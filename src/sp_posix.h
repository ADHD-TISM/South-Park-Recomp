#ifndef SP_POSIX_H
#define SP_POSIX_H

// The few Windows calls the game uses in several files, for Linux.
#ifndef _WIN32

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <system_error>
#include <thread>

#include <fcntl.h>
#include <unistd.h>

using DWORD = unsigned long;

inline uint64_t GetTickCount64() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline uint32_t GetTickCount() { return (uint32_t)GetTickCount64(); }
inline void Sleep(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
inline int GetCurrentProcessId() { return (int)getpid(); }
inline int _fseeki64(FILE* file, long long offset, int origin) { return fseeko(file, (off_t)offset, origin); }
inline long long _ftelli64(FILE* file) { return (long long)ftello(file); }

namespace sp {
    // Puts a rename in `folder` on the disk, so a power cut cannot undo it. Best effort.
    inline void sync_folder(const std::filesystem::path& folder) {
        const int fd = open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd >= 0) {
            fsync(fd);
            close(fd);
        }
    }

    // Renames `from` to `to` only if `to` is not there; 0 or an errno value (EEXIST: it is there).
    inline int rename_new(const std::filesystem::path& from, const std::filesystem::path& to) {
        if (renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0) {
            sync_folder(to.parent_path());
            return 0;
        }
        if (errno != EINVAL && errno != ENOSYS) {
            return errno;
        }
        // A file system without that flag: a second name, then the first one goes.
        if (link(from.c_str(), to.c_str()) != 0) {
            return errno;
        }
        if (unlink(from.c_str()) != 0) {
            const int code = errno;
            unlink(to.c_str());
            return code;
        }
        sync_folder(to.parent_path());
        return 0;
    }
}

#endif
#endif
