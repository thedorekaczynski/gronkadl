// loader/system.cpp - see system.h.
#include "loader/system.h"
#include "launcher/model.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwctype>
#include <vector>

namespace gk::loader::sys {
using Microsoft::WRL::ComPtr;

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring lower(std::wstring s) {
    for (wchar_t& c : s) c = (wchar_t)towlower(c);
    return s;
}

std::wstring data_dir() {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetEnvironmentVariableW(L"GRONKADL_HOME", buf, MAX_PATH * 2);
    if (n && n < MAX_PATH * 2) return buf;
    n = GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH * 2);
    return (n && n < MAX_PATH * 2 ? std::wstring(buf) : std::wstring(L".")) + L"\\gronkadl";
}

std::wstring exe_dir() {
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    return parent(std::wstring(buf, n));
}

bool read_file(const std::wstring& path, std::string& out, size_t max) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    GetFileSizeEx(f, &size);
    if ((uint64_t)size.QuadPart > max) { CloseHandle(f); return false; }
    out.resize((size_t)size.QuadPart);
    DWORD got = 0;
    const BOOL ok = out.empty() || ReadFile(f, out.data(), (DWORD)out.size(), &got, nullptr);
    CloseHandle(f);
    if (!ok) return false;
    out.resize(got);
    return true;
}

bool read_head(const std::wstring& path, std::string& out, size_t n) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    out.resize(n);
    DWORD got = 0;
    const BOOL ok = ReadFile(f, out.data(), (DWORD)n, &got, nullptr);
    CloseHandle(f);
    out.resize(ok ? got : 0);
    return ok != 0;
}

bool write_file(const std::wstring& path, const std::string& bytes) {
    // Written beside, then moved over: a crash never leaves half a file.
    const std::wstring tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    const BOOL ok = bytes.empty() || WriteFile(f, bytes.data(), (DWORD)bytes.size(), &put, nullptr);
    CloseHandle(f);
    if (!ok || put != bytes.size()) { DeleteFileW(tmp.c_str()); return false; }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

bool make_dirs(const std::wstring& dir) {
    const int rc = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    return rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS || rc == ERROR_FILE_EXISTS;
}

uint64_t file_size(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return 0;
    return ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
}

static int64_t to_unix(const FILETIME& ft) {
    const uint64_t t = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (int64_t)(t / 10000000ull) - 11644473600ll;
}

int64_t file_mtime(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return 0;
    return to_unix(a.ftLastWriteTime);
}

int64_t unix_now() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return to_unix(ft);
}

std::wstring file_name(const std::wstring& path) {
    const size_t at = path.find_last_of(L"\\/");
    return at == std::wstring::npos ? path : path.substr(at + 1);
}

std::wstring parent(const std::wstring& path) {
    const size_t at = path.find_last_of(L"\\/");
    return at == std::wstring::npos ? std::wstring(L".") : path.substr(0, at);
}

// ---- Steam -------------------------------------------------------------------------
static std::wstring reg_string(HKEY root, const wchar_t* key, const wchar_t* value) {
    wchar_t buf[MAX_PATH * 2];
    DWORD size = sizeof buf;
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return {};
    std::wstring s(buf);
    std::replace(s.begin(), s.end(), L'/', L'\\');
    return s;
}

Install find_install(const std::string& appid, const std::string& game_override) {
    Install in;
    in.steam_exe = reg_string(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamExe");
    std::wstring steam = reg_string(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    if (steam.empty()) steam = reg_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath");
    if (in.steam_exe.empty() && !steam.empty() && exists(steam + L"\\steam.exe")) in.steam_exe = steam + L"\\steam.exe";
    if (!in.steam_exe.empty() && !exists(in.steam_exe)) in.steam_exe.clear();

    std::vector<std::wstring> libs;
    std::string vdf;
    if (!steam.empty() && read_file(steam + L"\\steamapps\\libraryfolders.vdf", vdf, 1 << 20))
        for (const std::string& l : launcher::steam_libraries(vdf)) libs.push_back(widen(l));
    if (!steam.empty()) libs.push_back(steam);
    for (const std::wstring& lib : libs) {
        std::string acf, installdir, buildid;
        if (!read_file(lib + L"\\steamapps\\appmanifest_" + widen(appid) + L".acf", acf, 1 << 20)) continue;
        if (!launcher::parse_app_manifest(acf, installdir, buildid)) continue;
        const std::wstring exe = lib + L"\\steamapps\\common\\" + widen(installdir) + L"\\game\\bin\\win64\\deadlock.exe";
        if (!exists(exe)) continue;
        in.game_exe = exe;
        in.build_id = buildid;
        break;
    }
    if (!game_override.empty() && exists(widen(game_override))) in.game_exe = widen(game_override);
    return in;
}

// ---- the game's process ------------------------------------------------------------------
Watch look(const std::wstring& game_exe_name) {
    Watch w;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return w;
    PROCESSENTRY32W e{sizeof e};
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
        if (!_wcsicmp(e.szExeFile, L"steam.exe")) w.steam = true;
        else if (!w.game && !_wcsicmp(e.szExeFile, game_exe_name.c_str())) { w.game = true; w.pid = e.th32ProcessID; }
    }
    CloseHandle(snap);
    if (!w.game) return w;

    // A visible, sized top-level window of the game's: the engine has its window up.
    struct Find { DWORD pid; bool found; } find{w.pid, false};
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            Find& f = *(Find*)lp;
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (pid != f.pid || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
            // Minimised, its rect is a stub; it's still the game's window.
            RECT r{};
            if (!IsIconic(h) && (!GetWindowRect(h, &r) || r.right - r.left < 64 || r.bottom - r.top < 64)) return TRUE;
            f.found = true;
            return FALSE;
        },
        (LPARAM)&find);
    w.window = find.found;
    // The module list can fail while the process is still starting: the next look tries again.
    HANDLE mods = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 3 && mods == INVALID_HANDLE_VALUE; ++i) {
        mods = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, w.pid);
        if (mods == INVALID_HANDLE_VALUE && GetLastError() != ERROR_BAD_LENGTH) break;
    }
    if (mods == INVALID_HANDLE_VALUE) return w;
    MODULEENTRY32W m{sizeof m};
    for (BOOL ok = Module32FirstW(mods, &m); ok; ok = Module32NextW(mods, &m)) {
        if (!_wcsicmp(m.szModule, L"client.dll")) w.mapped = true;
        else if (!_wcsicmp(m.szModule, L"rendersystemdx11.dll")) w.renderer = 1;
        else if (!_wcsicmp(m.szModule, L"rendersystemvulkan.dll")) { if (!w.renderer) w.renderer = 2; }
        else if (!_wcsnicmp(m.szModule, L"gronkadl", 8)) w.held = m.szExePath;
    }
    CloseHandle(mods);
    return w;
}

bool launch(const Install& in, const std::string& appid, const std::string& args, std::string& why) {
    if (in.steam_exe.empty()) {
        why = "Steam isn't installed, so the game can't be started from here.";
        return false;
    }
    std::wstring cmd = L"\"" + in.steam_exe + L"\" -applaunch " + widen(appid);
    if (!args.empty()) cmd += L" " + widen(args);
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(in.steam_exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        why = "Steam didn't start (error " + std::to_string(GetLastError()) + ").";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool ask_unload(DWORD pid) {
    wchar_t name[64];
    swprintf(name, 64, L"Local\\gronkadl-unload-%lu", pid);
    HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
    if (!ev) return false;
    const BOOL ok = SetEvent(ev);
    CloseHandle(ev);
    return ok != 0;
}

bool inject(DWORD pid, const std::wstring& dll, std::string& why) {
    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ |
                              PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!proc) { why = "The game's process couldn't be opened (error " + std::to_string(GetLastError()) + ")."; return false; }
    const SIZE_T bytes = (dll.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    bool ok = false;
    if (!remote) why = "Memory in the game couldn't be reserved (error " + std::to_string(GetLastError()) + ").";
    else if (!WriteProcessMemory(proc, remote, dll.c_str(), bytes, nullptr)) why = "The DLL's path couldn't be written into the game.";
    else {
        // kernel32 is at the same address in every process of a session.
        auto load = (LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
        HANDLE th = CreateRemoteThread(proc, nullptr, 0, load, remote, 0, nullptr);
        if (!th) why = "A thread couldn't be started in the game (error " + std::to_string(GetLastError()) + ").";
        else {
            if (WaitForSingleObject(th, 15000) != WAIT_OBJECT_0) why = "The game didn't answer within 15 s.";
            else {
                DWORD code = 0;
                GetExitCodeThread(th, &code);   // the low 32 bits of the module handle
                ok = code != 0;
                if (!ok) why = "The game refused the DLL.";
            }
            CloseHandle(th);
        }
    }
    if (remote) VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
    CloseHandle(proc);
    return ok;
}

std::string hash_file(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    launcher::Sha256 h;
    std::vector<uint8_t> buf(1 << 20);
    DWORD got = 0;
    while (ReadFile(f, buf.data(), (DWORD)buf.size(), &got, nullptr) && got) h.update(buf.data(), got);
    CloseHandle(f);
    return h.hex();
}

bool pick_dll(HWND owner, std::wstring& out) {
    ComPtr<IFileOpenDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return false;
    const COMDLG_FILTERSPEC types[] = {{L"DLL", L"*.dll"}};
    d->SetFileTypes(1, types);
    d->SetTitle(L"Add a build");
    d->SetOptions(FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM);
    if (FAILED(d->Show(owner))) return false;
    ComPtr<IShellItem> item;
    if (FAILED(d->GetResult(&item))) return false;
    PWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return false;
    out = path;
    CoTaskMemFree(path);
    return true;
}

void open_folder(const std::wstring& dir) {
    make_dirs(dir);
    ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void open_file(const std::wstring& path) { ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

bool recycle(const std::wstring& path) {
    std::wstring from = path;
    from.push_back(L'\0');   // double-null terminated
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

void copy_text(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t))) {
        memcpy(GlobalLock(g), text.c_str(), (text.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(g);
        SetClipboardData(CF_UNICODETEXT, g);
    }
    CloseClipboard();
}

} // namespace gk::loader::sys
