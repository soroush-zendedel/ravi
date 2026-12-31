#pragma once

#include "common.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

struct ravi_configuration_profile {
    std::string name;
    std::map<std::string, std::string> settings;
};

struct ravi_configuration {
    std::vector<std::string> model_directories;
    std::map<std::string, ravi_configuration_profile> profiles;
    std::string selected_profile;
};

struct ravi_discovered_model {
    std::string name;
    std::string path;
    uintmax_t size_bytes = 0;
    bool split_shard = false;
    bool possible_mmproj = false;
};

struct ravi_model_discovery {
    std::vector<ravi_discovered_model> models;
    std::vector<std::string> warnings;
};

std::filesystem::path ravi_configuration_path();
ravi_configuration ravi_configuration_load(const std::filesystem::path & path);
void ravi_configuration_save(const ravi_configuration & config, const std::filesystem::path & path);

bool ravi_configuration_add_model_directory(ravi_configuration & config, const std::string & path, std::string & error);
bool ravi_configuration_remove_model_directory(ravi_configuration & config, const std::string & path);
ravi_model_discovery ravi_configuration_discover_models(const ravi_configuration & config, const std::string & env_model_dir = {});

bool ravi_configuration_set_profile(ravi_configuration & config, const std::string & name,
                                    const std::map<std::string, std::string> & settings, bool merge,
                                    std::string & error);
bool ravi_configuration_edit_profile(ravi_configuration & config, const std::string & name,
                                     const std::map<std::string, std::string> & settings, std::string & error);
bool ravi_configuration_select_profile(ravi_configuration & config, const std::string & name, std::string & error);
bool ravi_configuration_delete_profile(ravi_configuration & config, const std::string & name);
bool ravi_configuration_apply_profile(const ravi_configuration & config, const std::string & name,
                                      common_params & params, llama_example ex, std::string & error);

int ravi_configuration_cli(int argc, char ** argv);
