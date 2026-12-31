#include "arg.h"
#include "common.h"
#include "configuration.h"
#include "log.h"

#include "cli-context.h"
#ifdef LLAMA_AFSUN
#include "afsun-chat.h"
#include "afsun.h"
#endif

#include <signal.h>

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
        return afsun_run(params);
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

    cli_context ctx_cli(params);

    if (!ctx_cli.init()) {
        return 1;
    }

    return ctx_cli.run();
}
