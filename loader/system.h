// loader/system.h - the loader's reach into Windows: files and folders,
// Steam and the game's install, the game's process and modules, starting the
// game, loading and unloading the DLL, the file picker, the shell.
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

namespace gk::loader::sys {

std::wstring widen(const std::string& s);
std::string narrow(const std::wstring& s);
std::wstring lower(std::wstring s);

// %APPDATA%\gronkadl, or GRONKADL_HOME.
std::wstring data_dir();
std::wstring exe_dir();
bool read_file(const std::wstring& path, std::string& out, size_t max = 64u << 20);
// The first `n` bytes (fewer when the file is shorter).
bool read_head(const std::wstring& path, std::string& out, size_t n);
bool write_file(const std::wstring& path, const std::string& bytes);
bool exists(const std::wstring& path);
bool make_dirs(const std::wstring& dir);
uint64_t file_size(const std::wstring& path);
int64_t file_mtime(const std::wstring& path);   // unix seconds
std::wstring file_name(const std::wstring& path);
std::wstring parent(const std::wstring& path);
int64_t unix_now();

// Steam and the game, from the registry and Steam's own files.
struct Install {
    std::wstring steam_exe;          // empty: Steam isn't installed
    std::wstring game_exe;           // empty: the game isn't installed
    std::string build_id;            // Steam's build id of the installed game
};
Install find_install(const std::string& appid, const std::string& game_override);

// One look at what is running.
struct Watch {
    bool steam = false;
    bool game = false;
    DWORD pid = 0;
    bool mapped = false;             // client.dll is in the game
    uint8_t renderer = 0;            // launcher::Renderer: rendersystemdx11 or rendersystemvulkan, once loaded
    bool window = false;             // the game has a visible top-level window
    std::wstring held;               // the path of our DLL in the game; empty: none
    bool operator==(const Watch&) const = default;
};
Watch look(const std::wstring& game_exe_name);

// Steam starts the game with the user's arguments.
bool launch(const Install& in, const std::string& appid, const std::string& args, std::string& why);
// Asks the DLL in the game to unload (its named event).
bool ask_unload(DWORD pid);
// LoadLibraryW in the game on a remote thread; waits up to 15 s.
bool inject(DWORD pid, const std::wstring& dll, std::string& why);

// SHA-256 of a file, lower-case hex; empty when it can't be read.
std::string hash_file(const std::wstring& path);

bool pick_dll(HWND owner, std::wstring& out);
void open_folder(const std::wstring& dir);
void open_file(const std::wstring& path);
bool recycle(const std::wstring& path);
void copy_text(HWND owner, const std::wstring& text);

} // namespace gk::loader::sys
