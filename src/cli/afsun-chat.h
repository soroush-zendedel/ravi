#pragma once

#include "session-result.h"

struct common_params;
void afsun_interrupt();
bool afsun_interrupted();
int afsun_run(common_params & params, ravi_session_result * result = nullptr);
