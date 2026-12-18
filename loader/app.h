// loader/app.h - the loader's state and what its buttons do. launcher/model
// makes the decisions (the load's phases, options, manifests);
// this keeps the lists, watches the game on a thread, hashes builds on
// another, carries out the model's requests, and writes the log.
#pragma once
#include "launcher/model.h"
#include "loader/system.h"
#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace gk::loader {

enum class Page : uint8_t { Home, Builds, Log, Options };
enum class Verify : uint8_t { Checking, Ok, Mismatch, Unlisted, Missing };

struct BuildItem {
    launcher::Build b;
    std::wstring path;
    std::wstring title;      // "0.9.4", or the file's name
    std::wstring meta;       // "Built 2 h ago · 3.3 MB"
    Verify verify = Verify::Checking;
    std::string hash;        // the file's, once known
};

struct LogLine {
    int64_t at = 0;          // unix ms
    int level = 0;           // 0 info, 1 warning, 2 error
    std::wstring text;
};

struct Toast {
    std::wstring text;
    int level = 0;
    double born = 0;
    uint32_t id = 0;
};

// The accents, as the in-game menu has them.
inline constexpr uint32_t kAccents[launcher::kAccentCount] = {
    0xef3b3b, 0xf43f5e, 0xf59e0b, 0x10b981, 0x3b82f6, 0x8b5cf6, 0x94a3b8};
inline constexpr const wchar_t* kAccentNames[launcher::kAccentCount] = {
    L"Crimson", L"Rose", L"Amber", L"Emerald", L"Azure", L"Violet", L"Slate"};

// The copy of a build the game loads: %TEMP%\gronkadl-live\gronkadl-<12 hex of
// its SHA-256>.dll (and its .pdb when there is one). Empty, and `why`, when it
// can't be made.
std::wstring live_copy(const std::wstring& dll, std::string& why);

class App {
public:
    App() = default;
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // The live app: reads the options and lists, starts the watchers.
    void start(HWND wake);
    void stop();
    // A made-up state for the offscreen shots (no threads, no system).
    void demo(const std::string& scenario);

    // Every frame: the watcher's news, the model's next step.
    void tick(double now);
    bool live() const { return live_; }

    // ---- actions ----
    void primary();                       // Load / Cancel / Unload / Try again
    void cancel();
    void unload();
    void select_build(size_t i);
    void add_build(const std::wstring& path);
    void pick_build(HWND owner);
    void forget_build(size_t i);
    void open_log();
    void copy_log(HWND owner);
    void clear_log();
    void save_options();
    void say(int level, const std::wstring& text, bool toast = false);
    void toast(const std::wstring& text, int level = 0);

    // ---- state, read by the screens ----
    Page page = Page::Home;
    launcher::Options opts;
    launcher::Load load;
    sys::Install install;
    sys::Watch watch;
    std::vector<BuildItem> builds;
    int selected = -1;
    std::vector<LogLine> log;
    std::deque<Toast> toasts;
    double now = 0;
    bool drag_over = false;               // a file is being dragged over the window
    bool drag_ok = false;                 // ...and it is a DLL
    bool want_close = false;

    const BuildItem* build() const { return selected >= 0 && selected < (int)builds.size() ? &builds[selected] : nullptr; }
    // The build in the game right now, by our copy's name; empty: none or not ours.
    std::wstring loaded_title() const;
    bool held() const { return !watch.held.empty(); }
    // Why Load can't run now; empty: it can.
    std::wstring blocked() const;

private:
    void scan_builds();
    void hash_all();
    void watch_loop();
    void carry_out(launcher::Request r);
    launcher::Seen seen() const;
    bool held_same() const;
    std::wstring copy_for(const BuildItem& b, std::string& why);
    void wake();

    bool live_ = false;
    HWND wake_ = nullptr;
    std::wstring data_, exe_;
    launcher::Phase last_phase_ = launcher::Phase::Ready;
    std::wstring last_held_;
    uint32_t toast_seq_ = 0;
    double close_at_ = 0;                // close after loading, once the check has drawn

    std::mutex mu_;
    std::atomic<bool> quit_{false};
    std::thread watcher_, hasher_, injector_;
    sys::Watch watched_;                                     // under mu_
    std::unordered_map<std::wstring, std::string> hashes_;   // hash_key -> hash, under mu_
    static std::wstring hash_key(const BuildItem& b);        // the path, size and time: a rebuilt file is hashed again
    std::wstring builds_seen_;                               // the builds' sizes and times, to notice a rebuild
    std::wstring newest_package_;  // keep a manual pick until a newer package arrives
    double builds_checked_ = 0;
    bool inject_done_ = false, inject_ok_ = false;           // under mu_
    std::string inject_why_;                                 // under mu_
};

} // namespace gk::loader
