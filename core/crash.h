// core/crash.h - logs faults in our own code, with a stack, to the log file.
//
// A vectored handler sees every fault in the process first-chance. It reports
// one only when this module is on the faulting stack (the instruction or any
// of the first frames), and never handles it: the process goes on exactly as
// it would without us. The report is the exception, the address as
// module+offset, and the unwound stack as module+offset frames, which map to
// lines with the PDB. At most 8 reports a session.
//
// First chance means a report may be a fault something then handled. Faults
// we expect and handle ourselves (memory probes, guarded calls into the game)
// run inside an Expected scope and are never reported.
#pragma once

namespace gk::crash {

void install();
void uninstall();

namespace detail { extern thread_local int expected; }
// Faults on this thread while one is alive are expected: not reported.
struct Expected {
    Expected() { ++detail::expected; }
    ~Expected() { --detail::expected; }
    Expected(const Expected&) = delete;
    Expected& operator=(const Expected&) = delete;
};

} // namespace gk::crash
