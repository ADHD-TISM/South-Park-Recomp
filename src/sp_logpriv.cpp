// The log without the player's user name (ported from Dave Mirra Freestyle's runtime/logpriv.c,
// itself from Dave Mirra BMX 2). The user's profile folder (%USERPROFILE%, e.g. C:\Users\<name>,
// with either slash, any ASCII case, in UTF-8 and ANSI, and in its short 8.3 form) is written as "%USERPROFILE%";
// the game's data folder (sp::log_private_data) the same way as "%DATA%". The longer match wins.
// The log lines that print a path pass it through sp::log_path; the menu's Copy log runs
// sp::log_redact over all the text it copies, so any other line is covered there too. The folder
// is read once at start (sp::log_private_init, first thing in main); until then nothing is replaced.
#include "sp_logpriv.h"

#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <Windows.h>
#else
#include <pwd.h>
#include <unistd.h>
#endif

namespace {
    constexpr int max_patterns = 8;
    char patterns[max_patterns][600];
    size_t pattern_len[max_patterns];
    const char* pattern_tag[max_patterns];
    int pattern_count = 0;

    bool is_sep(char c) {
#ifdef _WIN32
        return c == '\\' || c == '/';
#else
        return c == '/';
#endif
    }

    void add_pattern(const char* raw, const char* tag) {
        char p[600];
        size_t m = 0; // separator runs collapsed: same() treats a run as one
        size_t i = 0;
        for (; raw[i] && m + 1 < sizeof p; i++) {
            if (!(is_sep(raw[i]) && m && is_sep(p[m - 1]))) p[m++] = raw[i];
        }
        if (raw[i]) return; // too long to hold whole: a cut prefix would name a parent folder
        p[m] = 0;
        size_t n = m;
        while (n > 1 && is_sep(p[n - 1])) n--; // no trailing slash
        // A folder name after a separator is needed: "C:\" (a whole drive) would match every path.
        size_t k = n;
        while (k > 0 && !is_sep(p[k - 1])) k--;
        if (k == 0 || k == n || n >= sizeof patterns[0] || pattern_count >= max_patterns) return;
        for (int j = 0; j < pattern_count; j++) {
            if (pattern_len[j] == n && std::memcmp(patterns[j], p, n) == 0) return;
        }
        std::memcpy(patterns[pattern_count], p, n);
        patterns[pattern_count][n] = 0;
        pattern_len[pattern_count] = n;
        pattern_tag[pattern_count] = tag;
        pattern_count++;
    }

    // How many characters of s pattern i covers, or 0 if s does not start with it. Never reads
    // past the end of s. A separator in the pattern matches a run of separators in s; either
    // slash matches either slash, and ASCII letters match in either case.
    size_t same(const char* s, int i) {
        size_t j = 0;
        for (size_t k = 0; k < pattern_len[i]; k++) {
            char a = s[j], b = patterns[i][k];
            if (!a) return 0;
            if (is_sep(b)) {
                if (!is_sep(a)) return 0;
                while (is_sep(s[j])) j++;
                continue;
            }
#ifdef _WIN32
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
#endif
            if (a != b) return 0;
            j++;
        }
        return j;
    }

    bool ends_name(char c) {
        // The folder itself or a path under it. A space and a full stop end it too, so a
        // sentence never leaks the name ("C:\Users\alice backup" reads "%USERPROFILE% backup").
        return c == 0 || is_sep(c) || c == '"' || c == '\'' || c == ')' || c == ' ' || c == '.' || c == '\n' ||
            c == '\r' || c == ',' || c == ';' || c == ':' || c == '\t' || c == ']' || c == '>';
    }

#ifdef _WIN32
    void add_folder(const wchar_t* wide, const char* tag) {
        auto add_as = [tag](const wchar_t* folder, UINT code_page) {
            char text[600];
            BOOL lossy = FALSE;
            const int len = WideCharToMultiByte(code_page, 0, folder, -1, text, (int)sizeof text, nullptr,
                code_page == CP_UTF8 ? nullptr : &lossy);
            // A name the ANSI code page cannot hold comes out with '?': no pattern, or it would match
            // other folders.
            if (len > 0 && !lossy) add_pattern(text, tag);
        };
        add_as(wide, CP_UTF8);
        add_as(wide, CP_ACP);
        wchar_t short_form[600];
        DWORD m = GetShortPathNameW(wide, short_form, 600);
        if (m != 0 && m < 600) add_as(short_form, CP_UTF8);
    }
#else
    // As given and with its links followed (a home folder is a link on some systems).
    void add_folder(const std::filesystem::path& folder, const char* tag) {
        add_pattern(folder.c_str(), tag);
        std::error_code ec;
        const std::filesystem::path real = std::filesystem::weakly_canonical(folder, ec);
        if (!ec) add_pattern(real.c_str(), tag);
    }
#endif
}

void sp::log_private_init() {
#ifdef _WIN32
    // Read as UTF-16: a name such as "José" has different bytes in UTF-8 (path_text, u8string)
    // and in the ANSI code page (path::string()). Patterns: the
    // long form in UTF-8 and in ANSI, and the short 8.3 form (C:\Users\LONGNA~1) in UTF-8.
    wchar_t wide[600];
    DWORD n = GetEnvironmentVariableW(L"USERPROFILE", wide, 600);
    if (n == 0 || n >= 600) return;
    add_folder(wide, "%USERPROFILE%");
#else
    const char* home = std::getenv("HOME");
    if (home == nullptr || *home == 0) {
        const passwd* user = getpwuid(getuid());
        home = user != nullptr ? user->pw_dir : nullptr;
    }
    if (home != nullptr && *home != 0) add_folder(home, "~");
#endif
}

void sp::log_private_data(const std::filesystem::path& folder) {
#ifdef _WIN32
    // The full path: a relative --data would match far too much.
    wchar_t full[600];
    const DWORD n = GetFullPathNameW(folder.c_str(), 600, full, nullptr);
    if (n == 0 || n >= 600) return;
    add_folder(full, "%DATA%");
#else
    add_folder(folder, "%DATA%"); // main made it absolute
#endif
}


std::string sp::log_redact(const std::string& text) {
    if (pattern_count == 0) return text;
    std::string out;
    out.reserve(text.size());
    const char* in = text.c_str();
    const char* const end = in + text.size();
    char prev = 0; // the character before *in
    while (in < end) {
        size_t used = 0;
        const char* tag = "";
        for (int i = 0; i < pattern_count; i++) { // the longest folder that matches
            if (is_sep(patterns[i][0]) && is_sep(prev)) continue; // inside a separator run
            size_t n = same(in, i);
            if (n != 0 && ends_name(in[n]) && n > used) {
                used = n;
                tag = pattern_tag[i];
            }
        }
        if (used != 0) {
            out += tag;
            in += used;
            prev = 0;
        }
        else {
            prev = *in;
            out += *in++;
        }
    }
    return out;
}

std::string sp::log_path(const std::string& path) {
    return log_redact(path);
}
