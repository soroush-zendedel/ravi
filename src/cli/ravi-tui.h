#pragma once

#include "configuration.h"
#include "session-result.h"

#include <string>
#include <vector>

// Returns 1 when Start session was selected, 0 on Quit, or -1 on error. The
// interactive terminal is restored before this function returns.
int ravi_tui_run(std::string & profile_name);

std::vector<std::string> ravi_tui_inference_settings(const ravi_configuration & config,
                                                     const std::string & profile_name,
                                                     std::string & error);
void ravi_tui_show_session_result(const std::string & result_json, int process_status);
