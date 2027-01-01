#include "ravi-tui.h"

#include "common.h"
#include "arg.h"
#include "configuration.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <optional>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

static volatile sig_atomic_t tui_interrupted = 0;
static volatile sig_atomic_t tui_resized = 0;

static void tui_signal(int signal_number) {
    if (signal_number == SIGWINCH) {
        tui_resized = 1;
    } else {
        tui_interrupted = 1;
    }
}

class tui_terminal {
public:
    tui_terminal() {
        if (::tcgetattr(STDIN_FILENO, &saved_) != 0) {
            throw std::runtime_error("cannot read terminal settings: " + std::string(std::strerror(errno)));
        }
        struct termios raw = saved_;
        raw.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO));
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        if (::tcsetattr(STDIN_FILENO, TCSANOW, &raw) != 0) {
            throw std::runtime_error("cannot enable interactive terminal input: " + std::string(std::strerror(errno)));
        }
        active_ = true;
    }

    ~tui_terminal() { restore(); }

    tui_terminal(const tui_terminal &) = delete;
    tui_terminal & operator=(const tui_terminal &) = delete;

    void restore() {
        if (active_) {
            ::tcsetattr(STDIN_FILENO, TCSANOW, &saved_);
            active_ = false;
        }
    }

    std::optional<std::string> line(const std::string & prompt) {
        std::printf("\n%s", prompt.c_str());
        std::fflush(stdout);
        std::string value;
        bool complete = false;
        bool cancelled = false;
        while (!complete && !cancelled && !tui_interrupted) {
            char c = 0;
            const ssize_t count = ::read(STDIN_FILENO, &c, 1);
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count <= 0) {
                break;
            }
            if (c == 27) {
                cancelled = true;
                break;
            }
            if (c == '\n' || c == '\r') {
                complete = true;
                break;
            }
            if ((c == 127 || c == 8) && !value.empty()) {
                value.pop_back();
                std::printf("\b \b");
                std::fflush(stdout);
            } else if (c >= 32 && c != 127 && value.size() < 4096) {
                value.push_back(c);
                std::fputc(static_cast<unsigned char>(c), stdout);
                std::fflush(stdout);
            }
        }
        std::printf("\n");
        std::fflush(stdout);
        if (!complete || cancelled || tui_interrupted) {
            return std::nullopt;
        }
        return value;
    }

private:
    struct termios saved_{};
    bool active_ = false;
};

enum class tui_key { up, down, enter, escape, other };

static std::optional<tui_key> next_key() {
    pollfd descriptor{STDIN_FILENO, POLLIN, 0};
    const int ready = ::poll(&descriptor, 1, 250);
    if (ready <= 0 || !(descriptor.revents & POLLIN)) {
        return std::nullopt;
    }
    unsigned char c = 0;
    if (::read(STDIN_FILENO, &c, 1) != 1) {
        return std::nullopt;
    }
    if (c == '\r' || c == '\n') {
        return tui_key::enter;
    }
    if (c == '\t') {
        return tui_key::down;
    }
    if (c != 27) {
        return tui_key::other;
    }
    pollfd sequence{STDIN_FILENO, POLLIN, 0};
    if (::poll(&sequence, 1, 30) <= 0) {
        return tui_key::escape;
    }
    unsigned char bracket = 0;
    unsigned char direction = 0;
    if (::read(STDIN_FILENO, &bracket, 1) != 1 || bracket != '[' || ::read(STDIN_FILENO, &direction, 1) != 1) {
        return tui_key::escape;
    }
    if (direction == 'A') return tui_key::up;
    if (direction == 'B') return tui_key::down;
    return tui_key::other;
}

static std::pair<int, int> terminal_size() {
    struct winsize size{};
    if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_row && size.ws_col) {
        return {size.ws_row, size.ws_col};
    }
    return {24, 80};
}

static bool use_color() {
    const char * term = std::getenv("TERM");
    return std::getenv("NO_COLOR") == nullptr && term && std::string(term) != "dumb";
}

static size_t visible_start(size_t selected, size_t count, size_t rows) {
    const size_t visible = std::max<size_t>(1, std::min(count, rows));
    return std::min(selected > visible / 2 ? selected - visible / 2 : 0, count > visible ? count - visible : 0);
}

static std::optional<size_t> select_menu(tui_terminal & terminal, const std::string & title,
                                         const std::string & subtitle, const std::vector<std::string> & items) {
    (void) terminal;
    if (items.empty()) return std::nullopt;
    size_t selected = 0;
    for (;;) {
        if (tui_interrupted) return std::nullopt;
        tui_resized = 0;
        const auto [rows, columns] = terminal_size();
        const size_t available = static_cast<size_t>(std::max(1, rows - 7));
        const size_t start = visible_start(selected, items.size(), available);
        const bool color = use_color();
        std::printf("\033[2J\033[H");
        if (color) std::printf("\033[1;36mRAVI\033[0m  /  %s\n", title.c_str());
        else std::printf("RAVI  /  %s\n", title.c_str());
        std::printf("%s\n\n", subtitle.c_str());
        for (size_t index = start; index < std::min(items.size(), start + available); ++index) {
            const std::string marker = index == selected ? ">" : " ";
            const size_t limit = columns > 5 ? static_cast<size_t>(columns - 5) : 1;
            std::string label = items[index];
            if (label.size() > limit) label = label.substr(0, limit > 3 ? limit - 3 : 1) + "...";
            if (color && index == selected) std::printf("\033[7m %s %s\033[0m\n", marker.c_str(), label.c_str());
            else std::printf(" %s %s\n", marker.c_str(), label.c_str());
        }
        std::printf("\nUp/Down or Tab move · Enter select · Esc back · Ctrl+C quit\n");
        std::fflush(stdout);
        const auto key = next_key();
        if (!key) continue;
        if (*key == tui_key::up && selected > 0) --selected;
        else if (*key == tui_key::down && selected + 1 < items.size()) ++selected;
        else if (*key == tui_key::enter) return selected;
        else if (*key == tui_key::escape) return std::nullopt;
    }
}

static void show_message(const std::string & title, const std::string & message) {
    std::printf("\033[2J\033[HRAVI  /  %s\n\n%s\n\nPress Enter to return.\n", title.c_str(), message.c_str());
    std::fflush(stdout);
    char c = 0;
    while (!tui_interrupted) {
        const ssize_t count = ::read(STDIN_FILENO, &c, 1);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0 || c == '\n' || c == '\r' || c == 27) break;
    }
}

static std::string setting(const ravi_configuration & config, const std::string & profile, const std::string & key,
                           const std::string & fallback = {}) {
    auto p = config.profiles.find(profile);
    if (p == config.profiles.end()) return fallback;
    auto value = p->second.settings.find(key);
    return value == p->second.settings.end() ? fallback : value->second;
}

static std::string output_label(const ravi_configuration & config) {
    const std::string value = setting(config, config.selected_profile, "--output", "");
    const std::string file = setting(config, config.selected_profile, "--output-file", "");
    if (value == "afsun") return "Afsun";
    if (!file.empty()) return "File: " + file;
    if (!value.empty()) return "File: " + value;
    return "Terminal";
}

static std::string compute_label(const ravi_configuration & config) {
    return setting(config, config.selected_profile, "--compute-policy", "performance");
}

static bool save_profile(ravi_configuration & config, const std::string & name,
                         const std::map<std::string, std::string> & settings, bool merge, std::string & error) {
    ravi_configuration next = config;
    if (!ravi_configuration_set_profile(next, name, settings, merge, error)) return false;
    try {
        ravi_configuration_save(next, ravi_configuration_path());
    } catch (const std::exception & e) {
        error = e.what();
        return false;
    }
    config = std::move(next);
    return true;
}

static bool replace_profile(ravi_configuration & config, const std::string & name,
                            const std::map<std::string, std::string> & settings, std::string & error) {
    ravi_configuration next = config;
    if (!ravi_configuration_edit_profile(next, name, settings, error)) return false;
    try {
        ravi_configuration_save(next, ravi_configuration_path());
    } catch (const std::exception & e) {
        error = e.what();
        return false;
    }
    config = std::move(next);
    return true;
}

static bool select_profile(ravi_configuration & config, const std::string & name, std::string & error) {
    ravi_configuration next = config;
    if (!ravi_configuration_select_profile(next, name, error)) return false;
    try {
        ravi_configuration_save(next, ravi_configuration_path());
    } catch (const std::exception & e) {
        error = e.what();
        return false;
    }
    config = std::move(next);
    return true;
}

static std::optional<std::string> ensure_profile(tui_terminal & terminal, ravi_configuration & config) {
    if (!config.selected_profile.empty() && config.profiles.count(config.selected_profile)) return config.selected_profile;
    auto name = terminal.line("Profile name for this setting change: ");
    if (!name || name->empty()) return std::nullopt;
    if (config.profiles.count(*name)) {
        show_message("Profile", "That profile already exists. Select it from Profiles, then try again.");
        return std::nullopt;
    }
    std::string error;
    if (!save_profile(config, *name, {}, false, error) || !select_profile(config, *name, error)) {
        show_message("Configuration error", error);
        return std::nullopt;
    }
    return *name;
}

static bool update_profile_settings(ravi_configuration & config, const std::string & name,
                                    std::map<std::string, std::string> settings) {
    std::string error;
    if (!replace_profile(config, name, settings, error)) {
        show_message("Configuration error", error);
        return false;
    }
    return true;
}

static bool update_setting(tui_terminal & terminal, ravi_configuration & config,
                           const std::string & key, std::optional<std::string> value) {
    auto name = ensure_profile(terminal, config);
    if (!name) return false;
    auto next = config.profiles.at(*name).settings;
    if (value) next[key] = *value;
    else next.erase(key);
    return update_profile_settings(config, *name, std::move(next));
}

static std::optional<std::string> prompt_value(tui_terminal & terminal, const std::string & label,
                                               const std::string & current) {
    std::string prompt = label + " [" + current + "] (Enter keeps current): ";
    auto value = terminal.line(prompt);
    if (!value) return std::nullopt;
    if (value->empty()) return current;
    return value;
}

static void directory_screen(tui_terminal & terminal, ravi_configuration & config);

static void model_screen(tui_terminal & terminal, ravi_configuration & config) {
    for (;;) {
        const char * env = std::getenv("RAVI_MODEL_DIR");
        const auto found = ravi_configuration_discover_models(config, env ? env : "");
        std::vector<std::string> entries;
        for (const auto & model : found.models) {
            std::string row = model.name + "  ·  " + std::to_string(model.size_bytes) + " bytes  ·  " + model.path;
            if (model.split_shard) row += "  ·  split shard; select companion files explicitly";
            if (model.possible_mmproj) row += "  ·  possible projector";
            entries.push_back(std::move(row));
        }
        const size_t model_count = entries.size();
        entries.push_back("Manage model directories");
        entries.push_back("Refresh discovered models");
        entries.push_back("Back");
        std::string subtitle = "Local GGUF discovery · no model loading or downloads";
        if (!found.warnings.empty()) subtitle += " · " + found.warnings.front();
        auto choice = select_menu(terminal, "Models", subtitle, entries);
        if (!choice || *choice == entries.size() - 1) return;
        if (*choice < model_count) {
            const auto & model = found.models[*choice];
            auto action = select_menu(terminal, "Select model", model.path,
                                      {"Use as model", "Use as multimodal projector", "Back"});
            if (!action || *action == 2) continue;
            if (!update_setting(terminal, config, *action == 0 ? "--model" : "--mmproj", model.path)) continue;
        } else if (*choice == model_count) {
            directory_screen(terminal, config);
        } else {
            continue;
        }
    }
}

static void directory_screen(tui_terminal & terminal, ravi_configuration & config) {
    for (;;) {
        std::vector<std::string> entries = config.model_directories;
        const size_t count = entries.size();
        entries.insert(entries.end(), {"Add model directory", "Remove model directory", "Back"});
        auto choice = select_menu(terminal, "Model directories", "Directories are searched locally; missing roots remain configured and show warnings.", entries);
        if (!choice || *choice == entries.size() - 1) return;
        ravi_configuration next = config;
        std::string error;
        if (*choice == count) {
            auto path = terminal.line("Model directory path: ");
            if (!path || path->empty()) continue;
            if (!ravi_configuration_add_model_directory(next, *path, error)) {
                show_message("Model directory", error);
                continue;
            }
        } else if (*choice == count + 1) {
            if (count == 0) {
                show_message("Model directories", "No configured directories to remove.");
                continue;
            }
            auto remove = select_menu(terminal, "Remove model directory", "The directory will no longer be searched.", config.model_directories);
            if (!remove || *remove >= config.model_directories.size()) continue;
            ravi_configuration_remove_model_directory(next, config.model_directories[*remove]);
        } else {
            continue;
        }
        try {
            ravi_configuration_save(next, ravi_configuration_path());
            config = std::move(next);
        } catch (const std::exception & e) {
            show_message("Configuration error", e.what());
        }
    }
}

static void compute_screen(tui_terminal & terminal, ravi_configuration & config) {
    auto active = ensure_profile(terminal, config);
    if (!active) return;
    const std::vector<std::string> keys = {"--compute-policy", "--compute-policy", "--threads", "--threads-batch",
        "--cpu-range", "--cpu-mask", "--cpu-strict", "--cpu-strict-batch", "--poll", "--poll-batch"};
    for (;;) {
        const std::string policy = compute_label(config);
        const std::string backend = common_compute_backend_uses_openmp() ? "OpenMP; Human is unsupported" : "GGML persistent workers";
        auto value = [&](const std::string & key) {
            const std::string saved = setting(config, *active, key, "");
            return saved.empty() ? std::string("default") : saved;
        };
        auto field = select_menu(terminal, "Compute settings", "Saved profile: " + *active + " · Backend: " + backend + " · Policy: " + policy,
            {"Policy: performance", "Policy: human", "Decode threads: " + value("--threads"), "Prefill threads: " + value("--threads-batch"),
             "CPU range: " + value("--cpu-range"), "CPU mask: " + value("--cpu-mask"),
             "Strict decode affinity: " + value("--cpu-strict"), "Strict prefill affinity: " + value("--cpu-strict-batch"),
             "Decode polling: " + value("--poll"), "Prefill polling: " + value("--poll-batch"), "Back"});
        if (!field || *field == 10) return;
        if (*field < 2) {
            const std::string value = *field == 0 ? "performance" : "human";
            if (update_setting(terminal, config, keys[*field], value) && *field == 1 && common_compute_backend_uses_openmp()) {
                show_message("Human compute policy", "This build uses OpenMP and cannot provide Human blocking waits. Rebuild Ravi with -DGGML_OPENMP=OFF (ravi-human preset). No policy was substituted; session launch will reject this setting.");
            }
        } else if (*field == 6 || *field == 7) {
            auto value = select_menu(terminal, "Strict affinity", "Uses Ravi's existing strict CPU placement setting.", {"Enabled (1)", "Disabled (0)", "Back"});
            if (value && *value < 2) update_setting(terminal, config, keys[*field], *value == 0 ? "1" : "0");
        } else {
            const std::string current = setting(config, *active, keys[*field], "");
            auto value = prompt_value(terminal, "Value for " + keys[*field], current);
            if (value) update_setting(terminal, config, keys[*field], *value);
        }
    }
}

static bool option_matches(const common_arg & option, const std::string & key) {
    return std::any_of(option.args.begin(), option.args.end(), [&](const char * alias) {
        return key == alias;
    });
}

static std::string inference_setting_source(const ravi_configuration_profile & profile,
                                            const std::vector<common_arg> & options,
                                            const std::string & key) {
    for (const auto & option : options) {
        if (!option_matches(option, key)) continue;
        std::string environment_value;
        if (option.get_value_from_env(environment_value)) return "environment";
        for (const auto & [stored_key, stored_value] : profile.settings) {
            (void) stored_value;
            if (option_matches(option, stored_key)) return "profile";
        }
        return "default";
    }
    return "unresolved";
}

std::vector<std::string> ravi_tui_inference_settings(const ravi_configuration & config,
                                                     const std::string & profile_name,
                                                     std::string & error) {
    const auto profile = config.profiles.find(profile_name);
    if (profile == config.profiles.end()) {
        error = "saved profile does not exist: " + profile_name;
        return {};
    }

    std::string program = "ravi";
    std::string profile_option = "--profile";
    std::string model_option = "--model";
    std::string model_placeholder = "settings-only.gguf";
    std::vector<char *> argv = {program.data(), profile_option.data(), const_cast<char *>(profile_name.c_str()),
                                model_option.data(), model_placeholder.data()};
    common_params params;
    if (!common_params_parse(static_cast<int>(argv.size()), argv.data(), params, LLAMA_EXAMPLE_CLI)) {
        error = "cannot resolve the selected profile with the CLI settings resolver";
        return {};
    }

    common_params defaults;
    auto context = common_params_parser_init(defaults, LLAMA_EXAMPLE_CLI);
    const auto source = [&](const std::string & key) {
        return inference_setting_source(profile->second, context.options, key);
    };
    const auto integer = [](int value) { return std::to_string(value); };
    const auto decimal = [](double value) { return string_format("%g", value); };
    const std::vector<std::pair<std::string, std::string>> values = {
        {"Context size", params.n_ctx == 0 ? "Automatic (model-dependent)" : integer(params.n_ctx)},
        {"Generation token limit", params.n_predict == -1 ? "Unlimited" : params.n_predict == -2 ? "Until context fills" : integer(params.n_predict)},
        {"Batch size", integer(params.n_batch)},
        {"Micro-batch size", integer(params.n_ubatch)},
        {"Temperature", decimal(params.sampling.temp)},
        {"Top K", integer(params.sampling.top_k)},
        {"Top P", decimal(params.sampling.top_p)},
        {"Repeat penalty", decimal(params.sampling.penalty_repeat)},
        {"Hesitation mode", params.sampling.hesitation},
        {"Hesitation tolerance", decimal(params.sampling.hesitation_tolerance)},
        {"Expression seed", params.sampling.seed == LLAMA_DEFAULT_SEED ? "random" : std::to_string(params.sampling.seed)},
        {"Generation mode", params.manual_generation ? "manual" : "auto"},
    };
    const std::vector<std::string> keys = {"--ctx-size", "--predict", "--batch-size", "--ubatch-size",
        "--temp", "--top-k", "--top-p", "--repeat-penalty", "--hesitation", "--hesitation-tolerance", "--seed", "--generation-mode"};
    std::vector<std::string> entries;
    entries.reserve(values.size());
    for (size_t i = 0; i < values.size(); ++i) {
        entries.push_back(values[i].first + ": " + values[i].second + " (" + source(keys[i]) + ")");
    }
    return entries;
}

static void inference_screen(tui_terminal & terminal, ravi_configuration & config) {
    auto active = ensure_profile(terminal, config);
    if (!active) return;
    const std::vector<std::string> keys = {"--ctx-size", "--predict", "--batch-size", "--ubatch-size", "--temp", "--top-k", "--top-p", "--repeat-penalty", "--hesitation", "--hesitation-tolerance", "--seed", "--generation-mode"};
    const std::vector<std::string> labels = {"Context size", "Generation token limit", "Batch size", "Micro-batch size", "Temperature", "Top K", "Top P", "Repeat penalty", "Hesitation off|observe|stop|pause", "Hesitation tolerance 0-1", "Expression seed integer or random", "Generation mode auto|manual"};
    for (;;) {
        std::string error;
        std::vector<std::string> entries = ravi_tui_inference_settings(config, *active, error);
        if (!error.empty()) {
            if (setting(config, *active, "--generation-mode", "auto") == "manual") {
                auto action = select_menu(terminal, "Manual generation",
                        "Check Human policy, both polls zero, local text model and terminal output.",
                        {"Switch to automatic generation", "Back"});
                if (action && *action == 0) update_setting(terminal, config, "--generation-mode", "auto");
                return;
            }
            show_message("Inference settings", error);
            return;
        }
        entries.push_back("Back");
        auto field = select_menu(terminal, "Inference settings", "Saved profile: " + *active + " · validated by Ravi's CLI settings handlers.",
            entries);
        if (!field || *field == keys.size()) return;
        auto value = prompt_value(terminal, labels[*field], setting(config, *active, keys[*field], ""));
        if (value) update_setting(terminal, config, keys[*field], *value);
    }
}

static void output_screen(tui_terminal & terminal, ravi_configuration & config) {
    auto active = ensure_profile(terminal, config);
    if (!active) return;
    for (;;) {
        auto output = select_menu(terminal, "Output settings", "Saved profile: " + *active + " · Current destination: " + output_label(config),
            {"Terminal", "Afsun", "Transcript file", "Back"});
        if (!output || *output == 3) return;
        auto settings = config.profiles.at(*active).settings;
        if (*output == 0) {
            settings.erase("--output");
            settings.erase("--output-file");
            settings.erase("--afsun-device");
            settings.erase("--afsun-layout");
            update_profile_settings(config, *active, std::move(settings));
        } else if (*output == 1) {
            settings.erase("--output-file");
            settings["--output"] = "afsun";
            if (!update_profile_settings(config, *active, std::move(settings))) continue;
            auto device = prompt_value(terminal, "Afsun device ID", setting(config, *active, "--afsun-device", ""));
            if (device && !device->empty()) update_setting(terminal, config, "--afsun-device", *device);
            auto layout = prompt_value(terminal, "Afsun layout us|fa", setting(config, *active, "--afsun-layout", "us"));
            if (layout && !layout->empty()) update_setting(terminal, config, "--afsun-layout", *layout);
        } else {
            auto path = terminal.line("Transcript file path: ");
            if (path && !path->empty()) {
                settings.erase("--output-file");
                settings.erase("--afsun-device");
                settings.erase("--afsun-layout");
                settings["--output"] = *path;
                update_profile_settings(config, *active, std::move(settings));
            }
        }
    }
}

static void profile_screen(tui_terminal & terminal, ravi_configuration & config) {
    for (;;) {
        std::vector<std::string> entries;
        std::vector<std::string> names;
        for (const auto & [name, profile] : config.profiles) {
            (void) profile;
            names.push_back(name);
            entries.push_back(name + (name == config.selected_profile ? "  ·  selected" : ""));
        }
        const size_t count = entries.size();
        entries.insert(entries.end(), {"Create profile", "Duplicate selected profile", "Edit selected profile", "Delete selected profile", "Back"});
        auto choice = select_menu(terminal, "Profiles", "Select to activate · profile data is saved immediately", entries);
        if (!choice || *choice == entries.size() - 1) return;
        if (*choice < count) {
            std::string error;
            if (!select_profile(config, names[*choice], error)) show_message("Profile", error);
            continue;
        }
        const size_t action = *choice - count;
        if (action == 0) {
            auto name = terminal.line("New profile name: ");
            if (!name || name->empty()) continue;
            std::string error;
            if (!save_profile(config, *name, {}, false, error)) show_message("Profile", error);
            else if (!select_profile(config, *name, error)) show_message("Profile", error);
            continue;
        }
        if (config.selected_profile.empty() || !config.profiles.count(config.selected_profile)) {
            show_message("Profiles", "Select a profile before this operation.");
            continue;
        }
        const std::string active = config.selected_profile;
        if (action == 1) {
            auto name = terminal.line("Copy selected profile as: ");
            if (!name || name->empty()) continue;
            std::string error;
            if (!save_profile(config, *name, config.profiles.at(active).settings, false, error)) show_message("Profile", error);
            else if (!select_profile(config, *name, error)) show_message("Profile", error);
        } else if (action == 2) {
            auto fields = select_menu(terminal, "Edit profile", active,
                {"Model path", "Multimodal projector", "Output destination", "Compute settings", "Inference settings", "Back"});
            if (!fields || *fields == 5) continue;
            if (*fields == 0) {
                auto value = prompt_value(terminal, "Model path", setting(config, active, "--model", ""));
                if (value) update_setting(terminal, config, "--model", value->empty() ? std::nullopt : value);
            } else if (*fields == 1) {
                auto action = select_menu(terminal, "Multimodal projector", "Select from discovered GGUF files in Select model, or enter a path.",
                                          {"Set projector path", "Clear projector", "Back"});
                if (!action || *action == 2) continue;
                if (*action == 1) update_setting(terminal, config, "--mmproj", std::nullopt);
                else {
                    auto value = prompt_value(terminal, "Projector path", setting(config, active, "--mmproj", ""));
                    if (value) update_setting(terminal, config, "--mmproj", value->empty() ? std::nullopt : value);
                }
            } else if (*fields == 2) output_screen(terminal, config);
            else if (*fields == 3) compute_screen(terminal, config);
            else if (*fields == 4) inference_screen(terminal, config);
        } else if (action == 3) {
            auto yes = select_menu(terminal, "Delete profile", "Delete " + active + "? This cannot be undone.", {"Cancel", "Delete profile"});
            if (yes && *yes == 1) {
                ravi_configuration next = config;
                if (ravi_configuration_delete_profile(next, active)) {
                    try { ravi_configuration_save(next, ravi_configuration_path()); config = std::move(next); }
                    catch (const std::exception & e) { show_message("Profile", e.what()); }
                }
            }
        }
    }
}

static void diagnostics_screen(tui_terminal & terminal, const ravi_configuration & config) {
    std::string body = "CPU backend: ";
    body += common_compute_backend_uses_openmp() ? "OpenMP\n" : "GGML persistent workers\n";
    body += "Online logical CPUs: " + std::to_string(::sysconf(_SC_NPROCESSORS_ONLN)) + "\n";
    body += "Physical CPU cores: " + std::to_string(common_cpu_get_num_physical_cores()) + "\n";
    common_params params;
    if (!config.selected_profile.empty() && config.profiles.count(config.selected_profile)) {
        std::string error;
        if (ravi_configuration_apply_profile(config, config.selected_profile, params, LLAMA_EXAMPLE_CLI, error)) {
            if (!common_compute_settings_apply_policy(params.compute, common_compute_backend_uses_openmp(), error)) {
                body += "Saved policy is unsupported by this build: " + error + "\n";
            } else {
                postprocess_cpu_params(params.compute.decode, nullptr);
                postprocess_cpu_params(params.compute.prefill, &params.compute.decode);
                body += "Environment and explicit launch overrides are applied when a session starts.\n";
            }
        } else body += "Configuration error: " + error + "\n";
    } else {
        body += "No selected profile.\n";
    }
    body += "Compute settings and effective process affinity:\n" + common_compute_settings_format(params.compute);
    show_message("Diagnostics", body);
    (void) terminal;
}

int ravi_tui_run(std::string & profile_name) {
    profile_name.clear();
    if (!::isatty(STDIN_FILENO) || !::isatty(STDOUT_FILENO)) {
        std::fprintf(stderr, "Ravi TUI requires interactive stdin and stdout.\n");
        return -1;
    }
    tui_interrupted = 0;
    tui_resized = 0;
    struct sigaction action{};
    struct sigaction old_int{};
    struct sigaction old_term{};
    struct sigaction old_winch{};
    action.sa_handler = tui_signal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, &old_int);
    sigaction(SIGTERM, &action, &old_term);
    sigaction(SIGWINCH, &action, &old_winch);
    bool start = false;
    bool failed = false;
    try {
        ravi_configuration config = ravi_configuration_load(ravi_configuration_path());
        tui_terminal terminal;
        for (;;) {
            const std::string selected = config.selected_profile.empty() ? "None" : config.selected_profile;
            const std::string model = setting(config, config.selected_profile, "--model", "Not selected");
            const std::string base_model = model == "Not selected" ? model : fs::path(model).filename().string();
            std::string policy = compute_label(config);
            const std::string backend = common_compute_backend_uses_openmp() ? "OpenMP" : "Persistent CPU workers";
            if (policy == "human" && common_compute_backend_uses_openmp()) policy += " (unsupported by this build)";
            const std::string status = "Saved profile: " + selected + "  ·  Model: " + base_model + "  ·  Output: " +
                output_label(config) + "  ·  Compute: " + policy + "  ·  Backend: " + backend +
                "  ·  Generation: " + setting(config, config.selected_profile, "--generation-mode", "auto");
            auto choice = select_menu(terminal, "The Human Interface", status,
                {"Start session", "Select model", "Profiles", "Compute settings", "Inference settings", "Output settings", "Model directories", "Diagnostics", "Quit"});
            if (!choice || *choice == 8 || tui_interrupted) break;
            if (*choice == 1) model_screen(terminal, config);
            else if (*choice == 2) profile_screen(terminal, config);
            else if (*choice == 3) compute_screen(terminal, config);
            else if (*choice == 4) inference_screen(terminal, config);
            else if (*choice == 5) output_screen(terminal, config);
            else if (*choice == 6) directory_screen(terminal, config);
            else if (*choice == 7) diagnostics_screen(terminal, config);
            else if (*choice == 0) {
                if (config.selected_profile.empty() || !config.profiles.count(config.selected_profile)) {
                    show_message("Start session", "Create or select a profile and choose a local model first.");
                    continue;
                }
                if (setting(config, config.selected_profile, "--model", "").empty()) {
                    show_message("Start session", "The selected profile has no model. Select a local GGUF model first.");
                    continue;
                }
                if (setting(config, config.selected_profile, "--generation-mode", "auto") == "manual") {
                    std::string error;
                    ravi_tui_inference_settings(config, config.selected_profile, error);
                    if (!error.empty()) {
                        show_message("Start session", "Manual generation needs Human policy, both polls zero and local terminal text chat.");
                        continue;
                    }
                }
                profile_name = config.selected_profile;
                start = true;
                break;
            }
        }
    } catch (const std::exception & e) {
        std::fprintf(stderr, "Ravi TUI: %s\n", e.what());
        failed = true;
        start = false;
    }
    std::printf("\033[0m\033[2J\033[H");
    std::fflush(stdout);
    sigaction(SIGINT, &old_int, nullptr);
    sigaction(SIGTERM, &old_term, nullptr);
    sigaction(SIGWINCH, &old_winch, nullptr);
    return failed ? -1 : start ? 1 : 0;
}

void ravi_tui_show_session_result(const std::string & result_json, int process_status) {
    ravi_session_result result;
    if (!ravi_session_result_from_json(result_json, result)) {
        result = ravi_session_result{};
    }
    const std::string body = ravi_session_result_display(result, process_status);
    const size_t newline = body.find('\n');
    const std::string title = body.substr(0, newline);
    const std::string detail = newline == std::string::npos ? std::string() : body.substr(newline + 1);
    try {
        tui_terminal terminal;
        show_message(title, detail);
    } catch (const std::exception & e) {
        std::fprintf(stderr, "Ravi TUI: cannot show session result: %s\n", e.what());
    }
}
