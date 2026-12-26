/*
 * MoreXournal
 *
 * Saving, autosaving, closing and recovering documents in the real application
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#ifndef _WIN32
#include <csignal>

#include <sys/resource.h>
#endif

#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/CrashHandler.h"
#include "control/RecentManager.h"
#include "control/ToolHandler.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "dialog/GtkTest.h"
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/PositionInputData.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/InsertUndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "util/PathUtil.h"

#include "config-test.h"
#include "filesystem.h"

namespace {

class TestControl: public Control {
public:
    using Control::Control;
    using Control::startSaving;
    void autosave() { Control::autosaveCallback(this); }
};

struct App {
    GladeSearchpath gladeSearchPath;
    std::unique_ptr<TestControl> control;
    std::unique_ptr<MainWindow> window;
    fs::path dir;

    explicit App(GtkApplication* app):
            dir(Util::getTmpDirSubfolder() / ("save-test-" + std::to_string(g_random_int()))) {
        fs::create_directories(dir);
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
        gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        control = std::make_unique<TestControl>(G_APPLICATION(app), &gladeSearchPath);
        window = std::make_unique<MainWindow>(&gladeSearchPath, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&gladeSearchPath);
        gtk_window_resize(GTK_WINDOW(window->getWindow()), 900, 900);
        window->show(nullptr);
        control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        control->getScheduler()->start();
        pump(100);
        window->getXournal()->layoutPages();
        pump(50);
        // If only this test was built, some resources are missing and the application says so
        while (GtkDialog* dialog = findDialog()) {
            gtk_dialog_response(dialog, GTK_RESPONSE_OK);
            pump(20);
        }
        window->getXournal()->getLayout()->updateVisibility();
    }

    ~App() {
        window->getXournal()->clearSelection();
        control->getScheduler()->stop();
        pump(10);  // jobs that have just finished
        window.reset();
        control.reset();
        for (const auto& entry: fs::directory_iterator(dir)) {
            RecentManager::removeRecentFileFilename(entry.path());
        }
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    static void pump(int64_t ms) {
        const int64_t deadline = g_get_monotonic_time() + ms * 1000;
        do {
            while (g_main_context_iteration(nullptr, FALSE)) {}
            g_usleep(500);
        } while (g_get_monotonic_time() < deadline);
    }
    template <class F>
    static bool pumpUntil(F&& condition) {
        const int64_t deadline = g_get_monotonic_time() + 20 * G_USEC_PER_SEC;
        while (!condition() && g_get_monotonic_time() < deadline) {
            pump(1);
        }
        return condition();
    }

    Document* doc() { return control->getDocument(); }
    bool changed() { return control->getUndoRedoHandler()->isChanged(); }
    Layer* layer() { return doc()->getPage(0)->getSelectedLayer(); }
    XojPageView* view() { return window->getXournal()->getViewFor(0); }

    /// A vertical line, added like a tool does it
    const Stroke* draw(double x) {
        auto s = std::make_unique<Stroke>();
        s->addPoint(Point(x, 100));
        s->addPoint(Point(x, 150));
        const Stroke* res = s.get();
        control->getUndoRedoHandler()->addUndoAction(
                std::make_unique<InsertUndoAction>(doc()->getPage(0), layer(), s.get()));
        std::lock_guard lock(*doc());
        layer()->addElement(std::move(s));
        return res;
    }

    void setPath(const fs::path& path) {
        std::lock_guard lock(*doc());
        doc()->setFilepath(path);
    }

    bool save() {
        std::optional<bool> result;
        control->save([&](bool ok) { result = ok; });
        EXPECT_TRUE(pumpUntil([&] { return result.has_value(); }));
        return result.value_or(false);
    }

    PositionInputData position(double x, double y) {
        const double zoom = window->getXournal()->getZoom();
        PositionInputData pos{};
        pos.x = x * zoom;
        pos.y = y * zoom;
        pos.pressure = Point::NO_PRESSURE;
        pos.timestamp = static_cast<guint32>(g_get_monotonic_time() / 1000);
        return pos;
    }

    /// @return nullptr if there is none
    static GtkDialog* findDialog() {
        GList* windows = gtk_window_list_toplevels();
        GtkDialog* res = nullptr;
        for (GList* l = windows; l; l = l->next) {
            if (GTK_IS_MESSAGE_DIALOG(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
                res = GTK_DIALOG(l->data);
            }
        }
        g_list_free(windows);
        return res;
    }
    static void respond(int response) {
        ASSERT_TRUE(pumpUntil([] { return findDialog() != nullptr; }));
        gtk_dialog_response(findDialog(), response);
        pump(20);
    }
};

/// The x coordinates of the strokes on the first page of the file
std::vector<double> strokesIn(const fs::path& path) {
    std::vector<double> res;
    auto doc = LoadHandler{}.loadDocument(path);
    for (const Element* e: doc->getPage(0)->getSelectedLayer()->getElementsView()) {
        res.push_back(static_cast<const Stroke*>(e)->getPoint(0).x);
    }
    return res;
}
using Xs = std::vector<double>;

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

}  // namespace

#define SAVE_TEST(NAME)                                 \
    class SaveTest_##NAME: public GtkTest {             \
        void runTest(GtkApplication* gtkApp) override { \
            App app(gtkApp);                            \
            body(app);                                  \
        }                                               \
        void body(App& app);                            \
    };                                                  \
    TEST_F(SaveTest_##NAME, works) {}                   \
    void SaveTest_##NAME::body(App& app)

SAVE_TEST(whatIsDrawnWhileSavingStaysUnsaved) {
    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    app.draw(10);

    std::optional<bool> result;
    app.control->save([&](bool ok) { result = ok; });
    EXPECT_FALSE(app.control->isBusy());
    app.draw(20);  // the job cannot be finished: that takes an iteration of the main loop
    ASSERT_TRUE(App::pumpUntil([&] { return result.has_value(); }));
    EXPECT_TRUE(*result);
    EXPECT_EQ(strokesIn(path), Xs{10});
    EXPECT_TRUE(app.changed());

    EXPECT_TRUE(app.save());
    EXPECT_EQ(strokesIn(path), (Xs{10, 20}));
    EXPECT_FALSE(app.changed());
}

SAVE_TEST(savingDoesNotCutAStrokeThatIsBeingDrawn) {
    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    app.control->getToolHandler()->selectTool(TOOL_PEN);
    app.control->getToolHandler()->setDrawingType(DRAWING_TYPE_DEFAULT);
    app.view()->onButtonPressEvent(app.position(50, 100));
    app.view()->onMotionNotifyEvent(app.position(100, 100));
    EXPECT_TRUE(app.save());
    app.view()->onMotionNotifyEvent(app.position(150, 100));
    app.view()->onMotionNotifyEvent(app.position(200, 100));
    app.view()->onButtonReleaseEvent(app.position(200, 100));

    ASSERT_EQ(app.layer()->getElementsView().size(), 1U);
    EXPECT_NEAR(app.layer()->getElementsView()[0]->getBoundingBox().width, 150, 5);
    EXPECT_TRUE(app.changed());
    EXPECT_TRUE(app.save());
    EXPECT_EQ(strokesIn(path).size(), 1U);
}

SAVE_TEST(closingWaitsForTheRunningSave) {
    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    app.draw(10);

    std::vector<std::string> events;
    app.control->save([&](bool ok) { events.push_back(ok ? "saved" : "failed"); });
    app.control->save([&](bool ok) { events.push_back(ok ? "saved" : "failed"); });
    app.control->close([&](bool ok) { events.push_back(ok ? "closed" : "open"); }, true);
    EXPECT_TRUE(events.empty());
    ASSERT_TRUE(App::pumpUntil([&] { return events.size() == 3; }));
    EXPECT_EQ(events, (std::vector<std::string>{"saved", "saved", "closed"}));
    EXPECT_EQ(App::findDialog(), nullptr);
    EXPECT_EQ(strokesIn(path), Xs{10});
}

SAVE_TEST(closingAsksAgainIfSomethingWasDrawnWhileSaving) {
    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    ASSERT_TRUE(app.save());
    app.draw(10);

    std::optional<bool> closed;
    app.control->close([&](bool ok) { closed = ok; }, true);
    ASSERT_NE(App::findDialog(), nullptr);
    app.control->getScheduler()->lock();        // keeps the save from finishing before the test has drawn
    gtk_dialog_response(App::findDialog(), 1);  // Save
    EXPECT_TRUE(App::pumpUntil([&] { return app.control->isSavingDocument(); }));
    app.draw(20);
    app.control->getScheduler()->unlock();
    ASSERT_TRUE(App::pumpUntil([&] { return !app.control->isSavingDocument(); }));
    App::pump(20);
    EXPECT_FALSE(closed.has_value());
    App::respond(1);  // Save, again
    ASSERT_TRUE(App::pumpUntil([&] { return closed.has_value(); }));
    EXPECT_TRUE(*closed);
    EXPECT_EQ(strokesIn(path), (Xs{10, 20}));
}

SAVE_TEST(failedSaveAsLeavesTheDocumentWhereItWas) {
    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    app.draw(10);
    ASSERT_TRUE(app.save());
    app.draw(20);

    std::optional<bool> result;
    app.control->startSaving(app.dir / "missing" / "b.xopp", [&](bool ok) { result = ok; });
    ASSERT_TRUE(App::pumpUntil([&] { return result.has_value(); }));
    EXPECT_FALSE(*result);
    App::respond(GTK_RESPONSE_OK);  // error message
    EXPECT_EQ(app.doc()->getFilepath(), path);
    EXPECT_TRUE(app.changed());
    EXPECT_EQ(strokesIn(path), Xs{10});

    EXPECT_TRUE(app.save());
    EXPECT_EQ(strokesIn(path), (Xs{10, 20}));
}

SAVE_TEST(asksBeforeOverwritingTheChangesOfAnotherWindow) {
    enum { OVERWRITE = 1 };
    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    app.draw(10);
    ASSERT_TRUE(app.save());
    app.draw(20);
    std::ofstream(path, std::ios::binary) << "written by another window";

    std::optional<bool> result;
    app.control->save([&](bool ok) { result = ok; });
    App::respond(GTK_RESPONSE_DELETE_EVENT);
    ASSERT_TRUE(result.has_value());
    EXPECT_FALSE(*result);
    EXPECT_EQ(read(path), "written by another window");
    EXPECT_TRUE(app.changed());

    // The autosave neither asks nor touches the file
    app.control->autosave();
    const auto autosave = app.dir / ".a.autosave.xopp";
    ASSERT_TRUE(App::pumpUntil([&] { return fs::exists(autosave); }));
    App::pump(20);
    EXPECT_EQ(App::findDialog(), nullptr);
    EXPECT_EQ(read(path), "written by another window");
    EXPECT_EQ(strokesIn(autosave), (Xs{10, 20}));

    result.reset();
    app.control->save([&](bool ok) { result = ok; });
    App::respond(OVERWRITE);
    ASSERT_TRUE(App::pumpUntil([&] { return result.has_value(); }));
    EXPECT_TRUE(*result);
    EXPECT_EQ(strokesIn(path), (Xs{10, 20}));
}

SAVE_TEST(autosaveKeepsTheSelectionAndWritesIt) {
    app.setPath(app.dir / "a.xopp");
    app.draw(10);
    const Stroke* selected = app.draw(20);
    app.draw(30);
    auto sel = SelectionFactory::createFromElementOnActiveLayer(app.control.get(), app.doc()->getPage(0), app.view(),
                                                                selected);
    sel->setTransient(true);
    app.window->getXournal()->setSelection(sel.release());
    const EditSelection* before = app.window->getXournal()->getSelection();
    ASSERT_TRUE(before);
    app.window->getXournal()->getSelection()->moveSelection(5, 0);

    app.control->autosave();
    const auto autosave = app.dir / ".a.autosave.xopp";
    ASSERT_TRUE(App::pumpUntil([&] { return !app.control->getUndoRedoHandler()->isChangedAutosave(); }));
    EXPECT_EQ(app.window->getXournal()->getSelection(), before);
    EXPECT_EQ(strokesIn(autosave), (Xs{10, 25, 30}));
    EXPECT_TRUE(app.changed());
    EXPECT_FALSE(fs::exists(app.dir / "a.xopp"));

    // It is deleted when the application ends
    app.window->getXournal()->clearSelection();
    app.control->deleteLastAutosaveFile();
    EXPECT_FALSE(fs::exists(autosave));
}

SAVE_TEST(failedAutosaveIsTriedAgain) {
    app.setPath(app.dir / "missing" / "a.xopp");
    app.draw(10);
    app.control->autosave();
    App::respond(GTK_RESPONSE_OK);
    EXPECT_TRUE(app.control->getUndoRedoHandler()->isChangedAutosave());

    // It says so only once
    app.control->autosave();
    App::pump(200);
    EXPECT_EQ(App::findDialog(), nullptr);

    fs::create_directories(app.dir / "missing");
    app.control->autosave();
    ASSERT_TRUE(App::pumpUntil([&] { return !app.control->getUndoRedoHandler()->isChangedAutosave(); }));
    EXPECT_EQ(strokesIn(app.dir / "missing" / ".a.autosave.xopp"), Xs{10});
}

SAVE_TEST(recoveredDocumentIsUnsavedAndItsFileIsKept) {
    const auto recovery = app.dir / "emergencysave-1-2.xopp";
    app.setPath(recovery);
    app.draw(10);
    ASSERT_TRUE(app.save());

    app.control->openFileWithoutSavingTheCurrentDocument(recovery, false, -1, [&](bool ok) {
        ASSERT_TRUE(ok);
        app.control->documentRecovered(recovery);
    });
    EXPECT_TRUE(app.changed());
    EXPECT_TRUE(app.doc()->getFilepath().empty());
    EXPECT_TRUE(fs::exists(recovery));

    // If the application crashes again, the file has the new state, with what is selected at the moment
    const Stroke* selected = app.draw(20);
    app.window->getXournal()->setSelection(SelectionFactory::createFromElementOnActiveLayer(
                                                   app.control.get(), app.doc()->getPage(0), app.view(), selected)
                                                   .release());
    emergencySave();
    EXPECT_EQ(strokesIn(recovery), (Xs{10, 20}));

    app.setPath(app.dir / "a.xopp");
    EXPECT_TRUE(app.save());
    EXPECT_FALSE(app.changed());
    EXPECT_FALSE(fs::exists(recovery));
    EXPECT_EQ(strokesIn(app.dir / "a.xopp"), (Xs{10, 20}));
}

SAVE_TEST(openedImageIsNotTheFileToSaveTo) {
    const auto image = app.dir / "photo.png";
    fs::copy_file(GET_TESTFILE(u8"load/pages.xopp.bg_1.png"), image);
    const auto before = read(image);
    app.control->openFileWithoutSavingTheCurrentDocument(image, false, -1, [](bool ok) { EXPECT_TRUE(ok); });
    EXPECT_TRUE(app.doc()->getFilepath().empty());
    EXPECT_TRUE(app.doc()->getPage(0)->getBackgroundType().isImagePage());
    EXPECT_EQ(read(image), before);
}

SAVE_TEST(unfinishedSplineIsSaved) {
    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    app.control->getToolHandler()->selectTool(TOOL_PEN);
    app.control->getToolHandler()->setDrawingType(DRAWING_TYPE_SPLINE);
    for (double x: {50., 100., 150.}) {
        const auto pos = app.position(x, 100 + x);
        app.view()->onButtonPressEvent(pos);
        app.view()->onButtonReleaseEvent(pos);
    }
    EXPECT_FALSE(app.changed());

    EXPECT_TRUE(app.save());
    ASSERT_EQ(strokesIn(path).size(), 1U);
    EXPECT_NEAR(strokesIn(path)[0], 50, 1);
    EXPECT_FALSE(app.changed());
    app.control->getToolHandler()->setDrawingType(DRAWING_TYPE_DEFAULT);
}

SAVE_TEST(elementsMovedByTheVerticalSpaceToolAreSaved) {
    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    app.draw(10);
    app.control->getToolHandler()->selectTool(TOOL_VERTICAL_SPACE);
    ASSERT_FALSE(app.view()->getVisiblePart().empty());
    app.view()->onButtonPressEvent(app.position(200, 50));
    app.view()->onMotionNotifyEvent(app.position(200, 80));
    ASSERT_FALSE(app.layer()->isAnnotated());

    app.control->autosave();
    ASSERT_TRUE(App::pumpUntil([&] { return !app.control->getUndoRedoHandler()->isChangedAutosave(); }));
    EXPECT_FALSE(app.layer()->isAnnotated());  // the drag goes on
    EXPECT_EQ(strokesIn(app.dir / ".a.autosave.xopp"), Xs{10});

    EXPECT_TRUE(app.save());
    EXPECT_EQ(strokesIn(path), Xs{10});
    app.view()->onButtonReleaseEvent(app.position(200, 80));
    EXPECT_EQ(app.layer()->getElementsView().size(), 1U);
}

#ifndef _WIN32
SAVE_TEST(quittingShowsThatTheSettingsWereNotSaved) {
    app.draw(10);
    struct rlimit oldLimit{};
    ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &oldLimit), 0);
    struct rlimit smallLimit = oldLimit;
    smallLimit.rlim_cur = 1024;
    auto oldSignal = std::signal(SIGXFSZ, SIG_IGN);
    ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &smallLimit), 0);
    Settings* settings = app.control->getSettings();
    settings->transactionStart();  // saved by quit() only
    settings->setAutosaveTimeout(settings->getAutosaveTimeout() == 7 ? 8 : 7);
    app.control->quit();
    App::pump(50);
    setrlimit(RLIMIT_FSIZE, &oldLimit);
    std::signal(SIGXFSZ, oldSignal);

    auto messageOnScreen = [] {
        gchar* text = nullptr;
        if (GtkDialog* dialog = App::findDialog()) {
            g_object_get(dialog, "text", &text, nullptr);
        }
        std::string res = text ? text : "";
        g_free(text);
        return res;
    };
    ASSERT_FALSE(settings->getLastSaveError().empty());
    EXPECT_EQ(messageOnScreen(), settings->getLastSaveError());
    EXPECT_GT(app.doc()->getPageCount(), 0U);

    // Quitting goes on when the message is closed, and the message was shown only once
    App::respond(GTK_RESPONSE_DELETE_EVENT);
    EXPECT_NE(messageOnScreen().find("not saved yet"), std::string::npos);
    App::respond(2);  // Discard
    EXPECT_EQ(app.doc()->getPageCount(), 0U);
    EXPECT_EQ(App::findDialog(), nullptr);
}
#endif
