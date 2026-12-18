#include "script/net.h"
#include "core/log.h"
#include "core/thread.h"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace gk::script::net {
namespace {

struct Job { uint64_t owner, id; std::string host, path; };

std::mutex g_mu;
std::condition_variable g_cv;
std::deque<Job> g_queue;
std::vector<Answer> g_done;
uint64_t g_running_owner = 0;   // the owner of the request in flight; 0 = none
StaticThread g_thread;
std::atomic<bool> g_stop{false};
HINTERNET g_request = nullptr;   // the request in flight, under g_mu: stop() closes it to cancel

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string win_error(const char* what, DWORD e) {
    char buf[96];
    snprintf(buf, sizeof buf, "%s failed (WinHTTP error %lu)", what, e);
    if (e == ERROR_WINHTTP_TIMEOUT) return "timed out";
    if (e == ERROR_WINHTTP_NAME_NOT_RESOLVED) return "the host name didn't resolve";
    if (e == ERROR_WINHTTP_CANNOT_CONNECT) return "couldn't connect";
    if (e == ERROR_WINHTTP_SECURE_FAILURE) return "the TLS certificate was refused";
    return buf;
}

void fetch(HINTERNET session, const Job& job, Answer& a) {
    HINTERNET conn = WinHttpConnect(session, widen(job.host).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!conn) { a.error = win_error("connect", GetLastError()); return; }
    HINTERNET req = WinHttpOpenRequest(conn, L"GET", widen(job.path).c_str(), nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!req) {
        a.error = win_error("open", GetLastError());
        WinHttpCloseHandle(conn);
        return;
    }
    {
        std::lock_guard lk(g_mu);
        if (g_stop.load()) {
            WinHttpCloseHandle(req);
            WinHttpCloseHandle(conn);
            a.error = "cancelled";
            return;
        }
        g_request = req;
    }
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never);
    DWORD no_cookies = WINHTTP_DISABLE_COOKIES;
    WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &no_cookies, sizeof no_cookies);
    const wchar_t* headers = L"Accept: application/json, text/plain, */*\r\n";
    if (!WinHttpSendRequest(req, headers, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req, nullptr)) {
        a.error = win_error("request", GetLastError());
    } else {
        DWORD status = 0, len = sizeof status;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &status, &len, WINHTTP_NO_HEADER_INDEX);
        a.status = (int)status;
        for (;;) {
            if (g_stop.load()) { a.error = "cancelled"; break; }
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail)) { a.error = win_error("read", GetLastError()); break; }
            if (!avail) break;
            if (a.body.size() + avail > kMaxBody) { a.error = "the answer is over 1 MB"; a.body.clear(); break; }
            const size_t at = a.body.size();
            a.body.resize(at + avail);
            DWORD got = 0;
            if (!WinHttpReadData(req, a.body.data() + at, avail, &got)) {
                a.error = win_error("read", GetLastError());
                break;
            }
            a.body.resize(at + got);
        }
        if (!a.error.empty()) a.body.clear();
    }
    {
        // stop() may have closed it already, to cancel.
        std::lock_guard lk(g_mu);
        if (g_request == req) {
            g_request = nullptr;
            WinHttpCloseHandle(req);
        }
    }
    WinHttpCloseHandle(conn);
}

void run() {
    HINTERNET session = WinHttpOpen(L"gronkadl-script/1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)   // before Windows 8.1 there is no automatic proxy
        session = WinHttpOpen(L"gronkadl-script/1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    if (session) {
        WinHttpSetTimeouts(session, kTimeoutMs, kTimeoutMs, kTimeoutMs, kTimeoutMs);
        DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
        if (!WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls)) {
            tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;   // a Windows without TLS 1.3 in WinHTTP
            WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls);
        }
    } else {
        GK_WARN("[script] WinHTTP didn't open (error %lu): net.get will fail", GetLastError());
    }
    for (;;) {
        Job job;
        {
            std::unique_lock lk(g_mu);
            g_cv.wait(lk, [] { return g_stop.load() || !g_queue.empty(); });
            if (g_stop.load()) break;
            job = std::move(g_queue.front());
            g_queue.pop_front();
            g_running_owner = job.owner;
        }
        Answer a;
        a.owner = job.owner;
        a.id = job.id;
        if (session) fetch(session, job, a);
        else a.error = "WinHTTP isn't available";
        std::lock_guard lk(g_mu);
        if (g_running_owner == job.owner) g_done.push_back(std::move(a));   // dropped if forgotten meanwhile
        g_running_owner = 0;
    }
    if (session) WinHttpCloseHandle(session);
}

bool valid_host_char(char c) { return std::isalnum((unsigned char)c) || c == '-' || c == '.'; }

} // namespace

bool parse_url(std::string_view url, std::string& host, std::string& path, std::string& error) {
    constexpr std::string_view kScheme = "https://";
    if (url.size() < kScheme.size() || !std::equal(kScheme.begin(), kScheme.end(), url.begin(), [](char a, char b) {
            return std::tolower((unsigned char)a) == b;
        })) {
        error = "only https:// addresses";
        return false;
    }
    url.remove_prefix(kScheme.size());
    const size_t end = url.find_first_of("/?#");
    std::string_view authority = url.substr(0, end);
    std::string_view rest = end == std::string_view::npos ? std::string_view{} : url.substr(end);
    if (authority.find('@') != std::string_view::npos) { error = "no user names or passwords in the address"; return false; }
    if (authority.size() > 4 && authority.substr(authority.size() - 4) == ":443") authority.remove_suffix(4);
    if (authority.empty() || authority.size() > 253 ||
        !std::all_of(authority.begin(), authority.end(), valid_host_char) || authority.front() == '.' ||
        authority.back() == '.' || authority.find("..") != std::string_view::npos) {
        error = authority.find(':') != std::string_view::npos ? "only the default https port" : "a malformed host";
        return false;
    }
    host.assign(authority);
    for (char& c : host) c = (char)std::tolower((unsigned char)c);
    if (const size_t hash = rest.find('#'); hash != std::string_view::npos) rest = rest.substr(0, hash);
    for (char c : rest)
        if ((unsigned char)c <= 0x20 || (unsigned char)c >= 0x7f) { error = "spaces or other unescaped characters in the address"; return false; }
    path = rest.empty() ? "/" : rest[0] == '?' ? "/" + std::string(rest) : std::string(rest);
    return true;
}

Fake g_fake = nullptr;

void fake(Fake f) {
    std::lock_guard lk(g_mu);
    g_fake = f;
}

void get(uint64_t owner, uint64_t id, const std::string& host, const std::string& path) {
    std::lock_guard lk(g_mu);
    if (g_fake) {
        Answer a;
        a.owner = owner;
        a.id = id;
        if (!g_fake(host, path, a.status, a.body)) a.error = "couldn't connect";
        else if (a.body.size() > kMaxBody) { a.body.clear(); a.error = "the answer is over 1 MB"; }
        g_done.push_back(std::move(a));
        return;
    }
    if (!g_thread.joinable()) {
        g_stop = false;
        g_thread.start(run);
    }
    g_queue.push_back({owner, id, host, path});
    g_cv.notify_one();
}

void take(uint64_t owner, std::vector<Answer>& out) {
    std::lock_guard lk(g_mu);
    auto it = std::stable_partition(g_done.begin(), g_done.end(), [&](const Answer& a) { return a.owner != owner; });
    for (auto i = it; i != g_done.end(); ++i) out.push_back(std::move(*i));
    g_done.erase(it, g_done.end());
}

void forget(uint64_t owner) {
    std::lock_guard lk(g_mu);
    std::erase_if(g_queue, [&](const Job& j) { return j.owner == owner; });
    std::erase_if(g_done, [&](const Answer& a) { return a.owner == owner; });
    if (g_running_owner == owner) g_running_owner = ~0ull;   // its answer is dropped when it lands
}

int pending(uint64_t owner) {
    std::lock_guard lk(g_mu);
    int n = (int)std::count_if(g_queue.begin(), g_queue.end(), [&](const Job& j) { return j.owner == owner; });
    return n + (g_running_owner == owner);
}

void stop() {
    {
        std::lock_guard lk(g_mu);
        g_stop = true;
        g_queue.clear();
        if (g_request) {   // a blocked send or read fails at once
            WinHttpCloseHandle(g_request);
            g_request = nullptr;
        }
        g_cv.notify_all();
    }
    if (g_thread.joinable()) g_thread.join();
    std::lock_guard lk(g_mu);
    g_done.clear();
    g_running_owner = 0;
}

} // namespace gk::script::net
