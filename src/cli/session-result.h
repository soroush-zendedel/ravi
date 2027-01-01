#pragma once

#include <cstddef>
#include <string>

enum class ravi_session_end_reason {
    unavailable,
    generation_end,
    generation_token_limit,
    context_limit,
    user_cancellation,
    user_exit,
    authorization_revoked,
    afsun_rejection,
    unsupported_character,
    connection_failure,
    timeout,
    token_uncertainty_limit,
};

struct ravi_session_result {
    ravi_session_end_reason reason = ravi_session_end_reason::unavailable;
    bool has_generated_tokens = false;
    size_t generated_tokens = 0;
    bool has_effective_limit = false;
    size_t effective_limit = 0;
    std::string hesitation_mode = "off";
    double hesitation_tolerance = 0.5;
    bool has_hesitation_max = false;
    double hesitation_max = 0.0;
    size_t hesitation_scored = 0;
    std::string generation_mode = "auto";
    size_t permits_consumed = 0;
};

std::string ravi_session_result_to_json(const ravi_session_result & result);
bool ravi_session_result_from_json(const std::string & value, ravi_session_result & result);
std::string ravi_session_result_display(const ravi_session_result & result, int process_status);
ravi_session_end_reason ravi_session_generation_end_reason(bool ended_by_eos, int requested_limit,
                                                            size_t context_remaining);
