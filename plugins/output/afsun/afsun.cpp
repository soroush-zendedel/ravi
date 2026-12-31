#include "afsun.h"
#include "json.h"
#include "unicode.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

using namespace std::chrono;
using json = common_json;

static constexpr size_t max_line = 2048;
static constexpr size_t max_chars = 64;
static size_t scalar_size(const std::string & text, size_t pos) {
    auto cp = common_parse_utf8_codepoint(text, pos);
    if (cp.status == utf8_parse_result::INCOMPLETE) {
        return 0;
    }
    const uint32_t minimum[] = {0, 0, 0x80, 0x800, 0x10000};
    if (cp.status != utf8_parse_result::SUCCESS || cp.codepoint < minimum[cp.bytes_consumed] ||
            (cp.codepoint >= 0xd800 && cp.codepoint <= 0xdfff) || cp.codepoint > 0x10ffff) {
        throw afsun_error("invalid generated UTF-8");
    }
    return cp.bytes_consumed;
}

size_t afsun_utf8_prefix(const std::string & text) {
    size_t pos = 0;
    while (pos < text.size()) {
        size_t n = scalar_size(text, pos);
        if (!n) {
            break;
        }
        pos += n;
    }
    return pos;
}

afsun_output::afsun_output(const std::atomic<bool> & interrupted) : interrupted(interrupted) {
    const char * runtime = getenv("XDG_RUNTIME_DIR");
    const char * home = getenv("HOME");
    std::string root = runtime ? runtime : home ? std::string(home) + "/.cache" : "";
    std::string path = root + "/afsun/external.sock";
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (root.empty() || root.front() != '/' || path.size() >= sizeof(addr.sun_path)) {
        throw afsun_error("invalid runtime directory");
    }
    memcpy(addr.sun_path, path.c_str(), path.size() + 1);
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0 || connect(fd, (sockaddr *) &addr, sizeof(addr)) < 0) {
        if (fd >= 0) {
            close(fd);
        }
        throw afsun_error("cannot connect to Afsun external socket");
    }
}

afsun_output::~afsun_output() {
    close(fd); // disconnect cancels any outstanding work
}

bool afsun_output::cancelled() const {
    // Called from CPU graph execution. Only the producer reads and parses replies.
    pollfd p{fd, POLLIN, 0};
    return interrupted.load() || !buffer.empty() || poll(&p, 1, 0) != 0;
}

bool afsun_output::ready(clock::time_point deadline) const {
    while (!interrupted.load()) {
        auto remaining = ceil<milliseconds>(deadline - clock::now());
        pollfd p{fd, POLLIN, 0};
        int rc = poll(&p, 1, std::min<int64_t>(100, std::max<int64_t>(0, remaining.count())));
        if (rc > 0) {
            return true;
        }
        if (rc < 0 && errno != EINTR) {
            throw afsun_error("socket poll failed");
        }
        if (clock::now() >= deadline) {
            return false;
        }
    }
    throw afsun_error("interrupted");
}

void afsun_output::check() {
    if (interrupted.load()) {
        throw afsun_error("interrupted");
    }
    if (cancelled()) {
        receive(2);
        throw afsun_error("unsolicited reply");
    }
}

void afsun_output::send_request(const json & request) {
    check();
    std::string line = request.dump() + "\n";
    if (line.size() > max_line) {
        throw afsun_error("request exceeds 2048 bytes");
    }
    if (send(fd, line.data(), line.size(), MSG_NOSIGNAL) != (ssize_t) line.size()) {
        throw afsun_error("socket write failed");
    }
}

static bool identifier(const std::string & s) {
    return !s.empty() && s.size() <= 128 &&
        s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
}

static bool count_is(const json & reply, const char * key, size_t n) {
    return reply.contains(key) && reply.at(key).is_number_integer() && reply.at(key) == n;
}

json afsun_output::receive(int timeout) {
    auto deadline = clock::now() + seconds(timeout);
    size_t end;
    while ((end = buffer.find('\n')) == std::string::npos) {
        if (buffer.size() >= max_line) {
            throw afsun_error("oversized reply");
        }
        if (!ready(deadline)) {
            throw afsun_error("reply timeout");
        }
        char bytes[max_line];
        ssize_t n = recv(fd, bytes, max_line - buffer.size(), 0);
        if (n <= 0) {
            throw afsun_error("session disconnected");
        }
        buffer.append(bytes, n);
    }

    if (buffer.find('\0') < end) {
        throw afsun_error("invalid reply");
    }
    auto reply = json::parse_no_throw(buffer.substr(0, end));
    buffer.erase(0, end + 1);
    if (!reply.is_object() || !count_is(reply, "v", 1) || !reply.contains("ok")) {
        throw afsun_error("invalid reply");
    }
    if (!(reply.at("ok") == true) || reply.contains("error")) {
        auto error = reply.value("error", std::string());
        throw afsun_error(identifier(error) ? error : "request denied");
    }
    return reply;
}

void afsun_output::authorize(const std::string & device, const std::string & layout) {
    json request = {{"v", 1}, {"op", "open"}, {"capability", "text"}};
    if (!device.empty()) {
        request["device"] = device;
    }
    if (!layout.empty()) {
        request["layout"] = layout;
    }
    send_request(request);
    auto pending = receive(5);
    auto code = pending.value("pending", std::string());
    if (!identifier(code) || pending.size() != 3) {
        throw afsun_error("invalid approval code");
    }
    fprintf(stderr, "Compare device, layout and code in Afsun before approving: %s\n", code.c_str());
    auto grant = receive(65);
    session = grant.value("session", std::string());
    auto selected = grant.value("layout", std::string());
    if (!identifier(session) || !grant.contains("capabilities") ||
            !(grant.at("capabilities") == std::vector<std::string>{"text"}) ||
            !count_is(grant, "max_chars", max_chars) || !count_is(grant, "max_line_bytes", max_line) ||
            !count_is(grant, "max_in_flight", 1) || (selected != "us" && selected != "fa") ||
            (!layout.empty() && selected != layout)) {
        throw afsun_error("unexpected text grant");
    }
    fprintf(stderr, "Afsun authorized layout %s. Focus an empty editor within eight seconds.\n", selected.c_str());
}

void afsun_output::focus() {
    if (!buffer.empty() || ready(clock::now() + seconds(8))) {
        check();
    }
}

void afsun_output::write(const std::string & text) {
    if (session.empty()) {
        throw afsun_error("missing text grant");
    }
    size_t pos = 0;
    while (pos < text.size()) {
        size_t start = pos;
        size_t count = 0;
        while (pos < text.size() && count < max_chars) {
            size_t n = scalar_size(text, pos);
            if (!n) {
                throw afsun_error("truncated response UTF-8");
            }
            pos += n;
            ++count;
        }
        send_request({{"v", 1}, {"op", "text"}, {"session", session}, {"text", text.substr(start, pos - start)}});
        auto accepted = receive(5);
        if (accepted.size() != 3 || !count_is(accepted, "accepted", count)) {
            throw afsun_error("invalid acceptance");
        }
        auto complete = receive(7 * count + 10);
        if (complete.size() != 3 || !count_is(complete, "complete", count)) {
            throw afsun_error("invalid completion");
        }
    }
}

void afsun_output::finish() {
    send_request({{"v", 1}, {"op", "close"}});
    auto reply = receive(2);
    if (reply.size() != 3 || !(reply.at("closed") == true)) {
        throw afsun_error("invalid close acknowledgement");
    }
    session.clear();
}
