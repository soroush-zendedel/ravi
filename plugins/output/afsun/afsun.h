#pragma once

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <string>

class common_json;

struct afsun_error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class afsun_output {
public:
    explicit afsun_output(const std::atomic<bool> & interrupted);
    ~afsun_output();
    afsun_output(const afsun_output &) = delete;
    afsun_output & operator=(const afsun_output &) = delete;

    void authorize(const std::string & device, const std::string & layout);
    void focus();
    // CPU callback: service control without blocking or aborting on pause.
    // Called synchronously by CPU worker 0; never concurrently with the producer.
    bool cancelled() noexcept;
    // Safe producer boundary: retain generation state and wait while paused.
    void check();
    void write(const std::string & text);
    void finish();

private:
    using clock = std::chrono::steady_clock;
    const std::atomic<bool> & interrupted;
    int fd = -1;
    std::string buffer;
    std::string session;
    std::string failure;
    bool negotiated = false;
    bool paused = false;
    bool probing = false;
    clock::time_point next_probe{};
    clock::time_point probe_deadline{};
    clock::time_point partial_deadline{};
    clock::time_point completion_deadline{};
    std::chrono::seconds completion_budget{0};

    void connect_socket();
    [[noreturn]] void fail(const std::string & message);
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
