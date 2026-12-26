#include "AutosaveFiles.h"

#include <algorithm>     // for all_of
#include <chrono>        // for hours
#include <cstdio>        // for snprintf
#include <fstream>       // for ofstream
#include <string_view>   // for string_view
#include <system_error>  // for error_code
#include <utility>       // for move

#include <glib.h>  // for g_random_int, g_warning

#include "control/xojfile/SaveHandler.h"  // for SaveHandler
#include "util/PathUtil.h"                // for getCacheSubfolder, clearExtensions
#include "util/StringUtils.h"             // for char_cast

static constexpr std::string_view AUTOSAVE_SUFFIX = ".autosave";
static constexpr std::string_view EXTENSION = ".xopp";
static constexpr size_t ID_LENGTH = 8;

/// The notes were saved after these files were written, so they are only kept for a while
static constexpr auto MAX_AGE_OF_OUTDATED_FILES = std::chrono::hours(30 * 24);
/// Nobody needs longer than this to write a document after its PDF
static constexpr auto MIN_AGE_OF_LEFTOVER_PDF = std::chrono::hours(24);

static fs::path getFolder() { return Util::getCacheSubfolder("autosaves"); }

static fs::path getLockFile(const std::string& id) { return getFolder() / (id + ".lock"); }

/// What the names of all autosaves of this document have in common, except for the folder. Empty if it has no file.
static fs::path getPrefix(const fs::path& document) {
    if (document.empty()) {
        return {};
    }
    auto prefix = fs::path(".") += document.filename();
    Util::clearExtensions(prefix);
    return prefix += AUTOSAVE_SUFFIX;
}

AutosaveFiles::~AutosaveFiles() {
    this->lock.release();
    if (!this->lockFile.empty()) {
        std::error_code ec;
        fs::remove(this->lockFile, ec);
    }
}

fs::path AutosaveFiles::getPath(const fs::path& document) {
    // Again if another window has deleted the file before it was locked
    for (int attempt = 0; this->id.empty() && attempt < 5; ++attempt) {
        char name[ID_LENGTH + 1];
        std::snprintf(name, sizeof(name), "%08x", static_cast<unsigned int>(g_random_int()));
        const auto file = getLockFile(name);
        std::ofstream(file, std::ios::app).close();
        if (auto newLock = xoj::util::FileLock::tryLock(file); newLock) {
            this->id = name;
            this->lockFile = file;
            this->lock = std::move(*newLock);
        } else {
            g_warning("Could not lock %s", char_cast(file.u8string().c_str()));
            if (attempt == 4) {
                this->id = name;  // Other windows may offer the autosave, but at least they do not overwrite it
            }
        }
    }

    if (document.empty()) {
        return getFolder() / (this->id + std::string(AUTOSAVE_SUFFIX) + std::string(EXTENSION));
    }
    return (document.parent_path() / getPrefix(document)) += "-" + this->id + std::string(EXTENSION);
}

/// Whether the window with this id is still open
static bool isInUse(const std::string& id) {
    const auto file = getLockFile(id);
    std::error_code ec;
    if (!fs::exists(file, ec)) {
        return false;
    }
    auto lock = xoj::util::FileLock::tryLock(file);
    if (!lock) {
        return fs::exists(file, ec);  // or it was closed just now
    }
    lock->release();  // Windows only deletes the file once nobody has it open
    fs::remove(file, ec);
    return false;
}

static bool isId(std::string_view str) {
    return str.size() == ID_LENGTH &&
           std::all_of(str.begin(), str.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

static void removeAutosave(const fs::path& file) {
    try {
        SaveHandler::removeWithAttachments(file);
    } catch (const fs::filesystem_error& e) {
        g_warning("Could not delete the autosave file: %s", e.what());
    }
}

void AutosaveFiles::removeIfLeftoverPdf(const fs::path& file) {
    auto document = file;
    document.replace_extension();  // ".pdf"
    document.replace_extension();  // ".bg"
    if (document.extension() != fs::path(EXTENSION) || SaveHandler::getAttachedPdfPath(document) != file) {
        return;
    }
    std::error_code ec;
    if (fs::exists(document, ec) || ec) {
        return;
    }
    const auto time = fs::last_write_time(file, ec);
    if (!ec && fs::file_time_type::clock::now() - time > MIN_AGE_OF_LEFTOVER_PDF) {
        fs::remove(file, ec);  // On Windows this fails if the PDF is still open, and the next window tries again
    }
}

std::vector<fs::path> AutosaveFiles::findAbandoned(const fs::path& document) {
    const auto prefix = getPrefix(document);
    std::vector<fs::path> files;

    std::error_code ec;
    const auto folder = document.empty() ? getFolder() : document.parent_path();
    const auto documentTime = document.empty() ? fs::file_time_type::min() : fs::last_write_time(document, ec);
    if (ec) {
        return files;
    }
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const auto& path = it->path();
        const auto filename = path.filename();
        if (!filename.native().starts_with(prefix.native())) {
            continue;
        }
        // Not u8string(), which throws on Windows if the name is not valid Unicode
        std::string name;
        for (auto c: filename.native().substr(prefix.native().size())) {
            name += c > 0 && c < 0x7f ? static_cast<char>(c) : '?';
        }

        // Versions up to 0.3.0 had no id. For documents without a file they used the process id.
        std::string id;
        if (document.empty()) {
            id = name.substr(0, name.find('.'));
        } else if (name.starts_with('-')) {
            id = name.substr(1, ID_LENGTH);
        }
        if (isId(id) && isInUse(id)) {
            continue;
        }
        if (path.extension() != fs::path(EXTENSION)) {
            removeIfLeftoverPdf(path);
            continue;
        }
        const auto stem = document.empty() ? id + std::string(AUTOSAVE_SUFFIX) : id.empty() ? "" : "-" + id;
        if (name != stem + std::string(EXTENSION)) {
            continue;  // Not written by the autosave
        }

        std::error_code fileError;
        const auto time = fs::last_write_time(path, fileError);
        if (fileError) {
            continue;
        }
        if (!document.empty() && Util::haveSameContent(path, document)) {
            removeAutosave(path);
        } else if (time > documentTime) {
            files.push_back(path);
        } else if (fs::file_time_type::clock::now() - time > MAX_AGE_OF_OUTDATED_FILES) {
            removeAutosave(path);
        }
    }
    return files;
}
