#include "XournalMain.h"

#include <algorithm>     // for copy, sort, max
#include <array>         // for array
#include <chrono>        // for time_point, duration, hours...
#include <clocale>       // for setlocale, LC_NUMERIC
#include <cstdio>        // for printf
#include <cstdlib>       // for exit, size_t
#include <exception>     // for exception
#include <iostream>      // for operator<<, endl, basic_...
#include <locale>        // for locale
#include <memory>        // for unique_ptr, allocator
#include <optional>      // for optional, nullopt
#include <shared_mutex>  // for shared_lock
#include <sstream>       // for stringstream
#include <stdexcept>     // for runtime_error
#include <string>        // for string, basic_string
#include <string_view>   // for string_view
#include <system_error>  // for error_code, errc, make_error_code
#include <utility>       // for move
#include <vector>        // for vector

#include <gio/gio.h>      // for GApplication, G_APPLICATION
#include <glib-object.h>  // for G_CALLBACK, g_signal_con...
#include <glib.h>         // for GOptionEntry, gchar, G_O...
#include <glib/gstdio.h>  // for g_stat
#include <libintl.h>      // for bindtextdomain, textdomain

#include "control/RecentManager.h"           // for RecentManager
#include "control/jobs/ExportParameters.h"   // for ExportBackgroundType
#include "control/jobs/XournalScheduler.h"   // for XournalScheduler
#include "control/settings/LatexSettings.h"  // for LatexSettings
#include "control/settings/Settings.h"       // for Settings
#include "control/settings/SettingsEnums.h"  // for ICON_THEME_COLOR, ICON_T...
#include "control/xojfile/LoadHandler.h"     // for LoadHandler
#include "control/xojfile/SaveHandler.h"     // for SaveHandler
#include "gui/GladeSearchpath.h"             // for GladeSearchpath
#include "gui/MainWindow.h"                  // for MainWindow
#include "gui/XournalView.h"                 // for XournalView
#include "model/Document.h"                  // for Document
#include "undo/UndoRedoHandler.h"            // for UndoRedoHandler
#include "util/GtkUtil.h"                    // for installScrolledWindowLongPressCrashGuard
#include "util/PathUtil.h"                   // for getConfigFolder, openFil...
#include "util/PlaceholderString.h"          // for PlaceholderString
#include "util/StringUtils.h"                // for char_cast, StringUtils
#include "util/Util.h"                       // for execInUiThread
#include "util/VersionInfo.h"                // for getVersionInfo
#include "util/XojMsgBox.h"                  // for XojMsgBox
#include "util/i18n.h"                       // for _, FS, _F
#include "util/raii/CStringWrapper.h"        // for OwnedCString

#include "AutosaveFiles.h"  // for AutosaveFiles
#include "Control.h"       // for Control
#include "CrashHandler.h"  // for claimRecoveryFile, releaseRecoveryFile, isEmergencySave
#include "ExportHelper.h"  // for exportImg, exportPdf
#include "config-dev.h"    // for ERRORLOG_DIR
#include "config-git.h"    // for GIT_BRANCH, GIT_ORIGIN_O...
#include "config.h"        // for GETTEXT_PACKAGE, ENABLE_NLS
#include "filesystem.h"    // for path, operator/, exists

namespace {

constexpr auto APP_FLAGS =
        GApplicationFlags(G_APPLICATION_SEND_ENVIRONMENT | G_APPLICATION_NON_UNIQUE | G_APPLICATION_HANDLES_OPEN);

/// Configuration migration status.
enum class MigrateStatus {
    NotNeeded,  ///< No migration was needed.
    Success,    ///< Migration was carried out successfully.
    Failure,    ///< Migration failed. */
};

struct MigrateResult {
    MigrateStatus status{};
    std::string message;  ///< Any additional information about the migration status.
};

auto migrateSettings() -> MigrateResult;

void initResourcePath(GladeSearchpath* gladePath, const gchar* relativePathAndFile, bool failIfNotFound = true);

void initCAndCoutLocales() {
    /**
     * Force numbers to be printed out and parsed by C libraries (cairo) in the "classic" locale.
     * This avoids issue with tags when exporting to PDF, see #3551
     */
    setlocale(LC_NUMERIC, "C");

    try {
        std::cout.imbue(std::locale());
    } catch (const std::runtime_error& e) {
        g_warning("Failed to imbue cout with locale: %s", e.what());
    }
}

auto migrateSettings() -> MigrateResult {
    const fs::path newConfigPath = Util::getConfigFolder();

    if (!fs::exists(newConfigPath)) {
        const std::array oldPaths = {
                // Settings of the upstream Xournal++ are copied (never moved) on first run
                Util::getConfigFolder().parent_path() / "xournalpp",
                Util::getConfigFolder().parent_path() / "com.github.xournalpp.xournalpp",
                Util::getConfigFolder().parent_path() / "com.github.xournalpp.xournalpp.exe",
                Util::GFilename(g_get_home_dir()).toPath().value_or(fs::path()) / ".xournalpp",
        };
        for (auto const& oldPath: oldPaths) {
            if (!fs::is_directory(oldPath)) {
                continue;
            }
            g_message("Migrating configuration from %s to %s", oldPath.string().c_str(),
                      newConfigPath.string().c_str());
            Util::ensureFolderExists(newConfigPath.parent_path());
            try {
                XournalMain::copyMigratedConfigDirectory(oldPath, newConfigPath);
                constexpr auto msg =
                        "MoreXournal uses its own configuration folder.\nThe configuration files have been "
                        "automatically copied from\n\t{1}\nto\n\t{2}";
                return {MigrateStatus::Success, FS(_F(msg) % oldPath.u8string() % newConfigPath.u8string())};
            } catch (const fs::filesystem_error& e) {
                constexpr auto msg = "MoreXournal uses its own configuration folder.\nHowever, when attempting to "
                                     "copy\n\t{1}\nto\n\t{2}\n"
                                     "migration failed:\n{3}";
                g_message("Migration failed: %s", e.what());
                return {MigrateStatus::Failure, FS(_F(msg) % oldPath.u8string() % newConfigPath.u8string() % e.what())};
            }
        }
    }
    return {MigrateStatus::NotNeeded, ""};
}

static void deleteRecoveryFile(const fs::path& file, GtkWindow* win) {
    try {
        SaveHandler::removeWithAttachments(file);
    } catch (const fs::filesystem_error& e) {
        std::stringstream msg;
        msg << FS(_F("Failed to delete file: {1}") % file.u8string()) << std::endl;
        msg << e.code() << std::endl << e.code().message() << std::endl;
        msg << FS(_F("Please delete the file manually"));
        XojMsgBox::showErrorToUser(win, msg.str());
    }
}

struct RecoveryFile {
    fs::path path;
    bool isAutosave = false;  ///< Otherwise it was written during a crash
    fs::path document{};      ///< The file that the autosave belongs to, if any
};

static std::string getRecoveryQuestion(const RecoveryFile& file) {
    if (!file.isAutosave) {
        return _("MoreXournal crashed last time. Would you like to restore the last edited file?");
    }
    std::string time = "?";
    if (GStatBuf st{}; g_stat(Util::toGFilename(file.path).c_str(), &st) == 0) {
        GDateTime* date = g_date_time_new_from_unix_local(st.st_mtime);
        if (auto str = xoj::util::OwnedCString::assumeOwnership(date ? g_date_time_format(date, "%x %H:%M") : nullptr);
            str) {
            time = str.get();
        }
        g_clear_pointer(&date, g_date_time_unref);
    }
    if (file.document.empty()) {
        return FS(_F("There is a note that was never saved to a file. Would you like to restore the copy that was "
                     "saved automatically on {1}?") %
                  time);
    }
    return FS(_F("The last changes to \"{1}\" were not saved. Would you like to restore the copy that was saved "
                 "automatically on {2}?") %
              file.document.filename().u8string() % time);
}

static void stopOffering(Control* control) {
    // The current document may have a recovery file, too, if there was more than one question
    if (const auto& current = control->getRecoveryFile(); current.empty() || !claimRecoveryFile(current)) {
        releaseRecoveryFile();
    }
}

static void restoreFile(Control* control, const RecoveryFile& file) {
    // Something may have been written while the question was open
    control->close(
            [control, file](bool closed) {
                // Another question may have released this file
                if (!closed || !claimRecoveryFile(file.path)) {
                    stopOffering(control);
                    return;
                }
                // Opening it makes its folder the one to save to
                const auto lastSavePath = control->getSettings()->getLastSavePath();
                control->openFileWithoutSavingTheCurrentDocument(
                        file.path, false, -1, [control, file, lastSavePath](bool success) {
                            if (success) {
                                control->documentRecovered(file.path, file.document);
                                control->getSettings()->setLastSavePath(lastSavePath);
                            } else {
                                stopOffering(control);
                            }
                        });
            },
            false, true);
}

static void askAboutRecoveryFiles(Control* control, std::vector<RecoveryFile> files) {
    // Some other window may have opened it since
    while (!files.empty() && !claimRecoveryFile(files.back().path)) {
        files.pop_back();
    }
    if (files.empty()) {
        return;
    }

    std::string msg = getRecoveryQuestion(files.back());
    if (files.size() > 1) {
        msg += "\n\n" +
               FS(_F("There are {1} recovery files. This is the newest one. If you restore it, the others stay where "
                     "they are until you open MoreXournal again.") %
                  files.size());
    }
    enum { DELETE_FILE = 1, RESTORE_FILE };
    XojMsgBox::askQuestion(control->getGtkWindow(), _("Recovery file detected"), msg,
                           {{_("Delete file"), DELETE_FILE, "destructive-action"},
                            {_("Restore file"), RESTORE_FILE, "suggested-action"}},
                           [files = std::move(files), ctrl = control](int response) mutable {
                               const auto file = std::move(files.back());
                               files.pop_back();
                               if (response == DELETE_FILE) {
                                   deleteRecoveryFile(file.path, ctrl->getGtkWindow());
                                   stopOffering(ctrl);
                                   askAboutRecoveryFiles(ctrl, std::move(files));
                               } else if (response == RESTORE_FILE) {
                                   restoreFile(ctrl, file);
                               } else {
                                   stopOffering(ctrl);  // Another window may offer it
                               }
                           });
}

static fs::path getCurrentFile(Control* control) {
    std::shared_lock lock(*control->getDocument());
    return control->getDocument()->getFilepath();
}

static void addAutosaves(std::vector<RecoveryFile>& files, const fs::path& document) {
    for (auto& path: AutosaveFiles::findAbandoned(document)) {
        if (claimRecoveryFile(path)) {
            files.push_back({std::move(path), true, document});
        }
    }
}

static void askAboutNewestFirst(Control* control, std::vector<RecoveryFile> files) {
    releaseRecoveryFile();  // Looking for the files claimed them
    // The newest one comes last
    std::sort(files.begin(), files.end(), [](const RecoveryFile& a, const RecoveryFile& b) {
        std::error_code ec;
        return fs::last_write_time(a.path, ec) < fs::last_write_time(b.path, ec);
    });
    askAboutRecoveryFiles(control, std::move(files));
}

}  // namespace

void XournalMain::checkForEmergencySave(Control* control) {
    std::vector<RecoveryFile> files;
    std::error_code ec;
    for (const auto& entry: fs::directory_iterator(Util::getConfigFolder(), ec)) {
        const auto& path = entry.path();
        if (!isEmergencySave(path)) {
            continue;
        }
        if (path.extension() != ".xopp") {
            AutosaveFiles::removeIfLeftoverPdf(path);
        } else if (claimRecoveryFile(path)) {
            files.push_back({path});
        }
    }
    addAutosaves(files, {});
    if (const auto document = getCurrentFile(control); !document.empty()) {
        addAutosaves(files, document);
    }
    askAboutNewestFirst(control, std::move(files));
}

void XournalMain::checkForAutosaves(Control* control) {
    if (const auto document = getCurrentFile(control); !document.empty()) {
        std::vector<RecoveryFile> files;
        addAutosaves(files, document);
        askAboutNewestFirst(control, std::move(files));
    }
}

namespace {
void throwIfMissingPdfFileName(const LoadHandler& loader) {
    if (!loader.getMissingPdfFilename().empty()) {
        throw std::runtime_error{
                FS(_F("The background file \"{1}\" could not be found. It might have been moved, renamed or deleted.") %
                   loader.getMissingPdfFilename().u8string())};
    }
}

auto loadDocumentOrExit(const fs::path& filename, ExportBackgroundType exportBackground) -> std::unique_ptr<Document> {
    try {
        LoadHandler loader;
        auto doc = loader.loadDocument(filename);

        if (exportBackground != EXPORT_BACKGROUND_NONE) {
            throwIfMissingPdfFileName(loader);
        }
        return doc;
    } catch (const std::exception& e) {
        std::cerr << FS(_F("Error loading document: {1}") % e.what()) << std::endl;
        std::exit(-2);  // Return error code for loading failure
    }
}


/**
 * @brief Export the input file as a bunch of image files (one per page)
 * @param infile Path to the input file
 * @param outfile Path to the output file(s)
 * @param range Page range to be parsed. If range=nullptr, exports the whole file
 * @param layerRange Layer range to be parsed. Will only export those layers, for every exported page.
 *                  If a number is too high for the number of layers on a given page, it is just ignored.
 *                  If range=nullptr, exports all layers.
 * @param pngDpi Set dpi for Png files. Non positive values are ignored
 * @param pngWidth Set the width for Png files. Non positive values are ignored
 * @param pngHeight Set the height for Png files. Non positive values are ignored
 * @param exportBackground If EXPORT_BACKGROUND_NONE, the exported image file has transparent background
 *
 *  The priority is: pngDpi overwrites pngWidth overwrites pngHeight
 *
 * @return 0 on success
 *
 * Calls std::exit(-2) on failure opening the input file and std::exit(-3) on export failure
 */
auto exportImg(fs::path infile, fs::path outfile, const char* range, const char* layerRange, int pngDpi, int pngWidth,
               int pngHeight, ExportBackgroundType exportBackground) -> int {
    auto doc = loadDocumentOrExit(infile, exportBackground);

    try {
        ExportHelper::exportImg(doc.get(), outfile, range, layerRange, pngDpi, pngWidth, pngHeight, exportBackground);
    } catch (const std::exception& e) {
        std::cerr << FS(_F("Error exporting image: {1}") % e.what()) << std::endl;
        std::exit(-3);  // Return error code for export failure
    }
    return 0;
}

/**
 * @brief Save a xopp-file with given pdf-background
 *
 * @param infile Path to the input .pdf file
 * @param outfile Path to the output .xopp file
 * @return int 0 on success
 *
 * Calls std::exit(-2) on failure reading the input file and std::exit(-3) on save failure
 */
auto saveDoc(fs::path infile, fs::path outfile) -> int {
    SaveHandler saver;
    auto handler = std::make_unique<DocumentHandler>();
    auto newDoc = std::make_unique<Document>(handler.get());
    const bool res = newDoc->readPdf(infile, /*initPages=*/true, false);
    if (!res) {
        std::cerr << FS(_F("Error reading PDF: {1}") % newDoc->getLastErrorMsg()) << std::endl;
        std::exit(-2);
    }
    const fs::path out = fs::absolute(outfile);
    saver.prepareSave(newDoc.get(), out);
    saver.saveTo(out);

    if (!saver.getErrorMessage().empty()) {
        std::cerr << FS(_F("Error saving document: {1}") % saver.getErrorMessage()) << std::endl;
        std::exit(-3);
    }
    return 0;
}

/**
 * @brief Export the input file as pdf
 * @param infile Path to the input file
 * @param outfile Path to the output file
 * @param layerRange Layer range to be parsed. Will only export those layers, for every exported page.
 *                  If a number is too high for the number of layers on a given page, it is just ignored.
 *                  If range=nullptr, exports all layers.
 * @param range Page range to be parsed. If range=nullptr, exports the whole file
 * @param exportBackground If EXPORT_BACKGROUND_NONE, the exported pdf file has white background
 * @param progressiveMode If true, then for each xournalpp page, instead of rendering one PDF page, the page layers are
 * rendered one by one to produce as many pages as there are layers.
 * @param backend The requested backend
 *
 * @return 0 on success
 *
 * Calls std::exit(-2) on failure opening the input file and std::exit(-3) on export failure
 */
auto exportPdf(fs::path infile, fs::path outfile, const char* range, const char* layerRange,
               ExportBackgroundType exportBackground, bool progressiveMode, PdfExportBackend backend) -> int {
    auto doc = loadDocumentOrExit(infile, exportBackground);

    try {
        ExportHelper::exportPdf(doc.get(), outfile, range, layerRange, exportBackground, progressiveMode, backend);
    } catch (const std::exception& e) {
        std::cerr << FS(_F("Error exporting PDF: {1}") % e.what()) << std::endl;
        std::exit(-3);  // Return error code for export failure
    }
    return 0;
}

struct XournalMainPrivate {
    XournalMainPrivate() = default;
    XournalMainPrivate(XournalMainPrivate&&) = delete;
    XournalMainPrivate(XournalMainPrivate const&) = delete;
    auto operator=(XournalMainPrivate&&) -> XournalMainPrivate = delete;
    auto operator=(XournalMainPrivate const&) -> XournalMainPrivate = delete;

    ~XournalMainPrivate() {
        g_strfreev(optFilename);
        g_free(pdfFilename);
        g_free(imgFilename);
        g_free(docFilename);
    }

    gchar** optFilename{};  ///< Array of paths, in GFilename encoding
    gchar* pdfFilename{};   ///< Single path, in GFilename encoding
    gchar* imgFilename{};   ///< Single path, in GFilename encoding
    gchar* docFilename{};   ///< Single path, in GFilename encoding
    gboolean showVersion = false;
    int openAtPageNumber = 0;  // when no --page is used, the document opens at the page specified in the metadata file
    gchar* exportRange{};
    gchar* exportLayerRange{};
    int exportPngDpi = -1;
    int exportPngWidth = -1;
    int exportPngHeight = -1;
    gboolean exportNoBackground = false;
    gboolean exportNoRuling = false;
    gboolean progressiveMode = false;
    gboolean disableAudio = false;
    gboolean attachMode = false;
    gchar* exportPdfBackend{};
    std::unique_ptr<GladeSearchpath> gladePath;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> win;
};
using XMPtr = XournalMainPrivate*;

/// Checks for input method compatibility and ensures it
void ensure_input_model_compatibility() {
    const char* imModule = g_getenv("GTK_IM_MODULE");
    if (imModule != nullptr) {
        const std::string imModuleString{imModule};
        if (imModuleString == "xim") {
            g_warning("Unsupported input method: %s", imModule);
        }
    }
}

/**
 * Find a file in a resource folder, and return the resource folder path
 * Return an empty string, if the folder was not found
 */
auto findResourcePath(const fs::path& searchFile) -> fs::path {
    auto search_for = [&searchFile](fs::path start) -> std::optional<fs::path> {
        constexpr auto* postfix = "share/morexournal";
        /// 1. relative install
        /// 2. windows install
        /// 3. build dir
        for (int i = 0; i < 3; ++i, start = start.parent_path()) {
            if (auto target = start / searchFile; fs::exists(target)) {
                return target.parent_path();
            }

            if (auto folder = start / postfix / searchFile; fs::exists(folder)) {
                return folder.parent_path();
            }
        }
        return std::nullopt;
    };
    /*    /// relative execution path
        if (auto path = search_for(fs::path{}); path) {
            return *path;
        }*/
    /// real execution path
    if (auto path = search_for(Util::getExePath().parent_path()); path) {
        return *path;
    }
    // Not found
    return {};
}

auto defaultLatexTemplatePath() -> fs::path {
    fs::path resourcesDir = findResourcePath("resources/default_template.tex");
    if (resourcesDir.empty()) {
        resourcesDir = Util::getDataPath() / "resources";
    }
    return resourcesDir / "default_template.tex";
}

void initResourcePath(GladeSearchpath* gladePath, const gchar* relativePathAndFile, bool failIfNotFound) {
    auto uiPath = findResourcePath(relativePathAndFile);  // i.e.  relativePathAndFile = "ui/about.glade"

    if (!uiPath.empty()) {
        gladePath->addSearchDirectory(uiPath);
        return;
    }

    // -----------------------------------------------------------------------

    fs::path p = Util::getDataPath();
    p /= relativePathAndFile;

    if (fs::exists(p)) {
        gladePath->addSearchDirectory(p.parent_path());
        return;
    }

    std::string msg =
            FS(_F("<span foreground='red' size='x-large'>Missing the needed UI file:\n<b>{1}</b></span>\nCould "
                  "not find them at any location.\n  Not relative\n  Not in the Working Path\n  Not in {2}") %
               StringUtils::markup_escape(relativePathAndFile) %
               StringUtils::markup_escape(char_cast(Util::getDataPath().u8string())));

    if (!failIfNotFound) {
        msg += _("\n\nWill now attempt to run without this file.");
        g_warning("%s", msg.c_str());
        XojMsgBox::showMarkupMessageToUser(nullptr, msg, "", GTK_MESSAGE_ERROR);
    } else {
        XojMsgBox::showErrorAndQuit(msg, 12);
    }
}

void on_activate(GApplication*, XMPtr) {}

gint on_command_line(GApplication*, GApplicationCommandLine*, XMPtr) {
    g_message("XournalMain::on_command_line: This should never happen, please file a bugreport with a detailed "
              "description how to reproduce this message");
    // Todo: implement this, if someone files the bug report
    return 0;
}

void on_open_files(GApplication* application, gpointer f, gint numFiles, gchar* hint, XMPtr app_data) {
    if (numFiles <= 0) {
        return;
    }
    auto* files = (GFile**)f;
    if (numFiles != 1) {
        const std::string msg = _("Sorry, Xournal++ can only open one file at once.\n"
                                  "Others are ignored.");
        XojMsgBox::showErrorToUser(GTK_WINDOW(app_data->win->getWindow()), msg);
    }

    const fs::path p = Util::fromGFile(files[0]);

    try {
        if (fs::exists(p)) {
            app_data->control->openFile(fs::absolute(p));
        } else {
            const std::string msg = FS(_F("File {1} does not exist.") % p.u8string());
            XojMsgBox::showErrorToUser(GTK_WINDOW(app_data->win->getWindow()), msg);
        }
    } catch (const fs::filesystem_error& e) {
        const std::string msg = FS(_F("Filesystem error: {1}\n"
                                      "Sorry, Xournal++ cannot open the file: {2}\n"
                                      "Consider copying the file to a local directory.") %
                                   e.what() % p.u8string());
        XojMsgBox::showErrorToUser(GTK_WINDOW(app_data->win->getWindow()), msg);
    }
    gtk_window_present(GTK_WINDOW(app_data->win->getWindow()));
}

void on_startup(GApplication* application, XMPtr app_data) {
#if GTK_MAJOR_VERSION == 3
    xoj::util::gtk::installScrolledWindowLongPressCrashGuard();
#endif
    XournalMain::initLocalisation();
    ensure_input_model_compatibility();
    const MigrateResult migrateResult = migrateSettings();

    app_data->gladePath = std::make_unique<GladeSearchpath>();
    initResourcePath(app_data->gladePath.get(), "ui/about.glade");
    initResourcePath(app_data->gladePath.get(), "ui/xournalpp.css", false);
    initResourcePath(app_data->gladePath.get(), "ui/morexournal-light.css");
    initResourcePath(app_data->gladePath.get(), "ui/morexournal-dark.css");
    initResourcePath(app_data->gladePath.get(), "ui/toolbar.ini", false);

    app_data->control = std::make_unique<Control>(application, app_data->gladePath.get());

    auto& globalLatexTemplatePath = app_data->control->getSettings()->latexSettings.globalTemplatePath;
    if (XournalMain::shouldResetLatexTemplatePath(globalLatexTemplatePath)) {
        fs::path defaultPath = defaultLatexTemplatePath();
        if (globalLatexTemplatePath != defaultPath) {
            globalLatexTemplatePath = std::move(defaultPath);
            g_message("Using default latex template in %s", char_cast(globalLatexTemplatePath.u8string().c_str()));
            app_data->control->getSettings()->save();
        }
    }

    app_data->win = std::make_unique<MainWindow>(app_data->gladePath.get(), app_data->control.get(),
                                                 GTK_APPLICATION(application));
    app_data->control->initWindow(app_data->win.get(), app_data->disableAudio);
    app_data->win->populate(app_data->gladePath.get());

    if (migrateResult.status != MigrateStatus::NotNeeded) {
        Util::execInUiThread(
                [=]() { XojMsgBox::showErrorToUser(app_data->control->getGtkWindow(), migrateResult.message); });
    }
    if (auto loadNotice = app_data->control->getSettings()->consumeLoadFailureNotice()) {
        Util::execInUiThread([win = app_data->control->getGtkWindow(), msg = std::move(*loadNotice)]() {
            XojMsgBox::showErrorToUser(win, msg);
        });
    }

    gtk_application_set_menubar(GTK_APPLICATION(application), app_data->win->getMenuModel());
    // Do we want stuff in gtk_application_set_app_menu?

    app_data->win->show(nullptr);

    fs::path p;
    if (app_data->optFilename) {
        if (g_strv_length(app_data->optFilename) != 1) {
            const std::string msg = _("Sorry, Xournal++ can only open one file at once.\n"
                                      "Others are ignored.");
            XojMsgBox::showErrorToUser(GTK_WINDOW(app_data->win->getWindow()), msg);
        }
        p = Util::fromGFilename(app_data->optFilename[0]);
        try {
            p = fs::absolute(p);
        } catch (const fs::filesystem_error& e) {
            g_warning("Unable to convert path %s to absolute path: %s", app_data->optFilename[0], e.what());
        }
    } else if (app_data->control->getSettings()->isAutoloadMostRecent()) {
        auto most_recent = RecentManager::getMostRecent();
        if (most_recent) {
            if (auto opt = Util::fromUri(gtk_recent_info_get_uri(most_recent.get()))) {
                p = opt.value();
            }
            if (std::error_code err; !fs::exists(p, err)) {
                if (err) {
                    g_warning("Failed to determine if recent path exists \"%s\": %s", char_cast(p.u8string().c_str()),
                              err.message().c_str());
                } else {
                    g_warning("Tried to open the most recent file but it no longer exists:\n\"%s\"",
                              char_cast(p.u8string().c_str()));
                }
                p = fs::path();
            }
        }
    }

    app_data->control->openFileWithoutSavingTheCurrentDocument(
            std::move(p), app_data->attachMode, app_data->openAtPageNumber - 1,
            [ctrl = app_data->control.get(), app = GTK_APPLICATION(application)](bool) {
                ctrl->getScheduler()->start();

                gtk_application_add_window(app, ctrl->getGtkWindow());

                // There is a timing issue with the layout
                // This fixes it, see #405
                Util::execInUiThread([ctrl]() {
                    ctrl->getWindow()->getXournal()->layoutPages();
                    XournalMain::checkForEmergencySave(ctrl);
                });
            });
}

auto on_handle_local_options(GApplication*, GVariantDict*, XMPtr app_data) -> gint {
    initCAndCoutLocales();

    auto print_version = [&] { std::cout << xoj::util::getVersionInfo() << std::endl; };

    auto exec_guarded = [&](auto&& fun, auto&& s) {
        try {
            return fun();
        } catch (const std::exception& e) {
            std::cerr << "Error: " << e.what() << std::endl;
            std::cerr << "In: " << s << std::endl;
            print_version();
            return (1);
        } catch (...) {
            std::cerr << "Error: Unknown exception" << std::endl;
            std::cerr << "In: " << s << std::endl;
            print_version();
            return (1);
        }
    };

    if (app_data->showVersion) {
        print_version();
        return (0);
    }

    if (app_data->pdfFilename && app_data->optFilename && *app_data->optFilename) {
        return exec_guarded(
                [&] {
                    return exportPdf(
                            Util::fromGFilename(*app_data->optFilename), Util::fromGFilename(app_data->pdfFilename),
                            app_data->exportRange, app_data->exportLayerRange,
                            app_data->exportNoBackground ? EXPORT_BACKGROUND_NONE :
                            app_data->exportNoRuling     ? EXPORT_BACKGROUND_UNRULED :
                                                           EXPORT_BACKGROUND_ALL,
                            app_data->progressiveMode, PdfExportBackend::fromString(app_data->exportPdfBackend));
                },
                "exportPdf");
    }
    if (app_data->imgFilename && app_data->optFilename && *app_data->optFilename) {
        return exec_guarded(
                [&] {
                    return exportImg(Util::fromGFilename(*app_data->optFilename),
                                     Util::fromGFilename(app_data->imgFilename), app_data->exportRange,
                                     app_data->exportLayerRange, app_data->exportPngDpi, app_data->exportPngWidth,
                                     app_data->exportPngHeight,
                                     app_data->exportNoBackground ? EXPORT_BACKGROUND_NONE :
                                     app_data->exportNoRuling     ? EXPORT_BACKGROUND_UNRULED :
                                                                    EXPORT_BACKGROUND_ALL);
                },
                "exportImg");
    }
    if (app_data->docFilename && app_data->optFilename && *app_data->optFilename) {
        return exec_guarded(
                [&] {
                    return saveDoc(Util::fromGFilename(*app_data->optFilename),
                                   Util::fromGFilename(app_data->docFilename));
                },
                "saveDocument");
    }
    return -1;
}

void on_shutdown(GApplication*, XMPtr app_data) {
    // Before the window goes, because the tools use it
    app_data->control->stopMcpServer();
    app_data->control->saveSettings();
    app_data->win->getXournal()->clearSelection();
    app_data->control->getScheduler()->stop();
}

}  // namespace


void XournalMain::initLocalisation() {
#ifdef ENABLE_NLS
    fs::path localeDir = Util::getGettextFilepath(Util::getLocalePath());

#ifdef _WIN32
    wbindtextdomain(GETTEXT_PACKAGE, localeDir.wstring().c_str());
#else
    bindtextdomain(GETTEXT_PACKAGE, char_cast(localeDir.u8string().c_str()));
#endif

    textdomain(GETTEXT_PACKAGE);
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");

#endif  // ENABLE_NLS

    // Not working on GNU g++(ucrt64) for Windows! Only working on Linux/macOS and with msvc
    try {
        std::locale::global(std::locale(""));  // "" - system default locale
        initCAndCoutLocales();
    } catch (const std::runtime_error& e) {
        g_warning("XournalMain: System default locale could not be set.\n - Caused by: %s\n - Note that it is not "
                  "supported to set the locale using mingw-w64-ucrt on windows.\n - This could be solved by compiling "
                  "xournalpp with msvc",
                  e.what());
    }
}

auto XournalMain::run(int argc, char** argv) -> int {

    XournalMainPrivate app_data;
    GtkApplication* app = gtk_application_new("io.github.antopatanto.morexournal", APP_FLAGS);
    g_object_set(G_OBJECT(app), "register-session", true, nullptr);  // Needed for opening files on MacOS from Finder
    g_set_prgname("io.github.antopatanto.morexournal");
    g_signal_connect(app, "activate", G_CALLBACK(&on_activate), &app_data);
    g_signal_connect(app, "command-line", G_CALLBACK(&on_command_line), &app_data);
    g_signal_connect(app, "open", G_CALLBACK(&on_open_files), &app_data);
    g_signal_connect(app, "startup", G_CALLBACK(&on_startup), &app_data);
    g_signal_connect(app, "shutdown", G_CALLBACK(&on_shutdown), &app_data);
    g_signal_connect(app, "handle-local-options", G_CALLBACK(&on_handle_local_options), &app_data);

    std::array options = {GOptionEntry{"page", 'n', 0, G_OPTION_ARG_INT, &app_data.openAtPageNumber,
                                       _("Jump to Page (first Page: 1)"), "N"},
                          GOptionEntry{G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, &app_data.optFilename,
                                       "<input>", nullptr},
                          GOptionEntry{"version", 0, 0, G_OPTION_ARG_NONE, &app_data.showVersion,
                                       _("Get version of xournalpp"), nullptr},
                          GOptionEntry{"disable-audio", 0, 0, G_OPTION_ARG_NONE, &app_data.disableAudio,
                                       _("Disable audio for this session"), nullptr},
                          GOptionEntry{"attach-mode", 0, 0, G_OPTION_ARG_NONE, &app_data.attachMode,
                                       _("Open PDF in attach mode\n"
                                         "                                       Ignored if no PDF file is specified."),
                                       nullptr},
                          GOptionEntry{"save", 's', 0, G_OPTION_ARG_FILENAME, &app_data.docFilename,
                                       _("Save xopp-file with the background PDF specified as FILE"), "XOPPFILE"},
                          GOptionEntry{nullptr}};  // Must be terminated by a nullptr. See gtk doc
    g_application_add_main_option_entries(G_APPLICATION(app), options.data());

    std::string pdfbackendMessage =
            FS(_F("Use the provided backend for PDF exports.\n"
                  "                                       Available backends: {1}\n"
                  "                                       No effect without -p/--create-pdf=foo.pdf") %
               PdfExportBackend::listAvailableBackends());
    /**
     * Export related options
     */
    std::array exportOptions = {
            GOptionEntry{"create-pdf", 'p', G_OPTION_FLAG_IN_MAIN, G_OPTION_ARG_FILENAME, &app_data.pdfFilename,
                         _("Export FILE as PDF"), "PDFFILE"},
            GOptionEntry{
                    "create-img", 'i', G_OPTION_FLAG_IN_MAIN, G_OPTION_ARG_FILENAME, &app_data.imgFilename,
                    _("Export FILE as image files (one per page)\n"
                      "                                       Guess the output format from the extension of IMGFILE\n"
                      "                                       Supported formats: .png, .svg"),
                    "IMGFILE"},
            GOptionEntry{
                    "export-no-background", 0, 0, G_OPTION_ARG_NONE, &app_data.exportNoBackground,
                    _("Export without background\n"
                      "                                       The exported file has transparent or white background,\n"
                      "                                       depending on what its format supports\n"),
                    0},
            GOptionEntry{"export-no-ruling", 0, 0, G_OPTION_ARG_NONE, &app_data.exportNoRuling,
                         _("Export without ruling\n"
                           "                                       The exported file has no paper ruling\n"),
                         0},
            GOptionEntry{
                    "export-layers-progressively", 0, 0, G_OPTION_ARG_NONE, &app_data.progressiveMode,
                    _("Export layers progressively\n"
                      "                                       In PDF export, Render layers progressively one by one.\n"
                      "                                       This results in N export pages per page with N layers,\n"
                      "                                       building up the layer stack progressively.\n"
                      "                                       The resulting PDF file can be used for a "
                      "presentation.\n"),
                    0},
            GOptionEntry{
                    "export-range", 0, 0, G_OPTION_ARG_STRING, &app_data.exportRange,
                    _("Only export the pages specified by RANGE (e.g. \"2-3,5,7-\")\n"
                      "                                       No effect without -p/--create-pdf or -i/--create-img"),
                    "RANGE"},
            GOptionEntry{
                    "export-layer-range", 0, 0, G_OPTION_ARG_STRING, &app_data.exportLayerRange,
                    _("Only export the layers specified by RANGE (e.g. \"2-3,5,7-\")\n"
                      "                                       No effect without -p/--create-pdf or -i/--create-img"),
                    "RANGE"},
            GOptionEntry{"export-png-dpi", 0, 0, G_OPTION_ARG_INT, &app_data.exportPngDpi,
                         _("Set DPI for PNG exports. Default is 300\n"
                           "                                       No effect without -i/--create-img=foo.png"),
                         "N"},
            GOptionEntry{"export-png-width", 0, 0, G_OPTION_ARG_INT, &app_data.exportPngWidth,
                         _("Set page width for PNG exports\n"
                           "                                       No effect without -i/--create-img=foo.png\n"
                           "                                       Ignored if --export-png-dpi is used"),
                         "N"},
            GOptionEntry{"export-png-height", 0, 0, G_OPTION_ARG_INT, &app_data.exportPngHeight,
                         _("Set page height for PNG exports\n"
                           "                                       No effect without -i/--create-img=foo.png\n"
                           "                                       Ignored if --export-png-dpi or --export-png-width "
                           "is used"),
                         "N"},
            GOptionEntry{"export-pdf-backend", 0, 0, G_OPTION_ARG_STRING, &app_data.exportPdfBackend,
                         pdfbackendMessage.c_str(), "BACKEND"},
            GOptionEntry{nullptr}};  // Must be terminated by a nullptr. See gtk doc
    GOptionGroup* exportGroup = g_option_group_new("export", _("Advanced export options"),
                                                   _("Display advanced export options"), nullptr, nullptr);
    g_option_group_add_entries(exportGroup, exportOptions.data());
    g_application_add_option_group(G_APPLICATION(app), exportGroup);

    auto rv = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return rv;
}

namespace {
auto createTempMigrationDir(const fs::path& cleanTarget) -> fs::path {
    const fs::path parent = cleanTarget.parent_path();
    if (!parent.empty()) {
        fs::create_directories(parent);
    }

    const fs::path baseName = cleanTarget.filename();
    for (int attempt = 0; attempt < 32; ++attempt) {
        char suffix[17];
        std::snprintf(suffix, sizeof(suffix), "%08x%08x", static_cast<unsigned int>(g_random_int()),
                      static_cast<unsigned int>(g_random_int()));
        fs::path tempName = baseName;
        tempName += ".migrating-";
        tempName += suffix;
        const fs::path candidate = parent.empty() ? tempName : (parent / tempName);
        if (fs::create_directory(candidate)) {
            return candidate;
        }
    }
    throw fs::filesystem_error("Failed to create temporary migration directory", cleanTarget,
                               std::make_error_code(std::errc::file_exists));
}

void copyMigratedEntry(const fs::path& src, const fs::path& dst) {
#ifdef _WIN32
    // Creating symlinks needs extra privileges on Windows, so links are followed there
    fs::copy(src, dst, fs::copy_options::recursive);
#else
    std::error_code ec;
    const auto symStatus = fs::symlink_status(src, ec);
    if (ec) {
        throw fs::filesystem_error("Failed to inspect migrated entry", src, ec);
    }

    if (fs::is_symlink(symStatus)) {
        // Copy content for symlinks to regular files so MoreXournal never modifies Xournal++'s dotfiles;
        // keep broken links and directory symlinks as links so they do not abort migration or loop.
        std::error_code targetEc;
        if (fs::is_regular_file(src, targetEc) && !targetEc) {
            fs::copy_file(fs::canonical(src), dst);
        } else {
            fs::copy_symlink(src, dst);
        }
        return;
    }

    if (fs::is_directory(symStatus)) {
        // Writable while it is filled, even if the original is not
        fs::create_directory(dst);
        fs::permissions(dst, fs::perms::owner_all);
        for (const auto& child: fs::directory_iterator(src)) {
            copyMigratedEntry(child.path(), dst / child.path().filename());
        }
        fs::permissions(dst, symStatus.permissions());
        return;
    }

    fs::copy(src, dst);
#endif
}

}  // namespace

void XournalMain::copyMigratedConfigDirectory(const fs::path& sourceDir, const fs::path& targetDir) {
    fs::path cleanTarget = targetDir;
    while (cleanTarget.filename().empty() && cleanTarget != cleanTarget.parent_path()) {
        cleanTarget = cleanTarget.parent_path();
    }

    const fs::path tempDir = createTempMigrationDir(cleanTarget);
    try {
        for (const auto& entry: fs::directory_iterator(sourceDir)) {
            const fs::path name = entry.path().filename();
            if (name == "emergencysave.xopp" || name == ERRORLOG_DIR || name == "errorlogs") {
                continue;
            }
            copyMigratedEntry(entry.path(), tempDir / name);
        }
        fs::rename(tempDir, cleanTarget);
    } catch (...) {
        std::error_code cleanupEc;
        fs::remove_all(tempDir, cleanupEc);
        if (cleanupEc) {
            g_warning("Failed to remove temporary migration directory %s: %s", char_cast(tempDir.u8string().c_str()),
                      cleanupEc.message().c_str());
        }
        throw;
    }
}

namespace {
auto toAsciiLower(std::string_view sv) -> std::string {
    std::string out;
    out.reserve(sv.size());
    for (char c: sv) {
        out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
    }
    return out;
}

auto pointsIntoXournalppDataDir(const fs::path& templatePath) -> bool {
    std::vector<std::string> parts;
    for (const auto& part: templatePath) {
        const auto u8 = part.u8string();
        parts.push_back(toAsciiLower(char_cast(u8)));
    }
    for (size_t i = 0; i < parts.size(); ++i) {
        // Linux, Windows, Flatpak, AppImage: .../share/xournalpp/...
        if (parts[i] == "share" && i + 1 < parts.size() && parts[i + 1] == "xournalpp") {
            return true;
        }
        // macOS app bundle: .../Xournal++.app/...
        if (parts[i] == "xournal++.app" || parts[i] == "xournalpp.app") {
            return true;
        }
        // Relative or source-tree Xournal++ resources: .../xournalpp/resources/...
        if ((parts[i] == "xournalpp" || parts[i] == "xournal++") && i + 1 < parts.size() &&
            parts[i + 1] == "resources") {
            return true;
        }
    }
    return false;
}
}  // namespace

auto XournalMain::shouldResetLatexTemplatePath(const fs::path& templatePath) -> bool {
    if (templatePath.empty()) {
        return true;
    }
    if (pointsIntoXournalppDataDir(templatePath)) {
        return true;
    }
    // A missing bundled template means the app moved (e.g. a new AppImage mount path). A missing custom template
    // may sit on a drive that is not mounted yet, so it is kept.
    std::error_code ec;
    return templatePath.filename() == "default_template.tex" && !fs::is_regular_file(templatePath, ec);
}
