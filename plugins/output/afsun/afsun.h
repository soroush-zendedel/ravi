#pragma once

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <string>
#include <optional>
#include <functional>
#include <vector>
#include <cstdint>

class common_json;

enum class afsun_failure_kind {
    protocol_rejection,
    unsupported_character,
    authorization_revoked,
    connection_failure,
    timeout,
    user_cancellation,
};

struct afsun_error : std::runtime_error {
    afsun_error(const std::string & message, afsun_failure_kind kind = afsun_failure_kind::protocol_rejection)
        : std::runtime_error(message), kind(kind) {}
    afsun_failure_kind kind;
};

// Opt-in, content-free diagnostics shared with the actual inference producer.
// All access is serialized by the producer / synchronous CPU callback.
struct afsun_trace {
    bool enabled = false;
    bool token_ids_enabled = false;
    bool prefill_done = false;
    bool generation_done = false;
    bool decode_in_flight = false;
    size_t prefill_tokens = 0;
    size_t prefill_batches = 0;
    size_t token_limit = 0;
    size_t context_tokens = 0;
    size_t batch_tokens = 0;
    int threads = 0;
    int batch_threads = 0;
    size_t samples = 0;
    size_t generated_tokens = 0;
    size_t decode_started = 0;
    size_t decode_completed = 0;
    size_t generated_bytes = 0;
    size_t parser_fed_bytes = 0; // retained history, not an unsent-output queue
    size_t visible_bytes = 0;
    size_t reasoning_bytes = 0;
    size_t utf8_suffix_bytes = 0;
    size_t pending_output_bytes = 0; // visible bytes awaiting completion
    size_t in_flight_bytes = 0;
    size_t submitted_chunks = 0;
    size_t accepted_chunks = 0;
    size_t completed_chunks = 0;
    void record(const char * event) const;
};

class afsun_output {
public:
    struct manual_status {
        const char * phase = "idle";
        uint64_t committed = 0;
        uint64_t ready_id = 0;
        uint64_t last_id = 0;
        const char * result = nullptr;
        bool tolerance_enabled = false;
    };
    explicit afsun_output(const std::atomic<bool> & interrupted, afsun_trace * trace = nullptr);
    ~afsun_output();
    afsun_output(const afsun_output &) = delete;
    afsun_output & operator=(const afsun_output &) = delete;

    void authorize(const std::string & device, const std::string & layout);
    void require_producer_controls(bool required) noexcept { producer_controls_required = required; }
    void require_manual_step(bool required) noexcept { manual_step_required = required; }
    bool producer_status_supported() const noexcept { return producer_status_negotiated; }
    void report_producer_status(double tolerance, std::optional<double> uncertainty, const char * state);
    void report_manual_status(double tolerance, std::optional<double> uncertainty, const char * state,
                              const manual_status & manual);
    uint64_t take_token_step() noexcept;
    bool take_pause_edge() noexcept { const bool edge = pause_edge; pause_edge = false; return edge; }
    void focus();
    // CPU callback: service control without blocking or aborting on pause.
    // Called synchronously by CPU worker 0; never concurrently with the producer.
    bool cancelled() noexcept;
    afsun_failure_kind failure_kind() const noexcept { return failure_kind_; }
    // Safe producer boundary: retain generation state and wait while paused.
    void check(const std::function<void(bool)> & state_changed = {});
    void wait_for_event();
    void service_pending() { service(); }
    bool operator_paused() const noexcept { return paused; }
    bool take_tolerance_update(double & tolerance, bool & blocking_edge) noexcept;
    void write(const std::string & text);
    void finish();

private:
    using clock = std::chrono::steady_clock;
    const std::atomic<bool> & interrupted;
    afsun_trace * trace;
    int fd = -1;
    std::string buffer;
    std::string session;
    std::string failure;
    afsun_failure_kind failure_kind_ = afsun_failure_kind::protocol_rejection;
    bool negotiated = false;
    bool producer_controls_required = false;
    bool producer_controls_negotiated = false;
    bool producer_status_negotiated = false;
    bool manual_step_required = false;
    bool manual_step_negotiated = false;
    std::vector<std::string> negotiated_features;
    bool producer_status_reported = false;
    bool producer_status_pending = false;
    double reported_tolerance = 0.0;
    std::optional<double> reported_uncertainty;
    std::string reported_state;
    manual_status reported_manual;
    uint64_t staged_token_step = 0;
    uint64_t advertised_ready_id = 0;
    bool pause_edge = false;
    double control_tolerance = 0.0;
    std::optional<double> control_uncertainty;
    bool tolerance_changed = false;
    bool tolerance_blocking_edge = false;
    bool paused = false;
    bool probing = false;
    clock::time_point next_probe{};
    clock::time_point probe_deadline{};
    clock::time_point partial_deadline{};
    clock::time_point completion_deadline{};
    std::chrono::seconds completion_budget{0};

    void connect_socket();
    [[noreturn]] void fail(const std::string & message,
                           afsun_failure_kind kind = afsun_failure_kind::protocol_rejection);
    bool ready(clock::time_point deadline);
    void send_request(const common_json & request);
    bool read_frame(common_json & reply);
    bool control(const common_json & reply);
    void service();
    void liveness();
    clock::time_point wakeup(clock::time_point deadline) const;
    common_json receive(int seconds, bool completion = false);
};

size_t afsun_utf8_prefix(const std::string & text);
