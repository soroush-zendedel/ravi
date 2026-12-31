#pragma once

#include <string>

// Returns 1 when Start session was selected, 0 on Quit, or -1 on error. The
// interactive terminal is restored before this function returns.
int ravi_tui_run(std::string & profile_name);
