#include "CrashHandler.h"

#ifndef _WIN32
#include <unistd.h>  // for alarm
#endif

#include <atomic>
#include <csignal>
#include <iostream>
#include <optional>
#include <string>

#include "control/xojfile/SaveHandler.h"  // for SaveHandler
#include "undo/UndoRedoHandler.h"         // for UndoRedoHandler
#include "util/FileLock.h"                // for FileLock
#include "util/PathUtil.h"
#include "util/Stacktrace.h"
#include "util/StringUtils.h"  // for char_cast, startsWith
#include "util/Util.h"         // for getPid
#include "util/VersionInfo.h"

#include "Control.h"     // for Control
#include "filesystem.h"  // for path

/// Name of the recovery files in the configuration folder. Files without a suffix come from older versions.
static constexpr const char* RECOVERY_FILE_PREFIX = "emergencysave";

static std::atomic<const Control*> control = nullptr;
static std::atomic<int> alreadyCrashed = 0;

extern "C" void forceClose(int sig) {
    g_warning("Force close requested with signal %i", sig);
    emergencySave();
    exit(1);
}

void setEmergencyControl(const Control* ctrl) { control = ctrl; }

static std::optional<xoj::util::FileLock> claimedRecoveryFile;

void releaseRecoveryFile() { claimedRecoveryFile.reset(); }

bool claimRecoveryFile(const fs::path& file) {
    releaseRecoveryFile();
    claimedRecoveryFile = xoj::util::FileLock::tryLock(file);
    return claimedRecoveryFile.has_value();
}

bool isEmergencySave(const fs::path& file) {
    return StringUtils::startsWith(char_cast(file.filename().u8string()), RECOVERY_FILE_PREFIX);
}

/// Every window is a process of its own, and several may be closed at once: they must not share the file
static fs::path makeRecoveryFilePath() {
    // The process id alone is not enough: inside a Flatpak it is the same for all windows
    static const auto NAME = std::string(RECOVERY_FILE_PREFIX) + "-" + std::to_string(Util::getPid()) + "-" +
                             std::to_string(g_random_int()) + ".xopp";
    return Util::getConfigFile(NAME);
}

static bool writeRecoveryFile(const Document* doc, const fs::path& filepath, const FloatingElements& floating) {
    SaveHandler handler;
    handler.prepareSave(doc, filepath, floating);
    handler.saveTo(filepath);

    if (!handler.getErrorMessage().empty()) {
        std::cerr << "Error: " << handler.getErrorMessage() << std::endl;
        return false;
    }
    return true;
}

void emergencySave() {
    const Control* ctrl = control;
    if (ctrl == nullptr) {
        return;
    }

    if (!ctrl->getUndoRedoHandler()->isChanged() && ctrl->describePendingInput().empty()) {
        std::cerr << "There are no unsaved changes to recover" << std::endl;
        return;
    }

    std::cerr << "Trying to emergency save the current open document..." << std::endl;

    const Document* doc = ctrl->getDocument();
    // If the document itself comes from such a file, that one can be replaced. An autosave cannot: the next start would
    // not find it unless the same note is opened.
    const auto& current = ctrl->getRecoveryFile();
    const auto filepath = !current.empty() && isEmergencySave(current) ? current : makeRecoveryFilePath();

    // The selection may be what crashed. So write the document without it first, and replace that file if all is well.
    bool saved = writeRecoveryFile(doc, filepath, {});
    if (const auto floating = ctrl->getFloatingElements(); !floating.elements.empty()) {
        saved = writeRecoveryFile(doc, filepath, floating) || saved;
    }

    if (saved) {
        std::cerr << "Successfully saved document to \"" << char_cast(filepath.u8string()) << "\"" << std::endl;
    }
}


/// Try to make an emergency save and print a backtrace
extern "C" void crashHandler(int sig) {
    int crash = ++alreadyCrashed;

#ifndef _WIN32
    if (crash == 1) {
        // Nothing below is safe in a signal handler. If the crash happened while a lock was held (the one of the heap
        // or of stderr, say), it may wait forever: end the process then, so that the wrapper can tell the user about
        // the crash.
        std::signal(SIGALRM, SIG_DFL);
        constexpr unsigned int TIMEOUT_IN_SECONDS = 60;  // Way more than any document needs to be saved
        alarm(TIMEOUT_IN_SECONDS);
    }
    // Come back here if emergencySave() crashes the same way, to print the stacktrace nevertheless
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, sig);
    sigaddset(&set, SIGALRM);
    pthread_sigmask(SIG_UNBLOCK, &set, nullptr);
#endif

    std::cerr << "\n\n\n*************************************************************************\n\n";
    std::cerr << "[Crash Handler] Crashed " << crash << " time(s) with signal " << sig << std::endl;
    if (crash == 1) {  // Avoid a loop in case we crash again on emergencySave()
        emergencySave();
    }
    static std::atomic<bool> stacktraceStarted = false;
    if (!stacktraceStarted.exchange(true)) {  // It may be what crashed
        std::cerr << xoj::util::getVersionInfo() << std::endl;

        std::cerr << "\nTry to get a stacktrace...\n";

        // Resolving the symbols takes the most memory and locks, so it comes after the document is safe
        Stacktrace::printStacktrace(std::cerr);
        std::cerr << std::endl;
    }

#ifndef _WIN32
    // Forward the signal for the system's default handling - we may get a coredump
    std::signal(sig, SIG_DFL);
    kill(getpid(), sig);
#endif

    exit(crash);
}

void installCrashHandlers() {
    std::signal(SIGTERM, forceClose);
    std::signal(SIGINT, forceClose);
    std::signal(SIGSEGV, crashHandler);
    std::signal(SIGFPE, crashHandler);
    std::signal(SIGILL, crashHandler);
    std::signal(SIGABRT, crashHandler);
#ifdef SIGTRAP
    std::signal(SIGTRAP, crashHandler);
#endif
}
