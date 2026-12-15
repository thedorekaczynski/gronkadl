// Crash reports: a fault in our code is logged with a stack; one we expect
// (crash::Expected) is not.
#include "core/build.h"
#include "core/crash.h"
#include "core/log.h"
#include "tools/tests/test.h"
#include <windows.h>
#include <cstdio>

using namespace gk;
using namespace gk::test;

namespace {
#pragma warning(push)
#pragma warning(disable : 4509)
// A write through null, handled here: the crash log sees it first-chance.
__declspec(noinline) bool fault_write() {
    __try { *(volatile int*)nullptr = 1; return false; } __except (EXCEPTION_EXECUTE_HANDLER) { return true; }
}
// A call through a null function pointer: the unwinder has to start from [rsp].
__declspec(noinline) bool fault_call() {
    using Fn = void (*)();
    volatile Fn fn = nullptr;
    __try { fn(); return false; } __except (EXCEPTION_EXECUTE_HANDLER) { return true; }
}
#pragma warning(pop)
} // namespace

GK_TEST(20, "crash: faults in our code are reported with a stack") {
    wipe_logs();
    log::open(folder().c_str());
    crash::install();
    const bool handled = fault_write();
    {
        crash::Expected e;
        fault_write();
    }
    fault_call();
    crash::uninstall();
    log::close();
    const std::string text = slurp(log_file(0));
    check(handled, "the test fault was handled by its own __except");
    check(count(text, "fault: access violation writing 0x0") == 1, "a fault in our code is reported once",
          "%zu reports (the Expected one must not count)", count(text, "fault: access violation writing 0x0"));
    check(text.find("gk_tests.exe+0x") != std::string::npos && text.find("#1 ") != std::string::npos,
          "with a module+offset stack");
    check(count(text, "fault: access violation executing 0x0") == 1, "a call through null is reported too");
    const size_t at = text.find("executing 0x0");
    check(at != std::string::npos && text.find("#1  gk_tests.exe+", at) != std::string::npos,
          "and unwinds back into the caller");
    check(text.find(std::string("build ") + build::hash()) != std::string::npos, "the session header names the build",
          "%s", build::describe());
    if (count(text, "fault:") != 2) printf("\n---- %s ----\n%s\n", log_file(0).c_str(), text.c_str());
}
