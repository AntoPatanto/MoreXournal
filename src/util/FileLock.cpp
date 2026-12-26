#include "util/FileLock.h"

#include <utility>  // for exchange

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>  // for errno

#include <fcntl.h>     // for open
#include <sys/file.h>  // for flock
#include <sys/stat.h>  // for fstat
#include <unistd.h>    // for close
#endif

using namespace xoj::util;

FileLock::FileLock(FileLock&& other) noexcept: handle(std::exchange(other.handle, NONE)) {}

FileLock& FileLock::operator=(FileLock&& other) noexcept {
    if (this != &other) {
        release();
        this->handle = std::exchange(other.handle, NONE);
    }
    return *this;
}

FileLock::~FileLock() { release(); }

#ifdef _WIN32
std::optional<FileLock> FileLock::tryLock(const fs::path& file) {
    // Everything is shared, so that this process and others can still read, rename and delete the file
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        // Access is denied to a file that was deleted while somebody still has it open
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_ACCESS_DENIED) {
            return std::nullopt;
        }
        return FileLock{};
    }
    // Nobody else can read a locked range, so lock a byte that is far behind the end of the file
    OVERLAPPED range{};
    range.OffsetHigh = 0x40000000;
    if (!LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &range)) {
        const DWORD error = GetLastError();
        CloseHandle(h);
        if (error == ERROR_LOCK_VIOLATION || error == ERROR_IO_PENDING) {
            return std::nullopt;
        }
        return FileLock{};
    }
    FileLock lock;
    lock.handle = reinterpret_cast<std::intptr_t>(h);
    return lock;
}

void FileLock::release() {
    if (this->handle != NONE) {
        CloseHandle(reinterpret_cast<HANDLE>(std::exchange(this->handle, NONE)));
    }
}
#else
std::optional<FileLock> FileLock::tryLock(const fs::path& file) {
    FileLock lock;
    const int fd = open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd == -1) {
        return errno == ENOENT ? std::nullopt : std::optional(std::move(lock));
    }
    lock.handle = fd;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK) {
        return std::nullopt;
    }
    // The previous owner may have deleted the file just before it released the lock
    struct stat st{};
    if (fstat(fd, &st) == 0 && st.st_nlink == 0) {
        return std::nullopt;
    }
    return lock;
}

void FileLock::release() {
    if (this->handle != NONE) {
        close(static_cast<int>(std::exchange(this->handle, NONE)));
    }
}
#endif
