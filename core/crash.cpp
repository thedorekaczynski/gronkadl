#include "core/crash.h"
#include "core/log.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>

namespace gk::crash {
namespace detail { thread_local int expected = 0; }

namespace {
PVOID g_handler = nullptr;
uintptr_t g_base = 0, g_end = 0;           // this module's image
std::atomic<int> g_reports{0};
std::atomic<bool> g_busy{false};           // one report at a time; the buffers below are shared
constexpr int kMaxReports = 8;
constexpr int kFrames = 24;
constexpr int kOursWithin = 12;            // our code must be this close to the fault to report it

// Static, not on the stack: a stack overflow leaves only a few KB to run in.
CONTEXT g_ctx;
uintptr_t g_frames[kFrames];
char g_text[6144];
wchar_t g_wpath[MAX_PATH];
char g_name[128];

bool fatal(DWORD code) {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: case EXCEPTION_IN_PAGE_ERROR: case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION: case EXCEPTION_INT_DIVIDE_BY_ZERO: case EXCEPTION_INT_OVERFLOW:
    case EXCEPTION_STACK_OVERFLOW: case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: case EXCEPTION_DATATYPE_MISALIGNMENT:
    case EXCEPTION_FLT_DIVIDE_BY_ZERO: case EXCEPTION_FLT_INVALID_OPERATION: case EXCEPTION_NONCONTINUABLE_EXCEPTION:
    case 0xC0000374:   // STATUS_HEAP_CORRUPTION
        return true;
    default:
        return false;   // breakpoints, single steps, C++ throws, thread naming: not crashes
    }
}

const char* name_of(DWORD code) {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: return "access violation";
    case EXCEPTION_IN_PAGE_ERROR: return "in-page error";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
    case EXCEPTION_PRIV_INSTRUCTION: return "privileged instruction";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer divide by zero";
    case EXCEPTION_INT_OVERFLOW: return "integer overflow";
    case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "array bounds exceeded";
    case EXCEPTION_DATATYPE_MISALIGNMENT: return "misaligned access";
    case EXCEPTION_FLT_DIVIDE_BY_ZERO: return "float divide by zero";
    case EXCEPTION_FLT_INVALID_OPERATION: return "invalid float operation";
    case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "noncontinuable exception";
    case 0xC0000374: return "heap corruption";
    default: return "exception";
    }
}

size_t g_len = 0;
void add(const char* fmt, ...) {
    if (g_len >= sizeof g_text - 1) return;
    va_list va; va_start(va, fmt);
    const int n = vsnprintf(g_text + g_len, sizeof g_text - g_len, fmt, va);
    va_end(va);
    if (n > 0) g_len = std::min(sizeof g_text - 1, g_len + (size_t)n);
}

// "client.dll+0x1a2b3", or the bare address outside any module.
void add_where(uintptr_t a) {
    HMODULE m = nullptr;
    if (a >= 0x10000 && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                           (LPCWSTR)a, &m) && m) {
        const DWORD len = GetModuleFileNameW(m, g_wpath, MAX_PATH);
        const wchar_t* base = g_wpath;
        for (DWORD i = 0; i < len; ++i) if (g_wpath[i] == L'\\' || g_wpath[i] == L'/') base = g_wpath + i + 1;
        if (!WideCharToMultiByte(CP_UTF8, 0, base, -1, g_name, sizeof g_name, nullptr, nullptr)) { g_name[0] = '?'; g_name[1] = 0; }
        add("%s+0x%llx", g_name, (unsigned long long)(a - (uintptr_t)m));
    } else {
        add("0x%llx", (unsigned long long)a);
    }
}

// Unwinds g_ctx into g_frames with the x64 unwind tables. A walk that faults
// (a smashed stack) stops where it got to.
int unwind() {
    int n = 0;
    ++detail::expected;
    __try {
        while (n < kFrames) {
            const DWORD64 pc = g_ctx.Rip;
            if (n > 0 && pc < 0x10000) break;
            g_frames[n++] = (uintptr_t)pc;
            DWORD64 image = 0;
            PRUNTIME_FUNCTION fn = pc >= 0x10000 ? RtlLookupFunctionEntry(pc, &image, nullptr) : nullptr;
            if (fn) {
                PVOID data = nullptr; DWORD64 frame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, pc, fn, &g_ctx, &data, &frame, nullptr);
            } else {
                // A leaf function, or a call through a bad pointer: the
                // return address is on top of the stack.
                g_ctx.Rip = *(const DWORD64*)g_ctx.Rsp;
                g_ctx.Rsp += 8;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    --detail::expected;
    return n;
}

void report(const EXCEPTION_RECORD* er, const CONTEXT* c, int frames) {
    g_len = 0;
    SYSTEMTIME st; GetLocalTime(&st);
    add("%02d:%02d:%02d.%03d ERROR ==== fault: %s", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, name_of(er->ExceptionCode));
    if ((er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || er->ExceptionCode == EXCEPTION_IN_PAGE_ERROR) && er->NumberParameters >= 2) {
        const ULONG_PTR op = er->ExceptionInformation[0];
        add(" %s 0x%llx", op == 0 ? "reading" : op == 1 ? "writing" : "executing", (unsigned long long)er->ExceptionInformation[1]);
    }
    add(" at ");
    add_where((uintptr_t)er->ExceptionAddress);
    add(", thread %lu (first chance) ====\n", GetCurrentThreadId());
    add("  rax %016llx  rbx %016llx  rcx %016llx  rdx %016llx\n", c->Rax, c->Rbx, c->Rcx, c->Rdx);
    add("  rsi %016llx  rdi %016llx  rbp %016llx  rsp %016llx\n", c->Rsi, c->Rdi, c->Rbp, c->Rsp);
    add("  r8  %016llx  r9  %016llx  r10 %016llx  r11 %016llx\n", c->R8, c->R9, c->R10, c->R11);
    add("  r12 %016llx  r13 %016llx  r14 %016llx  r15 %016llx\n", c->R12, c->R13, c->R14, c->R15);
    add("  stack:\n");
    for (int i = 0; i < frames; ++i) {
        add("    #%-2d ", i);
        add_where(g_frames[i]);
        add("\n");
    }
    log::write_raw(g_text, g_len);
}

LONG CALLBACK on_fault(EXCEPTION_POINTERS* ep) {
    const EXCEPTION_RECORD* er = ep->ExceptionRecord;
    if (detail::expected > 0 || !fatal(er->ExceptionCode)) return EXCEPTION_CONTINUE_SEARCH;
    if (g_reports.load(std::memory_order_relaxed) >= kMaxReports) return EXCEPTION_CONTINUE_SEARCH;
    if (g_busy.exchange(true)) return EXCEPTION_CONTINUE_SEARCH;
    g_ctx = *ep->ContextRecord;
    const int n = unwind();
    bool ours = false;
    for (int i = 0; i < n && i < kOursWithin; ++i) ours |= g_frames[i] >= g_base && g_frames[i] < g_end;
    if (ours && g_reports.fetch_add(1) < kMaxReports) report(er, ep->ContextRecord, n);
    g_busy = false;
    return EXCEPTION_CONTINUE_SEARCH;   // never handled here: the process does what it would have
}
} // namespace

void install() {
    if (g_handler) return;
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)&install, &self) || !self) return;
    const auto* dos = (const IMAGE_DOS_HEADER*)self;
    const auto* nt = (const IMAGE_NT_HEADERS*)((const uint8_t*)self + dos->e_lfanew);
    g_base = (uintptr_t)self;
    g_end = g_base + nt->OptionalHeader.SizeOfImage;
    g_handler = AddVectoredExceptionHandler(1, on_fault);
}

void uninstall() {
    if (g_handler) RemoveVectoredExceptionHandler(g_handler);
    g_handler = nullptr;
}

} // namespace gk::crash
