/*
 * MoreXournal
 *
 * Names and finds the files that the autosave writes
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "util/FileLock.h"  // for FileLock

#include "filesystem.h"  // for path

/**
 * The autosave files of one window. A note that has a file is autosaved next to it, any other one in the cache folder.
 *
 * The names contain an id. As long as the window is open, it has a lock on a file with that id in the cache folder.
 * This is how other windows know whether an autosave was left behind by a crash. A lock on the autosave itself would
 * not do, because every autosave replaces the file.
 */
class AutosaveFiles {
public:
    AutosaveFiles() = default;
    AutosaveFiles(const AutosaveFiles&) = delete;
    AutosaveFiles(AutosaveFiles&&) = delete;
    AutosaveFiles& operator=(const AutosaveFiles&) = delete;
    AutosaveFiles& operator=(AutosaveFiles&&) = delete;
    ~AutosaveFiles();

    /**
     * Where this window autosaves a document
     * @param document The file of the document, empty if it has none
     */
    fs::path getPath(const fs::path& document);

    /**
     * Autosaves without a window, which have something that the document does not have. Also deletes those that are no
     * longer of any use.
     * @param document The file of the document, or empty to get the autosaves of all documents without a file
     */
    static std::vector<fs::path> findAbandoned(const fs::path& document);

    /**
     * Deletes the attached PDF of a temporary document if only the PDF is left. This happens on Windows, which does not
     * delete a file that is still open.
     */
    static void removeIfLeftoverPdf(const fs::path& file);

private:
    std::string id;
    fs::path lockFile;
    xoj::util::FileLock lock;
};
