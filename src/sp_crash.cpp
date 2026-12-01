// Crash reporter: prints the exception and a symbolised stack to stderr.
// Needs the .pdb beside the executable for names and line numbers.
#ifdef _WIN32
#include <Windows.h>
#include <DbgHelp.h>
#include <TlHelp32.h>
#include <cstdlib>
#include <cstdio>
#include <cstring>

#include "sp_game.h"

namespace {
    LONG WINAPI on_crash(EXCEPTION_POINTERS* info) {
        static LONG entered = 0;
        if (InterlockedExchange(&entered, 1) != 0) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        const EXCEPTION_RECORD* rec = info->ExceptionRecord;
        HMODULE exe = GetModuleHandleW(nullptr);
        fprintf(stderr, "\n[crash] code %08lX at %p (exe base %p)\n",
            rec->ExceptionCode, rec->ExceptionAddress, (void*)exe);
        if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2) {
            fprintf(stderr, "[crash] %s address %p\n",
                rec->ExceptionInformation[0] == 1 ? "write to" : "read of",
                (void*)rec->ExceptionInformation[1]);
            if (sp::rdram_base != nullptr) {
                // Offset from RDRAM. KSEG0 0x80000000 is offset 0; a kuseg address V is 0x80000000 + V.
                fprintf(stderr, "[crash] rdram offset 0x%llX\n",
                    (unsigned long long)(rec->ExceptionInformation[1] - (ULONG_PTR)sp::rdram_base));
            }
        }

        HANDLE process = GetCurrentProcess();
        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        SymInitialize(process, nullptr, TRUE);

        CONTEXT ctx = *info->ContextRecord;
        STACKFRAME64 frame{};
        frame.AddrPC.Offset = ctx.Rip;
        frame.AddrPC.Mode = AddrModeFlat;
        frame.AddrFrame.Offset = ctx.Rbp;
        frame.AddrFrame.Mode = AddrModeFlat;
        frame.AddrStack.Offset = ctx.Rsp;
        frame.AddrStack.Mode = AddrModeFlat;

        for (int i = 0; i < 40; i++) {
            if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &ctx,
                    nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr)) {
                break;
            }
            DWORD64 pc = frame.AddrPC.Offset;
            if (pc == 0) {
                break;
            }
            char buf[sizeof(SYMBOL_INFO) + 256];
            SYMBOL_INFO* sym = (SYMBOL_INFO*)buf;
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = 255;
            DWORD64 disp = 0;
            IMAGEHLP_LINE64 line{};
            line.SizeOfStruct = sizeof(line);
            DWORD line_disp = 0;
            if (SymFromAddr(process, pc, &disp, sym)) {
                if (SymGetLineFromAddr64(process, pc, &line_disp, &line)) {
                    fprintf(stderr, "[crash] #%02d %s+0x%llX (%s:%lu)\n", i, sym->Name, disp, line.FileName, line.LineNumber);
                }
                else {
                    fprintf(stderr, "[crash] #%02d %s+0x%llX\n", i, sym->Name, disp);
                }
            }
            else {
                fprintf(stderr, "[crash] #%02d %p\n", i, (void*)pc);
            }
        }
        fflush(stderr);
        return EXCEPTION_EXECUTE_HANDLER;
    }
}

namespace {
    void print_stack(HANDLE process, HANDLE thread, CONTEXT ctx, int max_frames) {
        STACKFRAME64 frame{};
        frame.AddrPC.Offset = ctx.Rip;
        frame.AddrPC.Mode = AddrModeFlat;
        frame.AddrFrame.Offset = ctx.Rbp;
        frame.AddrFrame.Mode = AddrModeFlat;
        frame.AddrStack.Offset = ctx.Rsp;
        frame.AddrStack.Mode = AddrModeFlat;
        for (int i = 0; i < max_frames; i++) {
            if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, thread, &frame, &ctx,
                    nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr)) {
                break;
            }
            DWORD64 pc = frame.AddrPC.Offset;
            if (pc == 0) {
                break;
            }
            char buf[sizeof(SYMBOL_INFO) + 256];
            SYMBOL_INFO* sym = (SYMBOL_INFO*)buf;
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = 255;
            DWORD64 disp = 0;
            if (SymFromAddr(process, pc, &disp, sym)) {
                IMAGEHLP_LINE64 line{};
                line.SizeOfStruct = sizeof(line);
                DWORD line_disp = 0;
                if (SymGetLineFromAddr64(process, pc, &line_disp, &line)) {
                    const char* base = strrchr(line.FileName, '\\');
                    fprintf(stderr, "    %s+0x%llX (%s:%lu)\n", sym->Name, disp, base ? base + 1 : line.FileName, line.LineNumber);
                }
                else {
                    fprintf(stderr, "    %s+0x%llX\n", sym->Name, disp);
                }
            }
        }
    }

    // Print the stack of every thread that is inside recompiled game code
    // (a frame named func_* or *_recomp), after SP_DUMP_AT seconds.
    DWORD WINAPI dump_thread(LPVOID param) {
        Sleep((DWORD)(uintptr_t)param * 1000);
        HANDLE process = GetCurrentProcess();
        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        SymInitialize(process, nullptr, TRUE);
        DWORD self = GetCurrentThreadId();
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 te{};
        te.dwSize = sizeof(te);
        fprintf(stderr, "\n[dump] thread stacks\n");
        for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
            if (te.th32OwnerProcessID != GetCurrentProcessId() || te.th32ThreadID == self) {
                continue;
            }
            HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
            if (thread == nullptr) {
                continue;
            }
            SuspendThread(thread);
            CONTEXT ctx{};
            ctx.ContextFlags = CONTEXT_FULL;
            if (GetThreadContext(thread, &ctx)) {
                PWSTR name = nullptr;
                GetThreadDescription(thread, &name);
                fprintf(stderr, "[dump] thread %lu %ls\n", te.th32ThreadID, name ? name : L"");
                if (name) {
                    LocalFree(name);
                }
                print_stack(process, thread, ctx, 14);
            }
            ResumeThread(thread);
            CloseHandle(thread);
        }
        CloseHandle(snap);
        sp::dump_debug_ring();
        fflush(stderr);
        return 0;
    }
}

namespace {
    // First-chance report. Catches what the unhandled filter never sees: C++
    // exceptions that end in std::terminate, stack overflows, fail-fast paths.
    LONG WINAPI on_first_chance(EXCEPTION_POINTERS* info) {
        DWORD code = info->ExceptionRecord->ExceptionCode;
        // Thread naming and debugger output use exceptions: ignore them.
        if (code == 0x406D1388 || code == 0x40010006 || code == 0x4001000A || (code & 0xF0000000) != 0xC0000000 && code != 0xE06D7363) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        static LONG reports = 0;
        if (InterlockedIncrement(&reports) > 3) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        fprintf(stderr, "\n[first-chance] code %08lX at %p\n", code, info->ExceptionRecord->ExceptionAddress);
        HANDLE process = GetCurrentProcess();
        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        SymInitialize(process, nullptr, TRUE);
        print_stack(process, GetCurrentThread(), *info->ContextRecord, 16);
        fflush(stderr);
        return EXCEPTION_CONTINUE_SEARCH;
    }

    void on_exit_report() {
        fprintf(stderr, "[sp] process exiting through exit()\n");
    }
}

void sp::install_crash_handler() {
    SetUnhandledExceptionFilter(on_crash);
    AddVectoredExceptionHandler(1, on_first_chance);
    atexit(on_exit_report);
    if (const char* env = std::getenv("SP_DUMP_AT")) {
        CreateThread(nullptr, 0, dump_thread, (LPVOID)(uintptr_t)std::atoi(env), 0, nullptr);
    }
}
#else
#include "sp_game.h"
void sp::install_crash_handler() {}
#endif
