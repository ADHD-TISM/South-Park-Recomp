#ifndef SP_LOGPRIV_H
#define SP_LOGPRIV_H

#include <string>

// The user's profile folder written as %USERPROFILE% in the log (see sp_logpriv.cpp).
namespace sp {
    // Reads the profile folder once. Call first thing in main, before any thread logs.
    void log_private_init();
    // `text` with the profile folder (and its 8.3 form) replaced by %USERPROFILE%.
    std::string log_redact(const std::string& text);
    // A path for a log line, the profile folder replaced (the same as log_redact).
    std::string log_path(const std::string& path);
}

#endif
