// tools/tests/test.h - gk_tests' registry. Each file adds its cases:
//
//   GK_TEST(30, "events: a faulty subscriber is switched off") { ... check(...); }
//
// and main.cpp runs them by order (then name). The order keeps cases that
// share the log file (log, crash, events) apart; pure ones go after.
//
//   gk_tests.exe <scratch folder> [--simulation] [--times] [--jobs n] [filter]
//
// A filter runs only the cases whose name contains it ("projection").
// --jobs n splits the cases over n processes, each with a scratch folder of
// its own (--shard k/n is one of them); a case must not need another case to
// have run before it in the same process, except the shared-log ones, which
// stay together. --times lists the slowest cases.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace gk::test {

using Fn = void (*)();

struct Case {
    const char* name;
    int order;
    Fn fn;
    bool simulation;
    Case* next;
    Case(const char* name, int order, Fn fn, bool simulation);
};
Case* cases();

// One PASS or FAIL line; `fmt` adds detail after a colon.
void check(bool ok, const char* what, const char* fmt = "", ...);
// One SKIP line, counted in the summary: a case that needs something this
// machine doesn't have (the installed game) says so rather than passing.
void skip(const char* why, ...);

// The installed game's client.dll ("" if none): GK_CLIENT_DLL, else found
// through Steam's library folders (tools/tests/install.cpp). Asking marks
// the running case as one that reads the installed game: the runner then
// prints a GAME line after it, so a tool comparing two game builds
// (tools/build_watch.py) knows its details may follow the build, and the
// other cases' don't.
std::string deadlock_client();
bool& case_reads_game();

// ---- the scratch folder ----
const std::string& folder();
std::string log_file(int i);   // gronkadl.log, gronkadl.1.log, ...
void wipe_logs();
std::string slurp(const std::string& path);
size_t count(const std::string& hay, const char* needle);
uint64_t size_of(const std::string& path);
bool exists(const std::string& path);

} // namespace gk::test

#define GK_TEST_CAT2(a, b) a##b
#define GK_TEST_CAT(a, b) GK_TEST_CAT2(a, b)
#define GK_REGISTER_TEST(order, name, simulation)                                                   \
    static void GK_TEST_CAT(gk_test_, __LINE__)();                                                  \
    static ::gk::test::Case GK_TEST_CAT(gk_case_, __LINE__){                                        \
        name, order, GK_TEST_CAT(gk_test_, __LINE__), simulation};                                  \
    static void GK_TEST_CAT(gk_test_, __LINE__)()

#define GK_TEST(order, name) GK_REGISTER_TEST(order, name, false)
// Synthetic inputs and recorded fixtures only. Also included in full QA.
#define GK_SIM_TEST(order, name) GK_REGISTER_TEST(order, name, true)
