/*
 * MoreXournal
 *
 * Replaces a file without ever leaving a half-written one in its place
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>   // for uintmax_t
#include <optional>  // for optional

#include "filesystem.h"  // for path, file_time_type

namespace xoj::util {

/// What tells one version of a file on disk from another
struct FileStamp {
    fs::file_time_type mtime;
    std::uintmax_t size;

    /// @return nullopt if there is no such file
    static std::optional<FileStamp> of(const fs::path& path);

    bool operator==(const FileStamp& other) const;
};

/// Neither the new file nor the old one could be put in place. The old one is still there, as path2().
class TargetLostError: public fs::filesystem_error {
public:
    using fs::filesystem_error::filesystem_error;
};

/**
 * Write to getTempPath(), then call commit(). Until then the target keeps its old content. If commit() is never called,
 * the temporary file is deleted and the target is left alone.
 *
 * Symbolic links are followed, and the new file gets the permissions of the old one.
 *
 * The constructor and commit() throw fs::filesystem_error.
 */
class AtomicFile final {
public:
    explicit AtomicFile(const fs::path& target);
    AtomicFile(const AtomicFile&) = delete;
    AtomicFile(AtomicFile&&) = delete;
    AtomicFile& operator=(const AtomicFile&) = delete;
    AtomicFile& operator=(AtomicFile&&) = delete;
    ~AtomicFile();

    const fs::path& getTempPath() const { return tempPath; }

    /// To be called if commit() failed and the content is to get another name. No file may have that name yet.
    void setTarget(fs::path newTarget);

    /// Flushes the temporary file to disk and puts it in place of the target
    /// @return the stamp of the new file
    std::optional<FileStamp> commit();

private:
    void replaceTarget();

    fs::path target;
    fs::path tempPath;
    std::optional<fs::perms> permissions;  ///< of the file to replace, if there is one
};

}  // namespace xoj::util
