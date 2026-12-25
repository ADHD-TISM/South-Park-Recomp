#ifndef SP_LOGPRIV_H
#define SP_LOGPRIV_H

#include <filesystem>
#include <string>

// The user's profile folder written as %USERPROFILE%, and the data folder as %DATA%, in the log
// (see sp_logpriv.cpp). On Linux the home folder is written as ~.
namespace sp {
    // Reads the profile folder once. Call first thing in main, before any thread logs.
    void log_private_init();
    // The game's data folder is written as %DATA% too (it can be outside the profile folder).
    // Call once, as soon as the folder is known, still before other threads log.
    void log_private_data(const std::filesystem::path& folder);
    // `text` with the profile folder (and its 8.3 form) replaced by %USERPROFILE%, and the data folder by %DATA%.
    std::string log_redact(const std::string& text);
    // A path for a log line, the profile and data folders replaced (the same as log_redact).
    std::string log_path(const std::string& path);
}

#endif
