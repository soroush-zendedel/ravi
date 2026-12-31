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
    bool cancelled() const;
    void check();
    void write(const std::string & text);
    void finish();

private:
    using clock = std::chrono::steady_clock;
    const std::atomic<bool> & interrupted;
    int fd = -1;
    std::string buffer;
    std::string session;

    bool ready(clock::time_point deadline) const;
    void send_request(const common_json & request);
    common_json receive(int seconds);
};

size_t afsun_utf8_prefix(const std::string & text);
