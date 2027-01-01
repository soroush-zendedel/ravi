#include "afsun.h"
#include "afsun-chat.h"
#include "chat.h"
#include "common.h"
#include "log.h"
#include "manual-step.h"
#include "sampling.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <poll.h>
#include <unistd.h>

static_assert(std::atomic<bool>::is_always_lock_free, "signal handler requires lock-free stores");
static std::atomic<bool> interrupted{false};

bool afsun_interrupted() {
    return interrupted.load();
}

void afsun_interrupt() {
    interrupted.store(true);
}

static std::string read_prompt() {
    fprintf(stderr, "Enter one prompt before authorization:\n");
    std::string prompt;
    while (!afsun_interrupted()) {
        pollfd input{STDIN_FILENO, POLLIN, 0};
        int rc = poll(&input, 1, 100);
        if (rc == 0 || (rc < 0 && errno == EINTR)) {
            continue;
        }
        char bytes[4096];
        ssize_t n = rc < 0 ? -1 : read(STDIN_FILENO, bytes, sizeof(bytes));
        if (n < 0) {
            throw afsun_error("cannot read prompt");
        }
        auto end = std::find(bytes, bytes + n, '\n');
        prompt.append(bytes, end);
        if (prompt.size() > 1024 * 1024) {
            throw afsun_error("stdin prompt exceeds 1 MiB");
        }
        if (n == 0 || end != bytes + n) {
            if (prompt.empty()) {
                throw afsun_error("missing prompt");
            }
            return prompt;
        }
    }
    throw afsun_error("interrupted");
}

static void generate(common_params & params, llama_context * ctx, common_chat_session & chat,
                     common_sampler * sampler, llama_tokens & prompt, afsun_output & output, afsun_trace & trace,
                     ravi_session_result * result) {
    auto vocab = llama_model_get_vocab(llama_get_model(ctx));
    common_batch batch(ctx);
    llama_pos pos = 0;
    common_manual_step manual;
    if (params.manual_generation) manual.begin_turn();
    uint64_t last_step = 0;
    uint64_t current_ready_id = 0;
    const char * last_result = nullptr;
    const char * manual_phase = "generating";
    float active_tolerance = common_sampler_hesitation_tolerance(sampler);
    auto report_status = [&](std::optional<double> uncertainty, const char * state) {
        if (!params.manual_generation) {
            output.report_producer_status(active_tolerance, uncertainty, state);
            return;
        }
        afsun_output::manual_status ms;
        ms.phase = manual_phase;
        ms.committed = manual.committed.load();
        ms.ready_id = !strcmp(manual_phase, "waiting") ? current_ready_id : 0;
        ms.last_id = last_step;
        ms.result = last_result;
        ms.tolerance_enabled = params.sampling.hesitation == "pause";
        output.report_manual_status(active_tolerance, uncertainty, state, ms);
    };
    auto apply_controls = [&]() {
        double next_tolerance = active_tolerance;
        bool blocking_edge = false;
        const bool changed = output.take_tolerance_update(next_tolerance, blocking_edge);
        if (changed) {
            const bool old_uncertain = params.sampling.hesitation == "pause" &&
                common_hesitation_exceeds_tolerance(common_sampler_hesitation_score(sampler), active_tolerance);
            active_tolerance = static_cast<float>(next_tolerance);
            common_sampler_set_hesitation_tolerance(sampler, active_tolerance);
            if (params.manual_generation && params.sampling.hesitation == "pause") {
                const bool uncertain = common_hesitation_exceeds_tolerance(common_sampler_hesitation_score(sampler), active_tolerance);
                if (blocking_edge) manual.update_blockers(true, old_uncertain);
                manual.update_blockers(output.operator_paused(), uncertain);
            }
            if (params.sampling.hesitation_active_tolerance) {
                params.sampling.hesitation_active_tolerance->store(active_tolerance, std::memory_order_relaxed);
            }
            fprintf(stderr, "Afsun hesitation tolerance: %.2f\n", active_tolerance);
        }
        return changed;
    };
    auto check = [&]() {
        bool controls_changed = false;
        output.check([&](bool paused) {
            controls_changed = apply_controls() || controls_changed;
            if (params.manual_generation) {
                manual.update_blockers(paused, false);
                manual_phase = paused ? "blocked" : "generating";
            }
            auto uncertainty = common_sampler_hesitation_paused(sampler)
                ? std::optional<double>{common_sampler_hesitation_score(sampler)} : std::optional<double>{};
            report_status(uncertainty, paused ? "paused" : "generating");
        });
        controls_changed = apply_controls() || controls_changed;
        if (controls_changed && (!params.manual_generation || strcmp(manual_phase, "waiting"))) {
            if (params.manual_generation) {
                manual_phase = output.operator_paused() ? "blocked" : "generating";
            }
            const auto uncertainty = params.sampling.hesitation == "pause" && common_sampler_hesitation_paused(sampler)
                ? std::optional<double>{common_sampler_hesitation_score(sampler)} : std::optional<double>{};
            report_status(uncertainty, manual_phase && !strcmp(manual_phase, "blocked") ? "paused" : "generating");
        }
    };
    auto decode = [&](llama_token * tokens, int n) {
        check();
        batch.clear();
        for (int i = 0; i < n; ++i) {
            batch.add(tokens[i], pos++, 0, i == n - 1);
        }
        // Pause never aborts a partially evaluated graph: finish this one
        // llama_process call (at most n_batch prompt tokens, or one response
        // token), then block before sampling or scheduling another decode.
        ++trace.decode_started;
        trace.decode_in_flight = true;
        trace.record("decode_begin");
        int rc = llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, batch.get());
        trace.decode_in_flight = false;
        if (rc == 0) {
            ++trace.decode_completed;
            if (!trace.prefill_done) {
                trace.prefill_tokens += n;
                ++trace.prefill_batches;
            }
        }
        trace.record(rc == 0 ? "decode_end" : "decode_failed");
        if (!trace.prefill_done && trace.prefill_tokens == prompt.size()) {
            trace.prefill_done = true;
            trace.record("prefill_end");
        }
        check();
        if (rc != 0) {
            throw afsun_error("decode failed");
        }
    };
    trace.record("prefill_begin");
    for (size_t i = 0; i < prompt.size();) {
        size_t n = std::min<size_t>(llama_n_batch(ctx), prompt.size() - i);
        decode(prompt.data() + i, n);
        for (size_t j = i; j < i + n; ++j) {
            common_sampler_accept(sampler, prompt[j], false);
        }
        i += n;
    }

    std::vector<std::string> controls;
    for (auto id : params.sampling.preserved_tokens) {
        if (llama_vocab_is_control(vocab, id)) {
            controls.push_back(common_token_to_piece(vocab, id, true));
        }
    }
    std::string delivered;
    auto emit = [&](const common_chat_msg & msg) {
        if (msg.content.compare(0, delivered.size(), delivered) != 0) {
            throw afsun_error("chat parser revised delivered content");
        }
        trace.visible_bytes = msg.content.size();
        trace.reasoning_bytes = msg.reasoning_content.size();
        trace.pending_output_bytes = msg.content.size() - delivered.size();
        trace.record("parser_result");
        if (msg.content.size() > delivered.size()) {
            for (const auto & marker : controls) {
                if (!marker.empty() && msg.content.find(marker) != std::string::npos) {
                    throw afsun_error("chat parser exposed a control token");
                }
            }
            output.write(msg.content.substr(delivered.size()));
            delivered = msg.content;
        }
    };

    common_chat_input pending;
    size_t bytes = 0;
    size_t limit = llama_n_ctx(ctx) - prompt.size();
    if (params.n_predict >= 0) {
        limit = std::min<size_t>(limit, params.n_predict);
    }
    trace.token_limit = limit;
    if (result) {
        result->has_generated_tokens = true;
        result->has_effective_limit = true;
        result->effective_limit = limit;
    }
    trace.record("generation_begin");
    if (params.manual_generation && result) result->generation_mode = "manual";
    auto send_status = [&](std::optional<double> uncertainty, const char * producer_state, const char * phase, uint64_t ready_id = 0) {
        manual_phase = phase;
        current_ready_id = ready_id;
        afsun_output::manual_status ms;
        ms.phase = phase;
        ms.committed = manual.committed.load();
        ms.ready_id = ready_id;
        ms.last_id = last_step;
        ms.result = last_result;
        ms.tolerance_enabled = params.sampling.hesitation == "pause";
        output.report_manual_status(active_tolerance, uncertainty, producer_state, ms);
    };
    bool ended_by_eos = false;
    bool stopped_for_uncertainty = false;
    for (size_t i = 0; i < limit; ++i) {
        check();
        trace.record("sample_begin");
        common_sampling_state prepared = common_sampling_state::ready;
        if (params.manual_generation) {
            prepared = common_sampler_prepare(sampler, ctx, -1);
            if (prepared == common_sampling_state::invalid) throw afsun_error("hesitation uncertainty is unavailable for non-finite or transformed logits; disable backend sampling");
            if (prepared == common_sampling_state::stopped) {
                stopped_for_uncertainty = true;
                break;
            }
        }
        if (params.manual_generation && prepared != common_sampling_state::stopped) {
            bool uncertain = prepared == common_sampling_state::paused;
            manual.update_blockers(output.operator_paused(), uncertain);
            uint64_t ready_id = manual.arm();
            for (;;) {
                if (manual.blocked()) {
                    send_status(params.sampling.hesitation == "pause" ? std::optional<double>{common_sampler_hesitation_score(sampler)} : std::nullopt,
                                "paused", "blocked");
                } else {
                    ready_id = manual.arm();
                    send_status(params.sampling.hesitation == "pause" ? std::optional<double>{common_sampler_hesitation_score(sampler)} : std::nullopt,
                                "paused", "waiting", ready_id);
                }
                uint64_t request_id = output.take_token_step();
                if (!request_id) {
                    output.wait_for_event();
                    request_id = output.take_token_step();
                }
                output.service_pending();
                apply_controls();
                const bool next_uncertain = params.sampling.hesitation == "pause" &&
                    common_hesitation_exceeds_tolerance(common_sampler_hesitation_score(sampler), active_tolerance);
                if (output.operator_paused() || next_uncertain != uncertain) {
                    manual.update_blockers(output.operator_paused(), next_uncertain);
                    uncertain = next_uncertain;
                    ready_id = 0;
                    if (request_id) {
                        if (!(request_id == last_step && last_result && !strcmp(last_result, "accepted"))) {
                            last_step = request_id;
                            last_result = "discarded";
                        }
                        send_status(uncertain && params.sampling.hesitation == "pause"
                                        ? std::optional<double>{common_sampler_hesitation_score(sampler)} : std::nullopt,
                                    "paused", "blocked");
                    }
                    continue;
                }
                if (output.take_pause_edge()) {
                    manual.update_blockers(true, uncertain);
                    manual.update_blockers(false, uncertain);
                    if (request_id) {
                        if (!(request_id == last_step && last_result && !strcmp(last_result, "accepted"))) {
                            last_step = request_id;
                            last_result = "discarded";
                        }
                        send_status(uncertain ? std::optional<double>{common_sampler_hesitation_score(sampler)} : std::nullopt,
                                    "paused", uncertain ? "blocked" : "waiting", uncertain ? 0 : manual.arm());
                    }
                    continue;
                }
                if (request_id && manual.offer(request_id) && manual.try_consume()) {
                    last_step = request_id;
                    last_result = "accepted";
                    break;
                }
                if (request_id) {
                    if (!(request_id == last_step && last_result && !strcmp(last_result, "accepted"))) {
                        last_step = request_id;
                        last_result = "discarded";
                    }
                    send_status(uncertain ? std::optional<double>{common_sampler_hesitation_score(sampler)} : std::nullopt,
                                "paused", uncertain ? "blocked" : "waiting", uncertain ? 0 : manual.arm());
                }
                if (!request_id) continue;
            }
        }
        llama_token token = params.manual_generation ?
            (prepared == common_sampling_state::paused ? common_sampler_hesitation_resume_pending(sampler, ctx, -1) :
             common_sampler_sample_prepared(sampler, ctx, -1)) : common_sampler_sample(sampler, ctx, -1);
        if (trace.token_ids_enabled) fprintf(stderr, "AFSUN_TOKEN_ID %d\n", token);
        if (params.manual_generation) manual.record_commit(llama_vocab_is_eog(vocab, token));
        ++trace.samples;
        if (params.sampling.hesitation == "stop" && common_sampler_hesitation_invalid(sampler)) {
            throw afsun_error("hesitation uncertainty is unavailable for non-finite or transformed logits; disable backend sampling");
        }
        if (params.sampling.hesitation == "pause" && common_sampler_hesitation_invalid(sampler)) {
            throw afsun_error("hesitation uncertainty is unavailable for non-finite or transformed logits; disable backend sampling");
        }
        if (common_sampler_hesitation_stopped(sampler)) {
            stopped_for_uncertainty = true;
            if (result) {
                result->reason = ravi_session_end_reason::token_uncertainty_limit;
                result->generated_tokens = trace.generated_tokens;
                result->has_generated_tokens = true;
                result->hesitation_mode = params.sampling.hesitation;
                result->hesitation_tolerance = active_tolerance;
                result->has_hesitation_max = true;
                result->hesitation_max = common_sampler_hesitation_max(sampler);
                result->hesitation_scored = common_sampler_hesitation_scored(sampler);
            }
            trace.generation_done = true;
            trace.record("generation_end");
            break;
        }
        if (common_sampler_hesitation_paused(sampler)) {
            report_status(common_sampler_hesitation_score(sampler), "paused");
            fprintf(stderr, "Afsun hesitation pause: uncertainty %.6f; active tolerance %.6f. Waiting for authorized remote tolerance control.\n",
                    common_sampler_hesitation_score(sampler), active_tolerance);
            while (!common_sampler_hesitation_pending_permitted(sampler) || output.operator_paused()) {
                output.wait_for_event();
                apply_controls();
                report_status(common_sampler_hesitation_score(sampler),
                              output.operator_paused() ? "paused" : "generating");
            }
            token = common_sampler_hesitation_resume_pending(sampler, ctx, -1);
            if (token == LLAMA_TOKEN_NULL) {
                throw afsun_error("pending token distribution could not resume after hesitation pause");
            }
            report_status(std::nullopt, output.operator_paused() ? "paused" : "generating");
            if (trace.enabled) trace.record("hesitation_resumed");
        }
        if (!llama_vocab_is_eog(vocab, token)) {
            ++trace.generated_tokens;
        }
        if (params.manual_generation && result) result->permits_consumed = manual.consumed.load();
        if (result) result->generated_tokens = trace.generated_tokens;
        trace.record("sample_end");
        if (llama_vocab_is_eog(vocab, token) || i + 1 == limit) {
            // Sampling has actually ended, even if the final visible delta
            // still needs delivery. Keep this distinct from loop/drain exit.
            trace.generation_done = true;
            trace.record("generation_end");
        }
        check();
        if (params.manual_generation) send_status(std::nullopt, "generating",
            llama_vocab_is_eog(vocab, token) ? "generating" : "output");
        if (llama_vocab_is_eog(vocab, token)) {
            ended_by_eos = true;
            break;
        }
        common_sampler_accept(sampler, token, true);
        bool preserved = params.sampling.preserved_tokens.count(token) != 0;
        auto piece = common_token_to_piece(vocab, token, preserved);
        bytes += piece.size();
        trace.generated_bytes = bytes;
        if (bytes > 1024 * 1024) {
            throw afsun_error("response exceeds parser limit");
        }
        pending.append(piece, token);
        size_t end = afsun_utf8_prefix(pending.text);
        trace.utf8_suffix_bytes = pending.text.size() - end;
        trace.parser_fed_bytes += end;
        if (end) {
            emit(chat.feed(pending.substr(0, end)));
            pending = pending.substr(end);
        }
        if (i + 1 < limit) {
            decode(&token, 1);
        }
    }
    if (!trace.generation_done) {
        trace.generation_done = true;
        trace.record("generation_end");
    }
    if (result) {
        const size_t context_remaining = llama_n_ctx(ctx) > prompt.size() ? llama_n_ctx(ctx) - prompt.size() : 0;
        if (!stopped_for_uncertainty) result->reason = ravi_session_generation_end_reason(ended_by_eos, params.n_predict, context_remaining);
        result->hesitation_mode = params.sampling.hesitation;
        result->hesitation_tolerance = active_tolerance;
        if (params.sampling.hesitation != "off") {
            result->has_hesitation_max = common_sampler_hesitation_scored(sampler) > 0;
            result->hesitation_max = common_sampler_hesitation_max(sampler);
            result->hesitation_scored = common_sampler_hesitation_scored(sampler);
        }
    }
    trace.record("generation_loop_end");
    if (!pending.empty()) {
        throw afsun_error("truncated generated UTF-8");
    }
    emit(chat.finish());
    trace.record("producer_finished");
}

int afsun_run(common_params & params, ravi_session_result * result) {
    afsun_trace trace;
    const char * tracing = getenv("RAVI_AFSUN_TRACE");
    trace.enabled = tracing && strcmp(tracing, "1") == 0;
    const char * token_trace = getenv("RAVI_AFSUN_TRACE_TOKEN_IDS");
    trace.token_ids_enabled = token_trace && strcmp(token_trace, "1") == 0;
    if (params.manual_generation && result) result->generation_mode = "manual";
    try {
        common_log_set_verbosity_thold(LOG_LEVEL_ERROR);
        if (!params.server_base.empty() || params.model.path.empty() || !params.image.empty() ||
                !params.mmproj.path.empty() || !params.use_jinja || !params.enable_chat_template ||
                params.special || !params.antiprompt.empty() || params.sampling.backend_sampling ||
                params.sampling.grammar.type == COMMON_GRAMMAR_TYPE_OUTPUT_FORMAT ||
                params.sampling.reasoning_budget_tokens >= 0) {
            throw afsun_error("requires local text chat with Jinja, default special-token handling and no reverse prompts, schema, reasoning budget or backend sampling");
        }
        if (params.prompt.empty()) {
            params.prompt = read_prompt();
        }

        params.n_parallel = 1;
        params.warmup = false;
        params.load_progress_callback = [](float, void *) { return !afsun_interrupted(); };
        trace.record("model_load_begin");
        auto init = common_init_from_params(params);
        trace.record("model_load_end");
        auto ctx = init->context();
        auto model = init->model();
        if (!ctx || !model || llama_model_has_encoder(model) || !llama_model_has_decoder(model)) {
            throw afsun_error("cannot initialize local decoder model");
        }
        trace.context_tokens = llama_n_ctx(ctx);
        trace.batch_tokens = llama_n_batch(ctx);
        trace.threads = llama_n_threads(ctx);
        trace.batch_threads = llama_n_threads_batch(ctx);
        trace.record("model_ready");
        auto vocab = llama_model_get_vocab(model);
        auto templates = common_chat_templates_init(model, params.chat_template);
        common_chat_templates_inputs inputs;
        inputs.reasoning_format = COMMON_REASONING_FORMAT_DEEPSEEK;
        inputs.enable_thinking = params.enable_reasoning != 0 && common_chat_templates_support_enable_thinking(templates.get());
        inputs.chat_template_kwargs = params.default_template_kwargs;
        if (!params.system_prompt.empty()) {
            inputs.messages.emplace_back();
            inputs.messages.back().role = "system";
            inputs.messages.back().content = params.system_prompt;
        }
        inputs.messages.emplace_back();
        inputs.messages.back().role = "user";
        inputs.messages.back().content = params.prompt;
        common_chat_session chat(templates.get(), vocab, inputs);
        if (!chat.additional_stops().empty()) {
            throw afsun_error("template requires unsupported additional stops");
        }
        chat.apply_sampling(params.sampling);
        common_sampler_ptr sampler(common_sampler_init(model, params.sampling));
        if (params.sampling.hesitation != "off") {
            common_sampler_set_hesitation(sampler.get(), params.sampling.hesitation, params.sampling.hesitation_tolerance);
        }
        llama_tokens prompt;
        for (const auto & part : chat.prompt().parts) {
            auto tokens = common_tokenize(vocab, part.text, prompt.empty(), !part.is_input());
            prompt.insert(prompt.end(), tokens.begin(), tokens.end());
        }
        if (!sampler || prompt.empty() || prompt.size() >= llama_n_ctx(ctx)) {
            throw afsun_error("invalid sampler or prompt does not fit context");
        }

        afsun_output output(interrupted, trace.enabled ? &trace : nullptr);
        output.require_producer_controls(params.sampling.hesitation == "pause" || params.manual_generation);
        output.require_manual_step(params.manual_generation);
        output.authorize(params.afsun_device, params.afsun_layout);
        output.focus();
        if (params.manual_generation) {
            afsun_output::manual_status ms;
            ms.phase = "generating";
            ms.tolerance_enabled = params.sampling.hesitation == "pause";
            output.report_manual_status(common_sampler_hesitation_tolerance(sampler.get()), std::nullopt, "generating", ms);
        } else {
            output.report_producer_status(common_sampler_hesitation_tolerance(sampler.get()), std::nullopt, "generating");
        }
        // CPU worker 0 services the same adapter synchronously while this
        // producer waits in decode. It aborts only for terminal cancellation.
        llama_set_abort_callback(ctx, [](void * data) {
            return static_cast<afsun_output *>(data)->cancelled();
        }, &output);
        try {
            generate(params, ctx, chat, sampler.get(), prompt, output, trace, result);
        } catch (...) {
            llama_set_abort_callback(ctx, nullptr, nullptr);
            throw;
        }
        llama_set_abort_callback(ctx, nullptr, nullptr);
        if (params.manual_generation) {
            afsun_output::manual_status ms;
            ms.phase = "idle";
            ms.committed = result ? result->generated_tokens : trace.generated_tokens;
            ms.tolerance_enabled = params.sampling.hesitation == "pause";
            output.report_manual_status(common_sampler_hesitation_tolerance(sampler.get()), std::nullopt, "idle", ms);
        } else {
            output.report_producer_status(common_sampler_hesitation_tolerance(sampler.get()), std::nullopt, "idle");
        }
        output.finish();
        return 0;
    } catch (const afsun_error & e) {
        fprintf(stderr, "Afsun: %s\n", e.what());
        if (result) {
            switch (e.kind) {
                case afsun_failure_kind::unsupported_character:
                    result->reason = ravi_session_end_reason::unsupported_character;
                    break;
                case afsun_failure_kind::authorization_revoked:
                    result->reason = ravi_session_end_reason::authorization_revoked;
                    break;
                case afsun_failure_kind::connection_failure:
                    result->reason = ravi_session_end_reason::connection_failure;
                    break;
                case afsun_failure_kind::timeout:
                    result->reason = ravi_session_end_reason::timeout;
                    break;
                case afsun_failure_kind::user_cancellation:
                    result->reason = ravi_session_end_reason::user_cancellation;
                    break;
                case afsun_failure_kind::protocol_rejection:
                    result->reason = ravi_session_end_reason::afsun_rejection;
                    break;
            }
        }
    } catch (const std::exception &) {
        fprintf(stderr, "Afsun: invalid protocol data or chat processing failure\n");
        if (result) result->reason = ravi_session_end_reason::afsun_rejection;
    }
    return 1;
}
