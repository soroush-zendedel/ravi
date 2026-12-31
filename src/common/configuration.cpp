#include "configuration.h"

#include "arg.h"
#include "json.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>
#include <unordered_set>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

static bool valid_profile_name(const std::string & name) {
    if (name.empty() || name.size() > 64) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_' || c == '-';
    });
}

static std::string normalized_directory(const std::string & value) {
    std::error_code ec;
    fs::path path = fs::absolute(fs::path(value), ec);
    if (ec) {
        return fs::path(value).lexically_normal().string();
    }
    return path.lexically_normal().string();
}

static bool validate_profile(const ravi_configuration_profile & profile, std::string & error) {
    if (!valid_profile_name(profile.name)) {
        error = "profile names must contain 1 to 64 letters, digits, underscores, or hyphens";
        return false;
    }
    common_params params;
    return common_params_apply_profile_settings(params, profile.settings, LLAMA_EXAMPLE_CLI, error);
}

static common_json configuration_to_json(const ravi_configuration & config) {
    common_json result = common_json::object();
    result["version"] = 1;
    result["model_directories"] = common_json::array();
    for (const auto & path : config.model_directories) {
        result["model_directories"].push_back(path);
    }
    result["selected_profile"] = config.selected_profile.empty() ? common_json(nullptr) : common_json(config.selected_profile);
    result["profiles"] = common_json::object();
    for (const auto & [name, profile] : config.profiles) {
        common_json settings = common_json::object();
        for (const auto & [key, value] : profile.settings) {
            settings[key] = value;
        }
        result["profiles"][name] = common_json::object({{"settings", settings}});
    }
    return result;
}

std::filesystem::path ravi_configuration_path() {
    const char * xdg = std::getenv("XDG_CONFIG_HOME");
    fs::path base;
    if (xdg && *xdg && fs::path(xdg).is_absolute()) {
        base = xdg;
    } else {
        const char * home = std::getenv("HOME");
        if (!home || !*home) {
            throw std::runtime_error("cannot locate Ravi configuration: set XDG_CONFIG_HOME or HOME");
        }
        base = fs::path(home) / ".config";
    }
    return base / "ravi" / "config.json";
}

ravi_configuration ravi_configuration_load(const fs::path & path) {
    ravi_configuration result;
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        if (ec) {
            throw std::runtime_error("cannot inspect Ravi configuration " + path.string() + ": " + ec.message());
        }
        return result;
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot read Ravi configuration: " + path.string());
    }
    std::ostringstream contents;
    contents << input.rdbuf();
    if (input.bad()) {
        throw std::runtime_error("failed while reading Ravi configuration: " + path.string());
    }

    common_json root;
    try {
        root = common_json::parse(contents.str());
    } catch (const std::exception & e) {
        throw std::runtime_error("malformed Ravi configuration " + path.string() + ": " + e.what());
    }
    if (!root.is_object() || !root.contains("version") || !root.at("version").is_number_integer()) {
        throw std::runtime_error("invalid Ravi configuration: expected an object with an integer version");
    }
    if (root.at("version").get<int>() != 1) {
        throw std::runtime_error("unsupported Ravi configuration version " + root.at("version").dump());
    }
    for (const auto & item : root.items()) {
        if (item.k != "version" && item.k != "model_directories" && item.k != "selected_profile" && item.k != "profiles") {
            throw std::runtime_error("unsupported Ravi configuration field: " + item.k);
        }
    }
    if (!root.contains("model_directories") || !root.at("model_directories").is_array() ||
            !root.contains("profiles") || !root.at("profiles").is_object()) {
        throw std::runtime_error("invalid Ravi configuration: expected model_directories and profiles");
    }
    for (size_t i = 0; i < root.at("model_directories").size(); ++i) {
        const auto & value = root.at("model_directories").at(i);
        if (!value.is_string() || value.get<std::string>().empty()) {
            throw std::runtime_error("invalid Ravi configuration: model directory entries must be non-empty strings");
        }
        result.model_directories.push_back(value.get<std::string>());
    }
    if (root.contains("selected_profile") && !root.at("selected_profile").is_null()) {
        if (!root.at("selected_profile").is_string()) {
            throw std::runtime_error("invalid Ravi configuration: selected_profile must be a string or null");
        }
        result.selected_profile = root.at("selected_profile").get<std::string>();
    }
    for (const auto & item : root.at("profiles").items()) {
        if (!valid_profile_name(item.k) || !item.v.is_object() || !item.v.contains("settings") ||
                !item.v.at("settings").is_object()) {
            throw std::runtime_error("invalid Ravi profile: " + item.k);
        }
        for (const auto & field : item.v.items()) {
            if (field.k != "settings") {
                throw std::runtime_error("unsupported Ravi profile field in " + item.k + ": " + field.k);
            }
        }
        ravi_configuration_profile profile;
        profile.name = item.k;
        for (const auto & setting : item.v.at("settings").items()) {
            if (!setting.v.is_string()) {
                throw std::runtime_error("invalid setting in Ravi profile " + item.k + ": " + setting.k);
            }
            profile.settings[setting.k] = setting.v.get<std::string>();
        }
        std::string error;
        if (!validate_profile(profile, error)) {
            throw std::runtime_error("invalid Ravi profile " + item.k + ": " + error);
        }
        result.profiles.emplace(profile.name, std::move(profile));
    }
    if (!result.selected_profile.empty() && !result.profiles.count(result.selected_profile)) {
        throw std::runtime_error("invalid Ravi configuration: selected profile does not exist: " + result.selected_profile);
    }
    return result;
}

void ravi_configuration_save(const ravi_configuration & config, const fs::path & path) {
    std::error_code existing_error;
    if (fs::exists(path, existing_error)) {
        // Refuse to replace malformed or newer user settings, even when this API
        // is called directly instead of through a load/edit/save CLI command.
        (void) ravi_configuration_load(path);
    } else if (existing_error) {
        throw std::runtime_error("cannot inspect existing Ravi configuration " + path.string() + ": " + existing_error.message());
    }
    if (!config.selected_profile.empty() && !config.profiles.count(config.selected_profile)) {
        throw std::runtime_error("cannot save Ravi configuration: selected profile does not exist");
    }
    for (const auto & [name, profile] : config.profiles) {
        std::string error;
        if (name != profile.name || !validate_profile(profile, error)) {
            throw std::runtime_error("cannot save Ravi profile " + name + ": " + (error.empty() ? "profile name mismatch" : error));
        }
    }
    for (const auto & directory : config.model_directories) {
        if (directory.empty()) {
            throw std::runtime_error("cannot save Ravi configuration: model directory cannot be empty");
        }
    }

    const fs::path parent = path.parent_path().empty() ? fs::path(".") : path.parent_path();
    std::error_code ec;
    fs::create_directories(parent, ec);
    if (ec) {
        throw std::runtime_error("cannot create Ravi configuration directory " + parent.string() + ": " + ec.message());
    }
    if (::chmod(parent.c_str(), 0700) != 0) {
        throw std::runtime_error("cannot set private permissions on Ravi configuration directory: " + std::string(std::strerror(errno)));
    }

    const std::string data = configuration_to_json(config).dump(2) + "\n";
    const fs::path temporary = path.string() + ".tmp-" + std::to_string(::getpid()) + "-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const int fd = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        throw std::runtime_error("cannot create temporary Ravi configuration: " + std::string(std::strerror(errno)));
    }
    bool keep_temporary = false;
    auto cleanup = [&] { if (!keep_temporary) { ::unlink(temporary.c_str()); } };
    size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t written = ::write(fd, data.data() + offset, data.size() - offset);
        if (written < 0 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            const std::string error = std::strerror(errno);
            ::close(fd);
            cleanup();
            throw std::runtime_error("cannot write Ravi configuration: " + error);
        }
        offset += static_cast<size_t>(written);
    }
    const int sync_status = ::fsync(fd);
    const int sync_error = errno;
    const int close_status = ::close(fd);
    if (sync_status != 0 || close_status != 0) {
        const std::string error = std::strerror(sync_status != 0 ? sync_error : errno);
        cleanup();
        throw std::runtime_error("cannot flush Ravi configuration: " + error);
    }
    if (::rename(temporary.c_str(), path.c_str()) != 0) {
        const std::string error = std::strerror(errno);
        cleanup();
        throw std::runtime_error("cannot atomically update Ravi configuration: " + error);
    }
    keep_temporary = true;
    const int dir_fd = ::open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir_fd >= 0) {
        (void) ::fsync(dir_fd);
        ::close(dir_fd);
    }
}

bool ravi_configuration_add_model_directory(ravi_configuration & config, const std::string & path, std::string & error) {
    if (path.empty()) {
        error = "model directory path cannot be empty";
        return false;
    }
    const std::string normalized = normalized_directory(path);
    if (std::find(config.model_directories.begin(), config.model_directories.end(), normalized) == config.model_directories.end()) {
        config.model_directories.push_back(normalized);
    }
    return true;
}

bool ravi_configuration_remove_model_directory(ravi_configuration & config, const std::string & path) {
    const std::string normalized = normalized_directory(path);
    const auto old_size = config.model_directories.size();
    config.model_directories.erase(std::remove(config.model_directories.begin(), config.model_directories.end(), normalized),
                                   config.model_directories.end());
    return old_size != config.model_directories.size();
}

static bool has_gguf_extension(const fs::path & path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".gguf";
}

ravi_model_discovery ravi_configuration_discover_models(const ravi_configuration & config, const std::string & env_model_dir) {
    ravi_model_discovery result;
    std::vector<std::string> roots = config.model_directories;
    if (!env_model_dir.empty() && std::find(roots.begin(), roots.end(), env_model_dir) == roots.end()) {
        roots.push_back(env_model_dir);
    }
    constexpr size_t max_directories = 2048;
    constexpr size_t max_entries = 100000;
    constexpr unsigned max_depth = 8;
    std::unordered_set<std::string> visited_directories;
    std::unordered_set<std::string> found_files;
    size_t entries_seen = 0;
    bool hit_entry_limit = false;

    for (const auto & root_text : roots) {
        const fs::path root(root_text);
        std::error_code ec;
        const auto root_status = fs::status(root, ec);
        if (ec || !fs::is_directory(root_status)) {
            result.warnings.push_back("model directory unavailable: " + root_text + (ec ? " (" + ec.message() + ")" : ""));
            continue;
        }
        struct pending_directory { fs::path path; unsigned depth; };
        std::vector<pending_directory> pending{{root, 0}};
        while (!pending.empty()) {
            if (visited_directories.size() >= max_directories) {
                result.warnings.push_back("model discovery stopped at the directory limit");
                pending.clear();
                break;
            }
            auto current = std::move(pending.back());
            pending.pop_back();
            ec.clear();
            const fs::path canonical = fs::weakly_canonical(current.path, ec);
            const std::string canonical_text = (ec ? current.path.lexically_normal() : canonical).string();
            if (!visited_directories.insert(canonical_text).second) {
                continue;
            }
            fs::directory_iterator it(current.path, fs::directory_options::skip_permission_denied, ec);
            if (ec) {
                result.warnings.push_back("cannot read model directory " + current.path.string() + ": " + ec.message());
                continue;
            }
            for (const auto & entry : it) {
                if (++entries_seen > max_entries) {
                    hit_entry_limit = true;
                    break;
                }
                const fs::path file_path = entry.path();
                std::error_code status_error;
                const auto link_status = entry.symlink_status(status_error);
                if (status_error) {
                    if (has_gguf_extension(file_path)) {
                        result.warnings.push_back("cannot inspect model candidate " + file_path.string() + ": " + status_error.message());
                    }
                    continue;
                }
                if (fs::is_symlink(link_status)) {
                    const auto target_status = entry.status(status_error);
                    if (status_error || !fs::is_regular_file(target_status)) {
                        if (has_gguf_extension(file_path)) {
                            result.warnings.push_back("broken or non-file GGUF symlink: " + file_path.string());
                        }
                        continue; // directory symlinks are not traversed
                    }
                } else if (fs::is_directory(link_status)) {
                    if (current.depth < max_depth) {
                        pending.push_back({file_path, current.depth + 1});
                    }
                    continue;
                } else if (!fs::is_regular_file(link_status)) {
                    continue;
                }
                if (!has_gguf_extension(file_path)) {
                    continue;
                }
                status_error.clear();
                const std::string identity = file_path.lexically_normal().string();
                if (!found_files.insert(identity).second) {
                    continue;
                }
                const auto bytes = fs::file_size(file_path, status_error);
                if (status_error) {
                    result.warnings.push_back("cannot read GGUF file size for " + file_path.string() + ": " + status_error.message());
                    continue;
                }
                const std::string filename = file_path.filename().string();
                std::string lower = filename;
                std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                bool split = false;
                if (lower.size() >= 20) {
                    const auto suffix = lower.substr(lower.size() - 20);
                    split = suffix[0] == '-' && suffix.substr(6, 4) == "-of-" && suffix.substr(15) == ".gguf";
                    for (size_t i = 1; split && i <= 5; ++i) { split = std::isdigit(static_cast<unsigned char>(suffix[i])); }
                    for (size_t i = 10; split && i <= 14; ++i) { split = std::isdigit(static_cast<unsigned char>(suffix[i])); }
                }
                result.models.push_back({filename, file_path.string(), bytes, split, lower.find("mmproj") != std::string::npos});
            }
            if (hit_entry_limit) {
                break;
            }
        }
        if (hit_entry_limit) {
            result.warnings.push_back("model discovery stopped at the entry limit");
            break;
        }
    }
    std::sort(result.models.begin(), result.models.end(), [](const auto & a, const auto & b) {
        return a.path < b.path;
    });
    return result;
}

bool ravi_configuration_set_profile(ravi_configuration & config, const std::string & name,
                                    const std::map<std::string, std::string> & settings, bool merge,
                                    std::string & error) {
    const auto existing = config.profiles.find(name);
    if (!merge && existing != config.profiles.end()) {
        error = "profile already exists: " + name;
        return false;
    }
    if (merge && existing == config.profiles.end()) {
        error = "profile does not exist: " + name;
        return false;
    }
    ravi_configuration_profile profile;
    profile.name = name;
    if (merge && existing != config.profiles.end()) {
        profile.settings = existing->second.settings;
    }
    for (const auto & [key, value] : settings) {
        profile.settings[key] = value;
    }
    if (!validate_profile(profile, error)) {
        return false;
    }
    config.profiles[name] = std::move(profile);
    return true;
}

bool ravi_configuration_edit_profile(ravi_configuration & config, const std::string & name,
                                     const std::map<std::string, std::string> & settings, std::string & error) {
    if (!config.profiles.count(name)) {
        error = "profile does not exist: " + name;
        return false;
    }
    ravi_configuration_profile replacement;
    replacement.name = name;
    replacement.settings = settings;
    if (!validate_profile(replacement, error)) return false;
    config.profiles[name] = std::move(replacement);
    return true;
}

bool ravi_configuration_select_profile(ravi_configuration & config, const std::string & name, std::string & error) {
    if (!config.profiles.count(name)) {
        error = "profile does not exist: " + name;
        return false;
    }
    config.selected_profile = name;
    return true;
}

bool ravi_configuration_delete_profile(ravi_configuration & config, const std::string & name) {
    const bool removed = config.profiles.erase(name) != 0;
    if (config.selected_profile == name) {
        config.selected_profile.clear();
    }
    return removed;
}

bool ravi_configuration_apply_profile(const ravi_configuration & config, const std::string & name,
                                      common_params & params, llama_example ex, std::string & error) {
    const auto it = config.profiles.find(name);
    if (it == config.profiles.end()) {
        error = "saved profile does not exist: " + name;
        return false;
    }
    return common_params_apply_profile_settings(params, it->second.settings, ex, error);
}

static std::map<std::string, std::string> profile_settings_from_args(int argc, char ** argv) {
    std::map<common_arg, std::string> parsed;
    common_params_to_map(argc, argv, LLAMA_EXAMPLE_CLI, parsed);
    std::map<std::string, std::string> result;
    for (const auto & [option, value] : parsed) {
        if (option.args.empty()) {
            continue;
        }
        const std::string name = option.args.back();
        if (name == "--profile" || name == "--show-compute-config") {
            throw std::runtime_error("profiles cannot store configuration-management commands");
        }
        result[name] = value;
    }
    return result;
}

static int configuration_usage() {
    std::fprintf(stderr,
        "Ravi configuration commands:\n"
        "  ravi config show|path\n"
        "  ravi models list|add-dir PATH|remove-dir PATH\n"
        "  ravi profiles list|show NAME|create NAME [settings...]|edit NAME [settings...]\n"
        "  ravi profiles select NAME|delete NAME\n"
        "Inference: ravi --profile NAME [existing Ravi options...]\n");
    return 2;
}

int ravi_configuration_cli(int argc, char ** argv) {
    try {
        if (argc < 3) {
            return configuration_usage();
        }
        const std::string group = argv[1];
        const std::string command = argv[2];
        const fs::path path = ravi_configuration_path();
        if (group == "config" && command == "path" && argc == 3) {
            std::printf("%s\n", path.string().c_str());
            return 0;
        }
        ravi_configuration config = ravi_configuration_load(path);
        if (group == "config" && command == "show" && argc == 3) {
            std::printf("%s\n", configuration_to_json(config).dump(2).c_str());
            return 0;
        }
        if (group == "models" && command == "list" && argc == 3) {
            const char * env = std::getenv("RAVI_MODEL_DIR");
            auto found = ravi_configuration_discover_models(config, env ? env : "");
            for (const auto & warning : found.warnings) {
                std::fprintf(stderr, "warning: %s\n", warning.c_str());
            }
            for (const auto & model : found.models) {
                std::printf("%s\t%s\t%llu bytes%s%s\n", model.name.c_str(), model.path.c_str(),
                            static_cast<unsigned long long>(model.size_bytes),
                            model.split_shard ? "\tsplit shard; select companion shards explicitly" : "",
                            model.possible_mmproj ? "\tpossible multimodal projector; select separately" : "");
            }
            return 0;
        }
        if (group == "models" && command == "add-dir" && argc == 4) {
            std::string error;
            if (!ravi_configuration_add_model_directory(config, argv[3], error)) {
                throw std::runtime_error(error);
            }
            ravi_configuration_save(config, path);
            return 0;
        }
        if (group == "models" && command == "remove-dir" && argc == 4) {
            if (!ravi_configuration_remove_model_directory(config, argv[3])) {
                throw std::runtime_error("model directory is not configured: " + std::string(argv[3]));
            }
            ravi_configuration_save(config, path);
            return 0;
        }
        if (group == "profiles" && command == "list" && argc == 3) {
            for (const auto & [name, profile] : config.profiles) {
                (void) profile;
                std::printf("%s%s\n", name.c_str(), name == config.selected_profile ? "\t(selected)" : "");
            }
            return 0;
        }
        if (group == "profiles" && command == "show" && argc == 4) {
            const auto it = config.profiles.find(argv[3]);
            if (it == config.profiles.end()) {
                throw std::runtime_error("profile does not exist: " + std::string(argv[3]));
            }
            std::printf("%s\n", common_json(it->second.settings).dump(2).c_str());
            common_params params;
            std::string error;
            if (!ravi_configuration_apply_profile(config, it->first, params, LLAMA_EXAMPLE_CLI, error)) {
                throw std::runtime_error(error);
            }
            const bool supported = common_compute_settings_apply_policy(params.compute, common_compute_backend_uses_openmp(), error);
            if (supported) {
                postprocess_cpu_params(params.compute.decode, nullptr);
                postprocess_cpu_params(params.compute.prefill, &params.compute.decode);
            }
            std::printf("Compute settings (%s):\n%s",
                        supported ? "requested and resolved for this process" : "requested; unsupported by this build",
                        common_compute_settings_format(params.compute).c_str());
            if (!supported) {
                std::printf("Runtime capability: %s\n", error.c_str());
            }
            return 0;
        }
        if (group == "profiles" && (command == "create" || command == "edit") && argc >= 4) {
            const std::string name = argv[3];
            std::vector<char *> settings_argv;
            settings_argv.push_back(argv[0]);
            for (int i = 4; i < argc; ++i) {
                settings_argv.push_back(argv[i]);
            }
            const auto settings = profile_settings_from_args(settings_argv.size(), settings_argv.data());
            std::string error;
            if (!ravi_configuration_set_profile(config, name, settings, command == "edit", error)) {
                throw std::runtime_error(error);
            }
            ravi_configuration_save(config, path);
            return 0;
        }
        if (group == "profiles" && command == "select" && argc == 4) {
            std::string error;
            if (!ravi_configuration_select_profile(config, argv[3], error)) {
                throw std::runtime_error(error);
            }
            ravi_configuration_save(config, path);
            return 0;
        }
        if (group == "profiles" && command == "delete" && argc == 4) {
            if (!ravi_configuration_delete_profile(config, argv[3])) {
                throw std::runtime_error("profile does not exist: " + std::string(argv[3]));
            }
            ravi_configuration_save(config, path);
            return 0;
        }
        return configuration_usage();
    } catch (const std::exception & e) {
        std::fprintf(stderr, "ravi config: %s\n", e.what());
        return 1;
    }
}
