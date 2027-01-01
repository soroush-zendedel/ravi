#include "session-result.h"

#include "json.h"

using json = common_json;

ravi_session_end_reason ravi_session_generation_end_reason(bool ended_by_eos, int requested_limit,
                                                            size_t context_remaining) {
    if (ended_by_eos) return ravi_session_end_reason::generation_end;
    if (requested_limit >= 0 && static_cast<size_t>(requested_limit) <= context_remaining) {
        return ravi_session_end_reason::generation_token_limit;
    }
    return ravi_session_end_reason::context_limit;
}

static const char * reason_code(ravi_session_end_reason reason) {
    switch (reason) {
        case ravi_session_end_reason::generation_end: return "generation_end";
        case ravi_session_end_reason::generation_token_limit: return "generation_token_limit";
        case ravi_session_end_reason::context_limit: return "context_limit";
        case ravi_session_end_reason::user_cancellation: return "user_cancellation";
        case ravi_session_end_reason::user_exit: return "user_exit";
        case ravi_session_end_reason::authorization_revoked: return "authorization_revoked";
        case ravi_session_end_reason::afsun_rejection: return "afsun_rejection";
        case ravi_session_end_reason::unsupported_character: return "unsupported_character";
        case ravi_session_end_reason::connection_failure: return "connection_failure";
        case ravi_session_end_reason::timeout: return "timeout";
        case ravi_session_end_reason::token_uncertainty_limit: return "token_uncertainty_limit";
        case ravi_session_end_reason::unavailable: return "unavailable";
    }
    return "unavailable";
}

static ravi_session_end_reason reason_from_code(const std::string & code) {
    if (code == "generation_end") return ravi_session_end_reason::generation_end;
    if (code == "generation_token_limit") return ravi_session_end_reason::generation_token_limit;
    if (code == "context_limit") return ravi_session_end_reason::context_limit;
    if (code == "user_cancellation") return ravi_session_end_reason::user_cancellation;
    if (code == "user_exit") return ravi_session_end_reason::user_exit;
    if (code == "authorization_revoked") return ravi_session_end_reason::authorization_revoked;
    if (code == "afsun_rejection") return ravi_session_end_reason::afsun_rejection;
    if (code == "unsupported_character") return ravi_session_end_reason::unsupported_character;
    if (code == "connection_failure") return ravi_session_end_reason::connection_failure;
    if (code == "timeout") return ravi_session_end_reason::timeout;
    if (code == "token_uncertainty_limit") return ravi_session_end_reason::token_uncertainty_limit;
    return ravi_session_end_reason::unavailable;
}

std::string ravi_session_result_to_json(const ravi_session_result & result) {
    json data({
        {"reason", reason_code(result.reason)},
        {"has_generated_tokens", result.has_generated_tokens},
        {"generated_tokens", result.generated_tokens},
        {"has_effective_limit", result.has_effective_limit},
        {"effective_limit", result.effective_limit},
        {"hesitation_mode", result.hesitation_mode},
        {"hesitation_tolerance", result.hesitation_tolerance},
        {"has_hesitation_max", result.has_hesitation_max},
        {"hesitation_max", result.hesitation_max},
        {"hesitation_scored", result.hesitation_scored},
    });
    if (result.generation_mode == "manual") {
        data["generation_mode"] = result.generation_mode;
        data["permits_consumed"] = result.permits_consumed;
    }
    return data.dump();
}

bool ravi_session_result_from_json(const std::string & value, ravi_session_result & result) {
    const json parsed = json::parse_no_throw(value);
    if (!parsed.is_object() || !parsed.contains("reason") || !parsed.at("reason").is_string() ||
            !parsed.contains("has_generated_tokens") || !parsed.at("has_generated_tokens").is_boolean() ||
            !parsed.contains("generated_tokens") || !parsed.at("generated_tokens").is_number_integer() ||
            !parsed.contains("has_effective_limit") || !parsed.at("has_effective_limit").is_boolean() ||
            !parsed.contains("effective_limit") || !parsed.at("effective_limit").is_number_integer()) {
        return false;
    }
    const auto generated_tokens = parsed.at("generated_tokens").get<int64_t>();
    const auto effective_limit = parsed.at("effective_limit").get<int64_t>();
    if (generated_tokens < 0 || effective_limit < 0) return false;
    result.generation_mode = "auto";
    result.permits_consumed = 0;
    if (parsed.contains("generation_mode")) {
        if (parsed.at("generation_mode") != "auto" && parsed.at("generation_mode") != "manual") return false;
        result.generation_mode = parsed.at("generation_mode").get<std::string>();
    }
    if (parsed.contains("permits_consumed") != (result.generation_mode == "manual")) return false;
    if (parsed.contains("permits_consumed")) {
        if (!parsed.at("permits_consumed").is_number_integer()) return false;
        const auto count = parsed.at("permits_consumed").get<int64_t>();
        if (count < generated_tokens) return false;
        result.permits_consumed = static_cast<size_t>(count);
    }
    result.reason = reason_from_code(parsed.at("reason").get<std::string>());
    result.has_generated_tokens = parsed.at("has_generated_tokens").get<bool>();
    result.generated_tokens = static_cast<size_t>(generated_tokens);
    result.has_effective_limit = parsed.at("has_effective_limit").get<bool>();
    result.effective_limit = static_cast<size_t>(effective_limit);
    if (parsed.contains("hesitation_mode") && parsed.at("hesitation_mode").is_string()) result.hesitation_mode = parsed.at("hesitation_mode").get<std::string>();
    if (parsed.contains("hesitation_tolerance") && parsed.at("hesitation_tolerance").is_number()) result.hesitation_tolerance = parsed.at("hesitation_tolerance").get<double>();
    if (parsed.contains("has_hesitation_max") && parsed.at("has_hesitation_max").is_boolean()) result.has_hesitation_max = parsed.at("has_hesitation_max").get<bool>();
    if (parsed.contains("hesitation_max") && parsed.at("hesitation_max").is_number()) result.hesitation_max = parsed.at("hesitation_max").get<double>();
    if (parsed.contains("hesitation_scored") && parsed.at("hesitation_scored").is_number_integer()) {
        const auto scored = parsed.at("hesitation_scored").get<int64_t>();
        if (scored < 0) return false;
        result.hesitation_scored = static_cast<size_t>(scored);
    }
    return true;
}

std::string ravi_session_result_display(const ravi_session_result & result, int process_status) {
    const bool completed = result.reason == ravi_session_end_reason::generation_end ||
        result.reason == ravi_session_end_reason::generation_token_limit ||
        result.reason == ravi_session_end_reason::context_limit;
    std::string output = completed ? "Session completed\n" : "Session stopped\n";
    output += "Reason: ";
    switch (result.reason) {
        case ravi_session_end_reason::generation_end:
            output += "Generation ended (EOS or stop condition)";
            break;
        case ravi_session_end_reason::generation_token_limit:
            output += "Generation token limit reached";
            break;
        case ravi_session_end_reason::context_limit:
            output += "Context limit reached";
            break;
        case ravi_session_end_reason::user_cancellation:
            output += "User cancellation";
            break;
        case ravi_session_end_reason::user_exit:
            output += "User exited the chat";
            break;
        case ravi_session_end_reason::authorization_revoked:
            output += "Afsun authorization was revoked";
            break;
        case ravi_session_end_reason::afsun_rejection:
            output += "Afsun rejected the request";
            break;
        case ravi_session_end_reason::unsupported_character:
            output += "Afsun rejected an unsupported character or newline";
            break;
        case ravi_session_end_reason::connection_failure:
            output += "Connection to the inference or Afsun endpoint failed";
            break;
        case ravi_session_end_reason::timeout:
            output += "Inference or Afsun endpoint timed out";
            break;
        case ravi_session_end_reason::token_uncertainty_limit:
            output += "Token uncertainty exceeded the configured tolerance";
            break;
        case ravi_session_end_reason::unavailable:
            output += process_status == 0 ? "Generation end reason unavailable" :
                "Inference process exited with status " + std::to_string(process_status) + "; end reason unavailable";
            break;
    }
    output += '\n';
    if (result.generation_mode == "manual") {
        output += "Manual generation · Steps consumed: " + std::to_string(result.permits_consumed) + '\n';
    }
    if (result.has_generated_tokens) {
        output += "Generated tokens: " + std::to_string(result.generated_tokens) + '\n';
    }
    if (result.has_effective_limit) {
        output += "Effective generation limit: " + std::to_string(result.effective_limit) + '\n';
    }
    if (result.hesitation_mode != "off") {
        output += "Hesitation: " + result.hesitation_mode + " (tolerance " + std::to_string(result.hesitation_tolerance) + ")\n";
        output += "Scored tokens: " + std::to_string(result.hesitation_scored) + '\n';
        if (result.has_hesitation_max) output += "Maximum uncertainty: " + std::to_string(result.hesitation_max) + '\n';
    }
    if (result.reason == ravi_session_end_reason::unsupported_character) {
        output += "Check Afsun's authorized layout and Allow newline setting. Ravi does not enable either permission.\n";
    }
    return output;
}
