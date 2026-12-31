#pragma once

struct common_params;
void afsun_interrupt();
bool afsun_interrupted();
int afsun_run(common_params & params);
