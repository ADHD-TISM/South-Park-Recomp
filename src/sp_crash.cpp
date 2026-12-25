// Crash reporter: prints the exception and a symbolised stack to stderr, then writes a small
// minidump (logs\southpark.dmp beside the log; kept on this PC, nothing is sent anywhere).
// Needs the .pdb beside the executable for names and line numbers.
//
// Rules that keep a report from hanging the process:
// - DbgHelp is single-threaded. All Sym* and StackWalk64 calls hold one lock (sym_owner).
//   The first-chance report only tries it; the unhandled filter waits 3 s at most; a thread
//   that faults while it holds the lock never waits on itself. The minidump is the one
//   exception: if the lock cannot be had, it is written without it.
// - Output goes straight to the OS handle behind stderr, not through the CRT stream lock.
// - A watchdog thread, made at start-up, ends the process if one report runs over 15 s.
// - A stack overflow leaves the faulting thread almost no stack: a writer thread made at start-up
//   prints its report and writes its minidump; the faulting thread only wakes it and waits.
// After the report a crash box (a second, small run of this program) tells the player where the
// files are: only when this run's log is in the dump folder (not a console or a redirect), and
// not under RecompLauncher (it shows its own message), with SP_NOCRASHBOX, or in a scripted run
// (SP_NOACTIVATE, SP_NOPAD) unless SP_CRASHBOX_TEST takes its text.
#ifdef _WIN32
#include <thread>
#include <Windows.h>
#include <shellapi.h>
#include <DbgHelp.h>
#include <TlHelp32.h>
#include <io.h>
#include <cstdarg>
#include <cstdlib>
#include <cstdio>
#include <cstring>

#include "sp_game.h"

namespace {
    // Write to the handle behind stderr (a console, a pipe, or the log file main.cpp reopens
    // stderr to). stderr is unbuffered, so the order with fprintf output stays.
    void out(const char* format, ...) {
        char buf[1024];
        va_list args;
        va_start(args, format);
        int n = _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, format, args);
        va_end(args);
        if (n < 0) {
            n = (int)strlen(buf);
        }
        const int fd = _fileno(stderr);
        if (fd < 0) {
            return;
        }
        HANDLE handle = (HANDLE)_get_osfhandle(fd);
        if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
            return;
        }
        // CRLF, as the text-mode stream gives the rest of the log.
        char crlf[2 * sizeof(buf)];
        DWORD len = 0;
        for (int i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                crlf[len++] = '\r';
            }
            crlf[len++] = buf[i];
        }
        DWORD written = 0;
        WriteFile(handle, crlf, len, &written, nullptr);
    }

    // ---- the DbgHelp lock
    // Owner is a thread id (0 = free), so a thread that faults while it holds the lock (inside
    // DbgHelp itself) sees that and skips the stack instead of waiting on itself.
    volatile LONG sym_owner = 0;
    bool sym_ready = false; // SymInitialize done; only touched with the lock held
    wchar_t exe_folder[MAX_PATH] = L""; // the symbol search path, set at start-up

    enum class SymLock { Taken, Busy, Reentered };

    SymLock sym_try_lock() {
        const LONG self = (LONG)GetCurrentThreadId();
        const LONG prev = InterlockedCompareExchange(&sym_owner, self, 0);
        if (prev == 0) {
            return SymLock::Taken;
        }
        return prev == self ? SymLock::Reentered : SymLock::Busy;
    }

    // Bounded wait: gives up after `ms` milliseconds.
    SymLock sym_lock_for(DWORD ms) {
        const ULONGLONG until = GetTickCount64() + ms;
        for (;;) {
            const SymLock got = sym_try_lock();
            if (got != SymLock::Busy || GetTickCount64() >= until) {
                return got;
            }
            Sleep(5);
        }
    }

    void sym_unlock() {
        InterlockedExchange(&sym_owner, 0);
    }

    // Call with the lock held.
    void sym_init(HANDLE process) {
        if (!sym_ready) {
            SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
            // The program's folder first: the .pdb is named without a folder (/PDBALTPATH).
            sym_ready = SymInitializeW(process, exe_folder[0] != 0 ? exe_folder : nullptr, TRUE) != FALSE;
        }
    }

    const char* sym_skip_reason(SymLock got) {
        return got == SymLock::Reentered ? "fault inside the stack printer" : "another thread is printing a stack";
    }

    // ---- the watchdog
    // One deadline per kind of report, so the end of one never clears the other.
    // GetTickCount64() when the report began; 0 = none running.
    volatile LONG64 crash_since = 0;       // the unhandled filter (never cleared: the process ends)
    volatile LONG64 first_chance_since = 0; // a first-chance report (one at a time: it holds the lock)
    volatile LONG64 gpu_since = 0;         // the log line of sp::gpu_lost (not its message box)
    // Thread id of the thread inside sp::gpu_lost (0 = none).
    volatile LONG gpu_reporter = 0;
    HANDLE report_event = nullptr;         // wakes the watchdog
    constexpr ULONGLONG report_limit_ms = 15000;
    // First-chance reports also run in healthy games (the runtime throws and catches a C++
    // exception when a thread ends), and the first one loads the .pdb: a longer limit, so a
    // slow symbol load never ends a game that would have gone on.
    constexpr ULONGLONG first_chance_limit_ms = 60000;
    constexpr UINT watchdog_exit_code = 4;

    void report_begin(volatile LONG64& since) {
        InterlockedExchange64(&since, (LONG64)GetTickCount64());
        if (report_event != nullptr) {
            SetEvent(report_event);
        }
    }

    // True if the report is still running past its deadline. The deadline is claimed (set to
    // -1) atomically, so a report that ended after the read is never taken as stuck.
    bool overdue(volatile LONG64& since, ULONGLONG limit_ms, bool& running) {
        const LONG64 start = since;
        if (start == 0) {
            return false;
        }
        running = true;
        if (start < 0 || GetTickCount64() - (ULONGLONG)start <= limit_ms) {
            return false;
        }
        return InterlockedCompareExchange64(&since, -1, start) == start;
    }

    DWORD WINAPI watchdog_thread(LPVOID) {
        for (;;) {
            WaitForSingleObject(report_event, INFINITE);
            for (;;) {
                bool running = false;
                if (overdue(gpu_since, report_limit_ms, running)) {
                    TerminateProcess(GetCurrentProcess(), (UINT)sp::gpu_lost_exit_code);
                }
                if (overdue(crash_since, report_limit_ms, running) ||
                        overdue(first_chance_since, first_chance_limit_ms, running)) {
                    // Nothing is printed: a stalled report may be stuck on stderr itself.
                    // Exit code 4: not 3, which RecompLauncher reads as "ROM missing".
                    TerminateProcess(GetCurrentProcess(), watchdog_exit_code);
                }
                if (!running) {
                    break;
                }
                Sleep(250);
            }
        }
    }

    // Thread id of the thread inside the unhandled filter (0 = none).
    volatile LONG reporter = 0;

    // Where the minidump goes (set_crash_dump_folder); empty: none is written.
    wchar_t dump_folder[MAX_PATH] = L"";
    wchar_t dump_file[MAX_PATH] = L"";
    wchar_t dump_temp[MAX_PATH] = L"";
    // The watchdog thread: left out of the dump, so MiniDumpWriteDump does not suspend it and
    // it can still end a dump that hangs (another thread stopped while it held the heap lock).
    volatile DWORD watchdog_id = 0;

    BOOL CALLBACK dump_callback(PVOID, const PMINIDUMP_CALLBACK_INPUT input, PMINIDUMP_CALLBACK_OUTPUT) {
        if (input != nullptr && input->CallbackType == IncludeThreadCallback &&
                watchdog_id != 0 && input->IncludeThread.ThreadId == watchdog_id) {
            return FALSE;
        }
        return TRUE;
    }

    // Call with the DbgHelp lock held when it is free (MiniDumpWriteDump is DbgHelp too). Small: thread stacks,
    // registers and the module list, without the modules' data, so the game's 8 MB of RDRAM and
    // the pictures stay out of it. `thread_id`: the thread that faulted.
    void write_dump(EXCEPTION_POINTERS* info, DWORD thread_id) {
        if (dump_file[0] == 0) {
            return;
        }
        CreateDirectoryW(dump_folder, nullptr); // there already when the log is in it
        // Written under a temporary name and renamed when whole, so a dump cut off by the
        // watchdog never replaces the last good one.
        HANDLE file = CreateFileW(dump_temp, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            out("[crash] no minidump: the file could not be made (error %lu)\n", GetLastError());
            return;
        }
        MINIDUMP_EXCEPTION_INFORMATION exception{ thread_id, info, FALSE };
        const MINIDUMP_TYPE type = (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
        MINIDUMP_CALLBACK_INFORMATION callback{ dump_callback, nullptr };
        BOOL written = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type, &exception, nullptr, &callback);
        DWORD error = written ? 0 : GetLastError();
        CloseHandle(file);
        if (written && !MoveFileExW(dump_temp, dump_file, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            written = FALSE;
            error = GetLastError();
        }
        if (!written) {
            DeleteFileW(dump_temp);
            out("[crash] no minidump (error %lu)\n", error);
            return;
        }
        out("[crash] minidump written: logs\\southpark.dmp (kept on this PC; nothing is sent)\n");
    }

    // ---- stack printing (call with the DbgHelp lock held)
    void print_stack(HANDLE process, HANDLE thread, CONTEXT ctx, int max_frames, const char* prefix, bool numbered) {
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
            char number[16] = "";
            if (numbered) {
                _snprintf_s(number, sizeof(number), _TRUNCATE, "#%02d ", i);
            }
            // The file the code is in: a system or driver DLL has no names of its own ("Ordinal241").
            IMAGEHLP_MODULE64 module{};
            module.SizeOfStruct = sizeof(module);
            const char* const file_name = SymGetModuleInfo64(process, pc, &module) ? module.ModuleName : "?";
            if (SymFromAddr(process, pc, &disp, sym)) {
                IMAGEHLP_LINE64 line{};
                line.SizeOfStruct = sizeof(line);
                DWORD line_disp = 0;
                if (SymGetLineFromAddr64(process, pc, &line_disp, &line)) {
                    const char* file = line.FileName;
                    if (!numbered) {
                        const char* base = strrchr(line.FileName, '\\');
                        file = base ? base + 1 : line.FileName;
                    }
                    out("%s%s%s+0x%llX (%s:%lu)\n", prefix, number, sym->Name, disp, file, line.LineNumber);
                }
                else {
                    out("%s%s%s!%s+0x%llX\n", prefix, number, file_name, sym->Name, disp);
                }
            }
            else if (numbered) {
                out("%s%s%s %p\n", prefix, number, file_name, (void*)pc);
            }
        }
    }

    // Call with the DbgHelp lock held. Prints `header` and a stack, then frees the lock (and
    // clears the first-chance deadline, if asked) even if an exception unwinds through here.
    void locked_stack(const char* header, HANDLE thread, const CONTEXT* ctx, int max_frames,
            const char* prefix, bool numbered, bool first_chance) {
        __try {
            if (first_chance) {
                report_begin(first_chance_since);
            }
            out("%s", header);
            HANDLE process = GetCurrentProcess();
            sym_init(process);
            print_stack(process, thread, *ctx, max_frames, prefix, numbered);
        }
        __finally {
            // Deadline first: once the lock is free, the next report may arm its own.
            if (first_chance) {
                InterlockedExchange64(&first_chance_since, 0);
            }
            sym_unlock();
        }
    }

    // ---- the crash box
    // Set at start-up, read during a crash (no getenv then).
    bool crash_box_wanted = false;   // the settings allow it (install_crash_handler)
    bool log_in_folder = false;      // this run's log is in dump_folder (set_crash_dump_folder)
    wchar_t exe_path[MAX_PATH] = L"";
    wchar_t box_command[3 * MAX_PATH + 64] = L""; // static: a stack-overflow report has little stack

    // Starts "<exe> --crash-box <dump folder>" and lets it run on its own. Called once, by the
    // one thread that reports.
    void start_crash_box() {
        if (!crash_box_wanted || !log_in_folder || exe_path[0] == 0 || dump_folder[0] == 0) {
            return;
        }
        if (_snwprintf_s(box_command, _TRUNCATE, L"\"%s\" --crash-box \"%s\"", exe_path, dump_folder) < 0) {
            return;
        }
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (CreateProcessW(exe_path, box_command, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        }
    }

    // The report: exception, stack, minidump. `thread` and `thread_id`: the thread that faulted
    // (the stack-overflow writer reports for another thread).
    void report(EXCEPTION_POINTERS* info, HANDLE thread, DWORD thread_id) {
        report_begin(crash_since); // never ended: the process ends after this report
        const EXCEPTION_RECORD* rec = info->ExceptionRecord;
        HMODULE exe = GetModuleHandleW(nullptr);
        out("\n[crash] code %08lX at %p (exe base %p)%s\n", rec->ExceptionCode, rec->ExceptionAddress, (void*)exe,
            rec->ExceptionCode == EXCEPTION_STACK_OVERFLOW ? ": stack overflow" : "");
        if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2) {
            out("[crash] %s address %p\n",
                rec->ExceptionInformation[0] == 1 ? "write to" : "read of",
                (void*)rec->ExceptionInformation[1]);
            if (sp::rdram_base != nullptr) {
                // Offset from RDRAM. KSEG0 0x80000000 is offset 0; a kuseg address V is 0x80000000 + V.
                out("[crash] rdram offset 0x%llX\n",
                    (unsigned long long)(rec->ExceptionInformation[1] - (ULONG_PTR)sp::rdram_base));
            }
        }
        const SymLock got = sym_lock_for(3000);
        if (got == SymLock::Taken) {
            locked_stack("", thread, info->ContextRecord, 40, "[crash] ", true, false);
        }
        else {
            out("[crash] no stack: %s\n", sym_skip_reason(got));
        }
        // The dump after the stack, with the DbgHelp lock held: DbgHelp is not thread-safe, and a
        // dump written beside another thread's symbol lookup could hang until the watchdog ends
        // the process (exit 4: no dump and no crash box). If the lock stayed busy (3 s above, or
        // 3 s more here), there is no dump; the log line and the crash box still come.
        const SymLock dump_got = got == SymLock::Taken ? sym_lock_for(3000) : got;
        if (dump_got != SymLock::Taken) {
            out("[crash] no minidump: %s\n", sym_skip_reason(dump_got));
            return;
        }
        __try {
            write_dump(info, thread_id);
        }
        __finally {
            sym_unlock();
        }
    }

    // ---- the stack-overflow writer
    HANDLE overflow_request = nullptr;      // set by the faulting thread
    HANDLE overflow_done = nullptr;         // set by the writer when the report is done
    EXCEPTION_POINTERS* volatile overflow_info = nullptr;
    volatile DWORD overflow_thread = 0;
    volatile DWORD writer_id = 0;           // the writer thread: a fault there is inside a report

    DWORD WINAPI overflow_writer(LPVOID) {
        WaitForSingleObject(overflow_request, INFINITE);
        HANDLE thread = OpenThread(THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION | THREAD_SUSPEND_RESUME, FALSE, overflow_thread);
        report(overflow_info, thread != nullptr ? thread : GetCurrentThread(), overflow_thread);
        start_crash_box();
        if (thread != nullptr) {
            CloseHandle(thread);
        }
        SetEvent(overflow_done);
        return 0;
    }

    LONG WINAPI on_crash(EXCEPTION_POINTERS* info) {
        const LONG self = (LONG)GetCurrentThreadId();
        // A stack overflow: almost no stack is left here, so the writer thread does the report.
        // Nothing with a large frame runs on this thread before the wait.
        // A fault inside the writer's own report: end at once, as for any reporting thread.
        if (writer_id != 0 && (DWORD)self == writer_id) {
            return EXCEPTION_EXECUTE_HANDLER;
        }
        // The graphics device is lost and another thread is telling the player (as below; no
        // out() here: an overflowed thread has no room for its frame).
        if (info->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW && gpu_reporter != 0 && gpu_reporter != self) {
            Sleep(INFINITE);
        }
        // If the overflowed thread holds the heap or loader lock, the writer blocks on it: the
        // watchdog then ends the process at the report limit (exit code 4) with only the first
        // log line, no dump and no box. Bounded, never a hang.
        if (info->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW && overflow_request != nullptr &&
                InterlockedCompareExchange(&reporter, self, 0) == 0) {
            overflow_info = info;
            overflow_thread = (DWORD)self;
            SetEvent(overflow_request);
            WaitForSingleObject(overflow_done, (DWORD)report_limit_ms + 1000);
            return EXCEPTION_EXECUTE_HANDLER;
        }
        // The graphics device is lost and another thread is telling the player: a crash now comes
        // from that. Wait for it to end the process, or its message would vanish.
        const LONG telling = gpu_reporter;
        if (telling != 0 && telling != self) {
            out("[crash] code %08lX at %p, after the graphics device was lost\n",
                info->ExceptionRecord->ExceptionCode, info->ExceptionRecord->ExceptionAddress);
            Sleep(INFINITE);
        }
        const LONG prev = InterlockedCompareExchange(&reporter, self, 0);
        if (prev != 0) {
            // A second crashing thread: returning now would end the process in the middle of
            // the first thread's report. Wait: the first thread ends the process when its report
            // is done, or the watchdog ends it at the report's deadline. The extra second only
            // matters if the watchdog thread could not be made. A fault inside the report itself
            // (same thread) ends the process at once.
            if (prev != self) {
                Sleep((DWORD)report_limit_ms + 1000);
            }
            return EXCEPTION_EXECUTE_HANDLER;
        }
        report(info, GetCurrentThread(), (DWORD)self);
        start_crash_box();
        return EXCEPTION_EXECUTE_HANDLER;
    }

    // Print the stack of every thread, after SP_DUMP_AT seconds. Each thread is stopped only
    // to read its registers, then resumed before anything is printed: a stopped thread that
    // holds a lock (heap, loader, CRT) cannot block the dump.
    DWORD WINAPI dump_thread(LPVOID param) {
        Sleep((DWORD)(uintptr_t)param * 1000);
        DWORD self = GetCurrentThreadId();
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE) {
            return 0;
        }
        THREADENTRY32 te{};
        te.dwSize = sizeof(te);
        out("\n[dump] thread stacks\n");
        for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
            if (te.th32OwnerProcessID != GetCurrentProcessId() || te.th32ThreadID == self) {
                continue;
            }
            HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
            if (thread == nullptr) {
                continue;
            }
            CONTEXT ctx{};
            ctx.ContextFlags = CONTEXT_FULL;
            bool have_ctx = false;
            if (SuspendThread(thread) != (DWORD)-1) {
                have_ctx = GetThreadContext(thread, &ctx) != FALSE;
                ResumeThread(thread);
            }
            if (have_ctx) {
                char header[256];
                PWSTR name = nullptr;
                GetThreadDescription(thread, &name);
                _snprintf_s(header, sizeof(header), _TRUNCATE, "[dump] thread %lu %ls\n", te.th32ThreadID, name ? name : L"");
                if (name) {
                    LocalFree(name);
                }
                // The lock is taken per thread, so a crash meanwhile is not kept waiting long.
                const SymLock got = sym_lock_for(3000);
                if (got == SymLock::Taken) {
                    // The thread runs again: frames past its current depth may be stale. Reads go
                    // through ReadProcessMemory, so a changed stack gives wrong frames, not a fault.
                    locked_stack(header, thread, &ctx, 14, "    ", false, false);
                }
                else {
                    out("[dump] thread %lu: no stack: %s\n", te.th32ThreadID, sym_skip_reason(got));
                }
            }
            CloseHandle(thread);
            Sleep(10); // a crash waiting for the lock (it checks every 5 ms) gets it between threads
        }
        CloseHandle(snap);
        sp::dump_debug_ring();
        return 0;
    }

    // First-chance report. Catches what the unhandled filter never sees: C++
    // exceptions that end in std::terminate. (Fail-fast skips all handlers.)
    LONG WINAPI on_first_chance(EXCEPTION_POINTERS* info) {
        DWORD code = info->ExceptionRecord->ExceptionCode;
        // Thread naming and debugger output use exceptions: ignore them.
        if (code == 0x406D1388 || code == 0x40010006 || code == 0x4001000A || (code & 0xF0000000) != 0xC0000000 && code != 0xE06D7363) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        // A stack overflow leaves this thread no room for a stack walk: on_crash hands it to the
        // writer thread.
        if (code == EXCEPTION_STACK_OVERFLOW) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        // A fault inside the crash report itself: leave it to the unhandled filter.
        if (reporter == (LONG)GetCurrentThreadId() || (writer_id != 0 && GetCurrentThreadId() == writer_id)) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        char header[128]; // formatted before the lock: nothing that can fault runs between lock and __try
        _snprintf_s(header, sizeof(header), _TRUNCATE, "\n[first-chance] code %08lX at %p\n", code, info->ExceptionRecord->ExceptionAddress);
        // Never wait here: a thread that finds the lock taken (or faults while holding it)
        // skips its report. Only reports that ran count toward the limit of 3.
        if (sym_try_lock() != SymLock::Taken) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        static int reports = 0; // only changed with the lock held
        if (++reports > 3) {
            sym_unlock();
            return EXCEPTION_CONTINUE_SEARCH;
        }
        locked_stack(header, GetCurrentThread(), info->ContextRecord, 16, "    ", false, true); // arms the deadline, frees the lock
        return EXCEPTION_CONTINUE_SEARCH;
    }

    // SP_CRASH_AT test threads.
    DWORD WINAPI crash_test_write(LPVOID param) {
        Sleep((DWORD)(uintptr_t)param);
        *(volatile int*)nullptr = 1;
        return 0;
    }

    // Recursion the optimiser cannot turn into a loop: each frame keeps 4 KB live.
    int overflow_depth(int depth) {
        volatile char frame[4096];
        frame[depth & 4095] = (char)depth;
        return overflow_depth(depth + 1) + frame[(depth * 7) & 4095];
    }

    DWORD WINAPI crash_test_overflow(LPVOID param) {
        Sleep((DWORD)(uintptr_t)param);
        return (DWORD)overflow_depth(0);
    }

    void on_exit_report() {
        fprintf(stderr, "[sp] process exiting through exit()\n");
    }
}

void sp::set_crash_dump_folder(const std::filesystem::path& folder, bool log_here) {
    log_in_folder = log_here;
    // Backslashes only: the crash box shows the folder and opens it.
    std::error_code error;
    std::filesystem::path base = std::filesystem::absolute(folder, error);
    if (error) {
        base = folder;
    }
    base.make_preferred();
    const std::wstring dir = base.wstring();
    const std::wstring file = (base / L"southpark.dmp").wstring();
    const std::wstring temp = (base / L"southpark.dmp.tmp").wstring();
    if (temp.size() >= MAX_PATH) {
        return; // no dump rather than a cut path
    }
    // The last run's dump moves to southpark.prev.dmp, as its log moves to southpark.prev.log.
    const std::wstring prev = (base / L"southpark.prev.dmp").wstring();
    if (GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES) {
        MoveFileExW(file.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    wcscpy_s(dump_folder, dir.c_str());
    wcscpy_s(dump_file, file.c_str());
    wcscpy_s(dump_temp, temp.c_str());
}

void sp::install_crash_handler() {
    report_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (report_event != nullptr) {
        DWORD id = 0;
        HANDLE watchdog = CreateThread(nullptr, 64 * 1024, watchdog_thread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, &id);
        if (watchdog != nullptr) {
            watchdog_id = id;
            SetThreadDescription(watchdog, L"crash report watchdog");
            CloseHandle(watchdog);
        }
    }
    // The stack-overflow writer: 1 MB reserved (committed as used), for DbgHelp and the dump.
    overflow_request = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    overflow_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (overflow_request != nullptr && overflow_done != nullptr) {
        DWORD id = 0;
        HANDLE writer = CreateThread(nullptr, 1024 * 1024, overflow_writer, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, &id);
        if (writer != nullptr) {
            writer_id = id;
            SetThreadDescription(writer, L"stack overflow report");
            CloseHandle(writer);
        }
        else {
            overflow_request = nullptr; // the crashing thread then reports itself, as before
        }
    }
    // No box under RecompLauncher (its own message), with SP_NOCRASHBOX, or in a scripted run
    // (SP_NOACTIVATE, SP_NOPAD), unless SP_CRASHBOX_TEST sends its text to a file.
    const bool box_test = std::getenv("SP_CRASHBOX_TEST") != nullptr;
    crash_box_wanted = std::getenv("RECOMPLAUNCHER") == nullptr && std::getenv("SP_NOCRASHBOX") == nullptr &&
        (box_test || (std::getenv("SP_NOACTIVATE") == nullptr && std::getenv("SP_NOPAD") == nullptr));
    const DWORD length = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        exe_path[0] = 0;
    }
    else {
        wcscpy_s(exe_folder, exe_path);
        wchar_t* slash = wcsrchr(exe_folder, L'\\');
        if (slash != nullptr) {
            *slash = 0;
            // A search path replaces DbgHelp's default one: keep _NT_SYMBOL_PATH after ours.
            // Too long to fit: left out (wcscat_s would abort the program, not fail).
            const wchar_t* more = _wgetenv(L"_NT_SYMBOL_PATH");
            if (more != nullptr && wcslen(exe_folder) + 1 + wcslen(more) < MAX_PATH) {
                wcscat_s(exe_folder, L";");
                wcscat_s(exe_folder, more);
            }
        }
        else {
            exe_folder[0] = 0;
        }
    }
    SetUnhandledExceptionFilter(on_crash);
    AddVectoredExceptionHandler(1, on_first_chance);
    atexit(on_exit_report);
    if (const char* env = std::getenv("SP_DUMP_AT")) {
        CreateThread(nullptr, 0, dump_thread, (LPVOID)(uintptr_t)std::atoi(env), 0, nullptr);
    }
    // SP_CRASH_AT=ms (test only): a write to address 0 after that long, to check the report and
    // the dump; SP_CRASH_AT=ms,overflow: a stack overflow instead.
    if (const char* env = std::getenv("SP_CRASH_AT")) {
        const uintptr_t ms = (uintptr_t)std::atoi(env);
        const bool overflow = std::strstr(env, "overflow") != nullptr;
        CreateThread(nullptr, 0, overflow ? crash_test_overflow : crash_test_write, (LPVOID)ms, 0, nullptr);
    }
}

// The crash box process: a message box with the folder, and the folder opened on Yes.
bool sp::crash_box_main(int argc, char** argv) {
    if (argc < 2 || std::strcmp(argv[1], "--crash-box") != 0) {
        return false;
    }
    // The folder from the wide command line: argv is in the ANSI code page.
    int count = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
    const wchar_t* folder = wide != nullptr && count >= 3 ? wide[2] : L"";
    wchar_t text[2 * MAX_PATH + 512];
    _snwprintf_s(text, _TRUNCATE,
        L"The game stopped because of an error.\n\n"
        L"The log (southpark.log) is in:\n%s\n"
        L"with a crash file (southpark.dmp) if one could be written.\n\n"
        L"They stay on this PC; nothing is sent anywhere. To report the crash, open an issue on "
        L"the game's GitHub page and attach southpark.log. Send southpark.dmp only when asked: "
        L"it can show your Windows user name.\n\n"
        L"Open the folder now?", folder);
    // SP_CRASHBOX_TEST=<file> (test only): the text goes to that file (UTF-8) instead of a box,
    // so a scripted crash test puts no window on the screen.
    if (const wchar_t* test = _wgetenv(L"SP_CRASHBOX_TEST")) {
        FILE* file = _wfopen(test, L"wb");
        if (file != nullptr) {
            const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
            if (size > 1) {
                char* utf8 = new char[size];
                WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, size, nullptr, nullptr);
                std::fwrite(utf8, 1, (size_t)size - 1, file);
                delete[] utf8;
            }
            std::fclose(file);
        }
    }
    else if (MessageBoxW(nullptr, text, sp::program_title_wide, MB_YESNO | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND) == IDYES &&
            folder[0] != 0 && GetFileAttributesW(folder) != INVALID_FILE_ATTRIBUTES &&
            (GetFileAttributesW(folder) & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        // A folder only: "open" on a file would run it.
        // ShellExecute may hand off to shell extensions: COM first, as its documentation asks.
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ShellExecuteW(nullptr, L"open", folder, nullptr, nullptr, SW_SHOWNORMAL);
        if (SUCCEEDED(com)) {
            CoUninitialize();
        }
    }
    if (wide != nullptr) {
        LocalFree(wide);
    }
    return true;
}

// Seconds since this process started.
static ULONGLONG process_seconds() {
    FILETIME start, end, kernel, user, now;
    if (!GetProcessTimes(GetCurrentProcess(), &start, &end, &kernel, &user)) {
        return 0;
    }
    GetSystemTimeAsFileTime(&now);
    auto ticks = [](const FILETIME& time) { return ((ULONGLONG)time.dwHighDateTime << 32) | time.dwLowDateTime; };
    return (ticks(now) - ticks(start)) / 10000000;
}

void sp::limit_exit() {
    // 15 s: longer than all waits of a normal exit (main.cpp: 2 s and 7 s). Settings are saved before the quit, and the
    // game, which writes the Controller Pak block by block in place, has stopped long before.
    std::thread{[] {
        Sleep(15000);
        if (gpu_reporter != 0 || reporter != 0) {
            return;   // a report is on its way or on screen: it ends the process itself
        }
        // From another thread: stderr itself may be stuck (a stalled disk).
        std::thread{[] { fprintf(stderr, "[sp] the exit did not finish in 15 s; the process ends here\n"); }}.detach();
        Sleep(1000);
        if (gpu_reporter == 0 && reporter == 0) {
            TerminateProcess(GetCurrentProcess(), 0);
        }
    }}.detach();
}

void sp::gpu_lost(const char* where, uint32_t code, uint32_t reason) {
    // Several threads find out at about the same time: the first one reports and ends the
    // process. The rest wait here, so none goes on with a null buffer and crashes first.
    if (InterlockedCompareExchange(&gpu_reporter, (LONG)GetCurrentThreadId(), 0) != 0) {
        Sleep(INFINITE);
    }
    report_begin(gpu_since);
    out("[gpu] graphics device lost: %s failed with 0x%08X, device removed reason 0x%08X%s\n", where, code, reason,
        reason == 0x887A0005 ? " (removed)" : reason == 0x887A0006 ? " (hung)" : reason == 0x887A0007 ? " (reset)"
        : reason == 0x887A0020 ? " (driver internal error)" : reason == 0x887A0001 ? " (invalid call)" : reason == 0 ? " (not removed, or not known)" : "");
    // Where the game was: "after the intro" and the like.
    if (sp::rdram_base != nullptr) {
        uint32_t mode, episode, stage;
        std::memcpy(&mode, sp::rdram_base + sp::ram::mode, 4);
        std::memcpy(&episode, sp::rdram_base + sp::ram::episode, 4);
        std::memcpy(&stage, sp::rdram_base + sp::ram::stage, 4);
        out("[gpu] %llu s after the start, game mode %u, level %u-%u, %u game frames\n",
            (unsigned long long)process_seconds(), mode, episode, stage, sp::gfx_tasks.load());
    }
    if (dump_folder[0] != 0) {
        wchar_t path[MAX_PATH + 32];
        _snwprintf_s(path, _TRUNCATE, L"%s\\%s", dump_folder, sp::gpu_lost_file);
        CreateDirectoryW(dump_folder, nullptr); // there already when the log is in it
        const HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            static const char text[] = "The graphics card stopped in the last run. The next run writes more about it to southpark.log.\r\n";
            DWORD written = 0;
            WriteFile(file, text, sizeof text - 1, &written, nullptr);
            CloseHandle(file);
        }
    }
    sp::gpu_log_last_steps();   // last: it asks the driver, which may hang (the report's time limit still runs)
    InterlockedExchange64(&gpu_since, 0); // the message box may stay up as long as the player likes
    // RecompLauncher shows its own message for the exit code; a box would block it.
    if (std::getenv("RECOMPLAUNCHER") == nullptr) {
        ClipCursor(nullptr); // mouse play may hold it
        MessageBoxW(nullptr, L"The graphics driver stopped working or ran out of memory, so the game has to close.\n\n"
            L"Start the game again. If it keeps happening, update your graphics driver.\n"
            L"Your saves are kept, unless the game was saving just then.",
            sp::program_title_wide, MB_OK | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
    }
    TerminateProcess(GetCurrentProcess(), (UINT)gpu_lost_exit_code);
    Sleep(INFINITE);
    std::abort(); // not reached
}
#else
#include <cstdio>
#include <cstdlib>
#include <thread>
#include "sp_game.h"
#include "sp_posix.h"
void sp::install_crash_handler() {}
void sp::limit_exit() { // the same limit as on Windows
    std::thread{[] {
        Sleep(15000);
        // From another thread: stderr itself may be stuck.
        std::thread{[] { fprintf(stderr, "[sp] the exit did not finish in 15 s; the process ends here\n"); }}.detach();
        Sleep(1000);
        std::_Exit(0);
    }}.detach();
}
void sp::set_crash_dump_folder(const std::filesystem::path&, bool) {}
bool sp::crash_box_main(int, char**) { return false; }
void sp::gpu_lost(const char* where, uint32_t code, uint32_t reason) {
    fprintf(stderr, "[gpu] graphics device lost: %s failed with 0x%08X, reason 0x%08X\n", where, code, reason);
    std::_Exit(gpu_lost_exit_code);
}
#endif
