// loader/app.cpp - see app.h.
#include "loader/app.h"
#include <algorithm>
#include <cstdio>

namespace gk::loader {
using namespace launcher;

namespace {
constexpr UINT kWake = WM_APP + 1;
constexpr double kToastLife = 2.8;

std::wstring hash12_name(const std::string& hash) { return L"gronkadl-" + sys::widen(hash.substr(0, 12)) + L".dll"; }

std::wstring w(const std::string& s) { return sys::widen(s); }

std::wstring stamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return L"-;";
    return std::to_wstring(a.nFileSizeHigh) + L'|' + std::to_wstring(a.nFileSizeLow) + L'|' +
           std::to_wstring(a.ftLastWriteTime.dwHighDateTime) + L'|' +
           std::to_wstring(a.ftLastWriteTime.dwLowDateTime) + L';';
}
} // namespace

App::~App() { stop(); }

void App::wake() {
    if (wake_) PostMessageW(wake_, kWake, 0, 0);
}

// ---- start / stop ----------------------------------------------------------------------
void App::start(HWND wake) {
    wake_ = wake;
    live_ = true;
    data_ = sys::data_dir();
    exe_ = sys::exe_dir();
    sys::make_dirs(data_ + L"\\logs");
    std::string ini;
    if (sys::read_file(data_ + L"\\loader.ini", ini, 1 << 20)) opts = parse_options(ini);
    say(0, L"Loader started");

    install = sys::find_install(opts.appid, opts.game);
    if (install.steam_exe.empty()) say(1, L"Steam isn't installed");
    if (install.game_exe.empty()) say(1, L"Deadlock isn't installed in a Steam library");
    else say(0, L"Deadlock build " + w(install.build_id) + L" found in the Steam library");

    scan_builds();
    hash_all();
    watcher_ = std::thread([this] { watch_loop(); });
}

void App::stop() {
    quit_ = true;
    if (watcher_.joinable()) watcher_.join();
    if (hasher_.joinable()) hasher_.join();
    if (injector_.joinable()) injector_.join();
}

void App::watch_loop() {
    const std::wstring name = install.game_exe.empty() ? L"deadlock.exe" : sys::file_name(install.game_exe);
    while (!quit_) {
        const sys::Watch seen_now = sys::look(name);
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!(seen_now == watched_)) { watched_ = seen_now; changed = true; }
        }
        if (changed) wake();
        for (int i = 0; i < 8 && !quit_; ++i) Sleep(50);
    }
}

// ---- the frame -----------------------------------------------------------------------------
void App::tick(double t) {
    now = t;
    if (live_) {
        bool inject_done = false, inject_ok = false;
        std::string inject_why;
        {
            std::lock_guard<std::mutex> lock(mu_);
            watch = watched_;
            for (BuildItem& b : builds) {
                auto it = hashes_.find(hash_key(b));
                if (it == hashes_.end() || b.verify == Verify::Missing) continue;
                b.hash = it->second;
                if (b.hash.empty()) b.verify = Verify::Missing;
                else if (b.b.sha256.empty()) b.verify = Verify::Unlisted;
                else b.verify = b.hash == b.b.sha256 ? Verify::Ok : Verify::Mismatch;
            }
            if (inject_done_) { inject_done = true; inject_ok = inject_ok_; inject_why = inject_why_; inject_done_ = false; }
        }
        if (inject_done) {
            if (!inject_ok) say(2, w(inject_why));
            load.loaded(inject_ok, inject_ok ? "" : inject_why);
        }
        // A build rebuilt, replaced or deleted: list and hash it again.
        if (!load.busy() && now - builds_checked_ > 1) {
            builds_checked_ = now;
            // A package creates a new directory and publishes current.ini last.
            // None of the previously listed DLLs need change.
            std::wstring sig = stamp(exe_ + L"\\current.ini") + stamp(exe_ + L"\\builds") +
                               stamp(exe_ + L"\\gronkadl.dll");
            for (const BuildItem& b : builds) {
                sig += stamp(b.path);
                if (b.b.packaged) sig += stamp(sys::parent(b.path) + L"\\build.json");
            }
            if (sig != builds_seen_) {
                scan_builds();
                hash_all();
            }
            builds_seen_ = sig;
        }

        if (watch.held != last_held_) {
            if (!watch.held.empty()) say(0, loaded_title() + L" is in the game");
            else if (!last_held_.empty() && watch.game) say(0, L"The build in the game unloaded", true);
            if (watch.held.empty() && load.phase() == Phase::Loaded) load.reset();
            last_held_ = watch.held;
        }
        if (!watch.game && load.phase() == Phase::Loaded) { say(0, L"The game closed"); load.reset(); }

        if (load.busy()) {
            load.tick(seen());
            carry_out(load.take_request());
        }
    }

    const Phase ph = load.phase();
    if (ph != last_phase_) {
        switch (ph) {
        case Phase::Launching: case Phase::Waiting: case Phase::Replacing:
            say(0, w(load.why()));
            break;
        case Phase::Loading:
            say(0, std::wstring(last_phase_ == Phase::Replacing ? L"" : L"Deadlock is up. ") + L"Loading " +
                       (build() ? build()->title : std::wstring()));
            break;
        case Phase::Loaded:
            say(0, load.already() ? L"This build was already loaded" : L"Loaded " + (build() ? build()->title : std::wstring()));
            if (opts.close_after && live_) close_at_ = now + 1.6;
            break;
        // Home says why under the mark; elsewhere a toast does.
        case Phase::Failed: say(2, w(load.why()), page != Page::Home); break;
        case Phase::Cancelled: say(1, w(load.why())); break;
        default: break;
        }
        last_phase_ = ph;
    }

    if (close_at_ > 0 && now >= close_at_) {
        close_at_ = 0;
        if (load.phase() == Phase::Loaded) want_close = true;
    }
    while (!toasts.empty() && now - toasts.front().born > kToastLife) toasts.pop_front();
}

Seen App::seen() const {
    Seen s;
    s.now = now;
    s.running = watch.game;
    s.mapped = watch.mapped;
    s.renderer = (Renderer)watch.renderer;
    s.window = watch.window;
    s.held = held();
    s.held_same = held_same();
    return s;
}

bool App::held_same() const {
    const BuildItem* b = build();
    if (!b || b->hash.empty() || watch.held.empty()) return false;
    return sys::lower(sys::file_name(watch.held)) == sys::lower(hash12_name(b->hash));
}

std::wstring App::loaded_title() const {
    if (watch.held.empty()) return {};
    const std::wstring name = sys::lower(sys::file_name(watch.held));
    for (const BuildItem& b : builds)
        if (!b.hash.empty() && name == sys::lower(hash12_name(b.hash))) return b.title;
    return sys::file_name(watch.held);
}

std::wstring App::blocked() const {
    const BuildItem* b = build();
    if (!b) return L"Add a build first.";
    switch (b->verify) {
    case Verify::Missing: return L"This build's file is missing.";
    case Verify::Mismatch: return L"This build doesn't match its release. Pick another one.";
    case Verify::Checking: return L"Still checking this build.";
    default: break;
    }
    return {};
}

// ---- what the model asks for ----------------------------------------------------------------------
void App::carry_out(Request r) {
    switch (r) {
    case Request::None: return;
    case Request::Launch: {
        std::string why;
        if (sys::launch(install, opts.appid, opts.args, why)) say(0, L"Asked Steam to start the game");
        else load.launch_failed(why);
        return;
    }
    case Request::Unload:
        if (!sys::ask_unload(watch.pid)) sys::write_file(data_ + L"\\unload.request", "");
        say(0, L"Asked the build in the game to unload");
        return;
    case Request::Inject: {
        const BuildItem* b = build();
        if (!b) { load.loaded(false, "No build is selected."); return; }
        if (injector_.joinable()) injector_.join();
        const BuildItem item = *b;
        const DWORD pid = watch.pid;
        injector_ = std::thread([this, item, pid] {
            std::string why;
            const std::wstring copy = copy_for(item, why);
            bool ok = false;
            if (!copy.empty()) ok = sys::inject(pid, copy, why);
            {
                std::lock_guard<std::mutex> lock(mu_);
                inject_done_ = true;
                inject_ok_ = ok;
                inject_why_ = why;
            }
            wake();
        });
        return;
    }
    }
}

std::wstring App::copy_for(const BuildItem& b, std::string& why) { return live_copy(b.path, why); }

// A copy and its .pdb take about 130 MB, so only the newest few stay next to
// `current`. A copy still in the game is locked: it stays, and so does its .pdb.
static void prune_copies(const std::wstring& dir, const std::wstring& current) {
    constexpr size_t kOlderCopies = 4;
    std::vector<std::pair<int64_t, std::wstring>> older;   // when it was built, its path without the extension
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\gronkadl*.dll").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring path = dir + L"\\" + fd.cFileName;
        if (sys::lower(path) != sys::lower(current))
            older.emplace_back(sys::file_mtime(path), path.substr(0, path.size() - 4));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(older.rbegin(), older.rend());
    for (size_t i = kOlderCopies; i < older.size(); ++i)
        if (DeleteFileW((older[i].second + L".dll").c_str())) DeleteFileW((older[i].second + L".pdb").c_str());
}

// The game loads a copy, named by its hash, so the build's own file is never
// locked and the copy says which build is in the game.
std::wstring live_copy(const std::wstring& dll, std::string& why) {
    // Hashed now, not from the list: the file may have been rebuilt since.
    const std::string hash = sys::hash_file(dll);
    if (hash.empty()) { why = "The build's file couldn't be read."; return {}; }
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring dir = std::wstring(tmp) + L"gronkadl-live";
    sys::make_dirs(dir);
    const std::wstring copy = dir + L"\\" + hash12_name(hash);
    if (!(sys::exists(copy) && sys::file_size(copy) == sys::file_size(dll))) {
        if (!CopyFileW(dll.c_str(), copy.c_str(), FALSE)) {
            why = "The build couldn't be copied for loading (error " + std::to_string(GetLastError()) + ").";
            return {};
        }
        const std::wstring pdb = dll.substr(0, dll.size() - 4) + L".pdb";
        if (sys::exists(pdb)) CopyFileW(pdb.c_str(), (copy.substr(0, copy.size() - 4) + L".pdb").c_str(), FALSE);
    }
    prune_copies(dir, copy);
    return copy;
}

// ---- actions ----------------------------------------------------------------------------------
void App::primary() {
    if (load.busy()) { if (load.can_cancel()) cancel(); return; }
    if (load.phase() == Phase::Loaded || (load.phase() == Phase::Ready && held())) { unload(); return; }
    if (load.done()) load.reset();
    const std::wstring why = blocked();
    if (!why.empty()) { toast(why, 1); return; }
    if (const BuildItem* b = build()) {
        std::string head;
        std::string reason;
        if (sys::read_head(b->path, head, 4096) && !check_dll({(const uint8_t*)head.data(), head.size()}, reason)) {
            toast(w(reason), 2);
            return;
        }
        opts.build = sys::narrow(b->path);
        save_options();
    }
    LoadRules rules;
    rules.timeout = opts.timeout;
    rules.attach_only = opts.attach_only;
    load.start(rules, seen());
    carry_out(load.take_request());
}

void App::cancel() {
    load.cancel(now);
}

void App::unload() {
    if (!watch.game || !held()) return;
    if (!sys::ask_unload(watch.pid)) sys::write_file(data_ + L"\\unload.request", "");
    say(0, L"Asked the build in the game to unload");
}

void App::select_build(size_t i) {
    if (i >= builds.size()) return;
    selected = (int)i;
    opts.build = sys::narrow(builds[i].path);
    save_options();
}

void App::add_build(const std::wstring& path) {
    std::string head;
    std::string why;
    if (!sys::read_head(path, head, 4096)) { toast(L"That file couldn't be read.", 2); return; }
    if (!check_dll({(const uint8_t*)head.data(), head.size()}, why)) { toast(w(why), 2); return; }
    remember(opts, sys::narrow(path));
    opts.build = sys::narrow(path);
    save_options();
    scan_builds();
    hash_all();
    say(0, L"Added " + sys::file_name(path), true);
}

void App::pick_build(HWND owner) {
    std::wstring path;
    if (sys::pick_dll(owner, path)) add_build(path);
}

void App::forget_build(size_t i) {
    if (i >= builds.size() || builds[i].b.packaged) return;
    const std::string p = sys::lower(builds[i].path) == sys::lower(exe_ + L"\\gronkadl.dll") ? "" : sys::narrow(builds[i].path);
    opts.recent.erase(std::remove_if(opts.recent.begin(), opts.recent.end(),
                                     [&](const std::string& r) { return sys::lower(w(r)) == sys::lower(w(p)); }),
                      opts.recent.end());
    if ((int)i == selected) opts.build.clear();
    save_options();
    scan_builds();
}

// ---- builds ----------------------------------------------------------------------------------
void App::scan_builds() {
    std::vector<BuildItem> out;
    auto add = [&](const std::wstring& path, Build b) -> BuildItem* {
        const std::wstring key = sys::lower(path);
        for (BuildItem& o : out)
            if (sys::lower(o.path) == key) return &o;
        BuildItem it;
        it.b = std::move(b);
        it.path = path;
        it.b.path = sys::narrow(path);
        out.push_back(std::move(it));
        return &out.back();
    };

    // Packaged builds: builds\<name>\build.json and its DLL.
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((exe_ + L"\\builds\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
            const std::wstring dir = exe_ + L"\\builds\\" + fd.cFileName;
            std::string json;
            Build b;
            if (!sys::read_file(dir + L"\\build.json", json, 1 << 20) || !parse_build_json(json, b)) continue;
            WIN32_FIND_DATAW dd;
            HANDLE dh = FindFirstFileW((dir + L"\\*.dll").c_str(), &dd);
            if (dh == INVALID_HANDLE_VALUE) continue;
            const std::wstring dll = dir + L"\\" + dd.cFileName;
            FindClose(dh);
            b.packaged = true;
            add(dll, b);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    // current.ini: the package's chosen build.
    std::string cur;
    std::string payload, sha;
    if (sys::read_file(exe_ + L"\\current.ini", cur, 1 << 16) && parse_current_ini(cur, payload, sha)) {
        Build b;
        b.sha256 = sha;
        b.packaged = true;
        BuildItem* it = add(exe_ + L"\\" + w(payload), b);
        it->b.current = true;
    }
    // A build next to the loader (a developer's build folder).
    if (sys::exists(exe_ + L"\\gronkadl.dll")) add(exe_ + L"\\gronkadl.dll", Build{});
    // Files picked or dropped.
    for (const std::string& r : opts.recent) {
        const std::wstring p = w(r);
        Build b;
        std::string json;
        if (sys::read_file(sys::parent(p) + L"\\build.json", json, 1 << 20)) parse_build_json(json, b);
        add(p, b);
    }
    // The selected file, even when it has gone (so it can say so).
    if (!opts.build.empty()) add(w(opts.build), Build{});

    const int64_t t = sys::unix_now();
    for (BuildItem& it : out) {
        const bool there = sys::exists(it.path);
        it.b.size = there ? sys::file_size(it.path) : 0;
        it.b.mtime = there ? sys::file_mtime(it.path) : 0;
        it.title = !it.b.version.empty() ? w(it.b.version) : sys::file_name(it.path);
        const int64_t made = it.b.built.empty() ? 0 : parse_build_time(it.b.built);
        if (!there) it.meta = L"The file is gone";
        else it.meta = (made ? L"Built " + w(format_age(made, t)) : L"Changed " + w(format_age(it.b.mtime, t))) + L" · " +
                       w(format_size(it.b.size));
        it.verify = !there ? Verify::Missing : Verify::Checking;
        std::lock_guard<std::mutex> lock(mu_);
        auto known = hashes_.find(hash_key(it));
        if (there && known != hashes_.end() && !known->second.empty()) {
            it.hash = known->second;
            it.verify = it.b.sha256.empty() ? Verify::Unlisted : it.hash == it.b.sha256 ? Verify::Ok : Verify::Mismatch;
        }
    }
    // Releases first (newest first), then the rest in the order found.
    std::stable_sort(out.begin(), out.end(), [](const BuildItem& a, const BuildItem& b) {
        return newer_build(a.b, b.b);
    });

    builds = std::move(out);
    selected = -1;
    for (size_t i = 0; i < builds.size(); ++i) {
        const auto& candidate = builds[i];
        if (!candidate.b.packaged || candidate.verify == Verify::Missing || !candidate.b.size) continue;
        if (candidate.path != newest_package_) {
            newest_package_ = candidate.path;
            selected = (int)i;
            opts.build = sys::narrow(candidate.path);
            return;
        }
        break;
    }
    const std::wstring want = sys::lower(w(opts.build));
    for (size_t i = 0; i < builds.size(); ++i)
        if (!want.empty() && sys::lower(builds[i].path) == want) selected = (int)i;
    if (selected < 0)
        for (size_t i = 0; i < builds.size(); ++i)
            if (builds[i].b.current) selected = (int)i;
    if (selected < 0 && !builds.empty()) selected = 0;
}

std::wstring App::hash_key(const BuildItem& b) {
    return sys::lower(b.path) + L'|' + std::to_wstring(b.b.size) + L'|' + std::to_wstring(b.b.mtime);
}

void App::hash_all() {
    if (!live_) return;
    if (hasher_.joinable()) hasher_.join();
    std::vector<std::pair<std::wstring, std::wstring>> todo;   // path, key
    for (const BuildItem& b : builds)
        if (b.verify != Verify::Missing) todo.emplace_back(b.path, hash_key(b));
    hasher_ = std::thread([this, todo] {
        for (const auto& [path, key] : todo) {
            if (quit_) return;
            {
                std::lock_guard<std::mutex> lock(mu_);
                if (hashes_.count(key)) continue;
            }
            const std::string hash = sys::hash_file(path);
            {
                std::lock_guard<std::mutex> lock(mu_);
                hashes_[key] = hash;
            }
            wake();
        }
    });
}

// ---- the log ----------------------------------------------------------------------------------
void App::open_log() { if (live_) sys::open_file(data_ + L"\\logs\\loader.log"); }

void App::copy_log(HWND owner) {
    std::wstring all;
    for (const LogLine& l : log) {
        const time_t t = (time_t)(l.at / 1000);
        tm lt{};
        localtime_s(&lt, &t);
        wchar_t stamp[16];
        wcsftime(stamp, 16, L"%H:%M:%S", &lt);
        all += stamp;
        all += L"  ";
        all += l.text;
        all += L"\r\n";
    }
    sys::copy_text(owner, all);
    toast(L"Copied the log");
}

void App::clear_log() { log.clear(); }

void App::save_options() {
    if (!live_) return;
    sys::write_file(data_ + L"\\loader.ini", format_options(opts));
}

void App::say(int level, const std::wstring& text, bool show) {
    LogLine l;
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    l.at = (int64_t)((((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 10000ull) - 11644473600000ll;
    l.level = level;
    l.text = text;
    log.push_back(l);
    if (log.size() > 500) log.erase(log.begin(), log.begin() + 100);
    if (show) toast(text, level);
    if (!live_) return;
    HANDLE f = CreateFileW((data_ + L"\\logs\\loader.log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    char head[64];
    snprintf(head, sizeof head, "%04d-%02d-%02d %02d:%02d:%02d %s ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
             st.wSecond, level == 2 ? "error" : level == 1 ? "warn " : "info ");
    const std::string line = head + sys::narrow(text) + "\r\n";
    DWORD put = 0;
    WriteFile(f, line.data(), (DWORD)line.size(), &put, nullptr);
    CloseHandle(f);
}

void App::toast(const std::wstring& text, int level) {
    // The same words again restart the toast instead of stacking.
    for (auto it = toasts.begin(); it != toasts.end(); ++it)
        if (it->text == text) { toasts.erase(it); break; }
    toasts.push_back({text, level, now, ++toast_seq_});
    while (toasts.size() > 2) toasts.pop_front();
}

// ---- the offscreen shots -------------------------------------------------------------------------
void App::demo(const std::string& s) {
    live_ = false;
    now = 100;
    install.steam_exe = L"steam.exe";
    install.game_exe = L"deadlock.exe";
    install.build_id = "21907";
    watch = {};
    watch.steam = true;
    opts = Options{};
    const int64_t t = 1797000000;
    auto mk = [&](const char* ver, double hours_ago, uint64_t size, Verify v, const char* hash, bool packaged) {
        BuildItem b;
        b.b.version = ver;
        b.b.packaged = packaged;
        b.b.size = size;
        b.b.commit = "52e9b6d";
        b.b.game_build = "21907";
        b.b.sha256 = v == Verify::Unlisted ? "" : hash;
        b.hash = v == Verify::Mismatch ? std::string("0") + (hash + 1) : hash;
        b.path = packaged ? L"builds\\" + w(ver) + L"\\gronkadl.dll" : L"gronkadl.dll";
        b.title = packaged ? w(ver) : L"gronkadl.dll";
        b.meta = (packaged ? L"Built " : L"Changed ") + w(format_age(t - (int64_t)(hours_ago * 3600), t)) + L" · " +
                 w(format_size(size));
        b.verify = v;
        return b;
    };
    builds = {
        mk("0.9.4", 2.2, 3412480, Verify::Ok, "5be1c0d7a1f04e2b9c63d8a4f0e7b2c19d58a6e3f7b0c4d2e9a1b8f6c3d5e7a2", true),
        mk("0.9.3", 50, 3380224, Verify::Ok, "a07d3e91c2b84f56e0d1a9c7b3f5e2d8c6a4b0f9e7d5c3a1b8f2e6d4c0a9b7e5", true),
        mk("0.9.2", 9 * 24, 3301376, Verify::Mismatch, "e4c2a0b8f6d4e2c0a8b6f4d2e0c8a6b4f2d0e8c6a4b2f0d8e6c4a2b0f8d6e4c2", true),
        mk("dev", 0.3, 3420160, Verify::Unlisted, "0c9e7a5b3d1f8e6c4a2b0d9f7e5c3a1b8d6f4e2c0a9b7d5f3e1c8a6b4d2f0e9c", false),
    };
    builds[0].b.current = true;
    builds[0].b.changes = {"Steer camera turns the view through the game's own SetViewAngles",
                           "Assassinate, Killing Blow and lethal marks over enemies",
                           "A sure-hit gate for aimed casts, with hero stats from the game"};
    builds[1].b.changes = {"An exact arc shape and a GPU Gaussian blur pass"};
    selected = 0;
    const int64_t ms = (int64_t)t * 1000;
    log = {
        {ms, 0, L"Loader started"},
        {ms + 120, 0, L"Deadlock build 21907 found in the Steam library"},
        {ms + 900, 0, L"0.9.4 matches its release"},
        {ms + 1100, 0, L"0.9.3 matches its release"},
        {ms + 1400, 1, L"0.9.2 doesn't match its release: the file changed after it was published"},
        {ms + 9000, 0, L"Starting Deadlock"},
        {ms + 9100, 0, L"Asked Steam to start the game"},
        {ms + 30000, 0, L"Waiting for Deadlock to finish starting"},
        {ms + 52000, 0, L"Deadlock is up. Loading 0.9.4"},
        {ms + 52900, 0, L"Loaded 0.9.4"},
    };
    page = Page::Home;

    LoadRules rules;
    // `up`: client.dll, DirectX 11 and the window are all there.
    auto at = [&](double tt, bool running, bool up) {
        Seen x;
        x.now = tt; x.running = running; x.mapped = x.window = up;
        x.renderer = up ? Renderer::Dx11 : Renderer::None;
        return x;
    };
    auto game_up = [&] {
        watch.game = true;
        watch.mapped = watch.window = true;
        watch.renderer = (uint8_t)Renderer::Dx11;
        watch.pid = 18244;
    };
    if (s == "home-launching") {
        load.start(rules, at(90, false, false));
        load.take_request();
    } else if (s == "home-loading") {
        load.start(rules, at(90, false, false));
        load.take_request();
        load.tick(at(95, true, false));
        watch.game = true;
        watch.pid = 18244;
    } else if (s == "home-loaded" || s == "home-toast") {
        load.start(rules, at(90, true, true));
        load.take_request();
        load.loaded(true, "");
        game_up();
        watch.held = L"gronkadl-" + w(builds[0].hash.substr(0, 12)) + L".dll";
        if (s == "home-toast") toasts.push_back({L"The build in the game unloaded", 0, now - 0.4, 1});
    } else if (s == "home-failed") {
        load.start(rules, at(90, true, true));
        load.take_request();
        load.loaded(false, "Deadlock closed while loading.");
        watch.game = false;
    } else if (s == "home-vulkan") {
        Seen vk = at(90, true, true);
        vk.renderer = Renderer::Vulkan;
        load.start(rules, vk);
        game_up();
        watch.renderer = (uint8_t)Renderer::Vulkan;
    } else if (s == "home-injecting") {
        // The game is up: the build is being loaded now.
        load.start(rules, at(90, true, true));
        load.take_request();
        game_up();
    } else if (s == "home-running") {
        game_up();
    } else if (s == "home-nobuild") {
        builds.clear();
        selected = -1;
    } else if (s == "home-mismatch") {
        selected = 2;
    } else if (s == "builds") {
        page = Page::Builds;
    } else if (s == "builds-drop") {
        page = Page::Builds;
        drag_over = drag_ok = true;
    } else if (s == "options") {
        page = Page::Options;
    } else if (s == "log") {
        page = Page::Log;
    }
    last_phase_ = load.phase();
    last_held_ = watch.held;
}

} // namespace gk::loader
