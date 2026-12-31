#include "afsun.h"
#include "arg.h"
#include "json.h"
#include "unicode.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <future>
#include <poll.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

using namespace std::chrono;
using json = common_json;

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

    void start(bool overrides = false) {
        pollfd p{listener, POLLIN, 0};
        require(poll(&p, 1, 15000) == 1);
        fd = accept(listener, nullptr, nullptr);
        timeval timeout{20, 0};
        require(setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0);
        json expected = {{"v", 1}, {"op", "open"}, {"capability", "text"}};
        if (overrides) {
            expected["device"] = "mock";
            expected["layout"] = "fa";
        }
        require(read_request() == expected);
        send_line("{\"v\":1,");
        send_line("\"ok\":true,\"pending\":\"manual\"}\n");
    }

    void grant(bool fa = false) {
        json reply = {{"v", 1}, {"ok", true}, {"session", "token"}, {"layout", fa ? "fa" : "us"},
                      {"capabilities", std::vector<std::string>{"text"}}, {"max_chars", 64},
                      {"max_in_flight", 1}, {"max_line_bytes", 2048}};
        send_line(reply.dump() + "\n");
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
    for (auto flag : {"--output", "-o", "--output-file"}) {
        auto file = parse({"llama-cli", "--offline", flag, "result.txt"});
        require(!file.output_afsun && file.out_file == "result.txt");
    }
    require(parse({"llama-cli", "--offline", "--output-file", "afsun"}).out_file == "afsun");
    auto defaults = parse({"llama-cli", "--offline", "--output", "afsun"});
    require(defaults.output_afsun && defaults.afsun_device.empty() && defaults.afsun_layout.empty());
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
static void integration(const char * cli, const char * model, std::string mode) {
    endpoint peer;
    std::string prompt = "Write a story about a green boat.";
    if (mode == "inference") {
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
        long initial = ticks(pid);
        peer.grant(mode == "persian");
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
            size_t chunks = 0;
            size_t bytes = 0;
            std::string received;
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
                    require(used == 0);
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
                peer.ack("complete", count);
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
    bool success = mode == "success" || mode == "persian";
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
}

int main(int argc, char ** argv) try {
    setbuf(stdout, nullptr);
    alarm(150);
    if (argc == 1) {
        arguments();
        protocol();
    } else {
        require(argc == 3);
        for (auto mode : {"persian", "success", "override", "SIGINT", "idle", "inference", "stream", "SIGTERM"}) {
            integration(argv[1], argv[2], mode);
        }
    }
} catch (const std::exception & e) {
    fprintf(stderr, "%s\n", e.what());
    return 1;
}
