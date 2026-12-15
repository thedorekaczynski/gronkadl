// script/net.h - HTTPS GETs for scripts, on one background thread (WinHTTP).
//
// A request names its owner (a script); the answer waits until that owner
// takes it. Only https on port 443; redirects are never followed (a 3xx comes
// back as it is), so a request can't end up at a host it wasn't granted.
// Bodies over kMaxBody fail, and so does anything slower than kTimeout.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gk::script::net {

constexpr size_t kMaxBody = 1u << 20;
constexpr int kTimeoutMs = 10000;

// "https://api.coingecko.com/api/v3/x?y=1" -> host "api.coingecko.com", path
// "/api/v3/x?y=1". Lower-cases the host. False with `error` for anything but
// https on the default port, credentials in the URL, or a malformed host.
bool parse_url(std::string_view url, std::string& host, std::string& path, std::string& error);

struct Answer {
    uint64_t owner = 0, id = 0;
    int status = 0;            // the HTTP status; 0 when it never got one
    std::string body;
    std::string error;         // empty on a response (any status)
};

// Queues a GET; never blocks. Starts the thread on first use.
void get(uint64_t owner, uint64_t id, const std::string& host, const std::string& path);
// Moves the owner's finished answers into `out`.
void take(uint64_t owner, std::vector<Answer>& out);
// Drops the owner's queued requests and answers (a script unloaded).
void forget(uint64_t owner);
// How many of the owner's requests are queued or running.
int pending(uint64_t owner);
// Stops the thread (a running request is abandoned at its next read).
void stop();

// Tests and the harness: requests are answered by `f` at once, never sent
// (null: the network again). Return false for "couldn't connect".
using Fake = bool (*)(const std::string& host, const std::string& path, int& status, std::string& body);
void fake(Fake f);

} // namespace gk::script::net
