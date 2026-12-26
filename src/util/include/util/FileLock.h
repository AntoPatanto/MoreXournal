/*
 * MoreXournal
 *
 * Tells other processes that a file is in use
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>   // for intptr_t
#include <optional>  // for optional

#include "filesystem.h"  // for path

namespace xoj::util {

/**
 * An exclusive lock on an existing file. The system releases it when this process ends, no matter how. Other programs
 * can still read, replace and delete the file: only those that also ask for the lock notice it.
 */
class FileLock final {
public:
    FileLock() = default;
    FileLock(const FileLock&) = delete;
    FileLock(FileLock&& other) noexcept;
    FileLock& operator=(const FileLock&) = delete;
    FileLock& operator=(FileLock&& other) noexcept;
    ~FileLock();

    /**
     * Does not wait.
     * @return nullopt if somebody else has the lock, or if the file does not exist (any more). If the file system has
     * no locks, the result holds nothing, but is not nullopt.
     */
    static std::optional<FileLock> tryLock(const fs::path& file);

    void release();

private:
    static constexpr std::intptr_t NONE = -1;
    std::intptr_t handle = NONE;  ///< a file descriptor, or a HANDLE on Windows
};

}  // namespace xoj::util
