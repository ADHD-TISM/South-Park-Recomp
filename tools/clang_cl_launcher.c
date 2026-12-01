/* clang-cl.exe for this project.
 * The toolchain in C:/RecompDev/Toolchain has no clang-cl. N64ModernRuntime needs a
 * clang front end, and RT64 needs the MSVC ABI. This forwards to the toolchain's
 * clang in cl driver mode, targeting MSVC. Build: see build.bat. */
#include <windows.h>
#include <wchar.h>
#include <stdlib.h>

int wmain(void) {
    const wchar_t *prefix = L"\"C:/RecompDev/Toolchain/bin/clang-22.exe\" --driver-mode=cl --target=x86_64-pc-windows-msvc";
    wchar_t *cmd = GetCommandLineW();
    /* skip argv[0] */
    if (*cmd == L'"') {
        cmd++;
        while (*cmd && *cmd != L'"') cmd++;
        if (*cmd) cmd++;
    } else {
        while (*cmd && *cmd != L' ' && *cmd != L'\t') cmd++;
    }
    size_t n = wcslen(prefix) + wcslen(cmd) + 2;
    wchar_t *full = (wchar_t *)malloc(n * sizeof(wchar_t));
    wcscpy(full, prefix);
    wcscat(full, cmd);
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(NULL, full, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) return 127;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    return (int)code;
}
