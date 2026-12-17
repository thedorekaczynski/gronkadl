// tools/tests/main.cpp - runs the registered cases (test.h) and the helpers
// they share.
#include "tools/tests/test.h"
#include <windows.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

namespace gk::test {
namespace {
Case* g_cases = nullptr;
int g_failed = 0, g_passed = 0, g_skipped = 0;
std::string g_folder = "tests";
} // namespace

Case::Case(const char* n, int o, Fn f) : name(n), order(o), fn(f), next(g_cases) { g_cases = this; }
Case* cases() { return g_cases; }

void check(bool ok, const char* what, const char* fmt, ...) {
    char detail[256] = "";
    va_list va;
    va_start(va, fmt);
    vsnprintf(detail, sizeof detail, fmt, va);
    va_end(va);
    printf("  %s  %s%s%s\n", ok ? "PASS" : "FAIL", what, detail[0] ? ": " : "", detail);
    ++(ok ? g_passed : g_failed);
}

void skip(const char* fmt, ...) {
    char why[256];
    va_list va;
    va_start(va, fmt);
    vsnprintf(why, sizeof why, fmt, va);
    va_end(va);
    printf("  SKIP  %s\n", why);
    ++g_skipped;
}

const std::string& folder() { return g_folder; }
std::string log_file(int i) { return g_folder + (i ? "\\gronkadl." + std::to_string(i) + ".log" : "\\gronkadl.log"); }
void wipe_logs() { for (int i = 0; i < 8; ++i) DeleteFileA(log_file(i).c_str()); }

std::string slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

size_t count(const std::string& hay, const char* needle) {
    size_t n = 0;
    for (size_t at = hay.find(needle); at != std::string::npos; at = hay.find(needle, at + 1)) ++n;
    return n;
}

uint64_t size_of(const std::string& p) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExA(p.c_str(), GetFileExInfoStandard, &d)) return 0;
    return ((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
}

bool exists(const std::string& p) { return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

} // namespace gk::test

int main(int argc, char** argv) {
    using namespace gk::test;
    if (argc > 1) g_folder = argv[1];
    const char* filter = argc > 2 ? argv[2] : nullptr;
    CreateDirectoryA(g_folder.c_str(), nullptr);
    wipe_logs();

    std::vector<Case*> list;
    for (Case* c = cases(); c; c = c->next)
        if (!filter || strstr(c->name, filter)) list.push_back(c);
    std::sort(list.begin(), list.end(), [](const Case* a, const Case* b) {
        return a->order != b->order ? a->order < b->order : strcmp(a->name, b->name) < 0;
    });
    if (list.empty()) { printf("no case matches \"%s\"\n", filter ? filter : ""); return 1; }

    for (Case* c : list) {
        printf("%s\n", c->name);
        case_reads_game() = false;
        c->fn();
        if (case_reads_game()) printf("  GAME  read the installed game\n");
    }
    printf("\n%zu cases, %d checks: ", list.size(), g_passed + g_failed);
    printf(g_failed ? "%d FAILED" : "all passed", g_failed);
    printf(g_skipped ? ", %d skipped\n" : "\n", g_skipped);
    return g_failed ? 1 : 0;
}
