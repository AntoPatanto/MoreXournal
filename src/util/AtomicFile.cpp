#include "util/AtomicFile.h"

#include <array>         // for array
#include <cerrno>        // for errno
#include <chrono>        // for abs, seconds
#include <cstdio>        // for snprintf
#include <system_error>  // for error_code, generic_category
#include <utility>       // for move

#include <fcntl.h>        // for O_RDWR
#include <glib.h>         // for g_random_int, g_warning
#include <glib/gstdio.h>  // for g_open, g_close

#ifdef _WIN32
#include <io.h>  // for _commit
#else
#include <sys/stat.h>  // for stat
#include <unistd.h>    // for chown, fsync
#endif

#include "util/PathUtil.h"     // for toGFilename
#include "util/StringUtils.h"  // for char_cast

using namespace xoj::util;

std::optional<FileStamp> FileStamp::of(const fs::path& path) {
    std::error_code ec;
    const auto mtime = fs::last_write_time(path, ec);
    if (ec) {
        return std::nullopt;
    }
    const auto size = fs::file_size(path, ec);
    if (ec) {
        return std::nullopt;
    }
    return FileStamp{mtime, size};
}

bool FileStamp::operator==(const FileStamp& other) const {
    // Some file systems (FAT, network shares) round the time once the file has left the cache, by up to 2 seconds
    return size == other.size && std::chrono::abs(mtime - other.mtime) <= std::chrono::seconds(2);
}

/// Like fs::canonical(), but only for the last component, and the file at the end does not need to exist
static fs::path followSymlinks(fs::path path) {
    constexpr int MAX_LINKS = 40;  // same limit as Linux
    std::error_code ec;
    for (int i = 0; i < MAX_LINKS && fs::is_symlink(path, ec); ++i) {
        const auto linkTarget = fs::read_symlink(path);
        path = linkTarget.is_absolute() ? linkTarget : path.parent_path() / linkTarget;
    }
    return path;
}

static constexpr auto OWNER_READ_WRITE = fs::perms::owner_read | fs::perms::owner_write;

static fs::path makeTempPath(const fs::path& target) {
    // Not derived from the name of the target, which may already have the maximal length
    std::array<char, 40> name{};
    std::snprintf(name.data(), name.size(), ".morexournal-%08x%08x.tmp", static_cast<unsigned int>(g_random_int()),
                  static_cast<unsigned int>(g_random_int()));
    return target.parent_path() / name.data();
}

static void flushToDisk(const fs::path& path) {
#ifdef _WIN32
    const int fd = g_open(Util::toGFilename(path).c_str(), O_RDWR | O_BINARY, 0);
    const bool failed = fd == -1 || _commit(fd) != 0;
#else
    const int fd = ::open(path.c_str(), O_RDWR);
    // EINVAL, ENOTSUP: this file system cannot do it
    const bool failed = fd == -1 || (fsync(fd) != 0 && errno != EINVAL && errno != ENOTSUP);
#endif
    const auto error = errno;
    if (fd != -1) {
        g_close(fd, nullptr);
    }
    if (failed) {
        throw fs::filesystem_error("Could not write to disk", path, std::error_code(error, std::generic_category()));
    }
}

AtomicFile::AtomicFile(const fs::path& path): target(followSymlinks(path)) {
    const auto status = fs::status(this->target);
    if (fs::exists(status) && !fs::is_regular_file(status)) {
        // A pipe or a device cannot be replaced, only written to
        this->tempPath = this->target;
        return;
    }

    this->tempPath = makeTempPath(this->target);
    // Created empty, so that a private file is already protected when its content arrives. Until it has the permissions
    // of the old file, nobody else may open it.
    const int fd = g_open(Util::toGFilename(this->tempPath).c_str(), O_WRONLY | O_CREAT | O_EXCL,
                          fs::exists(status) ? 0600 : 0666);
    if (fd == -1) {
        const auto error = errno;
        throw fs::filesystem_error("Could not create file", this->tempPath,
                                   std::error_code(error, std::generic_category()));
    }
    g_close(fd, nullptr);
    if (fs::exists(status)) {
        this->permissions = status.permissions();
        std::error_code ec;
#ifndef _WIN32
        struct stat st{};
        if (::stat(this->target.c_str(), &st) == 0 &&
            chown(this->tempPath.c_str(), static_cast<uid_t>(-1), st.st_gid) != 0) {
            g_debug("Could not keep the group of %s", this->target.c_str());
        }
#endif
        fs::permissions(this->tempPath, *this->permissions | OWNER_READ_WRITE, ec);
        if (ec) {
            // Some file systems have no permissions
            g_warning("Could not copy the permissions of %s: %s", char_cast(this->target.u8string().c_str()),
                      ec.message().c_str());
        }
    }
}

AtomicFile::~AtomicFile() {
    if (!this->tempPath.empty() && this->tempPath != this->target) {
        std::error_code ec;
        fs::remove(this->tempPath, ec);
    }
}

void AtomicFile::replaceTarget() {
    std::error_code ec;
    fs::rename(this->tempPath, this->target, ec);
    if (!ec) {
        return;
    }
    if (!fs::is_regular_file(this->target)) {
        throw fs::filesystem_error("Could not rename file", this->tempPath, this->target, ec);
    }

    // Some file systems cannot rename over an existing file. Keep the old one as a backup until the new one is there.
    g_warning("Could not replace %s in one step: %s", char_cast(this->target.u8string().c_str()), ec.message().c_str());
    auto backup = fs::path(this->target) += "~";
    while (fs::exists(fs::symlink_status(backup))) {
        backup += "~";  // that one belongs to somebody else
    }
    fs::rename(this->target, backup);
    fs::rename(this->tempPath, this->target, ec);
    if (ec) {
        std::error_code restoreError;
        fs::rename(backup, this->target, restoreError);
        if (restoreError) {
            throw TargetLostError("Could not rename file, the old one is now the second path", this->target, backup,
                                  ec);
        }
        throw fs::filesystem_error("Could not rename file", this->tempPath, this->target, ec);
    }
    fs::permissions(backup, fs::perms::owner_write, fs::perm_options::add, ec);  // or Windows does not delete it
    if (!fs::remove(backup, ec)) {
        g_warning("Could not delete backup! Failed with %s", ec.message().c_str());
    }
}

void AtomicFile::setTarget(fs::path newTarget) { this->target = std::move(newTarget); }

std::optional<FileStamp> AtomicFile::commit() {
    if (this->tempPath == this->target) {
        return std::nullopt;
    }

    flushToDisk(this->tempPath);
    // Taken before the file gets its final name: from then on somebody else may change it
    const auto stamp = FileStamp::of(this->tempPath);
    replaceTarget();
    this->tempPath.clear();
    if (this->permissions && (*this->permissions & OWNER_READ_WRITE) != OWNER_READ_WRITE) {
        // Not earlier: Windows neither replaces nor deletes a read-only file
        std::error_code ec;
        fs::permissions(this->target, *this->permissions, ec);  // a failure was already reported
    }
    return stamp;
}
