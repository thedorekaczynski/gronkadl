// tools/tests/install.cpp - finds the installed game, for the cases that run
// our resolvers over the real client.dll: GK_CLIENT_DLL if set, else each
// Steam library in libraryfolders.vdf (as tools/source2.py does).
#include "tools/tests/test.h"
#include <windows.h>
#include <string>
#include <vector>

namespace gk::test {

namespace {

std::string reg_string(HKEY hive, const char* key, const char* name) {
    char buf[MAX_PATH];
    DWORD size = sizeof buf;
    if (RegGetValueA(hive, key, name, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return {};
    return buf;
}

// Every "path" value in libraryfolders.vdf, unescaped.
std::vector<std::string> libraries(const std::string& steam) {
    std::vector<std::string> out{steam};
    const std::string vdf = slurp(steam + "\\steamapps\\libraryfolders.vdf");
    for (size_t at = vdf.find("\"path\""); at != std::string::npos; at = vdf.find("\"path\"", at + 6)) {
        const size_t open = vdf.find('"', at + 6);
        if (open == std::string::npos) break;
        std::string path;
        size_t i = open + 1;
        for (; i < vdf.size() && vdf[i] != '"'; ++i) {
            if (vdf[i] == '\\' && i + 1 < vdf.size()) ++i;
            path += vdf[i];
        }
        out.push_back(path);
        at = i;
    }
    return out;
}

} // namespace

bool& case_reads_game() {
    static bool reads = false;
    return reads;
}

std::string deadlock_client() {
    case_reads_game() = true;
    char env[MAX_PATH];
    const DWORD n = GetEnvironmentVariableA("GK_CLIENT_DLL", env, sizeof env);
    if (n && n < sizeof env) return exists(env) ? env : "";
    std::vector<std::string> roots;
    for (const std::string& s : {reg_string(HKEY_CURRENT_USER, "Software\\Valve\\Steam", "SteamPath"),
                                 reg_string(HKEY_LOCAL_MACHINE, "SOFTWARE\\WOW6432Node\\Valve\\Steam", "InstallPath")})
        if (!s.empty()) roots.push_back(s);
    for (const std::string& root : roots)
        for (std::string lib : libraries(root)) {
            for (char& c : lib) if (c == '/') c = '\\';
            const std::string dll = lib + "\\steamapps\\common\\Deadlock\\game\\citadel\\bin\\win64\\client.dll";
            if (exists(dll)) return dll;
        }
    return {};
}

} // namespace gk::test
