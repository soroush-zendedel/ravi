#include "arg.h"
#include "configuration.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#undef assert
#define assert(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #condition); \
    std::abort(); \
} } while (false)

namespace fs = std::filesystem;

static std::vector<char *> make_argv(std::vector<std::string> & args) {
    std::vector<char *> result;
    for (auto & arg : args) {
        result.push_back(arg.data());
    }
    return result;
}

static bool parse_args(std::vector<std::string> args, common_params & params) {
    auto argv = make_argv(args);
    return common_params_parse(static_cast<int>(argv.size()), argv.data(), params, LLAMA_EXAMPLE_CLI);
}

int main() {
    char temp_template[] = "/tmp/ravi-config-test-XXXXXX";
    char * temp_name = mkdtemp(temp_template);
    assert(temp_name);
    const fs::path temp(temp_name);
    const fs::path config_path = temp / "xdg" / "ravi" / "config.json";

    const char * old_xdg_ptr = std::getenv("XDG_CONFIG_HOME");
    const std::string old_xdg = old_xdg_ptr ? old_xdg_ptr : "";
    const bool had_xdg = old_xdg_ptr != nullptr;
    const char * old_threads_ptr = std::getenv("LLAMA_ARG_THREADS");
    const std::string old_threads = old_threads_ptr ? old_threads_ptr : "";
    const bool had_threads = old_threads_ptr != nullptr;
    setenv("XDG_CONFIG_HOME", (temp / "xdg").c_str(), 1);
    unsetenv("LLAMA_ARG_THREADS");

    assert(ravi_configuration_path() == config_path);
    auto empty = ravi_configuration_load(config_path);
    assert(empty.profiles.empty() && empty.model_directories.empty());

    const fs::path model_dir = temp / "models";
    fs::create_directories(model_dir / "nested");
    fs::create_directories(temp / "env-models");
    auto write_file = [](const fs::path & path, const std::string & text) {
        std::ofstream out(path, std::ios::binary);
        out << text;
    };
    write_file(model_dir / "main.gguf", "not loaded as a model");
    write_file(model_dir / "split-00001-of-00002.gguf", "shard one");
    write_file(model_dir / "split-00002-of-00002.gguf", "shard two");
    write_file(model_dir / "mmproj-vision.gguf", "projector candidate");
    write_file(model_dir / "nested" / "nested.gguf", "nested candidate");
    write_file(temp / "env-models" / "env.gguf", "environment candidate");
    fs::create_symlink("main.gguf", model_dir / "alias.gguf");
    fs::create_symlink("missing.gguf", model_dir / "broken.gguf");
    fs::create_directory_symlink(model_dir, model_dir / "nested" / "loop");

    std::string error;
    assert(ravi_configuration_add_model_directory(empty, model_dir.string(), error));
    assert(ravi_configuration_add_model_directory(empty, (temp / "not-mounted").string(), error));
    auto discovered = ravi_configuration_discover_models(empty, (temp / "env-models").string());
    assert(discovered.models.size() == 7);
    assert(!discovered.warnings.empty()); // unavailable directory and broken GGUF symlink
    bool saw_alias = false;
    bool saw_split = false;
    bool saw_mmproj = false;
    bool saw_env = false;
    for (const auto & model : discovered.models) {
        saw_alias |= model.name == "alias.gguf" && model.size_bytes > 0;
        saw_split |= model.name == "split-00002-of-00002.gguf" && model.split_shard;
        saw_mmproj |= model.name == "mmproj-vision.gguf" && model.possible_mmproj;
        saw_env |= model.name == "env.gguf";
    }
    assert(saw_alias && saw_split && saw_mmproj && saw_env);

    std::map<std::string, std::string> writing_settings = {
        {"--model", (model_dir / "main.gguf").string()},
        {"--output", "afsun"},
        {"--threads", "2"},
        {"--compute-policy", "performance"},
        {"--hesitation", "observe"},
        {"--hesitation-tolerance", "0.35"},
        {"--afsun-device", "mock-device"},
        {"--afsun-layout", "us"},
    };
    assert(ravi_configuration_set_profile(empty, "writing", writing_settings, false, error));
    assert(!ravi_configuration_set_profile(empty, "writing", {}, false, error));
    assert(!ravi_configuration_set_profile(empty, "unsafe", {{"--hf-token", "secret"}}, false, error));
    assert(ravi_configuration_select_profile(empty, "writing", error));
    ravi_configuration_save(empty, config_path);

    struct stat config_stat{};
    assert(stat(config_path.c_str(), &config_stat) == 0);
    assert((config_stat.st_mode & 0777) == 0600);
    struct stat dir_stat{};
    assert(stat(config_path.parent_path().c_str(), &dir_stat) == 0);
    assert((dir_stat.st_mode & 0777) == 0700);
    auto loaded = ravi_configuration_load(config_path);
    assert(loaded.selected_profile == "writing");
    assert(loaded.profiles.at("writing").settings == writing_settings);

    auto edited = loaded;
    auto replacement = writing_settings;
    replacement.erase("--output");
    assert(ravi_configuration_edit_profile(edited, "writing", replacement, error));
    assert(!edited.profiles.at("writing").settings.count("--output"));
    assert(loaded.profiles.at("writing").settings.count("--output")); // edit starts from an explicit replacement snapshot
    auto rejected_edit = edited;
    const auto before_rejected_edit = rejected_edit.profiles.at("writing").settings;
    assert(!ravi_configuration_edit_profile(rejected_edit, "writing", {{"--poll", "101"}}, error));
    assert(rejected_edit.profiles.at("writing").settings == before_rejected_edit);

    common_params applied;
    assert(ravi_configuration_apply_profile(loaded, "writing", applied, LLAMA_EXAMPLE_CLI, error));
    assert(applied.model.path == (model_dir / "main.gguf").string());
    assert(applied.output_afsun && applied.afsun_device == "mock-device" && applied.afsun_layout == "us");
    assert(applied.sampling.hesitation == "observe" && std::abs(applied.sampling.hesitation_tolerance - 0.35f) < 1e-6f);
    assert(applied.compute.decode.n_threads == 2);

    auto invalid_settings = loaded;
    invalid_settings.profiles["writing"].settings["--poll"] = "101";
    bool rejected_invalid = false;
    try { ravi_configuration_save(invalid_settings, config_path); }
    catch (const std::exception &) { rejected_invalid = true; }
    assert(rejected_invalid);
    assert(ravi_configuration_load(config_path).profiles.count("writing")); // failed save preserved prior file

    auto human_settings = std::map<std::string, std::string>{{"--compute-policy", "human"},
                                                             {"--model", (model_dir / "main.gguf").string()}};
    assert(ravi_configuration_set_profile(loaded, "human", human_settings, false, error));
    human_settings["--generation-mode"] = "manual";
    assert(ravi_configuration_set_profile(loaded, "step", human_settings, false, error));
    ravi_configuration_save(loaded, config_path);

    setenv("LLAMA_ARG_THREADS", "6", 1);
    common_params env_params;
    assert(parse_args({"ravi", "--offline", "--profile", "writing"}, env_params));
    assert(env_params.profile_name == "writing" && env_params.compute.decode.n_threads == 6);
    assert(env_params.output_afsun); // applied only because --profile was explicit

    common_params explicit_params;
    assert(parse_args({"ravi", "--offline", "--profile", "writing", "--threads", "4",
                       "--output", "transcript.txt", "--hesitation", "stop", "--hesitation-tolerance", "0.65"}, explicit_params));
    assert(explicit_params.compute.decode.n_threads == 4);
    assert(!explicit_params.output_afsun && explicit_params.out_file == "transcript.txt");
    assert(explicit_params.sampling.hesitation == "stop" && std::abs(explicit_params.sampling.hesitation_tolerance - 0.65f) < 1e-6f);

    common_params legacy_params;
    assert(parse_args({"ravi", "--offline", "-m", "legacy.gguf"}, legacy_params));
    assert(!legacy_params.output_afsun); // selected profile is never implicitly applied to legacy CLI calls
    assert(!legacy_params.manual_generation);
    common_params profile_seed;
    const bool human_profile_seed_ok = parse_args({"ravi", "--offline", "--profile", "human"}, profile_seed);
    assert(human_profile_seed_ok == !common_compute_backend_uses_openmp());
    if (human_profile_seed_ok) assert(profile_seed.sampling.seed == 18);
    common_params saved_seed;
    auto saved_seed_settings = std::map<std::string, std::string>{{"--compute-policy", "performance"}, {"--seed", "37"}};
    assert(ravi_configuration_set_profile(loaded, "saved-seed", saved_seed_settings, false, error));
    ravi_configuration_save(loaded, config_path);
    auto reloaded = ravi_configuration_load(config_path);
    common_params saved_seed_params;
    assert(ravi_configuration_apply_profile(reloaded, "saved-seed", saved_seed_params, LLAMA_EXAMPLE_CLI, error));
    assert(saved_seed_params.sampling.seed == 37);
    common_params seed_override;
    const bool seed_override_ok = parse_args({"ravi", "--offline", "--profile", "human", "--seed", "91"}, seed_override);
    assert(seed_override_ok == !common_compute_backend_uses_openmp());
    if (seed_override_ok) assert(seed_override.sampling.seed == 91);
    common_params random_override;
    const bool random_override_ok = parse_args({"ravi", "--offline", "--profile", "human", "--seed", "random"}, random_override);
    assert(random_override_ok == !common_compute_backend_uses_openmp());
    if (random_override_ok) assert(random_override.sampling.seed == LLAMA_DEFAULT_SEED);
    common_params legacy_seed;
    assert(parse_args({"ravi", "--offline", "-m", "legacy.gguf"}, legacy_seed));
    assert(legacy_seed.sampling.seed == LLAMA_DEFAULT_SEED);
    common_params invalid_seed;
    assert(!parse_args({"ravi", "--offline", "-m", "legacy.gguf", "--seed", "4294967296"}, invalid_seed));

    common_params manual;
    bool supported = parse_args({"ravi", "--offline", "--profile", "step"}, manual);
    assert(supported == !common_compute_backend_uses_openmp());
    if (supported) assert(manual.manual_generation && !manual.manual_step);
    common_params automatic;
    assert(parse_args({"ravi", "--offline", "--profile", "step", "--compute-policy", "performance",
                       "--generation-mode", "auto"}, automatic));
    assert(!automatic.manual_generation);
    for (const auto & option : std::vector<std::vector<std::string>>{
             {"--compute-policy", "performance"}, {"--generation-mode", "fast"}, {"--poll", "1"},
             {"--poll-batch", "1"}, {"--context-shift"}, {"--server-base", "http://localhost"},
             {"--backend-sampling"}, {"--spec-type", "ngram-simple"}, {"--mmproj", "projector.gguf"}}) {
        common_params invalid;
        std::vector<std::string> args{"ravi", "--offline", "--profile", "step"};
        args.insert(args.end(), option.begin(), option.end());
        assert(!parse_args(args, invalid));
    }
    common_params manual_afsun;
    const bool manual_afsun_ok = parse_args({"ravi", "--offline", "-m", "model.gguf", "--output", "afsun",
        "--generation-mode", "manual", "--compute-policy", "human", "--poll", "0", "--poll-batch", "0"}, manual_afsun);
    assert(manual_afsun_ok == !common_compute_backend_uses_openmp());
    if (manual_afsun_ok) assert(manual_afsun.manual_generation && manual_afsun.output_afsun);
    assert(legacy_params.sampling.hesitation == "off");
    assert(std::abs(legacy_params.sampling.hesitation_tolerance - 0.66f) < 1e-6f);

    common_params hesitation_params;
    assert(parse_args({"ravi", "--offline", "-m", "model.gguf", "--hesitation", "observe", "--hesitation-tolerance", "0.35"}, hesitation_params));
    assert(hesitation_params.sampling.hesitation == "observe");
    assert(std::abs(hesitation_params.sampling.hesitation_tolerance - 0.35f) < 1e-6f);
    common_params pause_params;
    const bool pause_ok = parse_args({"ravi", "--offline", "-m", "model.gguf", "--compute-policy", "human",
                                      "--poll", "0", "--poll-batch", "0", "--hesitation", "pause"}, pause_params);
    assert(pause_ok == !common_compute_backend_uses_openmp());
    if (pause_ok) assert(pause_params.sampling.hesitation == "pause");
    common_params unsupported_pause_params;
    assert(!parse_args({"ravi", "--offline", "-m", "model.gguf", "--hesitation", "pause"}, unsupported_pause_params));
    common_params afsun_pause_params;
    const bool afsun_pause_ok = parse_args({"ravi", "--offline", "-m", "model.gguf", "--output", "afsun",
        "--compute-policy", "human", "--hesitation", "pause"}, afsun_pause_params);
    assert(afsun_pause_ok == !common_compute_backend_uses_openmp());
    if (afsun_pause_ok) assert(afsun_pause_params.sampling.hesitation == "pause");
    common_params invalid_hesitation_params;
    assert(!parse_args({"ravi", "--offline", "-m", "model.gguf", "--hesitation", "stop", "--hesitation-tolerance", "1.01"}, invalid_hesitation_params));

    common_params human_params;
    const bool human_parse_ok = parse_args({"ravi", "--offline", "--profile", "human"}, human_params);
    if (common_compute_backend_uses_openmp()) {
        assert(!human_parse_ok);
    } else {
        assert(human_parse_ok);
        assert(human_params.compute.decode.poll == 0 && human_params.compute.prefill.poll == 0);
    }

    std::ifstream saved_in(config_path, std::ios::binary);
    std::string saved_text((std::istreambuf_iterator<char>(saved_in)), std::istreambuf_iterator<char>());
    assert(saved_text.find("secret") == std::string::npos);
    assert(saved_text.find("authorization") == std::string::npos);

    write_file(config_path, "{");
    bool rejected_malformed = false;
    try { (void) ravi_configuration_load(config_path); }
    catch (const std::exception &) { rejected_malformed = true; }
    assert(rejected_malformed);
    bool save_rejected_malformed = false;
    try { ravi_configuration_save(empty, config_path); }
    catch (const std::exception &) { save_rejected_malformed = true; }
    assert(save_rejected_malformed);
    std::ifstream malformed_in(config_path);
    std::string still_malformed((std::istreambuf_iterator<char>(malformed_in)), std::istreambuf_iterator<char>());
    assert(still_malformed == "{");

    write_file(config_path, R"({"version":9,"model_directories":[],"profiles":{}})");
    bool rejected_version = false;
    try { (void) ravi_configuration_load(config_path); }
    catch (const std::exception &) { rejected_version = true; }
    assert(rejected_version);

    if (had_xdg) { setenv("XDG_CONFIG_HOME", old_xdg.c_str(), 1); } else { unsetenv("XDG_CONFIG_HOME"); }
    if (had_threads) { setenv("LLAMA_ARG_THREADS", old_threads.c_str(), 1); } else { unsetenv("LLAMA_ARG_THREADS"); }
    fs::remove_all(temp);
    return 0;
}
