// tools/inject.cpp - loads a DLL into a running process.
//
//   gk_inject.exe <process.exe> <dll>
//
// LoadLibraryW in the target, on a thread made with CreateRemoteThread; waits
// for it and reports whether the DLL loaded. tools/live.ps1 inject uses it on
// a copy of the build, so the build output never stays locked by the game.
#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cwchar>
#include <string>

namespace {

DWORD pid_of(const wchar_t* exe) {
    DWORD pid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W e{sizeof e};
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e))
        if (!_wcsicmp(e.szExeFile, exe)) { pid = e.th32ProcessID; break; }
    CloseHandle(snap);
    return pid;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        printf("usage: gk_inject <process.exe> <dll>\n");
        return 2;
    }
    wchar_t dll[MAX_PATH];
    if (!GetFullPathNameW(argv[2], MAX_PATH, dll, nullptr) || GetFileAttributesW(dll) == INVALID_FILE_ATTRIBUTES) {
        printf("no such DLL: %ls\n", argv[2]);
        return 1;
    }
    const DWORD pid = pid_of(argv[1]);
    if (!pid) { printf("%ls is not running\n", argv[1]); return 1; }

    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ |
                              PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!proc) { printf("OpenProcess(%lu) failed: %lu\n", pid, GetLastError()); return 1; }

    const SIZE_T bytes = (wcslen(dll) + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    int rc = 1;
    if (!remote) {
        printf("VirtualAllocEx failed: %lu\n", GetLastError());
    } else if (!WriteProcessMemory(proc, remote, dll, bytes, nullptr)) {
        printf("WriteProcessMemory failed: %lu\n", GetLastError());
    } else {
        // kernel32 is at the same address in every process of a session.
        auto load = (LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
        HANDLE th = CreateRemoteThread(proc, nullptr, 0, load, remote, 0, nullptr);
        if (!th) {
            printf("CreateRemoteThread failed: %lu\n", GetLastError());
        } else {
            WaitForSingleObject(th, 15000);
            DWORD code = 0;
            GetExitCodeThread(th, &code);   // the low 32 bits of the module handle
            CloseHandle(th);
            if (code) { printf("injected %ls into pid %lu\n", dll, pid); rc = 0; }
            else printf("LoadLibraryW returned null in the target: the DLL failed to load\n");
        }
    }
    if (remote) VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
    CloseHandle(proc);
    return rc;
}
