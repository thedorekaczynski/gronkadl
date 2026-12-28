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

Case::Case(const char* n, int o, Fn f, bool sim)
    : name(n), order(o), fn(f), simulation(sim), next(g_cases) { g_cases = this; }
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

namespace {

// Cases ordered below this share the log file (log, crash, events): they run
// in one process, in order.
constexpr int kSharedLog = 40;

bool make_folder(const std::string& path) {
    if (CreateDirectoryA(path.c_str(), nullptr)) return true;
    const DWORD attrs = GetFileAttributesA(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

// --jobs n: the cases split n ways (--shard k/n), each part in a process of
// its own with its own scratch folder; their output in turn, then one total.
int run_jobs(int jobs, bool simulation, bool times, const char* filter) {
    if (!make_folder(gk::test::folder())) {
        printf("cannot create scratch directory \"%s\"\n", gk::test::folder().c_str());
        return 1;
    }
    char exe[MAX_PATH]{};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::vector<PROCESS_INFORMATION> procs(jobs);
    std::vector<std::string> outs(jobs);
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    for (int k = 0; k < jobs; ++k) {
        const std::string dir = gk::test::folder() + "\\part-" + std::to_string(k + 1);
        outs[k] = dir + ".txt";
        std::string cmd = "\"" + std::string(exe) + "\" \"" + dir + "\" --shard " + std::to_string(k) + "/" +
                          std::to_string(jobs);
        if (simulation) cmd += " --simulation";
        if (times) cmd += " --times";
        if (filter) cmd += " \"" + std::string(filter) + "\"";
        HANDLE out = CreateFileA(outs[k].c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, nullptr);
        if (out == INVALID_HANDLE_VALUE) { printf("cannot write \"%s\"\n", outs[k].c_str()); return 1; }
        STARTUPINFOA si{sizeof si};
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = si.hStdError = out;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        const BOOL ok = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &procs[k]);
        CloseHandle(out);
        if (!ok) { printf("cannot start part %d\n", k + 1); return 1; }
    }
    size_t cases = 0;
    int checks = 0, failed = 0, skipped = 0, code = 0;
    for (int k = 0; k < jobs; ++k) {
        WaitForSingleObject(procs[k].hProcess, INFINITE);
        DWORD exit = 1;
        GetExitCodeProcess(procs[k].hProcess, &exit);
        CloseHandle(procs[k].hProcess);
        CloseHandle(procs[k].hThread);
        const std::string text = gk::test::slurp(outs[k]);
        fwrite(text.data(), 1, text.size(), stdout);
        // The part's total: "N cases, M checks: all passed|F FAILED[, S skipped]".
        bool counted = false;
        for (size_t at = text.find(" cases, "); at != std::string::npos; at = text.find(" cases, ", at + 1)) {
            size_t start = text.rfind('\n', at);
            start = start == std::string::npos ? 0 : start + 1;
            size_t n = 0;
            int m = 0, f = 0, s = 0;
            char rest[64]{};
            if (sscanf_s(text.c_str() + start, "%zu cases, %d checks: %63[^\r\n]", &n, &m, rest, (unsigned)sizeof rest) != 3)
                continue;
            if (strstr(rest, "FAILED")) sscanf_s(rest, "%d", &f);
            if (const char* sk = strstr(rest, ", ")) sscanf_s(sk + 2, "%d", &s);
            cases += n; checks += m; failed += f; skipped += s;
            counted = true;
        }
        if (!counted || exit != 0) code = 1;
        if (!counted) { printf("part %d printed no total\n", k + 1); ++failed; }
    }
    printf("\nall %d parts: %zu cases, %d checks: ", jobs, cases, checks);
    printf(failed ? "%d FAILED" : "all passed", failed);
    printf(skipped ? ", %d skipped\n" : "\n", skipped);
    return code || failed ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    using namespace gk::test;
    constexpr const char* usage =
        "usage: gk_tests [scratch] [--simulation] [--times] [--jobs n | --shard k/n] [filter]\n";
    bool simulation = false, has_folder = false, times = false;
    int jobs = 0, shard = 0, shards = 0;
    const char* filter = nullptr;
    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        if (!strcmp(arg, "--help")) { printf("%s", usage); return 0; }
        if (!strcmp(arg, "--simulation") && !simulation) simulation = true;
        else if (!strcmp(arg, "--times") && !times) times = true;
        else if (!strcmp(arg, "--jobs") && i + 1 < argc && !jobs && !shards) {
            jobs = atoi(argv[++i]);
            if (jobs < 1 || jobs > 16) { printf("%s", usage); return 1; }
        } else if (!strcmp(arg, "--shard") && i + 1 < argc && !jobs && !shards) {
            if (sscanf_s(argv[++i], "%d/%d", &shard, &shards) != 2 || shards < 1 || shard < 0 || shard >= shards) {
                printf("%s", usage);
                return 1;
            }
        } else if (!strncmp(arg, "--", 2) || filter) { printf("%s", usage); return 1; }
        else if (!has_folder) { g_folder = arg; has_folder = true; }
        else filter = arg;
    }
    if (jobs > 1) return run_jobs(jobs, simulation, times, filter);

    std::vector<Case*> list;
    for (Case* c = cases(); c; c = c->next)
        if ((!simulation || c->simulation) && (!filter || strstr(c->name, filter))) list.push_back(c);
    std::sort(list.begin(), list.end(), [](const Case* a, const Case* b) {
        return a->order != b->order ? a->order < b->order : strcmp(a->name, b->name) < 0;
    });
    // A part: every n-th case. The cases that share the log file (the lowest
    // orders) all go to the first part, in order.
    if (shards > 1) {
        std::vector<Case*> part;
        for (size_t i = 0; i < list.size(); ++i)
            if ((list[i]->order < kSharedLog ? 0 : (int)(i % shards)) == shard) part.push_back(list[i]);
        list.swap(part);
    }
    if (list.empty()) {
        if (shards > 1) { printf("\n0 cases, 0 checks: all passed\n"); return 0; }
        printf("no case matches \"%s\"\n", filter ? filter : "");
        return 1;
    }

    if (!make_folder(g_folder)) {
        printf("cannot create scratch directory \"%s\"\n", g_folder.c_str());
        return 1;
    }
    if (!simulation) wipe_logs();

    LARGE_INTEGER freq{}, t0{}, t1{};
    QueryPerformanceFrequency(&freq);
    std::vector<std::pair<double, const char*>> took;
    for (Case* c : list) {
        printf("%s\n", c->name);
        case_reads_game() = false;
        const int skipped = g_skipped;
        QueryPerformanceCounter(&t0);
        c->fn();
        QueryPerformanceCounter(&t1);
        took.emplace_back(double(t1.QuadPart - t0.QuadPart) / double(freq.QuadPart), c->name);
        if (c->simulation && (case_reads_game() || skipped != g_skipped))
            check(false, "simulation must run without an installed game or skipped checks");
        if (case_reads_game()) printf("  GAME  read the installed game\n");
    }
    printf("\n%zu cases, %d checks: ", list.size(), g_passed + g_failed);
    printf(g_failed ? "%d FAILED" : "all passed", g_failed);
    printf(g_skipped ? ", %d skipped\n" : "\n", g_skipped);
    if (times) {
        std::sort(took.begin(), took.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        double all = 0;
        for (const auto& t : took) all += t.first;
        printf("\n%.1f s in all; the slowest:\n", all);
        for (size_t i = 0; i < took.size() && i < 30; ++i) printf("  %7.2f s  %s\n", took[i].first, took[i].second);
    }
    return g_failed ? 1 : 0;
}
