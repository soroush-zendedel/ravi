#include "afsun.h"
#include "arg.h"
#include "configuration.h"
#include "json.h"
#include "ravi-tui.h"
#include "session-result.h"
#include "unicode.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <future>
#include <sstream>
#include <poll.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

using namespace std::chrono;
using json = common_json;
static void require(bool ok);

static void settings_and_results() {
    char xdg[] = "/tmp/ravi-settings-XXXXXX";
    require(mkdtemp(xdg) != nullptr);
    const char * old_xdg_value = getenv("XDG_CONFIG_HOME");
    const std::string old_xdg = old_xdg_value ? old_xdg_value : "";
    const bool had_xdg = old_xdg_value != nullptr;
    const char * old_predict_value = getenv("LLAMA_ARG_N_PREDICT");
    const std::string old_predict = old_predict_value ? old_predict_value : "";
    const bool had_predict = old_predict_value != nullptr;
    require(setenv("XDG_CONFIG_HOME", xdg, 1) == 0 && unsetenv("LLAMA_ARG_N_PREDICT") == 0);
    try {
        require(mkdir((std::string(xdg) + "/ravi").c_str(), 0700) == 0);
        ravi_configuration config;
        config.selected_profile = "focused";
        config.profiles.emplace("focused", ravi_configuration_profile{"focused", {}});
        ravi_configuration_save(config, ravi_configuration_path());
        std::string error;
        auto values = ravi_tui_inference_settings(config, "focused", error);
        require(error.empty() && values.size() == 12);
        require(values[10] == "Expression seed: 18 (default)");
        require(values[11] == "Generation mode: auto (default)");
        require(values[0].find("Context size: ") == 0 && values[0].find(" (default)") != std::string::npos);
        require(values[1].find("Generation token limit: ") == 0 && values[1].find(" (default)") != std::string::npos);
        require(values[4].find("Temperature: ") == 0 && values[4].find(" (default)") != std::string::npos);
        require(values[8] == "Hesitation mode: off (default)");
        require(values[9] == "Hesitation tolerance: 0.66 (default)");

        config.profiles.at("focused").settings = {{"--ctx-size", "4096"}, {"--predict", "256"}, {"--temp", "0.7"},
            {"--compute-policy", common_compute_backend_uses_openmp() ? "performance" : "human"},
            {"--hesitation", common_compute_backend_uses_openmp() ? "observe" : "pause"},
            {"--hesitation-tolerance", "0.35"}};
        if (!common_compute_backend_uses_openmp()) {
            config.profiles.at("focused").settings["--generation-mode"] = "manual";
            config.profiles.at("focused").settings["--poll"] = "0";
            config.profiles.at("focused").settings["--poll-batch"] = "0";
        }
        ravi_configuration_save(config, ravi_configuration_path());
        values = ravi_tui_inference_settings(config, "focused", error);
        require(error.empty() && values[0].find("Context size: 4096 (profile)") == 0);
        require(values[1].find("Generation token limit: 256 (profile)") == 0);
        require(values[4].find("Temperature: 0.7 (profile)") == 0);
        require(values[8].find(common_compute_backend_uses_openmp() ? "Hesitation mode: observe (profile)" :
                               "Hesitation mode: pause (profile)") == 0);
        require(values[9].find("Hesitation tolerance: 0.35 (profile)") == 0);
        require(values[10] == "Expression seed: 18 (default)");
        require(values[11] == (common_compute_backend_uses_openmp() ?
                "Generation mode: auto (default)" : "Generation mode: manual (profile)"));
        config.profiles.at("focused").settings["--seed"] = "37";
        ravi_configuration_save(config, ravi_configuration_path());
        values = ravi_tui_inference_settings(config, "focused", error);
        require(error.empty() && values[10] == "Expression seed: 37 (profile)");

        require(setenv("LLAMA_ARG_N_PREDICT", "128", 1) == 0);
        values = ravi_tui_inference_settings(config, "focused", error);
        require(error.empty() && values[1].find("Generation token limit: 128 (environment)") == 0);
    } catch (...) {
        if (had_xdg) setenv("XDG_CONFIG_HOME", old_xdg.c_str(), 1); else unsetenv("XDG_CONFIG_HOME");
        if (had_predict) setenv("LLAMA_ARG_N_PREDICT", old_predict.c_str(), 1); else unsetenv("LLAMA_ARG_N_PREDICT");
        unlink((std::string(xdg) + "/ravi/config.json").c_str());
        rmdir((std::string(xdg) + "/ravi").c_str());
        rmdir(xdg);
        throw;
    }
    if (had_xdg) setenv("XDG_CONFIG_HOME", old_xdg.c_str(), 1); else unsetenv("XDG_CONFIG_HOME");
    if (had_predict) setenv("LLAMA_ARG_N_PREDICT", old_predict.c_str(), 1); else unsetenv("LLAMA_ARG_N_PREDICT");
    unlink((std::string(xdg) + "/ravi/config.json").c_str());
    rmdir((std::string(xdg) + "/ravi").c_str());
    rmdir(xdg);

    ravi_session_result input;
    input.reason = ravi_session_end_reason::generation_token_limit;
    input.has_generated_tokens = true;
    input.generated_tokens = 256;
    input.has_effective_limit = true;
    input.effective_limit = 256;
    ravi_session_result output;
    require(ravi_session_result_from_json(ravi_session_result_to_json(input), output));
    const auto limit_text = ravi_session_result_display(output, 0);
    require(limit_text.find("Generation token limit reached") != std::string::npos &&
            limit_text.find("Generated tokens: 256") != std::string::npos &&
            limit_text.find("Effective generation limit: 256") != std::string::npos);
    input.reason = ravi_session_end_reason::generation_end;
    require(ravi_session_result_display(input, 0).find("EOS or stop condition") != std::string::npos);
    input.reason = ravi_session_end_reason::unsupported_character;
    require(ravi_session_result_display(input, 1).find("Allow newline setting") != std::string::npos);
    input.reason = ravi_session_end_reason::authorization_revoked;
    require(ravi_session_result_display(input, 1).find("authorization was revoked") != std::string::npos);
    input.reason = ravi_session_end_reason::user_cancellation;
    require(ravi_session_result_display(input, 130).find("User cancellation") != std::string::npos);
    input.reason = ravi_session_end_reason::unavailable;
    require(ravi_session_result_display(input, 1).find("end reason unavailable") != std::string::npos);
    input.reason = ravi_session_end_reason::token_uncertainty_limit;
    input.hesitation_mode = "stop";
    input.hesitation_tolerance = 0.25;
    input.has_hesitation_max = true;
    input.hesitation_max = 0.5;
    input.hesitation_scored = 4;
    ravi_session_result uncertainty_roundtrip;
    require(ravi_session_result_from_json(ravi_session_result_to_json(input), uncertainty_roundtrip));
    const auto uncertainty_text = ravi_session_result_display(uncertainty_roundtrip, 0);
    require(uncertainty_roundtrip.reason == ravi_session_end_reason::token_uncertainty_limit);
    require(uncertainty_text.find("Token uncertainty exceeded") != std::string::npos);
    require(uncertainty_text.find("Maximum uncertainty") != std::string::npos);
    require(uncertainty_roundtrip.generation_mode == "auto");
    input.generation_mode = "manual";
    input.permits_consumed = input.generated_tokens + 1;
    require(ravi_session_result_from_json(ravi_session_result_to_json(input), output));
    require(output.generation_mode == "manual" && output.permits_consumed == input.permits_consumed);
    require(ravi_session_result_display(output, 0).find("Steps consumed") != std::string::npos);
    input.permits_consumed = 0;
    require(!ravi_session_result_from_json(ravi_session_result_to_json(input), output));
    require(ravi_session_generation_end_reason(true, 256, 1024) == ravi_session_end_reason::generation_end);
    require(ravi_session_generation_end_reason(false, 256, 1024) == ravi_session_end_reason::generation_token_limit);
    require(ravi_session_generation_end_reason(false, 1024, 256) == ravi_session_end_reason::context_limit);
}

static void require(bool ok) {
    if (!ok) {
        throw std::runtime_error("Afsun test failed");
    }
}

struct endpoint {
    char root[64] = "/tmp/llama-afsun-XXXXXX";
    sockaddr_un addr{};
    int listener;
    int fd = -1;

    endpoint() {
        require(mkdtemp(root) && setenv("XDG_RUNTIME_DIR", root, 1) == 0);
        require(mkdir((std::string(root) + "/afsun").c_str(), 0700) == 0);
        addr.sun_family = AF_UNIX;
        snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/afsun/external.sock", root);
        listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        require(bind(listener, (sockaddr *) &addr, sizeof(addr)) == 0 && listen(listener, 1) == 0);
    }

    ~endpoint() {
        close(fd);
        close(listener);
        unlink(addr.sun_path);
        rmdir((std::string(root) + "/afsun").c_str());
        rmdir(root);
    }

    json read_request() {
        std::string line;
        char c;
        while (recv(fd, &c, 1, 0) == 1) {
            if (c == '\n') {
                return json::parse(line);
            }
            line += c;
            require(line.size() < 2048);
        }
        throw std::runtime_error("missing request");
    }

    void send_line(const std::string & data) {
        require(send(fd, data.data(), data.size(), MSG_NOSIGNAL) == (ssize_t) data.size());
    }

    void start(bool overrides = false, bool features = true, bool pending = true, bool producer = false, bool manual = false) {
        pollfd p{listener, POLLIN, 0};
        require(poll(&p, 1, 15000) == 1);
        fd = accept(listener, nullptr, nullptr);
        timeval timeout{20, 0};
        require(setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0);
        json expected = {{"v", 1}, {"op", "open"}, {"capability", "text"}};
        if (features) {
            expected["features"] = manual ? std::vector<std::string>{"pause_resume", "producer_controls", "producer_status", "manual_step_v1"} :
                producer ? std::vector<std::string>{"pause_resume", "producer_controls", "producer_status"}
                                             : std::vector<std::string>{"pause_resume", "producer_status"};
        }
        if (overrides) {
            expected["device"] = "mock";
            expected["layout"] = "fa";
        }
        require(read_request() == expected);
        if (!pending) { return; }
        send_line("{\"v\":1,");
        send_line("\"ok\":true,\"pending\":\"manual\"}\n");
    }

    void grant(bool fa = false, bool negotiated = false, bool probe = false, bool paused = false, bool producer = false, bool manual = false) {
        json reply = {{"v", 1}, {"ok", true}, {"session", "token"}, {"layout", fa ? "fa" : "us"},
                      {"capabilities", std::vector<std::string>{"text"}}, {"max_chars", 64},
                      {"max_in_flight", 1}, {"max_line_bytes", 2048}};
        if (negotiated) {
            reply["features"] = manual ? std::vector<std::string>{"pause_resume", "producer_controls", "producer_status", "manual_step_v1"} :
                producer ? std::vector<std::string>{"pause_resume", "producer_controls", "producer_status"}
                                          : std::vector<std::string>{"pause_resume", "producer_status"};
            reply["state"] = paused ? "paused" : "running";
        }
        if (probe) { reply.erase("session"); }
        send_line(reply.dump() + "\n");
    }

    void state(bool paused) {
        send_line(json({{"v", 1}, {"ok", true}, {"event", "session_state"},
                        {"state", paused ? "paused" : "running"}}).dump() + "\n");
    }

    void ack(const char * key, size_t count) {
        json reply = {{"v", 1}, {"ok", true}, {key, count}};
        send_line(reply.dump() + "\n");
    }

    void error(const std::string & reason) {
        json reply = {{"v", 1}, {"ok", false}, {"error", reason}};
        send_line(reply.dump() + "\n");
    }

    void finish() {
        send_line("{\"v\":1,\"ok\":true,\"closed\":true}\n");
    }
};

static void arguments() {
    auto parse = [](std::vector<std::string> args) {
        args.insert(args.end(), {"-m", "mock.gguf"});
        std::vector<char *> argv;
        for (auto & arg : args) {
            argv.push_back(arg.data());
        }
        common_params params;
        require(common_params_parse(argv.size(), argv.data(), params, LLAMA_EXAMPLE_CLI));
        return params;
    };
    auto normal = parse({"llama-cli", "--offline"});
    require(!normal.output_afsun && normal.out_file.empty());
    require(normal.compute.policy == common_compute_policy::performance);
    require(normal.compute.decode.n_threads == normal.compute.prefill.n_threads);
    require(normal.compute.decode.poll == 50 && normal.compute.prefill.poll == 50);
    const auto default_report = common_compute_settings_format(normal.compute);
    require(default_report.find("Compute policy: performance") != std::string::npos);
    require(default_report.find(common_compute_backend_uses_openmp() ? "Compiled CPU backend: OpenMP" :
                                "Compiled CPU backend: GGML persistent workers") != std::string::npos);
    require(default_report.find("Prefill/decode worker pool: shared") != std::string::npos);
    for (auto flag : {"--output", "-o", "--output-file"}) {
        auto file = parse({"llama-cli", "--offline", flag, "result.txt"});
        require(!file.output_afsun && file.out_file == "result.txt");
    }
    require(parse({"llama-cli", "--offline", "--output-file", "afsun"}).out_file == "afsun");
    auto defaults = parse({"llama-cli", "--offline", "--output", "afsun"});
    require(defaults.output_afsun && defaults.afsun_device.empty() && defaults.afsun_layout.empty());

    if (common_compute_backend_uses_openmp()) {
        std::vector<std::string> args{"llama-cli", "--offline", "--compute-policy", "human", "-m", "mock.gguf"};
        std::vector<char *> argv;
        for (auto & arg : args) { argv.push_back(arg.data()); }
        common_params unsupported;
        require(!common_params_parse(argv.size(), argv.data(), unsupported, LLAMA_EXAMPLE_CLI));
        args = {"llama-cli", "--offline", "--compute-policy", "human", "--poll", "0", "--poll-batch", "0",
                "--hesitation", "pause", "-m", "mock.gguf"};
        argv.clear();
        for (auto & arg : args) { argv.push_back(arg.data()); }
        common_params unsupported_pause;
        require(!common_params_parse(argv.size(), argv.data(), unsupported_pause, LLAMA_EXAMPLE_CLI));
    } else {
        auto human = parse({"llama-cli", "--offline", "--compute-policy", "human"});
        require(human.compute.policy == common_compute_policy::human);
        require(human.compute.decode.poll == 0 && human.compute.prefill.poll == 0);

        auto overrides = parse({"llama-cli", "--offline", "--compute-policy", "human", "--poll", "20",
                                "--poll-batch", "1", "-t", "4", "-tb", "3", "--cpu-range", "0-3",
                                "--cpu-range-batch", "4-5", "--cpu-strict", "1", "--cpu-strict-batch", "0"});
        require(overrides.compute.decode.n_threads == 4 && overrides.compute.prefill.n_threads == 3);
        require(overrides.compute.decode.poll == 20 && overrides.compute.prefill.poll == 1);
        require(overrides.compute.decode.strict_cpu && !overrides.compute.prefill.strict_cpu);
        require(overrides.compute.decode.mask_valid && overrides.compute.prefill.mask_valid);
        require(overrides.compute.decode.cpumask[0] && overrides.compute.prefill.cpumask[4]);
    }

    for (auto args : {std::vector<std::string>{"llama-cli", "--poll", "101"},
                      std::vector<std::string>{"llama-cli", "--poll-batch", "2"}}) {
        args.push_back("--offline");
        args.push_back("-m");
        args.push_back("mock.gguf");
        std::vector<char *> argv;
        for (auto & arg : args) { argv.push_back(arg.data()); }
        common_params invalid;
        require(!common_params_parse(argv.size(), argv.data(), invalid, LLAMA_EXAMPLE_CLI));
    }
}

static void protocol() {
    const std::string fa = u8"\u0645\u06cc\u200c\u0631\u0648\u0645";
    std::string pending;
    std::string result;
    for (char c : fa) {
        pending += c;
        auto n = afsun_utf8_prefix(pending);
        result += pending.substr(0, n);
        pending.erase(0, n);
        require(pending.size() <= 3);
    }
    require(result == fa && pending.empty());
    for (auto bad : {"\x80", "\xc0\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80"}) {
        try {
            afsun_utf8_prefix(bad);
            require(false);
        } catch (const afsun_error &) {}
    }

    for (auto reason : {"success", "denied", "idle", "physical_input", "unsupported_character",
                        "malformed", "oversize", "disconnect", "order", "count", "truncated"}) {
        std::string mode(reason);
        printf("protocol %s\n", reason);
        endpoint peer;
        bool overrides = mode == "success";
        std::atomic<bool> interrupted{false};
        auto client = std::async(std::launch::async, [&]() -> std::string {
            try {
                afsun_output out(interrupted);
                out.authorize(overrides ? "mock" : "", overrides ? "fa" : "");
                if (mode == "idle") {
                    out.focus();
                }
                out.write(std::string(64, 'a') + fa + "\"\\\n\t");
                if (mode == "truncated") {
                    out.write("\xe2");
                }
                out.finish();
                return "success";
            } catch (const afsun_error & e) {
                if (mode == "unsupported_character") require(e.kind == afsun_failure_kind::unsupported_character);
                if (mode == "idle") require(e.kind == afsun_failure_kind::authorization_revoked);
                if (mode == "denied") require(e.kind == afsun_failure_kind::protocol_rejection);
                if (mode == "disconnect") require(e.kind == afsun_failure_kind::connection_failure);
                return e.what();
            }
        });
        peer.start(overrides);
        if (mode == "denied") {
            peer.error("denied");
        } else {
            peer.grant(overrides);
            if (mode == "idle") {
                peer.error("authorization_revoked");
            } else {
                auto first = peer.read_request();
                require(first.at("session") == "token" && first.at("text") == std::string(64, 'a'));
                if (mode == "malformed") {
                    peer.send_line("{\n");
                } else if (mode == "oversize") {
                    peer.send_line(std::string(2048, 'x'));
                } else if (mode == "disconnect") {
                    shutdown(peer.fd, SHUT_RDWR);
                } else if (mode == "unsupported_character") {
                    peer.error(mode);
                } else if (mode == "order") {
                    peer.ack("complete", 64);
                } else if (mode == "count") {
                    peer.ack("accepted", 63);
                } else {
                    peer.ack("accepted", 64);
                    pollfd p{peer.fd, POLLIN, 0};
                    require(poll(&p, 1, 50) == 0);
                    if (mode == "physical_input") {
                        peer.error(mode);
                    } else {
                        peer.ack("complete", 64);
                        require(peer.read_request().at("text") == fa + "\"\\\n\t");
                        peer.ack("accepted", 10);
                        peer.ack("complete", 10);
                        if (mode == "success") {
                            require(peer.read_request().at("op") == "close");
                            peer.finish();
                        }
                    }
                }
            }
        }
        auto status = client.get();
        require((status == "success") == (mode == "success"));
        if (mode == "idle") {
            require(status == "authorization_revoked");
        }
        if (mode == "physical_input" || mode == "unsupported_character" || mode == "denied") {
            require(status == mode);
        }
    }
}

// The server and producer synchronize at protocol frames and promises. No
// scheduling sleeps are needed to force state at a producer boundary.
static void negotiation() {
    for (auto mode : {"fallback", "fallback_denied", "late_invalid", "denied"}) {
        endpoint peer;
        std::atomic<bool> interrupted{false};
        auto client = std::async(std::launch::async, [&]() -> std::string {
            try {
                afsun_output out(interrupted);
                out.authorize("mock", "fa");
                out.write("a");
                out.finish();
                return "success";
            } catch (const afsun_error & e) { return e.what(); }
        });
        std::string test(mode);
        bool fallback = test == "fallback" || test == "fallback_denied";
        peer.start(true, true, test == "late_invalid");
        peer.error(test == "denied" ? "denied" : "invalid_request");
        if (fallback) {
            close(peer.fd);
            peer.fd = -1;
            peer.start(true, false);
            if (test == "fallback_denied") {
                peer.error("invalid_request");
            } else {
                peer.grant(true);
                require(peer.read_request().at("text") == "a");
                peer.ack("accepted", 1);
                peer.ack("complete", 1);
                require(peer.read_request().at("op") == "close");
                peer.finish();
            }
        }
        require(client.wait_for(seconds(3)) == std::future_status::ready);
        require(client.get() == (test == "fallback" ? "success" : test == "denied" ? "denied" : "invalid_request"));
        pollfd p{peer.listener, POLLIN, 0};
        require(poll(&p, 1, 0) == 0); // no further authorization attempts
    }
}

static void producer_controls() {
    {
        printf("producer controls unsupported negotiation\n");
        endpoint peer;
        std::atomic<bool> interrupted{false};
        auto client = std::async(std::launch::async, [&]() {
            afsun_output out(interrupted);
            out.require_producer_controls(true);
            try {
                out.authorize("", "");
                return std::string("unexpected success");
            } catch (const afsun_error & e) { return std::string(e.what()); }
        });
        peer.start(false, true, false, true);
        peer.error("invalid_request");
        require(client.wait_for(seconds(3)) == std::future_status::ready);
        require(client.get().find("required pause/resume and producer_controls") != std::string::npos);
        pollfd p{peer.listener, POLLIN, 0};
        require(poll(&p, 1, 0) == 0); // required controls never fall back to keyboard output
    }
    {
        printf("producer controls event and operator pause\n");
        endpoint peer;
        std::atomic<bool> interrupted{false};
        std::promise<void> authorized;
        auto authorized_future = authorized.get_future();
        std::promise<void> control_seen;
        auto control_seen_future = control_seen.get_future();
        auto client = std::async(std::launch::async, [&]() {
            afsun_output out(interrupted);
            out.require_producer_controls(true);
            out.authorize("", "");
            authorized.set_value();
            out.wait_for_event();
            double tolerance = 0.0;
            bool edge = false;
            require(out.take_tolerance_update(tolerance, edge) && std::abs(tolerance - 0.05) < 1e-6 && !edge);
            require(out.operator_paused());
            control_seen.set_value();
            out.wait_for_event();
            require(!out.operator_paused());
            return std::string("success");
        });
        peer.start(false, true, true, true);
        peer.grant(false, true, false, false, true);
        require(authorized_future.wait_for(seconds(3)) == std::future_status::ready);
        peer.send_line(json({{"v", 1}, {"ok", true}, {"event", "session_state"}, {"state", "paused"}}).dump() + "\n" +
            json({{"v", 1}, {"ok", true}, {"event", "producer_control"},
                {"control", {{"type", "inference_tolerance"}, {"direction", "up"}}}}).dump() + "\n");
        require(control_seen_future.wait_for(seconds(3)) == std::future_status::ready);
        peer.state(false);
        require(client.wait_for(seconds(3)) == std::future_status::ready);
        require(client.get() == "success");
    }
    for (auto mode : {"revoked", "interrupted", "disconnected"}) {
        endpoint peer;
        std::atomic<bool> interrupted{false};
        std::promise<void> authorized;
        auto authorized_future = authorized.get_future();
        std::promise<void> waiting;
        auto waiting_future = waiting.get_future();
        auto client = std::async(std::launch::async, [&]() {
            afsun_output out(interrupted);
            out.require_producer_controls(true);
            try {
                out.authorize("", "");
                authorized.set_value();
                out.wait_for_event();
                waiting.set_value();
                out.wait_for_event(); // no output chunk is outstanding
                return std::string("unexpected success");
            } catch (const afsun_error & e) { return std::string(e.what()); }
        });
        peer.start(false, true, true, true);
        peer.grant(false, true, false, false, true);
        require(authorized_future.wait_for(seconds(3)) == std::future_status::ready);
        peer.state(true);
        require(waiting_future.wait_for(seconds(3)) == std::future_status::ready);
        if (std::string(mode) == "revoked") {
            peer.error("authorization_revoked");
        } else if (std::string(mode) == "interrupted") {
            interrupted.store(true);
        } else {
            shutdown(peer.fd, SHUT_RDWR);
        }
        require(client.wait_for(seconds(3)) == std::future_status::ready);
        const auto error = client.get();
        require(error != "unexpected success");
        if (std::string(mode) == "revoked") require(error == "authorization_revoked");
        if (std::string(mode) == "interrupted") require(error == "interrupted");
        if (std::string(mode) == "disconnected") require(error == "session disconnected");
    }
}

static void producer_status() {
    printf("producer status feedback\n");
    {
        endpoint peer;
        std::atomic<bool> interrupted{false};
        std::promise<void> reported;
        auto client = std::async(std::launch::async, [&]() {
            afsun_output out(interrupted);
            out.require_producer_controls(true);
            out.authorize("", "");
            require(out.producer_status_supported());
            out.report_producer_status(0.7, 0.72, "paused");
            require(out.operator_paused());
            double tolerance = 0.0;
            bool edge = false;
            require(out.take_tolerance_update(tolerance, edge) && std::abs(tolerance - 0.75) < 1e-9 && edge);
            reported.set_value();
            out.report_producer_status(0.7, 0.72, "paused"); // unchanged snapshots are suppressed
            out.report_producer_status(0.75, std::nullopt, "generating");
            return std::string("success");
        });
        peer.start(false, true, true, true);
        peer.grant(false, true, false, false, true);
        auto request = peer.read_request();
        const auto first_status = json({{"v", 1}, {"op", "producer_status"}, {"session", "token"},
                                        {"tolerance", 0.7}, {"uncertainty", 0.72}, {"state", "paused"}});
        require(request.size() == 6 && request.at("v") == 1 && request.at("op") == "producer_status" &&
                request.at("session") == "token" && request.at("tolerance").get<double>() == 0.7 &&
                request.at("uncertainty").get<double>() == 0.72 && request.at("state") == "paused");
        peer.state(true);
        for (const char * direction : {"up", "down", "up"}) {
            peer.send_line(json({{"v", 1}, {"ok", true}, {"event", "producer_control"},
                {"control", {{"type", "inference_tolerance"}, {"direction", direction}}}}).dump() + "\n");
        }
        peer.send_line(json({{"v", 1}, {"ok", true}, {"accepted", true}}).dump() + "\n");
        require(reported.get_future().wait_for(seconds(3)) == std::future_status::ready);
        request = peer.read_request();
        require(request.size() == 5 && request.at("v") == 1 && request.at("op") == "producer_status" &&
                request.at("session") == "token" && request.at("tolerance").get<double>() == 0.75 &&
                request.at("state") == "generating" && !request.contains("uncertainty"));
        peer.send_line(json({{"v", 1}, {"ok", true}, {"accepted", true}}).dump() + "\n");
        require(client.wait_for(seconds(3)) == std::future_status::ready);
        require(client.get() == "success");
    }
    {
        endpoint peer;
        std::atomic<bool> interrupted{false};
        auto client = std::async(std::launch::async, [&]() {
            afsun_output out(interrupted);
            out.authorize("", "");
            require(!out.producer_status_supported());
            out.report_producer_status(0.5, std::nullopt, "generating");
            return std::string("success");
        });
        peer.start();
        peer.send_line(json({{"v", 1}, {"ok", true}, {"session", "token"}, {"layout", "us"},
            {"capabilities", std::vector<std::string>{"text"}}, {"max_chars", 64},
            {"max_in_flight", 1}, {"max_line_bytes", 2048},
            {"features", std::vector<std::string>{"pause_resume"}}, {"state", "running"}}).dump() + "\n");
        require(client.wait_for(seconds(3)) == std::future_status::ready);
        require(client.get() == "success");
        char byte;
        require(recv(peer.fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT) == 0); // EOF, with no unsupported request
    }
    {
        endpoint peer;
        std::atomic<bool> interrupted{false};
        auto client = std::async(std::launch::async, [&]() {
            afsun_output out(interrupted);
            out.require_producer_controls(true);
            try {
                out.authorize("", "");
                out.report_producer_status(0.5, std::nullopt, "generating");
                return std::string("unexpected success");
            } catch (const afsun_error & e) { return std::string(e.what()); }
        });
        peer.start(false, true, true, true);
        peer.grant(false, true, false, false, true);
        require(peer.read_request().at("op") == "producer_status");
        peer.error("authorization_revoked");
        require(client.wait_for(seconds(3)) == std::future_status::ready);
        require(client.get() == "authorization_revoked");
    }
}

static void manual_step_protocol() {
    printf("manual step protocol\n");
    {
        endpoint peer;
        std::atomic<bool> interrupted{false};
        std::promise<uint64_t> selected;
        auto future = selected.get_future();
        auto client = std::async(std::launch::async, [&]() {
            afsun_output out(interrupted);
            out.require_producer_controls(true);
            out.require_manual_step(true);
            out.authorize("", "");
            afsun_output::manual_status status;
            status.phase = "waiting";
            status.ready_id = 7;
            out.report_manual_status(0.66, std::nullopt, "paused", status);
            selected.set_value(out.take_token_step());
            status.phase = "generating";
            status.committed = 7;
            status.ready_id = 0;
            status.last_id = 7;
            status.result = "accepted";
            out.report_manual_status(0.66, std::nullopt, "generating", status);
            return std::string("success");
        });
        peer.start(false, true, true, false, true);
        peer.grant(false, true, false, false, false, true);
        auto request = peer.read_request();
        require(request.at("manual").at("phase") == "waiting" && request.at("manual").at("ready_id") == 7 &&
                request.at("state") == "paused" && !request.contains("uncertainty") && request.at("tolerance") == 0.66);
        peer.send_line(json({{"v", 1}, {"ok", true}, {"event", "producer_control"},
            {"control", {{"type", "token_step"}, {"ready_id", 7}}}}).dump() + "\n");
        peer.send_line(json({{"v", 1}, {"ok", true}, {"accepted", true}}).dump() + "\n");
        require(future.wait_for(seconds(3)) == std::future_status::ready && future.get() == 7);
        request = peer.read_request();
        require(request.at("manual").at("phase") == "generating" && request.at("manual").at("committed") == 7 &&
                request.at("manual").at("last_id") == 7 && request.at("manual").at("result") == "accepted" &&
                request.at("state") == "generating");
        peer.send_line(json({{"v", 1}, {"ok", true}, {"accepted", true}}).dump() + "\n");
        require(client.wait_for(seconds(3)) == std::future_status::ready && client.get() == "success");
    }
    {
        endpoint peer;
        std::atomic<bool> interrupted{false};
        auto client = std::async(std::launch::async, [&]() {
            afsun_output out(interrupted);
            out.require_manual_step(true);
            try { out.authorize("", ""); return std::string("unexpected success"); }
            catch (const afsun_error & e) { return std::string(e.what()); }
        });
        peer.start(false, true, true, false, true);
        peer.grant(false, true, false, false, true, false); // producer controls grant lacks manual_step_v1
        require(client.wait_for(seconds(3)) == std::future_status::ready);
        const auto error = client.get();
        require(error.find("manual inference capability") != std::string::npos);
    }
    {
        endpoint peer;
        std::atomic<bool> interrupted{false};
        auto client = std::async(std::launch::async, [&]() {
            afsun_output out(interrupted);
            out.require_manual_step(true);
            try { out.authorize("", ""); return std::string("unexpected success"); }
            catch (const afsun_error & e) { return std::string(e.what()); }
        });
        peer.start(false, true, false, false, true);
        peer.send_line("{\"v\":1,\"ok\":false,\"error\":\"invalid_request\"}\n");
        require(client.wait_for(seconds(3)) == std::future_status::ready);
        require(client.get().find("manual_step_v1") != std::string::npos);
        pollfd p{peer.listener, POLLIN, 0};
        require(poll(&p, 1, 0) == 0); // manual mode never opens a legacy retry connection
    }
}

static void pause_boundaries() {
    for (auto mode : {"resume", "revoke", "interrupt", "disconnect", "cancel", "malformed", "partial"}) {
        printf("pause boundary %s\n", mode);
        endpoint peer;
        std::atomic<bool> interrupted{false};
        std::atomic<int> generated{0};
        std::promise<void> enter, observed, proceed;
        auto enter_future = enter.get_future();
        auto proceed_future = proceed.get_future();
        auto client = std::async(std::launch::async, [&]() -> std::string {
            afsun_output out(interrupted);
            try {
                out.authorize("", "");
                enter_future.get();
                // Model callback must observe pause without aborting the current
                // operation. A safe boundary then blocks before any new work.
                require(!out.cancelled());
                observed.set_value();
                proceed_future.get();
                for (int i = 0; i < 3; ++i) {
                    out.check();
                    ++generated;
                    out.write(std::string(65, char('a' + i)));
                }
                out.finish();
                return "success";
            } catch (const afsun_error & e) {
                std::string error = e.what();
                // A caught terminal error cannot revive this object.
                interrupted.store(false);
                try { out.write("MUST NOT SEND"); require(false); } catch (const afsun_error &) {}
                return error;
            }
        });
        peer.start();
        peer.grant(false, true);
        peer.state(true);
        enter.set_value();
        require(observed.get_future().wait_for(seconds(3)) == std::future_status::ready);
        require(generated == 0);
        proceed.set_value();
        std::string test(mode);
        if (test == "resume") {
            peer.state(false);
            std::string received;
            for (int i = 0; i < 3; ++i) {
                auto first = peer.read_request();
                require(first.at("text") == std::string(64, char('a' + i)));
                received += first.at("text").get<std::string>();
                peer.state(true); // before acceptance, while waiting for completion
                peer.ack("accepted", 64);
                peer.state(false);
                // Complete and pause in one write: next chunk cannot pass check.
                peer.send_line("{\"v\":1,\"ok\":true,\"complete\":64}\n"
                               "{\"v\":1,\"ok\":true,\"event\":\"session_state\",\"state\":\"paused\"}\n");
                peer.state(false);
                auto last = peer.read_request();
                require(last.at("text") == std::string(1, char('a' + i)));
                received += last.at("text").get<std::string>();
                peer.ack("accepted", 1);
                peer.ack("complete", 1);
            }
            require(received == std::string(65, 'a') + std::string(65, 'b') + std::string(65, 'c'));
            require(peer.read_request().at("op") == "close");
            peer.finish();
        } else if (test == "interrupt") {
            interrupted.store(true);
        } else if (test == "disconnect") {
            shutdown(peer.fd, SHUT_RDWR);
        } else if (test == "cancel") {
            peer.finish();
        } else if (test == "partial") {
            peer.send_line("{");
        } else if (test == "malformed") {
            peer.send_line("{\"v\":1,\"ok\":true,\"event\":\"session_state\",\"state\":\"bogus\"}\n");
        } else {
            // Queued resume must never revive a revoked session.
            peer.send_line("{\"v\":1,\"ok\":false,\"error\":\"authorization_revoked\"}\n"
                           "{\"v\":1,\"ok\":true,\"event\":\"session_state\",\"state\":\"running\"}\n");
        }
        require(client.wait_for(seconds(3)) == std::future_status::ready);
        auto result = client.get();
        require((result == "success") == (test == "resume"));
        require(generated == (test == "resume" ? 3 : 0));
        char byte;
        require(recv(peer.fd, &byte, 1, 0) == 0); // no post-termination text
    }
}

static void pause_deadlines() {
    // Real contract intervals: acceptance 5 s; one-scalar completion 17 s;
    // capabilities every 15 s, with a 10 s response deadline even while paused.
    for (auto mode : {"extended", "lost_liveness", "active_timeout", "missing_accept"}) {
        printf("pause deadlines %s\n", mode);
        endpoint peer;
        std::atomic<bool> interrupted{false};
        std::string test(mode);
        auto client = std::async(std::launch::async, [&]() -> std::string {
            try {
                afsun_output out(interrupted);
                out.authorize("", "");
                out.write("x");
                out.write("y");
                out.finish();
                return "success";
            } catch (const afsun_error & e) { return e.what(); }
        });
        peer.start();
        peer.grant(false, true);
        require(peer.read_request().at("text") == "x");
        if (test != "missing_accept") { peer.ack("accepted", 1); }
        bool paused = test != "active_timeout";
        if (paused) { peer.state(true); }
        auto started = steady_clock::now();
        if (test != "missing_accept") {
            require(peer.read_request().at("op") == "capabilities");
            if (test != "lost_liveness") { peer.grant(false, true, true, paused); }
        }
        if (test == "extended") {
            require(peer.read_request().at("op") == "capabilities");
            require(steady_clock::now() - started > seconds(17));
            peer.grant(false, true, true, true);
            peer.state(false);
            peer.ack("complete", 1);
            require(peer.read_request().at("text") == "y");
            peer.ack("accepted", 1);
            peer.ack("complete", 1);
            require(peer.read_request().at("op") == "close");
            peer.finish();
        }
        require(client.wait_for(seconds(12)) == std::future_status::ready);
        require(client.get() == (test == "extended" ? "success" :
                                test == "lost_liveness" ? "liveness timeout" : "reply timeout"));
    }
}

static long ticks(pid_t pid, bool producer = false) {
    auto id = std::to_string(pid);
    std::ifstream stat("/proc/" + id + (producer ? "/task/" + id : "") + "/stat");
    std::string field;
    for (int i = 0; i < 13; ++i) {
        stat >> field;
    }
    long user, system;
    require(bool(stat >> user >> system));
    return user + system;
}

// Optional integration test with a local GGUF and a private runtime.
static std::string integration(const char * cli, const char * model, std::string mode) {
    std::string received;
    endpoint peer;
    std::string prompt = "Write a story about a green boat.";
    if (mode == "inference" || mode == "prefill_baseline" || mode == "pause_prefill") {
        for (int i = 0; i < 700; ++i) {
            prompt += " word";
        }
    }
    FILE * terminal = tmpfile();
    FILE * diagnostic = tmpfile();
    require(terminal && diagnostic);
    auto pid = fork();
    require(pid >= 0);
    if (!pid) {
        dup2(fileno(terminal), STDOUT_FILENO);
        dup2(fileno(diagnostic), STDERR_FILENO);
        if (mode == "persian") {
            execl(cli, cli, "-m", model, "--offline", "-c", "1024", "-t", "4", "-n", "32", "-p", prompt.c_str(),
                  "--grammar", u8"root ::= \"\u0645\u06cc\u200c\u0631\u0648\u0645\"",
                  "--output", "afsun", "--afsun-device", "mock", "--afsun-layout", "fa", nullptr);
        } else if (mode == "override") {
            execl(cli, cli, "-m", model, "--offline", "-c", "1024", "-p", prompt.c_str(),
                  "--output", "afsun", "--afsun-device", "mock", "--afsun-layout", "fa", nullptr);
        } else {
            execl(cli, cli, "-m", model, "--offline", "-c", "1024", "-t", "4", "-n", "40", "--temp", "0",
                  "--seed", "42", "-st", "-p", prompt.c_str(), "--output", "afsun", nullptr);
        }
        _exit(127);
    }
    peer.start(mode == "override" || mode == "persian");
    auto event = steady_clock::now();
    if (mode == "override") {
        peer.error("denied");
    } else if (mode == "SIGINT") {
        std::this_thread::sleep_for(milliseconds(100));
        event = steady_clock::now();
        require(kill(pid, SIGINT) == 0);
    } else {
        long initial = ticks(pid, mode == "pause_prefill");
        peer.grant(mode == "persian", mode == "pause" || mode == "pause_SIGINT" || mode == "pause_revoke" || mode == "pause_prefill");
        if (mode == "inference") {
            while (ticks(pid) < initial + 3 && steady_clock::now() - event < seconds(15)) {
                std::this_thread::sleep_for(milliseconds(5));
            }
            require(ticks(pid) >= initial + 3);
            event = steady_clock::now();
            peer.error("authorization_revoked");
        } else if (mode == "idle") {
            std::this_thread::sleep_for(seconds(2));
            printf("focus CPU ticks per 2 s: %ld\n", ticks(pid) - initial);
            event = steady_clock::now();
            peer.error("authorization_revoked");
        } else {
            if (mode == "pause_prefill") {
                while (ticks(pid, true) < initial + 3 && steady_clock::now() - event < seconds(15)) {
                    std::this_thread::sleep_for(milliseconds(5));
                }
                require(ticks(pid, true) >= initial + 3);
                peer.state(true);
                // The callback services the pause during decode; completion of
                // at most the current decode leaves the producer blocked.
                require(peer.read_request().at("op") == "capabilities");
                peer.grant(false, true, true, true);
                auto before = ticks(pid, true);
                pollfd p{peer.fd, POLLIN, 0};
                require(poll(&p, 1, 2000) == 0);
                printf("prefill paused generation-thread CPU ticks / 2 s: %ld\n", ticks(pid, true) - before);
                require(ticks(pid, true) - before <= 1);
                peer.state(false);
            }
            size_t chunks = 0;
            size_t bytes = 0;
            steady_clock::time_point first;
            for (;;) {
                auto request = peer.read_request();
                if (request.at("op") == "close") {
                    require(chunks > 1);
                    if (mode == "persian") {
                        require(received == u8"\u0645\u06cc\u200c\u0631\u0648\u0645");
                    }
                    printf("%zu bytes, %zu chunks, first to close %.3f s including 1 s hold\n",
                           bytes, chunks, duration<double>(steady_clock::now() - first).count());
                    peer.finish();
                    event = steady_clock::now();
                    break;
                }
                require(request.at("op") == "text" && request.at("session") == "token");
                auto text = request.at("text").get<std::string>();
                size_t count = 0;
                for (size_t i = 0; i < text.size(); ++count) {
                    auto cp = common_parse_utf8_codepoint(text, i);
                    require(cp.status == utf8_parse_result::SUCCESS);
                    i += cp.bytes_consumed;
                }
                require(count > 0 && count <= 64);
                bytes += text.size();
                received += text;
                peer.ack("accepted", count);
                if (chunks++ == 0) {
                    first = steady_clock::now();
                    require(first - event >= seconds(8));
                    long before = ticks(pid, true);
                    pollfd p{peer.fd, POLLIN, 0};
                    require(poll(&p, 1, 1000) == 0);
                    long used = ticks(pid, true) - before;
                    printf("producer CPU ticks during 1 s hold: %ld\n", used);
                    require(used <= 1); // procfs reports CPU time in 10 ms ticks
                    event = steady_clock::now();
                    if (mode == "SIGTERM") {
                        require(kill(pid, SIGTERM) == 0);
                        break;
                    }
                    if (mode == "stream") {
                        peer.error("physical_input");
                        break;
                    }
                }
                if ((mode == "pause" && (chunks == 1 || chunks == 3)) ||
                        ((mode == "pause_SIGINT" || mode == "pause_revoke") && chunks == 1)) {
                    peer.send_line(json({{"v", 1}, {"ok", true}, {"complete", count}}).dump() + "\n" +
                                   "{\"v\":1,\"ok\":true,\"event\":\"session_state\",\"state\":\"paused\"}\n");
                    // Completion has released backpressure, so this measures
                    // the generation boundary's pause, not an ACK wait.
                    require(peer.read_request().at("op") == "capabilities");
                    peer.grant(false, true, true, true);
                    long before = ticks(pid, true);
                    pollfd p{peer.fd, POLLIN, 0};
                    require(poll(&p, 1, 2000) == 0);
                    long used = ticks(pid, true) - before;
                    printf("paused generation-thread CPU ticks / 2 s: %ld\n", used);
                    require(used <= 1); // procfs resolution, allow one scheduling tick
                    if (mode == "pause_SIGINT") {
                        event = steady_clock::now();
                        require(kill(pid, SIGINT) == 0);
                        break;
                    }
                    if (mode == "pause_revoke") {
                        event = steady_clock::now();
                        peer.error("authorization_revoked");
                        break;
                    }
                    peer.state(false);
                } else {
                    peer.ack("complete", count);
                }
            }
        }
    }
    int status;
    rusage usage{};
    require(wait4(pid, &status, 0, &usage) == pid);
    printf("%s: event to exit %.2f ms, peak %ld KiB\n", mode.c_str(),
           duration<double, std::milli>(steady_clock::now() - event).count(), usage.ru_maxrss);
    rewind(diagnostic);
    std::string errors;
    char line[512];
    while (fgets(line, sizeof(line), diagnostic)) {
        errors += line;
    }
    bool success = mode == "success" || mode == "persian" || mode == "pause" ||
                   mode == "prefill_baseline" || mode == "pause_prefill";
    require(WIFEXITED(status) && WEXITSTATUS(status) == (success ? 0 : 1));
    require(errors.find("manual") != std::string::npos);
    if (mode == "inference" || mode == "idle") {
        require(errors.find("authorization_revoked") != std::string::npos);
    }
    if (mode == "stream") {
        require(errors.find("physical_input") != std::string::npos);
    }
    rewind(terminal);
    require(fgetc(terminal) == EOF);
    fclose(terminal);
    fclose(diagnostic);
    return received;
}

// Content-free trace from the actual producer, drained independently of the
// mock socket so diagnostics cannot become an accidental backpressure source.
struct producer_trace_reader {
    int fd;
    pid_t producer_pid;
    const char * scenario;
    std::string buffer;
    std::vector<json> records;

    void pump(int timeout) {
        pollfd p{fd, POLLIN, 0};
        int rc = poll(&p, 1, timeout);
        require(rc >= 0);
        if (!rc) { return; }
        char bytes[4096];
        ssize_t n = read(fd, bytes, sizeof(bytes));
        require(n > 0);
        buffer.append(bytes, n);
        size_t end;
        while ((end = buffer.find('\n')) != std::string::npos) {
            auto line = buffer.substr(0, end);
            buffer.erase(0, end + 1);
            const std::string prefix = "AFSUN_TRACE ";
            if (line.compare(0, prefix.size(), prefix) != 0) { continue; }
            auto entry = json::parse(line.substr(prefix.size()));
            if (!records.empty()) {
                require(entry.at("monotonic_ns").get<int64_t>() >= records.back().at("monotonic_ns").get<int64_t>());
            }
            require(entry.at("submitted_chunks").get<size_t>() - entry.at("completed_chunks").get<size_t>() <= 1);
            if (entry.at("event") == "sample_begin" || entry.at("event") == "decode_begin") {
                require(entry.at("submitted_chunks") == entry.at("completed_chunks"));
            }
            entry["scenario"] = scenario;
            entry["pid"] = producer_pid;
            printf("PRODUCER_TRACE %s\n", entry.dump().c_str());
            records.push_back(std::move(entry));
        }
    }

    json wait(const char * event, size_t after = 0) {
        auto deadline = steady_clock::now() + seconds(20);
        for (;;) {
            for (; after < records.size(); ++after) {
                if (records[after].at("event") == event) { return records[after]; }
            }
            require(steady_clock::now() < deadline);
            pump(100);
        }
    }

    json request(endpoint & peer) {
        for (;;) {
            pollfd p[] = {{fd, POLLIN, 0}, {peer.fd, POLLIN, 0}};
            require(poll(p, 2, 20000) > 0);
            if (p[0].revents) { pump(0); }
            if (p[1].revents) { return peer.read_request(); }
        }
    }

    void hold(endpoint & peer, milliseconds duration, bool paused = false) {
        auto deadline = steady_clock::now() + duration;
        while (steady_clock::now() < deadline) {
            auto left = ceil<milliseconds>(deadline - steady_clock::now()).count();
            pollfd p[] = {{fd, POLLIN, 0}, {peer.fd, POLLIN, 0}};
            require(poll(p, 2, std::max<int64_t>(0, left)) >= 0);
            if (p[1].revents) {
                // Keep liveness independent of delivery. No additional text
                // submission or close is legal during a blocked interval.
                require(peer.read_request().at("op") == "capabilities");
                peer.grant(false, true, true, paused);
            }
            if (p[0].revents) { pump(0); }
        }
    }
};

// Test-only sampling of the producer's /proc thread counters and last CPU.
// CPU numbers are point samples; they do not establish continuous placement.
struct cpu_signature_sampler {
    pid_t pid = -1;
    std::atomic<bool> stop_requested{false};
    std::thread sampler;

    void start(pid_t producer_pid) {
        pid = producer_pid;
        sampler = std::thread([this] {
            while (!stop_requested.load(std::memory_order_relaxed)) {
                std::string task_dir = "/proc/" + std::to_string(pid) + "/task";
                DIR * dir = opendir(task_dir.c_str());
                if (dir) {
                    while (auto * entry = readdir(dir)) {
                        char * end = nullptr;
                        long tid = strtol(entry->d_name, &end, 10);
                        if (!end || *end || tid <= 0) { continue; }
                        std::ifstream stat(task_dir + "/" + entry->d_name + "/stat");
                        std::string line;
                        if (!std::getline(stat, line)) { continue; }
                        size_t close = line.rfind(')');
                        if (close == std::string::npos) { continue; }
                        std::istringstream fields(line.substr(close + 2));
                        std::vector<std::string> values;
                        std::string value;
                        while (fields >> value) { values.push_back(value); }
                        if (values.size() <= 36) { continue; }
                        std::ifstream status_file(task_dir + "/" + entry->d_name + "/status");
                        std::string status_line;
                        std::string allowed_cpus;
                        while (std::getline(status_file, status_line)) {
                            if (status_line.rfind("Cpus_allowed_list:", 0) == 0) {
                                allowed_cpus = status_line.substr(status_line.find(':') + 1);
                                break;
                            }
                        }
                        json sample = {
                            {"pid", pid},
                            {"tid", tid},
                            {"monotonic_ns", duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count()},
                            {"utime_ticks", values[11]},
                            {"stime_ticks", values[12]},
                            {"last_cpu", values[36]},
                            {"allowed_cpus", allowed_cpus},
                        };
                        flockfile(stdout);
                        fprintf(stdout, "CPU_SAMPLE %s\n", sample.dump().c_str());
                        funlockfile(stdout);
                    }
                    closedir(dir);
                }
                std::this_thread::sleep_for(milliseconds(5));
            }
        });
    }

    void stop() {
        stop_requested.store(true, std::memory_order_relaxed);
        if (sampler.joinable()) { sampler.join(); }
    }

    ~cpu_signature_sampler() { stop(); }
};

static void same_producer_progress(const json & a, const json & b) {
    for (auto key : {"samples", "generated_tokens", "decode_started", "decode_completed", "decode_in_flight",
                     "generated_bytes", "parser_fed_bytes", "visible_bytes", "reasoning_bytes", "utf8_suffix_bytes",
                     "pending_output_bytes", "in_flight_bytes", "submitted_chunks", "accepted_chunks",
                     "completed_chunks", "generation_done"}) {
        require(a.at(key) == b.at(key));
    }
}

static std::string producer_backpressure(const char * cli, const char * model, const char * scenario,
                                         bool slow, bool long_prompt, bool pause_prefill = false, bool owner_defaults = false,
                                         int thread_count = 4, const char * signature_mode = nullptr,
                                         const char * wait_strategy = "openmp-default") {
    endpoint peer;
    int diagnostic[2];
    require(pipe(diagnostic) == 0);
    int session_result_pipe[2];
    require(pipe(session_result_pipe) == 0);
    FILE * terminal = tmpfile();
    require(terminal);
    std::string prompt = "Write a story about a green boat.";
    if (owner_defaults) {
        prompt = "Write a long philosophical story about a traveler seeking meaning.";
    }
    if (long_prompt) {
        for (int i = 0; i < 700; ++i) { prompt += " word"; }
    }
    auto pid = fork();
    require(pid >= 0);
    if (!pid) {
        close(session_result_pipe[0]);
        const auto result_fd = std::to_string(session_result_pipe[1]);
        setenv("RAVI_TUI_RESULT_FD", result_fd.c_str(), 1);
        if (signature_mode) {
            cpu_set_t allowed;
            CPU_ZERO(&allowed);
            for (int cpu = 0; cpu < thread_count; ++cpu) { CPU_SET(cpu, &allowed); }
            if (sched_setaffinity(0, sizeof(allowed), &allowed) != 0) { _exit(126); }
        }
        close(diagnostic[0]);
        dup2(diagnostic[1], STDERR_FILENO);
        close(diagnostic[1]);
        dup2(fileno(terminal), STDOUT_FILENO);
        setenv("RAVI_AFSUN_TRACE", "1", 1);
        if (signature_mode && std::string(wait_strategy) == "openmp-passive") {
            setenv("OMP_WAIT_POLICY", "PASSIVE", 1);
        } else if (signature_mode && std::string(wait_strategy) == "openmp-default") {
            unsetenv("OMP_WAIT_POLICY");
        }
        if (owner_defaults) {
            execl(cli, cli, "-m", model, "--offline", "--output", "afsun", "-n", "1024", "-p", prompt.c_str(), nullptr);
        } else {
            std::string threads = std::to_string(thread_count);
            if (signature_mode) {
                std::string cpu_range = "0-" + std::to_string(thread_count - 1);
                if (std::string(wait_strategy) == "persistent-human") {
                    execl(cli, cli, "-m", model, "--offline", "-c", "1024", "-t", threads.c_str(),
                          "--cpu-range", cpu_range.c_str(), "--cpu-strict", "1", "--compute-policy", "human",
                          "-n", "40", "--temp", "0", "--seed", "42", "-p", prompt.c_str(),
                          "--output", "afsun", nullptr);
                } else if (std::string(wait_strategy) == "persistent-performance") {
                    execl(cli, cli, "-m", model, "--offline", "-c", "1024", "-t", threads.c_str(),
                          "--cpu-range", cpu_range.c_str(), "--cpu-strict", "1", "--compute-policy", "performance",
                          "-n", "40", "--temp", "0", "--seed", "42", "-p", prompt.c_str(),
                          "--output", "afsun", nullptr);
                } else if (std::string(wait_strategy) == "ggml-poll0") {
                    execl(cli, cli, "-m", model, "--offline", "-c", "1024", "-t", threads.c_str(),
                          "--cpu-range", cpu_range.c_str(), "--cpu-strict", "1", "--poll", "0",
                          "--poll-batch", "0", "-n", "40", "--temp", "0", "--seed", "42", "-p",
                          prompt.c_str(), "--output", "afsun", nullptr);
                } else {
                    execl(cli, cli, "-m", model, "--offline", "-c", "1024", "-t", threads.c_str(),
                          "--cpu-range", cpu_range.c_str(), "--cpu-strict", "1", "-n", "40", "--temp",
                          "0", "--seed", "42", "-p", prompt.c_str(), "--output", "afsun", nullptr);
                }
            } else {
                execl(cli, cli, "-m", model, "--offline", "-c", "1024", "-t", threads.c_str(), "-n", "40",
                      "--temp", "0", "--seed", "42", "-p", prompt.c_str(), "--output", "afsun", nullptr);
            }
        }
        _exit(127);
    }
    close(session_result_pipe[1]);
    close(diagnostic[1]);
    producer_trace_reader trace{diagnostic[0], pid, scenario, {}, {}};
    trace.wait("model_load_end");
    cpu_signature_sampler cpu_samples;
    if (signature_mode) { cpu_samples.start(pid); }
    peer.start();
    peer.grant(false, true);
    if (pause_prefill) {
        trace.wait("decode_begin");
        size_t after = trace.records.size();
        peer.state(true);
        auto observed = trace.wait("pause_observed", after);
        require(observed.at("decode_in_flight") == true && observed.at("generated_tokens") == 0);
        auto boundary = trace.wait("producer_paused_boundary", after);
        require(boundary.at("decode_in_flight") == false && boundary.at("generation_done") == false);
        require(boundary.at("decode_started") == boundary.at("decode_completed"));
        trace.hold(peer, seconds(3), true);
        same_producer_progress(boundary, trace.records.back());
        after = trace.records.size();
        peer.state(false);
        same_producer_progress(boundary, trace.wait("resume_observed", after));
    }
    auto prefill = trace.wait("prefill_end");
    require(prefill.at("generated_tokens") == 0 && prefill.at("prefill_done") == true);
    std::string received; // compare in memory only; never log content
    size_t chunks = 0;
    size_t resumed_from = 0;
    bool verify_resume = false;
    for (;;) {
        auto request = trace.request(peer);
        if (request.at("op") == "capabilities") {
            peer.grant(false, true, true, false);
            continue;
        }
        if (request.at("op") == "close") { break; }
        require(request.at("op") == "text");
        auto text = request.at("text").get<std::string>();
        size_t count = 0;
        for (size_t i = 0; i < text.size(); ++count) {
            auto cp = common_parse_utf8_codepoint(text, i);
            require(cp.status == utf8_parse_result::SUCCESS);
            i += cp.bytes_consumed;
        }
        require(count > 0 && count <= 64);
        received += text;
        ++chunks;
        size_t after = trace.records.size();
        peer.ack("accepted", count);
        auto accepted = trace.wait("chunk_accepted", after);
        require(accepted.at("submitted_chunks") == chunks && accepted.at("completed_chunks") == chunks - 1);
        if (verify_resume) {
            require(accepted.at("generated_tokens").get<size_t>() > resumed_from);
            verify_resume = false;
        }
        int pace_ms = slow ? 250 : 0;
        bool pause_after_chunk = slow;
        if (signature_mode) {
            pace_ms = std::string(signature_mode) == "paced" ? 100 : 0;
            pause_after_chunk = std::string(signature_mode) == "paused";
        }
        if (pace_ms && (!owner_defaults || chunks <= 16 || chunks % 32 == 0)) {
            trace.hold(peer, milliseconds(pace_ms));
            same_producer_progress(accepted, trace.records.back());
        }
        if (pause_after_chunk && chunks == (owner_defaults ? 16 : 4)) {
            require(accepted.at("generation_done") == false);
            require(accepted.at("generated_tokens").get<size_t>() < accepted.at("token_limit").get<size_t>());
            after = trace.records.size();
            // Release completion credit before pausing. The pause test must
            // block the live producer, not merely wait for this chunk's ACK.
            peer.send_line(json({{"v", 1}, {"ok", true}, {"complete", count}}).dump() + "\n" +
                           "{\"v\":1,\"ok\":true,\"event\":\"session_state\",\"state\":\"paused\"}\n");
            auto boundary = trace.wait("producer_paused_boundary", after);
            require(boundary.at("generation_done") == false && boundary.at("decode_in_flight") == false);
            require(boundary.at("pending_output_bytes") == 0 && boundary.at("completed_chunks") == chunks);
            trace.hold(peer, seconds(3), true);
            same_producer_progress(boundary, trace.records.back());
            after = trace.records.size();
            peer.state(false);
            auto resumed = trace.wait("resume_observed", after);
            same_producer_progress(boundary, resumed);
            resumed_from = resumed.at("generated_tokens").get<size_t>();
            verify_resume = true;
        } else {
            peer.ack("complete", count);
        }
    }
    auto end = trace.wait("producer_finished");
    auto generation_end = trace.wait("generation_end");
    if (owner_defaults) {
        require(end.at("generated_tokens").get<size_t>() > resumed_from);
        require(end.at("generated_tokens").get<size_t>() <= 1024);
    } else {
        require(generation_end.at("generated_tokens") == 40 && generation_end.at("completed_chunks") == chunks - 1);
        require(end.at("generated_tokens") == 40);
    }
    require(end.at("generation_done") == true);
    require(end.at("pending_output_bytes") == 0 && end.at("completed_chunks") == chunks);
    require(!verify_resume && chunks > 4);
    peer.finish();
    int status;
    rusage usage{};
    require(wait4(pid, &status, 0, &usage) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    std::string session_json;
    char result_buffer[256];
    for (;;) {
        const ssize_t count = read(session_result_pipe[0], result_buffer, sizeof(result_buffer));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) break;
        session_json.append(result_buffer, static_cast<size_t>(count));
    }
    close(session_result_pipe[0]);
    ravi_session_result session_result;
    require(ravi_session_result_from_json(session_json, session_result));
    if (!owner_defaults) {
        require(session_result.reason == ravi_session_end_reason::generation_token_limit);
        require(session_result.has_generated_tokens && session_result.generated_tokens == 40);
        require(session_result.has_effective_limit && session_result.effective_limit == 40);
    } else {
        require(session_result.reason == ravi_session_end_reason::generation_end);
        require(session_result.has_generated_tokens && session_result.has_effective_limit);
        require(session_result.generated_tokens < session_result.effective_limit);
    }
    cpu_samples.stop();
    rewind(terminal);
    require(fgetc(terminal) == EOF);
    fclose(terminal);
    close(diagnostic[0]);
    printf("producer backpressure %s: passed, %zu chunks, %zu bytes\n", scenario, chunks, received.size());
    if (signature_mode) {
        uint64_t output_digest = UINT64_C(14695981039346656037);
        for (unsigned char byte : received) {
            output_digest = (output_digest ^ byte) * UINT64_C(1099511628211);
        }
        printf("PROCESS_RESULT %s\n", json({
            {"scenario", scenario}, {"pid", pid}, {"threads_configured", thread_count},
            {"wait_strategy", wait_strategy},
            {"cpu_range", "0-" + std::to_string(thread_count - 1)}, {"peak_rss_kb", usage.ru_maxrss},
            {"user_seconds", usage.ru_utime.tv_sec + usage.ru_utime.tv_usec / 1e6},
            {"system_seconds", usage.ru_stime.tv_sec + usage.ru_stime.tv_usec / 1e6},
            {"output_fnv1a64", output_digest},
        }).dump().c_str());
    }
    return received;
}

int main(int argc, char ** argv) try {
    setbuf(stdout, nullptr);
    alarm(240);
    if (argc == 1) {
        settings_and_results();
        arguments();
        protocol();
        negotiation();
        producer_controls();
        producer_status();
    manual_step_protocol();
        pause_boundaries();
        pause_deadlines();
    } else if (argc == 2 && std::string(argv[1]) == "--settings-and-results") {
        settings_and_results();
    } else if (argc == 4 && std::string(argv[1]) == "--producer-owner-profile") {
        producer_backpressure(argv[2], argv[3], "owner_defaults_1024", true, false, false, true);
    } else if (argc == 4 && std::string(argv[1]) == "--producer-backpressure") {
        auto reference = producer_backpressure(argv[2], argv[3], "short_immediate", false, false);
        require(producer_backpressure(argv[2], argv[3], "short_slow_pause", true, false) == reference);
        auto long_reference = producer_backpressure(argv[2], argv[3], "long_slow_pause", true, true);
        require(producer_backpressure(argv[2], argv[3], "long_prefill_pause", false, true, true) == long_reference);
    } else if ((argc == 6 || argc == 7) && std::string(argv[1]) == "--producer-cpu-signature") {
        int threads = std::stoi(argv[4]);
        std::string mode = argv[5];
        std::string wait_strategy = argc == 7 ? argv[6] : "openmp-default";
        require((threads == 1 || threads == 2 || threads == 4 || threads == 6) &&
                (mode == "native" || mode == "paced" || mode == "paused") &&
                (wait_strategy == "openmp-default" || wait_strategy == "openmp-passive" ||
                 wait_strategy == "ggml-poll0" || wait_strategy == "persistent-performance" ||
                 wait_strategy == "persistent-human"));
        std::string scenario = "signature_" + std::to_string(threads) + "_" + mode + "_" + wait_strategy;
        producer_backpressure(argv[2], argv[3], scenario.c_str(), false, false, false, false,
                              threads, mode.c_str(), wait_strategy.c_str());
    } else {
        require(argc == 3);
        auto baseline = integration(argv[1], argv[2], "success");
        require(integration(argv[1], argv[2], "pause") == baseline);
        auto prefill = integration(argv[1], argv[2], "prefill_baseline");
        require(integration(argv[1], argv[2], "pause_prefill") == prefill);
        for (auto mode : {"persian", "override", "SIGINT", "idle", "inference", "stream", "SIGTERM",
                          "pause_SIGINT", "pause_revoke"}) {
            integration(argv[1], argv[2], mode);
        }
    }
} catch (const std::exception & e) {
    fprintf(stderr, "%s\n", e.what());
    return 1;
}
