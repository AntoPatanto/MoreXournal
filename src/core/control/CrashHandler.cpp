#include "CrashHandler.h"

#include <atomic>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

#ifndef _WIN32
#include <cerrno>

#include <fcntl.h>    // for fcntl
#include <poll.h>     // for poll
#include <pthread.h>  // for pthread_self, pthread_sigmask
#include <unistd.h>   // for alarm, pipe, read, write
#endif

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

void setEmergencyControl(const Control* ctrl) { control = ctrl; }

/// Unlike std::cerr this takes no lock, which the thread that crashed may hold
static void printMessage(std::string_view msg) {
#ifdef _WIN32
    std::cerr << msg << std::flush;
#else
    while (!msg.empty()) {
        const auto written = write(STDERR_FILENO, msg.data(), msg.size());
        if (written > 0) {
            msg.remove_prefix(static_cast<size_t>(written));
        } else if (errno != EINTR) {
            return;  // Nobody to tell
        }
    }
#endif
}

/// Does not allocate memory
static void printNumber(int number) {
    char digits[16];
    size_t pos = sizeof(digits);
    do {
        digits[--pos] = static_cast<char>('0' + number % 10);
        number /= 10;
    } while (number > 0 && pos > 0);
    printMessage({digits + pos, sizeof(digits) - pos});
}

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
        printMessage("Error: " + handler.getErrorMessage() + "\n");
        return false;
    }
    return true;
}

bool emergencySave() {
    const Control* ctrl = control;
    if (ctrl == nullptr) {
        return true;
    }

    if (!ctrl->getUndoRedoHandler()->isChanged() && ctrl->describePendingInput().empty()) {
        printMessage("There are no unsaved changes to recover\n");
        return true;
    }

    printMessage("Trying to emergency save the current open document...\n");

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
        printMessage("Successfully saved document to \"");
        printMessage(char_cast(filepath.u8string()));
        printMessage("\"\n");
    }
    return saved;
}

/// For the case that the user or the system ends the application: unlike after a crash, the recovery file can be
/// trusted
static bool emergencySaveBeforeClosing() {
    const Control* ctrl = control;
    if (!emergencySave()) {
        return false;
    }
    if (const auto autosave = ctrl ? ctrl->getLastAutosaveFile() : fs::path{}; !autosave.empty()) {
        try {
            SaveHandler::removeWithAttachments(autosave);
        } catch (const fs::filesystem_error& e) {
            printMessage(std::string("Could not delete the autosave file: ") + e.what() + "\n");
        }
    }
    return true;
}

using SaveFunction = bool (*)();

#ifndef _WIN32
/**
 * Does the emergency save in place of the thread that got the signal, which only waits for it.
 *
 * That thread was interrupted at any point, maybe while it held the lock of the heap. It could not allocate memory
 * then, and a stack overflow leaves it no space for the save. Another thread is not affected: glibc and macOS give it a
 * part of the heap with a lock of its own. If it still gets stuck, the wait ends after a while.
 *
 * Everything the signal handlers do with it is safe there.
 */
namespace saver {
static int requestPipe[2] = {-1, -1};
static int donePipe[2] = {-1, -1};
static pthread_t thread;
static std::atomic<bool> isRunning = false;
static std::atomic<SaveFunction> request = nullptr;
static pid_t processId = 0;
static constexpr int TIMEOUT_IN_S = 60;  ///< Way more than any document needs to be saved

static void finish() {
    while (write(donePipe[1], "x", 1) == -1 && errno == EINTR) {}
}

static void waitForRequest() {
    char c{};
    while (read(requestPipe[0], &c, 1) == -1 && errno == EINTR) {}
    request.load()();
    finish();
}

static bool openPipe(int (&fds)[2]) {
    return pipe(fds) == 0 && fcntl(fds[0], F_SETFD, FD_CLOEXEC) == 0 && fcntl(fds[1], F_SETFD, FD_CLOEXEC) == 0;
}

static void start() {
    processId = getpid();
    if (!openPipe(requestPipe) || !openPipe(donePipe)) {
        return;
    }
    // It must not be the one that is interrupted by a signal, unless it crashes itself
    sigset_t blocked;
    sigset_t old;
    sigfillset(&blocked);
    for (int sig: {SIGSEGV, SIGFPE, SIGILL, SIGABRT, SIGTRAP, SIGBUS}) {
        sigdelset(&blocked, sig);
    }
    pthread_sigmask(SIG_SETMASK, &blocked, &old);
    try {
        std::thread t(waitForRequest);
        thread = t.native_handle();
        t.detach();
        isRunning = true;
    } catch (const std::system_error& e) {
        g_warning("Could not start the thread for emergency saves: %s", e.what());
    }
    pthread_sigmask(SIG_SETMASK, &old, nullptr);
}

static bool isCurrentThread() { return isRunning && pthread_equal(pthread_self(), thread); }

static void requestAndWait(SaveFunction save) {
    if (SaveFunction none = nullptr; request.compare_exchange_strong(none, save)) {
        while (write(requestPipe[1], "x", 1) == -1 && errno == EINTR) {}
    }
    // The result stays in the pipe, so several threads can wait for it
    constexpr int STEP_IN_MS = 100;
    for (int waited = 0; waited < TIMEOUT_IN_S * 1000; waited += STEP_IN_MS) {
        struct pollfd fd{donePipe[0], POLLIN, 0};
        if (poll(&fd, 1, STEP_IN_MS) > 0) {
            return;
        }
    }
    printMessage("The emergency save takes too long, giving up\n");
}
}  // namespace saver

/// A child process has the signal handlers until it starts its program, but the document is not its business
static bool passOnInChildProcess(int sig) {
    if (getpid() == saver::processId) {
        return false;
    }
    std::signal(sig, SIG_DFL);
    raise(sig);  // It has its effect when the signal handler returns
    return true;
}

static pthread_t firstThread;
/// The signal of the first crash, if any. Set after firstThread.
static std::atomic<int> firstSignal = 0;

static void endWithFirstSignal() {
    const int sig = firstSignal;
    // For the system's default handling - we may get a coredump
    std::signal(sig, SIG_DFL);
    raise(sig);  // Not kill(): another thread may get that signal while this one already runs exit()
}

extern "C" void timeIsUp(int) {
    printMessage("[Crash Handler] This takes too long, giving up\n");
    if (firstSignal != 0) {
        endWithFirstSignal();
    }
    _exit(1);
}

/// Ends the process if a signal handler gets stuck, so that the wrapper can tell the user about the crash
static void setTimeLimit(unsigned int seconds) {
    std::signal(SIGALRM, timeIsUp);
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGALRM);
    pthread_sigmask(SIG_UNBLOCK, &set, nullptr);
    alarm(seconds);
}
#endif

/// Saves the document from within a signal handler
static void saveFromHandler(SaveFunction save) {
#ifndef _WIN32
    if (saver::isRunning) {
        saver::requestAndWait(save);
        return;
    }
#endif
    save();
}

extern "C" void forceClose(int sig) {
#ifndef _WIN32
    if (passOnInChildProcess(sig)) {
        return;
    }
    if (alreadyCrashed > 0) {
        return;  // The process is about to end anyway
    }
    setTimeLimit(saver::TIMEOUT_IN_S + 20);
#endif
    printMessage("Force close requested with signal ");
    printNumber(sig);
    printMessage("\n");
    saveFromHandler(emergencySaveBeforeClosing);
    exit(1);
}

static void printStacktrace() {
    std::cerr << xoj::util::getVersionInfo() << std::endl;

    std::cerr << "\nTry to get a stacktrace...\n";

    // Resolving the symbols takes the most memory and locks, so it comes after the document is safe
    Stacktrace::printStacktrace(std::cerr);
    std::cerr << std::endl;
}

/// Try to make an emergency save and print a backtrace
extern "C" void crashHandler(int sig) {
    const int crash = ++alreadyCrashed;

#ifndef _WIN32
    if (passOnInChildProcess(sig)) {
        return;
    }
    if (crash == 1) {
        setTimeLimit(saver::TIMEOUT_IN_S + 20);
        firstThread = pthread_self();
        firstSignal = sig;
    }
    // Come back here if the code below crashes the same way, to print the stacktrace nevertheless
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, sig);
    pthread_sigmask(SIG_UNBLOCK, &set, nullptr);
#endif

    printMessage("\n\n\n*************************************************************************\n\n"
                 "[Crash Handler] Crashed ");
    printNumber(crash);
    printMessage(" time(s) with signal ");
    printNumber(sig);
    printMessage("\n");

#ifndef _WIN32
    if (saver::isCurrentThread()) {
        static std::atomic<bool> stacktraceStarted = false;
        if (!stacktraceStarted.exchange(true)) {  // It may be what crashed
            printMessage("[Crash Handler] The emergency save crashed\n");
            printStacktrace();
        }
        saver::finish();
        while (true) {
            pause();  // The first thread that crashed ends the process
        }
    }
    if (firstSignal == 0 || !pthread_equal(pthread_self(), firstThread)) {
        while (true) {
            pause();  // Do not interrupt the save
        }
    }
#endif

    if (crash == 1) {  // Avoid a loop in case we crash again on emergencySave()
        saveFromHandler(emergencySave);
    }
    static std::atomic<bool> stacktraceStarted = false;
    if (!stacktraceStarted.exchange(true)) {  // It may be what crashed
#ifndef _WIN32
        // Unlike the save, this waits forever if this thread was interrupted while it held the lock of the heap
        setTimeLimit(20);
#endif
        printStacktrace();
    }

#ifndef _WIN32
    endWithFirstSignal();
#endif

    exit(crash);
}

void installCrashHandlers() {
#ifdef _WIN32
    const auto install = [](int sig, void (*handler)(int)) { std::signal(sig, handler); };
#else
    saver::start();

    // Without a stack of its own, the handler could not run after a stack overflow
    static char stack[256 * 1024];
    stack_t altStack{};
    altStack.ss_sp = stack;
    altStack.ss_size = sizeof(stack);
    sigaltstack(&altStack, nullptr);
    const auto install = [](int sig, void (*handler)(int)) {
        struct sigaction action{};
        action.sa_handler = handler;
        action.sa_flags = SA_RESTART | SA_ONSTACK;
        sigemptyset(&action.sa_mask);
        sigaction(sig, &action, nullptr);
    };
#endif
    install(SIGTERM, forceClose);
    install(SIGINT, forceClose);
    install(SIGSEGV, crashHandler);
    install(SIGFPE, crashHandler);
    install(SIGILL, crashHandler);
    install(SIGABRT, crashHandler);
#ifdef SIGTRAP
    install(SIGTRAP, crashHandler);
#endif
}
