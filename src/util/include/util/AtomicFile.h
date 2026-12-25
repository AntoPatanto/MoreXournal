/*
 * MoreXournal
 *
 * Replaces a file without ever leaving a half-written one in its place
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional

#include "filesystem.h"  // for path, perms

namespace xoj::util {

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

    /// Flushes the temporary file to disk and puts it in place of the target
    void commit();

private:
    void replaceTarget();

    fs::path target;
    fs::path tempPath;
    std::optional<fs::perms> permissions;  ///< of the file to replace, if there is one
};

}  // namespace xoj::util
