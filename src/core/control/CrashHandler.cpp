#include "CrashHandler.h"

#ifndef _WIN32
#include <unistd.h>  // for alarm
#endif

#include <atomic>
#include <cerrno>
#include <csignal>
#include <iostream>
#include <string>

#ifndef _WIN32
#include <fcntl.h>     // for open
#include <sys/file.h>  // for flock
#include <sys/stat.h>  // for fstat
#include <unistd.h>    // for close
#endif

#include "control/xojfile/SaveHandler.h"  // for SaveHandler
#include "undo/UndoRedoHandler.h"         // for UndoRedoHandler
#include "util/PathUtil.h"
#include "util/Stacktrace.h"
#include "util/Util.h"  // for getPid
#include "util/VersionInfo.h"

#include "Control.h"     // for Control
#include "filesystem.h"  // for path

static std::atomic<const Control*> control = nullptr;
static std::atomic<int> alreadyCrashed = 0;

extern "C" void forceClose(int sig) {
    g_warning("Force close requested with signal %i", sig);
    emergencySave();
    exit(1);
}

void setEmergencyControl(const Control* ctrl) { control = ctrl; }

#ifndef _WIN32
static int claimedRecoveryFile = -1;
#endif

void releaseRecoveryFile() {
#ifndef _WIN32
    if (claimedRecoveryFile != -1) {
        close(claimedRecoveryFile);
        claimedRecoveryFile = -1;
    }
#endif
}

bool claimRecoveryFile(const fs::path& file) {
#ifdef _WIN32
    // shortcut: two windows may offer the same file here, use LockFileEx() if that turns out to be a problem
    return true;
#else
    releaseRecoveryFile();
    // The system releases the lock when this process ends, no matter how
    claimedRecoveryFile = open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (claimedRecoveryFile == -1) {
        return errno != ENOENT;
    }
    if (flock(claimedRecoveryFile, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK) {
        return false;
    }
    // The window that had the lock may have deleted the file just before it was released
    struct stat st{};
    return fstat(claimedRecoveryFile, &st) != 0 || st.st_nlink > 0;
#endif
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

    if (!ctrl->getUndoRedoHandler()->isChanged()) {
        std::cerr << "There are no unsaved changes to recover" << std::endl;
        return;
    }

    std::cerr << "Trying to emergency save the current open document..." << std::endl;

    const Document* doc = ctrl->getDocument();
    // If the document itself comes from a recovery file, that one can be replaced
    const auto filepath = ctrl->getRecoveryFile().empty() ? makeRecoveryFilePath() : ctrl->getRecoveryFile();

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
