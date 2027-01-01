#include "arg.h"
#include "common.h"
#include "configuration.h"
#include "log.h"
#include "manual-step.h"
#include "ravi-tui.h"

#include "cli-context.h"
#ifdef LLAMA_AFSUN
#include "afsun-chat.h"
#include "afsun.h"
#endif

#include <signal.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

static void report_tui_session_result(const ravi_session_result & result) {
    const char * descriptor = std::getenv("RAVI_TUI_RESULT_FD");
    if (!descriptor || !*descriptor) return;
    char * end = nullptr;
    const long fd = std::strtol(descriptor, &end, 10);
    if (!end || *end || fd < 0 || fd > 0x7fffffff) return;
    const std::string payload = ravi_session_result_to_json(result) + '\n';
    size_t written = 0;
    while (written < payload.size()) {
        const ssize_t count = ::write(static_cast<int>(fd), payload.data() + written, payload.size() - written);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return;
        written += static_cast<size_t>(count);
    }
}

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#   define NOMINMAX
#endif
#include <windows.h>
#endif

#if defined (__unix__) || (defined (__APPLE__) && defined (__MACH__)) || defined (_WIN32)
static void signal_handler(int) {
    if (cli_context::interrupted().load()) {
        // second Ctrl+C - exit immediately
        // make sure to clear colors before exiting (not using LOG or console.cpp here to avoid deadlock)
        fprintf(stdout, "\033[0m\n");
        fflush(stdout);
        std::exit(130);
    }
    cli_context::interrupted().store(true);
}
#endif

// satisfies -Wmissing-declarations
int llama_cli(int argc, char ** argv);

int llama_cli(int argc, char ** argv) {
    if (argc >= 2 && (std::string(argv[1]) == "config" || std::string(argv[1]) == "models" ||
                      std::string(argv[1]) == "profiles")) {
        return ravi_configuration_cli(argc, argv);
    }

    const std::string executable = argc > 0 ? argv[0] : "";
    const size_t slash = executable.find_last_of('/');
    const bool ravi_binary = (slash == std::string::npos ? executable : executable.substr(slash + 1)) == "ravi";
    const bool explicit_tui = ravi_binary && argc == 2 && std::string(argv[1]) == "tui";
    const bool implicit_tui = ravi_binary && argc == 1 && ::isatty(STDIN_FILENO) && ::isatty(STDOUT_FILENO);
    if (explicit_tui || implicit_tui) {
        char executable_path[4096];
        const ssize_t executable_length = ::readlink("/proc/self/exe", executable_path, sizeof(executable_path) - 1);
        const std::string session_program = executable_length > 0
            ? std::string(executable_path, static_cast<size_t>(executable_length)) : executable;
        for (;;) {
            std::string profile;
            const int action = ravi_tui_run(profile);
            if (action < 0) return 1;
            if (action == 0) return 0;

            char profile_option[] = "--profile";
            char * session_argv[] = {const_cast<char *>(session_program.c_str()), profile_option, profile.data(), nullptr};
            int result_pipe[2] = {-1, -1};
            if (::pipe(result_pipe) != 0) {
                std::fprintf(stderr, "Ravi: cannot create session result pipe: %s\n", std::strerror(errno));
                continue;
            }

            struct sigaction ignore{};
            struct sigaction old_int{};
            struct sigaction old_term{};
            ignore.sa_handler = SIG_IGN;
            sigemptyset(&ignore.sa_mask);
            sigaction(SIGINT, &ignore, &old_int);
            sigaction(SIGTERM, &ignore, &old_term);
            const pid_t child = ::fork();
            if (child == 0) {
                ::close(result_pipe[0]);
                const std::string result_fd = std::to_string(result_pipe[1]);
                if (::setenv("RAVI_TUI_RESULT_FD", result_fd.c_str(), 1) != 0) _exit(127);
                // execvp dispatches argv directly; no shell parses profile data.
                if (session_program.find('/') != std::string::npos) ::execv(session_program.c_str(), session_argv);
                else ::execvp(session_program.c_str(), session_argv);
                std::fprintf(stderr, "Ravi: cannot launch selected session: %s\n", std::strerror(errno));
                _exit(127);
            }
            if (child < 0) {
                std::fprintf(stderr, "Ravi: cannot start session process: %s\n", std::strerror(errno));
                ::close(result_pipe[0]);
                ::close(result_pipe[1]);
            } else {
                ::close(result_pipe[1]);
                int status = 0;
                pid_t waited;
                do {
                    waited = ::waitpid(child, &status, 0);
                } while (waited < 0 && errno == EINTR);
                std::string result_json;
                char buffer[512];
                for (;;) {
                    const ssize_t count = ::read(result_pipe[0], buffer, sizeof(buffer));
                    if (count < 0 && errno == EINTR) continue;
                    if (count <= 0) break;
                    result_json.append(buffer, static_cast<size_t>(count));
                }
                ::close(result_pipe[0]);
                const int process_status = waited < 0 ? 1 : WIFEXITED(status) ? WEXITSTATUS(status) :
                    WIFSIGNALED(status) ? 128 + WTERMSIG(status) : 1;
                ravi_tui_show_session_result(result_json, process_status);
            }
            sigaction(SIGINT, &old_int, nullptr);
            sigaction(SIGTERM, &old_term, nullptr);
        }
    }

    common_params params;

    params.verbosity = LOG_LEVEL_ERROR; // by default, less verbose logs

    common_init();

    if (!common_params_parse(argc, argv, params, LLAMA_EXAMPLE_CLI)) {
        return 1;
    }

    if (params.show_compute_config) {
        printf("%s", common_compute_settings_format(params.compute).c_str());
        return 0;
    }

    llama_backend_init();
    llama_numa_init(params.numa);

    if (params.output_afsun) {
#ifdef LLAMA_AFSUN
        if (!params.out_file.empty()) {
            fprintf(stderr, "Afsun cannot be combined with transcript output\n");
            return 1;
        }
        struct sigaction action{};
        action.sa_handler = [](int) { afsun_interrupt(); };
        sigemptyset(&action.sa_mask);
        if (sigaction(SIGINT, &action, nullptr) || sigaction(SIGTERM, &action, nullptr)) {
            fprintf(stderr, "Cannot install Afsun interruption handlers\n");
            return 1;
        }
        ravi_session_result result;
        const int status = afsun_run(params, &result);
        report_tui_session_result(result);
        return status;
#else
        fprintf(stderr, "Afsun output requires Linux and LLAMA_AFSUN\n");
        return 1;
#endif
    }
    if (!params.afsun_device.empty() || !params.afsun_layout.empty()) {
        fprintf(stderr, "Afsun options require --output afsun\n");
        return 1;
    }

#if defined (__unix__) || (defined (__APPLE__) && defined (__MACH__))
    struct sigaction sigint_action;
    sigint_action.sa_handler = signal_handler;
    sigemptyset (&sigint_action.sa_mask);
    sigint_action.sa_flags = 0;
    sigaction(SIGINT, &sigint_action, NULL);
    sigaction(SIGTERM, &sigint_action, NULL);
#elif defined (_WIN32)
    auto console_ctrl_handler = +[](DWORD ctrl_type) -> BOOL {
        return (ctrl_type == CTRL_C_EVENT) ? (signal_handler(SIGINT), true) : false;
    };
    SetConsoleCtrlHandler(reinterpret_cast<PHANDLER_ROUTINE>(console_ctrl_handler), true);
#endif

    std::atomic<float> active_hesitation_tolerance(params.sampling.hesitation_tolerance);
    common_manual_step step;
    if (params.manual_generation || params.sampling.hesitation == "pause") {
        if (!::isatty(STDIN_FILENO)) {
            fprintf(stderr, "%s\n", params.manual_generation ? "Manual generation requires an interactive terminal" :
                    "Hesitation pause requires an interactive terminal for threshold adjustment");
            return 1;
        }
        if (params.manual_generation) params.manual_step = &step;
        params.sampling.hesitation_cancel = &cli_context::interrupted();
        params.sampling.hesitation_active_tolerance = &active_hesitation_tolerance;
    }

    cli_context ctx_cli(params);

    if (!ctx_cli.init()) {
        return 1;
    }

    ravi_session_result result;
    const int status = ctx_cli.run(&result);
    report_tui_session_result(result);
    return status;
}
