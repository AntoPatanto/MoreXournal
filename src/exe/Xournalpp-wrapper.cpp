/*
 * Xournal++
 *
 * The main application
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2
 */

#include <cerrno>
#include <cstring>
#include <iostream>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <gio/gio.h>
#include <gtk/gtk.h>

#ifdef _WIN32
// clang-format off
#include <windows.h>
#include <shellapi.h>
// clang-format on
#else
#include <unistd.h>
#endif

#include "util/PathUtil.h"
#include "util/VersionInfo.h"
#include "util/XojMsgBox.h"
#include "util/glib_casts.h"
#include "util/gtk4_helper.h"
#include "util/raii/CStringWrapper.h"
#include "util/raii/GObjectSPtr.h"
#include "util/safe_casts.h"

#include "config.h"
#include "filesystem.h"

static constexpr const char* UI_RESOURCE = "/org/xournalpp/wrapper/ui/crashDialog.glade";

// See emergencySave() in CrashHandler.cpp
static constexpr const char* EMERGENCY_SAVE_MSG_REGEX = "Successfully saved document to \"(.*)\"";
static constexpr const char* NOTHING_TO_SAVE_MSG = "There are no unsaved changes to recover";

static auto escape(const std::string& str) {
    return xoj::util::OwnedCString::assumeOwnership(g_uri_escape_string(str.c_str(), nullptr, true));
}

/// Create a URL which opens a crash report on github, pre-filled with the data we can get
static std::string makeCrashReportURL() {
    // See .github/ISSUE_TEMPLATE/crash_report.yml for the keywords (id)
    std::stringstream str;
    str.imbue(std::locale::classic());

    str << PROJECT_CRASHREPORT;
    str << "&os=" << escape(xoj::util::getOsInfo()).get();

#ifdef __linux__
    auto getEnvTruncated = [](const char* var) {
        if (auto* value = std::getenv(var); value) {
            auto d = std::string(value);
            if (d.length() > 20) {
                // No control over the environment variable: limit the length
                d.resize(20);
            }
            return d;
        } else {
            return std::string("unknown");
        }
    };
    str << "&desktop=" << escape(getEnvTruncated("DESKTOP_SESSION") + " " + getEnvTruncated("XDG_SESSION_TYPE")).get();
    str << "&displayserver=" << escape(xoj::util::getGdkBackend()).get();
#endif

    str << "&version=" << escape(xoj::util::getXournalppVersion()).get();
    str << "&gtk=" << gtk_major_version << "." << gtk_minor_version << "." << gtk_micro_version;

    return str.str();
}

/// Consumes the bytes. Unlike g_subprocess_communicate_utf8(), this keeps the output if some of it is not valid UTF-8
static std::string toString(GBytes* bytes) {
    std::string res;
    if (bytes) {
        gsize size = 0;
        if (const auto* data = static_cast<const char*>(g_bytes_get_data(bytes, &size)); data) {
            res.assign(data, size);
        }
        g_bytes_unref(bytes);
    }
    return res;
}

static void activate(GtkApplication* app, std::string* str) {
    xoj::util::GObjectSPtr<GtkBuilder> builder(gtk_builder_new_from_resource(UI_RESOURCE), xoj::util::adopt);
    auto* window = GTK_WIDGET(gtk_builder_get_object(builder.get(), "crashDialog"));
    gtk_application_add_window(app, GTK_WINDOW(window));
    auto* view = GTK_TEXT_VIEW(gtk_builder_get_object(builder.get(), "textViewLog"));
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(view), str->data(), -1);

    auto* entry = GTK_ENTRY(gtk_builder_get_object(builder.get(), "entryPathEmergencySave"));
    std::smatch res;
    std::regex_search(*str, res, std::regex(EMERGENCY_SAVE_MSG_REGEX));
    if (str->find(NOTHING_TO_SAVE_MSG) != std::string::npos) {
        gtk_editable_set_text(GTK_EDITABLE(entry), "All changes were already saved");
    } else if (res.empty()) {
        gtk_editable_set_text(GTK_EDITABLE(entry), "FAILED");
        gtk_widget_add_css_class(GTK_WIDGET(entry), "error");
    } else {
        gtk_editable_set_text(GTK_EDITABLE(entry), res[1].str().c_str());
    }

    g_signal_connect_object(gtk_builder_get_object(builder.get(), "closeBtn"), "clicked",
                            G_CALLBACK(+[](GtkButton* btn, gpointer w) { gtk_window_close(GTK_WINDOW(w)); }), window,
                            GConnectFlags(0));
    g_signal_connect_object(gtk_builder_get_object(builder.get(), "reportBtn"), "clicked",
                            G_CALLBACK(+[](GtkButton* btn, gpointer w) {
                                XojMsgBox::openURL(GTK_WINDOW(w), makeCrashReportURL().c_str());
                            }),
                            window, GConnectFlags(0));
    gtk_window_present(GTK_WINDOW(window));
}

auto main(int argc, char* argv[]) -> int {
#ifndef _WIN32
    if (argc >= 2 && std::string_view(argv[1]) == "--mcp-bridge") {
        const std::u8string bridgeU8 = (Util::getExePath() / "morexournal-mcp").u8string();
        const std::string bridgePath(char_cast(bridgeU8.c_str()));
        std::vector<char*> bridgeArgv;
        bridgeArgv.reserve(static_cast<size_t>(argc));
        bridgeArgv.push_back(const_cast<char*>(bridgePath.c_str()));
        for (int i = 2; i < argc; ++i) {
            bridgeArgv.push_back(argv[i]);
        }
        bridgeArgv.push_back(nullptr);
        execv(bridgePath.c_str(), bridgeArgv.data());
        std::cerr << "morexournal-wrapper: failed to exec " << bridgePath << ": " << std::strerror(errno) << '\n';
        return 1;
    }
#endif

    GError* err = nullptr;
    std::stringstream errorlog;
    errorlog.imbue(std::locale::classic());

    auto p = [&]() {
        static constexpr auto FLAGS = GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_PIPE
#ifdef _WIN32  // On Windows, STDERR_MERGE does not work. See https://gitlab.gnome.org/GNOME/glib/-/issues/3723
                                                       | G_SUBPROCESS_FLAGS_STDERR_PIPE
#else
                                                       | G_SUBPROCESS_FLAGS_STDERR_MERGE
#endif
        );

        std::vector<const char*> subargv;

        const std::u8string path = (Util::getExePath() / "morexournal").u8string();
        subargv.emplace_back(char_cast(path.c_str()));  // Data is owned by `path` - Do not delete it
        errorlog << "Executing \"" << char_cast(path);

#ifdef _WIN32
        std::vector<std::string> utf8_args;

        LPWSTR* szArglist;
        int nArgs;
        szArglist = CommandLineToArgvW(GetCommandLineW(), &nArgs);

        if (szArglist != nullptr) {
            // Start from 1 to skip program name
            for (int i = 1; i < nArgs; i++) {
                // Calculate required buffer size for UTF-8
                int size_needed = WideCharToMultiByte(CP_UTF8, 0, szArglist[i], -1, nullptr, 0, nullptr, nullptr);
                if (size_needed > 0) {
                    std::string utf8_arg(size_needed - 1, 0);  // -1 to exclude null terminator
                    WideCharToMultiByte(CP_UTF8, 0, szArglist[i], -1, &utf8_arg[0], size_needed, nullptr, nullptr);
                    utf8_args.push_back(std::move(utf8_arg));
                }
            }
            LocalFree(szArglist);

            // Add UTF-8 encoded arguments
            for (const auto& arg: utf8_args) {
                subargv.emplace_back(arg.c_str());
                errorlog << " " << arg;
            }
        } else {
            // Fallback to original argv if CommandLineToArgvW fails
            for (int i = 1; i < argc; i++) {
                subargv.emplace_back(argv[i]);
                errorlog << " " << argv[i];
            }
        }
#else
        for (int i = 1; i < argc; i++) {
            subargv.emplace_back(argv[i]);
            errorlog << " " << argv[i];
        }
#endif
        subargv.emplace_back(nullptr);
        errorlog << "\"" << std::endl;

        xoj::util::GObjectSPtr<GSubprocessLauncher> launcher(g_subprocess_launcher_new(FLAGS), xoj::util::adopt);
        g_subprocess_launcher_set_environ(launcher.get(), nullptr);  // Copies the host's environment
        g_subprocess_launcher_setenv(launcher.get(), "G_MESSAGES_DEBUG", G_LOG_DOMAIN, false);  // Print xopp debug
#ifdef __APPLE__
        // Inside MoreXournal.app, let dlopen() (e.g. LuaGObject loading GTK by name) find the bundled libraries.
        // The path is derived from the executable so the app works wherever the bundle lives.
        auto bundleLibs = Util::getExePath().parent_path() / "Resources" / "lib";
        std::error_code ec;  // Non-throwing overload: an unreadable path must not stop the app from starting
        if (fs::is_directory(bundleLibs, ec)) {
            g_subprocess_launcher_setenv(launcher.get(), "DYLD_LIBRARY_PATH", bundleLibs.c_str(), true);
        }
#endif

        return xoj::util::GObjectSPtr<GSubprocess>(g_subprocess_launcher_spawnv(launcher.get(), subargv.data(), &err),
                                                   xoj::util::adopt);
    }();

    int exitstatus = -1;

    if (err) {
        std::cerr << "Failed to start: " << err->message << std::endl;
        errorlog << "Failed to start: " << err->message << std::endl;
        g_error_free(err);
        err = nullptr;
    } else {
        GBytes* stdoutBytes = nullptr;
#ifdef _WIN32  // On Windows, STDERR_MERGE does not work. See https://gitlab.gnome.org/GNOME/glib/-/issues/3723
        GBytes* stderrBytes = nullptr;
#endif

        errorlog << "MoreXournal started with PID: " << g_subprocess_get_identifier(p.get()) << std::endl;

        g_subprocess_communicate(p.get(), nullptr, nullptr, &stdoutBytes,
#ifdef _WIN32  // On Windows, STDERR_MERGE does not work. See https://gitlab.gnome.org/GNOME/glib/-/issues/3723
                                 &stderrBytes,
#else
                                 nullptr,
#endif
                                 &err);
        const std::string stdoutBuffer = toString(stdoutBytes);
#ifdef _WIN32
        const std::string stderrBuffer = toString(stderrBytes);
#endif

        if (g_subprocess_get_if_exited(p.get())) {
            exitstatus = g_subprocess_get_exit_status(p.get());
            if (exitstatus == 0) [[likely]] {
                if (!stdoutBuffer.empty()) {
                    std::cout.write(stdoutBuffer.data(), as_signed(stdoutBuffer.size()));
                    std::cout.flush();
                }
#ifdef _WIN32
                if (!stderrBuffer.empty()) {
                    std::cerr.write(stderrBuffer.data(), as_signed(stderrBuffer.size()));
                    std::cerr.flush();
                }
#endif
                return 0;
            } else {
                std::cerr << "Exited with error status: " << exitstatus << std::endl;
                errorlog << "Exited with error status: " << exitstatus << std::endl;
            }
        }
        if (g_subprocess_get_if_signaled(p.get())) {
            auto sig = g_subprocess_get_term_sig(p.get());
            std::cerr << "Crashed with signal: " << sig << std::endl;
            errorlog << "Crashed with signal: " << sig << std::endl;
        }

        if (err) {
            errorlog << "    Error: " << err->message << std::endl;
            g_error_free(err);
            err = nullptr;
        }

        time_t lt = time(nullptr);
        errorlog << "    Date: " << ctime(&lt) << std::endl;

        errorlog << xoj::util::getVersionInfo();
        errorlog << "  (The GDK backend is probably printed out below)\n";

        errorlog << "\n*** Output: ***\n\n" << stdoutBuffer;

#ifdef _WIN32
        errorlog << "\n\n*** Cerr: ***\n\n" << stderrBuffer;
#endif
    }

    // The arguments, the output and the paths may contain any byte, but GTK only shows valid UTF-8
    const std::string log = errorlog.str();
    const auto validLog =
            xoj::util::OwnedCString::assumeOwnership(g_utf8_make_valid(log.data(), as_signed(log.size())));

    // Non-unique: if two windows crash, each one needs its own report
    GtkApplication* app = gtk_application_new("io.github.antopatanto.morexournal", G_APPLICATION_NON_UNIQUE);
    g_signal_connect_data(app, "activate", xoj::util::wrap_for_g_callback_v<activate>, new std::string(validLog.get()),
                          xoj::util::closure_notify_cb<std::string>, GConnectFlags(0));

    g_application_run(G_APPLICATION(app), 0, nullptr);
    g_object_unref(app);

    return exitstatus;
}
