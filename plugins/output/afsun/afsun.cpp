#include "afsun.h"
#include "json.h"
#include "unicode.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

using namespace std::chrono;
using json = common_json;

static constexpr size_t max_line = 2048;
static constexpr size_t max_chars = 64;

void afsun_trace::record(const char * event) const {
    if (!enabled) {
        return;
    }
    // No token IDs, text, approval codes, paths or session identifiers.
    json entry = {
        {"event", event}, {"monotonic_ns", duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count()},
        {"prefill_done", prefill_done}, {"prefill_tokens", prefill_tokens},
        {"prefill_batches", prefill_batches}, {"token_limit", token_limit},
        {"context_tokens", context_tokens}, {"batch_tokens", batch_tokens},
        {"threads", threads}, {"batch_threads", batch_threads},
        {"samples", samples}, {"generated_tokens", generated_tokens},
        {"decode_started", decode_started}, {"decode_completed", decode_completed},
        {"response_decodes", prefill_done ? decode_completed - prefill_batches : 0},
        {"decode_in_flight", decode_in_flight}, {"generation_done", generation_done},
        {"generated_bytes", generated_bytes}, {"parser_fed_bytes", parser_fed_bytes},
        {"visible_bytes", visible_bytes}, {"reasoning_bytes", reasoning_bytes}, {"utf8_suffix_bytes", utf8_suffix_bytes},
        {"pending_output_bytes", pending_output_bytes}, {"in_flight_bytes", in_flight_bytes},
        {"submitted_chunks", submitted_chunks}, {"accepted_chunks", accepted_chunks}, {"completed_chunks", completed_chunks},
    };
    fprintf(stderr, "AFSUN_TRACE %s\n", entry.dump().c_str());
}

static size_t scalar_size(const std::string & text, size_t pos) {
    auto cp = common_parse_utf8_codepoint(text, pos);
    if (cp.status == utf8_parse_result::INCOMPLETE) {
        return 0;
    }
    const uint32_t minimum[] = {0, 0, 0x80, 0x800, 0x10000};
    if (cp.status != utf8_parse_result::SUCCESS || cp.codepoint < minimum[cp.bytes_consumed] ||
            (cp.codepoint >= 0xd800 && cp.codepoint <= 0xdfff) || cp.codepoint > 0x10ffff) {
        throw afsun_error("invalid generated UTF-8");
    }
    return cp.bytes_consumed;
}

size_t afsun_utf8_prefix(const std::string & text) {
    size_t pos = 0;
    while (pos < text.size()) {
        size_t n = scalar_size(text, pos);
        if (!n) {
            break;
        }
        pos += n;
    }
    return pos;
}

afsun_output::afsun_output(const std::atomic<bool> & interrupted, afsun_trace * trace) : interrupted(interrupted), trace(trace) {
    connect_socket();
}

void afsun_output::connect_socket() {
    const char * runtime = getenv("XDG_RUNTIME_DIR");
    const char * home = getenv("HOME");
    std::string root = runtime ? runtime : home ? std::string(home) + "/.cache" : "";
    std::string path = root + "/afsun/external.sock";
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (root.empty() || root.front() != '/' || path.size() >= sizeof(addr.sun_path)) {
        throw afsun_error("invalid runtime directory", afsun_failure_kind::connection_failure);
    }
    memcpy(addr.sun_path, path.c_str(), path.size() + 1);
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0 || connect(fd, (sockaddr *) &addr, sizeof(addr)) < 0) {
        if (fd >= 0) {
            close(fd);
            fd = -1;
        }
        throw afsun_error("cannot connect to Afsun external socket", afsun_failure_kind::connection_failure);
    }
}

afsun_output::~afsun_output() {
    close(fd); // disconnect cancels any outstanding work
}

[[noreturn]] void afsun_output::fail(const std::string & message, afsun_failure_kind kind) {
    if (failure.empty()) {
        failure = message;
        failure_kind_ = kind;
        shutdown(fd, SHUT_RDWR); // discard pending text; never reconnect an ended session
    }
    throw afsun_error(failure, failure_kind_);
}

bool afsun_output::cancelled() noexcept {
    try {
        service();
        return false;
    } catch (const std::exception & e) {
        if (failure.empty()) {
            failure = e.what();
            failure_kind_ = dynamic_cast<const afsun_error *>(&e)
                ? static_cast<const afsun_error &>(e).kind : afsun_failure_kind::protocol_rejection;
            shutdown(fd, SHUT_RDWR);
        }
        return true;
    }
}

bool afsun_output::ready(clock::time_point deadline) {
    while (!interrupted.load()) {
        auto remaining = ceil<milliseconds>(deadline - clock::now());
        pollfd p{fd, POLLIN, 0};
        int rc = poll(&p, 1, std::min<int64_t>(100, std::max<int64_t>(0, remaining.count())));
        if (rc > 0) {
            return true;
        }
        if (rc < 0 && errno != EINTR) {
            fail("socket poll failed", afsun_failure_kind::connection_failure);
        }
        if (clock::now() >= deadline) {
            return false;
        }
    }
    fail("interrupted", afsun_failure_kind::user_cancellation);
}

void afsun_output::check(const std::function<void(bool)> & state_changed) {
    bool waiting = false;
    for (;;) {
        service();
        if (state_changed && producer_status_negotiated &&
                (!producer_status_reported || reported_state != (paused ? "paused" : "generating"))) {
            state_changed(paused);
            continue;
        }
        if (!paused) {
            return;
        }
        if (trace && !waiting) {
            trace->record("producer_paused_boundary");
            waiting = true;
        }
        ready(wakeup(clock::time_point::max()));
    }
}

void afsun_output::send_request(const json & request) {
    if (!failure.empty()) {
        fail(failure, failure_kind_);
    }
    if (interrupted.load()) {
        fail("interrupted", afsun_failure_kind::user_cancellation);
    }
    std::string line = request.dump() + "\n";
    if (line.size() > max_line) {
        fail("request exceeds 2048 bytes");
    }
    if (send(fd, line.data(), line.size(), MSG_NOSIGNAL) != (ssize_t) line.size()) {
        fail("socket write failed", afsun_failure_kind::connection_failure);
    }
}

static bool identifier(const std::string & s) {
    return !s.empty() && s.size() <= 128 &&
        s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
}

static std::string string_field(const json & reply, const char * key) {
    return reply.contains(key) && reply.at(key).is_string() ? reply.at(key).get<std::string>() : "";
}

static bool count_is(const json & reply, const char * key, size_t n) {
    return reply.contains(key) && reply.at(key).is_number_integer() && reply.at(key) == n;
}

bool afsun_output::read_frame(json & reply) {
    auto end = buffer.find('\n');
    if (end == std::string::npos) {
        if (buffer.size() >= max_line) {
            fail("oversized reply");
        }
        char bytes[max_line];
        ssize_t n = recv(fd, bytes, max_line - buffer.size(), MSG_DONTWAIT);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            if (!buffer.empty() && clock::now() >= partial_deadline) {
                fail("partial reply timeout", afsun_failure_kind::timeout);
            }
            return false;
        }
        if (n <= 0) {
            fail("session disconnected", afsun_failure_kind::connection_failure);
        }
        if (buffer.empty()) {
            partial_deadline = clock::now() + seconds(2);
        }
        buffer.append(bytes, n);
        end = buffer.find('\n');
        if (end == std::string::npos) {
            if (buffer.size() >= max_line) {
                fail("oversized reply");
            }
            return false;
        }
    }
    if (buffer.find('\0') < end) {
        fail("invalid reply");
    }
    reply = json::parse_no_throw(buffer.substr(0, end));
    buffer.erase(0, end + 1);
    partial_deadline = clock::now() + seconds(2);
    if (!reply.is_object() || !count_is(reply, "v", 1) || !reply.contains("ok")) {
        fail("invalid reply");
    }
    // Open's initial invalid_request is inspected by authorize before fail().
    return true;
}

bool afsun_output::control(const json & reply) {
    if (!(reply.at("ok") == true) || reply.contains("error")) {
        auto error = string_field(reply, "error");
        const auto kind = error == "unsupported_character" ? afsun_failure_kind::unsupported_character :
            error == "authorization_revoked" ? afsun_failure_kind::authorization_revoked :
            afsun_failure_kind::protocol_rejection;
        fail(identifier(error) ? error : "request denied", kind);
    }
    if (reply.contains("event")) {
        if (reply.at("event") == "producer_control") {
            if (!producer_controls_negotiated || reply.size() != 4 || !reply.contains("control") || !reply.at("control").is_object()) {
                fail("invalid producer control");
            }
            const auto & c = reply.at("control");
            if (c.contains("type") && c.at("type") == "inference_tolerance" && c.size() == 2 && c.contains("direction") &&
                    (c.at("direction") == "up" || c.at("direction") == "down")) {
                const float before = static_cast<float>(control_tolerance);
                const float delta = c.at("direction") == "up" ? 0.05f : -0.05f;
                control_tolerance = std::clamp(before + delta, 0.0f, 1.0f);
                const bool was_blocked = control_uncertainty && *control_uncertainty > before;
                const bool is_blocked = control_uncertainty && *control_uncertainty > control_tolerance;
                tolerance_blocking_edge = tolerance_blocking_edge || was_blocked != is_blocked;
                tolerance_changed = tolerance_changed || before != control_tolerance;
            } else if (manual_step_negotiated && c.size() == 2 && c.contains("type") && c.at("type") == "token_step" &&
                       c.contains("ready_id") && c.at("ready_id").is_number_integer() && c.at("ready_id").get<uint64_t>() > 0) {
                const uint64_t id = c.at("ready_id").get<uint64_t>();
                if (staged_token_step == 0) staged_token_step = id;
            } else {
                fail("invalid producer control");
            }
            return true;
        }
        if (!negotiated || reply.size() != 4 || reply.at("event") != "session_state" ||
                !reply.contains("state") || (reply.at("state") != "paused" && reply.at("state") != "running")) {
            fail("invalid session state");
        }
        bool next = reply.at("state") == "paused";
        pause_edge = true;
        advertised_ready_id = 0;
        staged_token_step = 0;
        if (paused && !next) {
            completion_deadline = clock::now() + completion_budget;
        }
        paused = next;
        if (trace) {
            trace->record(paused ? "pause_observed" : "resume_observed");
        }
        return true;
    }
    if (reply.contains("capabilities") && !session.empty()) {
        if (!negotiated || !probing || reply.contains("session") || reply.contains("accepted") ||
                reply.contains("complete") || reply.contains("closed") ||
                reply.at("capabilities") != std::vector<std::string>{"text"} ||
                !reply.contains("features") || reply.at("features") != negotiated_features ||
                !count_is(reply, "max_chars", max_chars) || !count_is(reply, "max_line_bytes", max_line) ||
                !count_is(reply, "max_in_flight", 1) || !reply.contains("state") ||
                reply.at("state") != (paused ? "paused" : "running")) {
            fail("invalid liveness reply");
        }
        probing = false; // no delivery credit or completion deadline extension
        return true;
    }
    return false;
}

bool afsun_output::take_tolerance_update(double & tolerance, bool & blocking_edge) noexcept {
    if (!tolerance_changed) return false;
    tolerance = control_tolerance;
    blocking_edge = tolerance_blocking_edge;
    tolerance_changed = false;
    tolerance_blocking_edge = false;
    return true;
}

void afsun_output::report_producer_status(double tolerance, std::optional<double> uncertainty, const char * state) {
    report_manual_status(tolerance, uncertainty, state, manual_status{});
}

uint64_t afsun_output::take_token_step() noexcept {
    const uint64_t id = staged_token_step;
    staged_token_step = 0;
    return id;
}

void afsun_output::report_manual_status(double tolerance, std::optional<double> uncertainty, const char * state,
                                        const manual_status & manual) {
    if (!producer_status_negotiated) return;
    control_tolerance = tolerance;
    control_uncertainty = uncertainty;
    if (!std::isfinite(tolerance) || tolerance < 0.0 || tolerance > 1.0 ||
            (uncertainty && (!std::isfinite(*uncertainty) || *uncertainty < 0.0 || *uncertainty > 1.0)) ||
            (strcmp(state, "generating") && strcmp(state, "paused") && strcmp(state, "idle"))) {
        fail("invalid producer status");
    }
    if (manual_step_required && (strcmp(manual.phase, "waiting") && strcmp(manual.phase, "blocked") &&
            strcmp(manual.phase, "generating") && strcmp(manual.phase, "output") && strcmp(manual.phase, "idle"))) fail("invalid manual status");
    if (manual_step_required) {
        const bool waiting = !strcmp(manual.phase, "waiting");
        const bool has_result = manual.result != nullptr;
        const char * mapped = waiting || !strcmp(manual.phase, "blocked") ? "paused" :
            !strcmp(manual.phase, "idle") ? "idle" : "generating";
        if ((waiting ? manual.ready_id == 0 : manual.ready_id != 0) || (manual.last_id == 0) != !has_result ||
                (has_result && strcmp(manual.result, "accepted") && strcmp(manual.result, "discarded")) || strcmp(state, mapped)) {
            fail("invalid manual status");
        }
    }
    if (producer_status_reported && reported_tolerance == tolerance && reported_uncertainty == uncertainty && reported_state == state &&
            (!manual_step_required || (reported_manual.phase == std::string(manual.phase) && reported_manual.committed == manual.committed &&
             reported_manual.ready_id == manual.ready_id && reported_manual.last_id == manual.last_id &&
             ((reported_manual.result == nullptr && manual.result == nullptr) || (reported_manual.result && manual.result && !strcmp(reported_manual.result, manual.result))) &&
             reported_manual.tolerance_enabled == manual.tolerance_enabled))) return;
    advertised_ready_id = manual_step_required && !strcmp(manual.phase, "waiting") ? manual.ready_id : 0;
    if (!advertised_ready_id) staged_token_step = 0;
    producer_status_pending = true;
    const auto deadline = clock::now() + seconds(10);
    while (probing) {
        liveness();
        json reply;
        if (read_frame(reply)) {
            if (!control(reply)) fail("unsolicited reply");
            continue;
        }
        if (clock::now() >= deadline) fail("liveness timeout", afsun_failure_kind::timeout);
        ready(wakeup(deadline));
    }
    json request = {{"v", 1}, {"op", "producer_status"}, {"session", session},
                    {"tolerance", tolerance}, {"state", state}};
    if (uncertainty) request["uncertainty"] = *uncertainty;
    if (manual_step_required) {
        json m = {{"phase", manual.phase}, {"committed", manual.committed}};
        if (!strcmp(manual.phase, "waiting")) m["ready_id"] = manual.ready_id;
        if (manual.last_id) m["last_id"] = manual.last_id;
        if (manual.result) m["result"] = manual.result;
        if (manual.tolerance_enabled) m["tolerance_enabled"] = true;
        request["manual"] = std::move(m);
    }
    send_request(request);
    const auto status_deadline = clock::now() + seconds(5);
    for (;;) {
        liveness();
        json reply;
        if (read_frame(reply)) {
            if (control(reply)) continue;
            if (reply.size() == 3 && count_is(reply, "v", 1) && reply.at("ok") == true &&
                    reply.contains("accepted") && reply.at("accepted") == true) {
                producer_status_reported = true;
                reported_tolerance = tolerance;
                reported_uncertainty = uncertainty;
                reported_state = state;
                reported_manual = manual;
                producer_status_pending = false;
                return;
            }
            fail("invalid producer status acknowledgement");
        }
        if (clock::now() >= status_deadline) fail("producer status acknowledgement timeout", afsun_failure_kind::timeout);
        ready(wakeup(status_deadline));
    }
}

void afsun_output::wait_for_event() {
    const bool before_paused = paused;
    service();
    if (tolerance_changed || paused != before_paused) {
        return;
    }
    if (!failure.empty()) fail(failure, failure_kind_);
    ready(wakeup(clock::time_point::max()));
    service();
}

void afsun_output::liveness() {
    if (!failure.empty()) {
        fail(failure, failure_kind_);
    }
    if (interrupted.load()) {
        fail("interrupted", afsun_failure_kind::user_cancellation);
    }
    if (!negotiated) {
        return;
    }
    auto now = clock::now();
    if (probing && now >= probe_deadline) {
        fail("liveness timeout", afsun_failure_kind::timeout);
    }
    if (!probing && !producer_status_pending && now >= next_probe) {
        send_request({{"v", 1}, {"op", "capabilities"}, {"session", session}});
        probing = true;
        next_probe = now + seconds(15);
        probe_deadline = now + seconds(10);
    }
}

// One reader, shared by synchronous waits and CPU worker 0's callback. The
// producer is blocked inside llama_process while that callback runs.
void afsun_output::service() {
    liveness();
    json reply;
    while (read_frame(reply)) {
        if (!control(reply)) {
            fail("unsolicited reply");
        }
        liveness();
    }
}

afsun_output::clock::time_point afsun_output::wakeup(clock::time_point deadline) const {
    if (negotiated) {
        deadline = std::min(deadline, probing ? probe_deadline : next_probe);
    }
    if (!buffer.empty()) {
        deadline = std::min(deadline, partial_deadline);
    }
    return deadline;
}

json afsun_output::receive(int timeout, bool completion) {
    auto deadline = clock::now() + seconds(timeout);
    if (completion) {
        completion_budget = seconds(timeout);
        completion_deadline = deadline;
    }
    for (;;) {
        liveness();
        auto active_deadline = completion ? (paused ? clock::time_point::max() : completion_deadline) : deadline;
        if (clock::now() >= active_deadline) {
            fail("reply timeout", afsun_failure_kind::timeout);
        }
        json reply;
        if (read_frame(reply)) {
            if (control(reply)) {
                continue;
            }
            return reply;
        }
        ready(wakeup(active_deadline));
    }
}

void afsun_output::authorize(const std::string & device, const std::string & layout) {
    std::vector<std::string> requested_features{"pause_resume"};
    if (producer_controls_required || manual_step_required) requested_features.push_back("producer_controls");
    requested_features.push_back("producer_status");
    if (manual_step_required) requested_features.push_back("manual_step_v1");
    json request = {{"v", 1}, {"op", "open"}, {"capability", "text"},
                    {"features", requested_features}};
    if (!device.empty()) {
        request["device"] = device;
    }
    if (!layout.empty()) {
        request["layout"] = layout;
    }
    send_request(request);
    json pending;
    auto deadline = clock::now() + seconds(5);
    while (!read_frame(pending)) {
        if (!ready(wakeup(deadline)) || clock::now() >= deadline) {
            fail("reply timeout", afsun_failure_kind::timeout);
        }
    }
    // Only this exact first response permits a single fresh legacy connection.
    // No pending approval, grant or text can have been observed or replayed.
    if (pending == json({{"v", 1}, {"ok", false}, {"error", "invalid_request"}})) {
        if (producer_controls_required || manual_step_required) {
            fail(manual_step_required ? "Afsun must support pause_resume, producer_controls, producer_status and manual_step_v1 for manual generation; update Afsun and retry" :
                 "Afsun does not support required pause/resume and producer_controls capabilities");
        }
        if (!buffer.empty()) {
            fail("unexpected data after negotiation rejection");
        }
        close(fd);
        fd = -1;
        connect_socket();
        request.erase("features");
        fprintf(stderr, "Afsun rejected feature negotiation; requesting fresh legacy approval.\n");
        send_request(request);
        pending = receive(5);
    } else if (control(pending)) {
        fail("unexpected open reply");
    }
    auto code = string_field(pending, "pending");
    if (!identifier(code) || pending.size() != 3) {
        fail("invalid approval code");
    }
    fprintf(stderr, "Compare device, layout and code in Afsun before approving: %s\n", code.c_str());
    auto grant = receive(65);
    session = string_field(grant, "session");
    auto selected = string_field(grant, "layout");
    if (!identifier(session) || !grant.contains("capabilities") ||
            !(grant.at("capabilities") == std::vector<std::string>{"text"}) ||
            !count_is(grant, "max_chars", max_chars) || !count_is(grant, "max_line_bytes", max_line) ||
            !count_is(grant, "max_in_flight", 1) || (selected != "us" && selected != "fa") ||
            (!layout.empty() && selected != layout)) {
        fail("unexpected text grant");
    }
    if (grant.contains("features")) {
        const auto features = grant.at("features");
        if (!features.is_array() || !grant.contains("state") || grant.at("state") != "running") {
            fail("Afsun did not grant the requested session controls");
        }
        negotiated_features.clear();
        for (const auto & feature : features) {
            if (!feature.is_string()) fail("invalid granted features");
            auto name = feature.get<std::string>();
            if (std::find(requested_features.begin(), requested_features.end(), name) == requested_features.end() ||
                    std::find(negotiated_features.begin(), negotiated_features.end(), name) != negotiated_features.end())
                fail("invalid granted features");
            negotiated_features.push_back(name);
        }
        if (negotiated_features.empty() || negotiated_features.front() != "pause_resume" ||
                (producer_controls_required && std::find(negotiated_features.begin(), negotiated_features.end(), "producer_controls") == negotiated_features.end()) ||
                (manual_step_required && negotiated_features != requested_features))
            fail(manual_step_required ? "Afsun grant is missing a required manual inference capability; update Afsun and retry" : "Afsun did not grant the requested session controls");
        negotiated = true;
        producer_controls_negotiated = std::find(negotiated_features.begin(), negotiated_features.end(), "producer_controls") != negotiated_features.end();
        producer_status_negotiated = std::find(negotiated_features.begin(), negotiated_features.end(), "producer_status") != negotiated_features.end();
        manual_step_negotiated = std::find(negotiated_features.begin(), negotiated_features.end(), "manual_step_v1") != negotiated_features.end();
        next_probe = clock::now() + seconds(15);
    } else if (producer_controls_required || manual_step_required) {
        fail("Afsun did not negotiate required producer_controls capability");
    }
    fprintf(stderr, "Afsun %s mode.\n", negotiated ? "pause/resume" : "legacy");
    fprintf(stderr, "Afsun authorized layout %s. Focus an empty editor within eight seconds.\n", selected.c_str());
}

void afsun_output::focus() {
    auto deadline = clock::now() + seconds(8);
    do {
        service();
        if (clock::now() >= deadline) {
            break;
        }
        ready(wakeup(deadline));
    } while (true);
    check();
}

void afsun_output::write(const std::string & text) {
    if (session.empty()) {
        fail("missing text grant");
    }
    size_t pos = 0;
    if (trace) {
        trace->pending_output_bytes = text.size();
        trace->record("output_pending");
    }
    while (pos < text.size()) {
        check();
        size_t start = pos;
        size_t count = 0;
        while (pos < text.size() && count < max_chars) {
            size_t n = scalar_size(text, pos);
            if (!n) {
                fail("truncated response UTF-8");
            }
            pos += n;
            ++count;
        }
        send_request({{"v", 1}, {"op", "text"}, {"session", session}, {"text", text.substr(start, pos - start)}});
        if (trace) {
            ++trace->submitted_chunks;
            trace->in_flight_bytes = pos - start;
            trace->record("chunk_submitted");
        }
        auto accepted = receive(5);
        if (accepted.size() != 3 || !count_is(accepted, "accepted", count)) {
            fail("invalid acceptance");
        }
        if (trace) {
            ++trace->accepted_chunks;
            trace->record("chunk_accepted");
        }
        auto complete = receive(7 * count + 10, true);
        if (complete.size() != 3 || !count_is(complete, "complete", count)) {
            fail("invalid completion");
        }
        if (trace) {
            ++trace->completed_chunks;
            trace->pending_output_bytes -= pos - start;
            trace->in_flight_bytes = 0;
            trace->record("chunk_completed");
        }
    }
}

void afsun_output::finish() {
    check();
    send_request({{"v", 1}, {"op", "close"}});
    auto reply = receive(2);
    if (reply.size() != 3 || !(reply.at("closed") == true)) {
        fail("invalid close acknowledgement");
    }
    session.clear();
    negotiated = false;
    failure = "session closed";
    shutdown(fd, SHUT_RDWR);
}
