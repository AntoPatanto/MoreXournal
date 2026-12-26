/*
 * MoreXournal
 *
 * Saving, autosaving, closing and recovering documents in the real application
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>

#include <cairo-pdf.h>
#ifndef _WIN32
#include <csignal>

#include <sys/resource.h>
#endif

#include <gtk/gtk.h>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "control/AutosaveFiles.h"
#include "control/Control.h"
#include "control/CrashHandler.h"
#include "control/RecentManager.h"
#include "control/ToolHandler.h"
#include "control/XournalMain.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "control/tools/TextEditor.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "dialog/GtkTest.h"
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/inputdevices/PositionInputData.h"
#include "model/BackgroundImage.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/PageType.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "pdf/base/XojPdfExport.h"
#include "pdf/base/XojPdfExportFactory.h"
#include "undo/InsertUndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "util/PathUtil.h"
#include "util/raii/CStringWrapper.h"

#include "config-features.h"
#include "config-test.h"
#include "filesystem.h"

#ifdef ENABLE_QPDF
#include "pdf/base/QPdfExport.h"
#endif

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

    /// Sends a button or motion event to the canvas, as if it came from the X server
    void sendMouse(GdkEventType type, double x, double y) {
        GtkWidget* canvas = window->getXournal()->getWidget();
        const auto origin = view()->getPixelPosition();
        const double zoom = window->getXournal()->getZoom();
        GdkDevice* pointer = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(canvas)));
        GdkEvent* event = gdk_event_new(type);
        event->any.window = GDK_WINDOW(g_object_ref(gtk_widget_get_window(canvas)));
        const double wx = origin.x + x * zoom;
        const double wy = origin.y + y * zoom;
        const auto time = static_cast<guint32>(g_get_monotonic_time() / 1000);
        if (type == GDK_MOTION_NOTIFY) {
            event->motion.x = wx;
            event->motion.y = wy;
            event->motion.time = time;
            event->motion.state = GDK_BUTTON1_MASK;
            event->motion.device = pointer;
        } else {
            event->button.x = wx;
            event->button.y = wy;
            event->button.time = time;
            event->button.button = 1;
            event->button.state = type == GDK_BUTTON_RELEASE ? GDK_BUTTON1_MASK : GdkModifierType{};
            event->button.device = pointer;
        }
        gdk_event_set_source_device(event, pointer);
        gtk_main_do_event(event);
        gdk_event_free(event);
        pump(5);
    }

    /// Opens a document with one page and an attached PDF, which is saved to the given path
    void saveDocumentWithAttachedPdf(const fs::path& path) {
        const auto pdf = dir / "book.pdf";
        cairo_surface_t* surface = cairo_pdf_surface_create(char_cast(pdf.u8string().c_str()), 300, 300);
        cairo_t* cr = cairo_create(surface);
        cairo_rectangle(cr, 10, 10, 20, 20);
        cairo_fill(cr);
        cairo_show_page(cr);
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        control->openFileWithoutSavingTheCurrentDocument(pdf, true, -1, [](bool ok) { EXPECT_TRUE(ok); });
        setPath(path);
        draw(10);
        EXPECT_TRUE(save());
        fs::remove(pdf);
    }

    /// Sends a key to the text editor
    void type(guint key) {
        ASSERT_NE(window->getXournal()->getTextEditor(), nullptr);
        GdkEvent* event = gdk_event_new(GDK_KEY_PRESS);
        event->key.window = GDK_WINDOW(g_object_ref(gtk_widget_get_window(window->getXournal()->getWidget())));
        event->key.keyval = key;
        view()->onKeyPressEvent(KeyEvent{key, GdkModifierType{}, event});
        gdk_event_free(event);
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
    static GtkFileChooser* findFileChooser() {
        GList* windows = gtk_window_list_toplevels();
        GtkFileChooser* res = nullptr;
        for (GList* l = windows; l; l = l->next) {
            if (GTK_IS_FILE_CHOOSER_DIALOG(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
                res = GTK_FILE_CHOOSER(l->data);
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

/// The autosave files of a note called "a.xopp" in this folder
std::vector<fs::path> autosavesIn(const fs::path& dir) {
    std::vector<fs::path> res;
    for (const auto& entry: fs::directory_iterator(dir)) {
        const auto name = entry.path().filename().string();
        if (name.starts_with(".a.autosave") && name.ends_with(".xopp")) {
            res.push_back(entry.path());
        }
    }
    return res;
}
/// The one autosave file in this folder
fs::path autosaveIn(const fs::path& dir) {
    const auto files = autosavesIn(dir);
    EXPECT_EQ(files.size(), 1U);
    return files.empty() ? fs::path{} : files.front();
}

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
    app.sendMouse(GDK_BUTTON_PRESS, 50, 100);
    app.sendMouse(GDK_MOTION_NOTIFY, 100, 100);

    app.control->getScheduler()->lock();  // the save does not end before the pen is lifted
    std::optional<bool> result;
    app.control->save([&](bool ok) { result = ok; });
    app.sendMouse(GDK_MOTION_NOTIFY, 150, 100);
    app.sendMouse(GDK_MOTION_NOTIFY, 200, 100);
    app.sendMouse(GDK_BUTTON_RELEASE, 200, 100);
    EXPECT_FALSE(result.has_value());
    app.control->getScheduler()->unlock();
    ASSERT_TRUE(App::pumpUntil([&] { return result.has_value(); }));
    EXPECT_TRUE(*result);

    ASSERT_EQ(app.layer()->getElementsView().size(), 1U);
    EXPECT_NEAR(app.layer()->getElementsView()[0]->getBoundingBox().width, 150, 5);
    EXPECT_TRUE(app.changed());

    // The next stroke is not lost either
    app.sendMouse(GDK_BUTTON_PRESS, 50, 200);
    app.sendMouse(GDK_MOTION_NOTIFY, 100, 200);
    app.sendMouse(GDK_BUTTON_RELEASE, 100, 200);
    EXPECT_EQ(app.layer()->getElementsView().size(), 2U);
    EXPECT_TRUE(app.save());
    EXPECT_EQ(strokesIn(path).size(), 2U);
}

SAVE_TEST(savingAgainIncludesWhatIsNotFinishedYet) {
    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    app.draw(10);

    // Every input begins while a save is running, and "Save" is chosen again before that save ends
    auto saveTwice = [&](auto&& input) {
        std::vector<bool> results;
        app.control->getScheduler()->lock();
        app.control->save([&](bool ok) { results.push_back(ok); });
        input();
        app.control->save([&](bool ok) { results.push_back(ok); });
        app.control->getScheduler()->unlock();
        ASSERT_TRUE(App::pumpUntil([&] { return results.size() == 2; }));
        EXPECT_EQ(results, (std::vector<bool>{true, true}));
        EXPECT_FALSE(app.changed());
    };
    auto elementsInFile = [&] {
        return LoadHandler{}.loadDocument(path)->getPage(0)->getSelectedLayer()->getElementsView().size();
    };

    app.control->getToolHandler()->selectTool(TOOL_PEN);
    app.control->getToolHandler()->setDrawingType(DRAWING_TYPE_SPLINE);
    saveTwice([&] {
        for (double x: {50., 100., 150.}) {
            app.view()->onButtonPressEvent(app.position(x, 300 + x));
            app.view()->onButtonReleaseEvent(app.position(x, 300 + x));
        }
    });
    EXPECT_EQ(elementsInFile(), 2U);
    app.control->getToolHandler()->setDrawingType(DRAWING_TYPE_DEFAULT);

    app.control->getToolHandler()->selectTool(TOOL_TEXT);
    saveTwice([&] {
        app.view()->onButtonPressEvent(app.position(200, 200));
        app.view()->onButtonReleaseEvent(app.position(200, 200));
        app.type(GDK_KEY_a);
        ASSERT_FALSE(app.window->getXournal()->getTextEditor()->bufferEmpty());
    });
    EXPECT_EQ(elementsInFile(), 3U);

    app.control->getToolHandler()->selectTool(TOOL_VERTICAL_SPACE);
    saveTwice([&] {
        app.view()->onButtonPressEvent(app.position(200, 50));
        app.view()->onMotionNotifyEvent(app.position(200, 80));
    });
    // Moved from 100 by about 30, because the tool snaps to the grid
    const auto doc = LoadHandler{}.loadDocument(path);
    EXPECT_NEAR(static_cast<const Stroke*>(doc->getPage(0)->getSelectedLayer()->getElementsView()[0])->getPoint(0).y,
                130, 5);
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
    ASSERT_TRUE(App::pumpUntil([&] { return !autosavesIn(app.dir).empty(); }));
    const auto autosave = autosaveIn(app.dir);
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
    ASSERT_TRUE(App::pumpUntil([&] { return !app.control->getUndoRedoHandler()->isChangedAutosave(); }));
    const auto autosave = autosaveIn(app.dir);
    EXPECT_EQ(app.window->getXournal()->getSelection(), before);
    EXPECT_EQ(strokesIn(autosave), (Xs{10, 25, 30}));
    EXPECT_TRUE(app.changed());
    EXPECT_FALSE(fs::exists(app.dir / "a.xopp"));

    // It is deleted when the application ends
    app.window->getXournal()->clearSelection();
    app.control->deleteLastAutosaveFile();
    EXPECT_FALSE(fs::exists(autosave));
}

SAVE_TEST(windowsWithTheSameNoteHaveTheirOwnAutosave) {
    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    app.draw(10);
    ASSERT_TRUE(app.save());
    // Another window has autosaved this note. It is only simulated, since the application has one window per process.
    std::optional<AutosaveFiles> other(std::in_place);
    const auto otherFile = other->getPath(path);
    fs::copy_file(path, otherFile);

    app.draw(20);
    app.control->autosave();
    ASSERT_TRUE(App::pumpUntil([&] { return !app.control->getUndoRedoHandler()->isChangedAutosave(); }));
    EXPECT_EQ(strokesIn(otherFile), Xs{10});
    EXPECT_EQ(autosavesIn(app.dir).size(), 2U);
    ASSERT_TRUE(app.save());
    EXPECT_EQ(autosaveIn(app.dir), otherFile);  // deletes only its own file

    app.control->openFile(path);
    App::pump(50);
    EXPECT_EQ(App::findDialog(), nullptr);  // the other window is still open
    EXPECT_TRUE(fs::exists(otherFile));
    other.reset();
    fs::last_write_time(otherFile, fs::file_time_type::clock::now() + std::chrono::hours(1));
    app.control->openFile(path);
    ASSERT_NE(App::findDialog(), nullptr);
    App::respond(GTK_RESPONSE_DELETE_EVENT);
}

SAVE_TEST(autosaveLeftByAnEarlierVersionIsOffered) {
    enum { DELETE_FILE = 1, RESTORE = 2 };
    const auto path = app.dir / "a.xopp";
    const auto autosave = app.dir / ".a.autosave.xopp";
    app.setPath(autosave);
    app.draw(10);
    app.draw(20);
    ASSERT_TRUE(app.save());
    app.control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    app.setPath(path);
    app.draw(10);
    ASSERT_TRUE(app.save());

    // The note was saved after it
    fs::last_write_time(autosave, fs::last_write_time(path) - std::chrono::hours(1));
    app.control->openFile(path);
    App::pump(50);
    EXPECT_EQ(App::findDialog(), nullptr);
    EXPECT_TRUE(fs::exists(autosave));

    fs::last_write_time(autosave, fs::last_write_time(path) + std::chrono::minutes(3));
    app.control->openFile(path);
    App::respond(GTK_RESPONSE_DELETE_EVENT);
    EXPECT_TRUE(fs::exists(autosave));
    EXPECT_FALSE(app.changed());

    app.control->openFile(path);
    App::respond(RESTORE);
    EXPECT_TRUE(app.changed());
    EXPECT_EQ(app.doc()->getFilepath(), path);
    EXPECT_EQ(app.layer()->getElementsView().size(), 2U);
    EXPECT_EQ(strokesIn(path), Xs{10});
    EXPECT_TRUE(fs::exists(autosave));
    EXPECT_TRUE(app.save());
    EXPECT_EQ(strokesIn(path), (Xs{10, 20}));
    EXPECT_FALSE(fs::exists(autosave));

    // A copy without changes is not worth a question
    fs::copy_file(path, autosave);
    fs::last_write_time(autosave, fs::last_write_time(path) + std::chrono::minutes(3));
    app.control->openFile(path);
    App::pump(50);
    EXPECT_EQ(App::findDialog(), nullptr);
    EXPECT_FALSE(fs::exists(autosave));
}

SAVE_TEST(savingOrDiscardingDeletesTheAutosave) {
    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    app.draw(10);
    auto autosave = [&] {
        app.control->autosave();
        ASSERT_TRUE(App::pumpUntil([&] { return !app.control->getUndoRedoHandler()->isChangedAutosave(); }));
    };
    autosave();
    EXPECT_EQ(autosavesIn(app.dir).size(), 1U);
    EXPECT_TRUE(app.save());
    EXPECT_TRUE(autosavesIn(app.dir).empty());
    EXPECT_FALSE(app.control->getUndoRedoHandler()->isChangedAutosave());

    // What was autosaved before is not on disk any more
    app.control->getUndoRedoHandler()->undo();
    EXPECT_TRUE(app.control->getUndoRedoHandler()->isChangedAutosave());

    app.draw(20);
    autosave();
    EXPECT_EQ(autosavesIn(app.dir).size(), 1U);
    app.control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    EXPECT_TRUE(autosavesIn(app.dir).empty());
}

SAVE_TEST(autosaveHasTheTextThatIsBeingTyped) {
    app.setPath(app.dir / "a.xopp");
    ASSERT_TRUE(app.save());
    app.control->getToolHandler()->selectTool(TOOL_TEXT);
    auto click = [&](double x, double y) {
        app.view()->onButtonPressEvent(app.position(x, y));
        app.view()->onButtonReleaseEvent(app.position(x, y));
    };
    auto textsIn = [&](const fs::path& file) {
        std::vector<std::string> res;
        const auto doc = LoadHandler{}.loadDocument(file);
        for (const Element* e: doc->getPage(0)->getSelectedLayer()->getElementsView()) {
            res.push_back(static_cast<const Text*>(e)->getText());
        }
        return res;
    };
    auto autosave = [&] {
        app.control->autosave();
        return App::pumpUntil([&] { return !autosavesIn(app.dir).empty(); });
    };
    using Texts = std::vector<std::string>;

    click(200, 200);
    app.type(GDK_KEY_a);
    const TextEditor* editor = app.window->getXournal()->getTextEditor();
    const auto state = app.control->getUndoRedoHandler()->currentState();
    ASSERT_TRUE(autosave());
    App::pump(20);
    EXPECT_EQ(textsIn(autosaveIn(app.dir)), Texts{"a"});
    EXPECT_EQ(app.window->getXournal()->getTextEditor(), editor);
    EXPECT_EQ(app.control->getUndoRedoHandler()->currentState(), state);
    EXPECT_EQ(app.layer()->getElementsView().size(), 0U);

    // Not again if nothing new was typed
    fs::remove(autosaveIn(app.dir));
    app.control->autosave();
    App::pump(200);
    EXPECT_TRUE(autosavesIn(app.dir).empty());
    app.type(GDK_KEY_b);
    ASSERT_TRUE(autosave());
    App::pump(20);
    EXPECT_EQ(textsIn(autosaveIn(app.dir)), Texts{"ab"});  // the cursor did not move

    // A text that was already there is not written twice
    ASSERT_TRUE(app.save());
    ASSERT_EQ(app.layer()->getElementsView().size(), 1U);
    const auto box = app.layer()->getElementsView()[0]->getBoundingBox();
    click(box.x + box.width / 2, box.y + box.height / 2);
    ASSERT_NE(app.window->getXournal()->getTextEditor(), nullptr);
    ASSERT_NE(app.window->getXournal()->getTextEditor()->getCurrentText(), "");
    app.control->autosave();  // nothing was typed yet
    App::pump(200);
    EXPECT_TRUE(autosavesIn(app.dir).empty());
    auto front = std::make_unique<Text>();
    front->setText("front");
    app.layer()->addElement(std::move(front));
    app.type(GDK_KEY_End);
    app.type(GDK_KEY_c);
    ASSERT_TRUE(autosave());
    App::pump(20);
    EXPECT_EQ(textsIn(autosaveIn(app.dir)), (Texts{"abc", "front"}));  // in the order of the layer
    EXPECT_EQ(textsIn(app.dir / "a.xopp"), Texts{"ab"});

    // An emergency save has it, too
    const auto recovery = app.dir / "emergencysave-1-2.xopp";
    app.control->documentRecovered(recovery);
    app.control->getUndoRedoHandler()->documentSaved(app.control->getUndoRedoHandler()->currentState());
    emergencySave();
    EXPECT_EQ(textsIn(recovery), (Texts{"abc", "front"}));
    app.window->getXournal()->endTextAllPages();
}

SAVE_TEST(autosaveHasTheUnfinishedSpline) {
    app.setPath(app.dir / "a.xopp");
    ASSERT_TRUE(app.save());
    app.control->getToolHandler()->selectTool(TOOL_PEN);
    app.control->getToolHandler()->setDrawingType(DRAWING_TYPE_SPLINE);
    for (double x: {50., 100., 150.}) {
        app.view()->onButtonPressEvent(app.position(x, 100 + x));
        app.view()->onButtonReleaseEvent(app.position(x, 100 + x));
    }
    app.control->autosave();
    ASSERT_TRUE(App::pumpUntil([&] { return !autosavesIn(app.dir).empty(); }));
    App::pump(20);
    ASSERT_EQ(strokesIn(autosaveIn(app.dir)).size(), 1U);
    EXPECT_NEAR(strokesIn(autosaveIn(app.dir))[0], 50, 1);
    EXPECT_FALSE(app.changed());

    // The spline goes on
    app.view()->onButtonPressEvent(app.position(200, 400));
    app.view()->onButtonReleaseEvent(app.position(200, 400));
    EXPECT_TRUE(app.save());
    ASSERT_EQ(app.layer()->getElementsView().size(), 1U);
    EXPECT_NEAR(app.layer()->getElementsView()[0]->getBoundingBox().width, 150, 5);
    app.control->getToolHandler()->setDrawingType(DRAWING_TYPE_DEFAULT);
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
    EXPECT_EQ(strokesIn(autosaveIn(app.dir / "missing")), Xs{10});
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
    EXPECT_EQ(strokesIn(autosaveIn(app.dir)), Xs{10});

    EXPECT_TRUE(app.save());
    EXPECT_EQ(strokesIn(path), Xs{10});
    app.view()->onButtonReleaseEvent(app.position(200, 80));
    EXPECT_EQ(app.layer()->getElementsView().size(), 1U);
}

SAVE_TEST(failedOpenAtStartupLeavesAnEmptyDocument) {
    const auto broken = app.dir / "broken.xopp";
    std::ofstream(broken, std::ios::binary) << "this is not a journal";
    {
        // At startup there is no document yet
        std::lock_guard lock(*app.doc());
        *app.doc() = Document(app.control.get());
    }
    ASSERT_EQ(app.doc()->getPageCount(), 0U);

    std::optional<bool> result;
    app.control->openFileWithoutSavingTheCurrentDocument(broken, false, -1, [&](bool ok) { result = ok; });
    App::respond(GTK_RESPONSE_OK);
    ASSERT_TRUE(result.has_value());
    EXPECT_FALSE(*result);
    ASSERT_EQ(app.doc()->getPageCount(), 1U);
    app.control->insertNewPage(1);  // crashed without a page
    EXPECT_EQ(app.doc()->getPageCount(), 2U);
}

SAVE_TEST(opensAtTheRequestedPageOfANewFile) {
    const auto path = app.dir / "pages.xopp";
    {
        Document doc(app.control.get());
        for (int i = 0; i < 5; ++i) {
            doc.addPage(std::make_shared<XojPage>(595, 842));
        }
        SaveHandler saver;
        saver.prepareSave(&doc, path);
        saver.saveTo(path);
        ASSERT_EQ(saver.getErrorMessage(), "");
    }
    app.control->openFileWithoutSavingTheCurrentDocument(path, false, 3, [](bool ok) { EXPECT_TRUE(ok); });
    EXPECT_TRUE(App::pumpUntil([&] { return app.control->getCurrentPageNo() == 3; }))
            << "on page " << app.control->getCurrentPageNo();
}

SAVE_TEST(verticalSpaceWaitsForWhoeverReadsTheDocument) {
    app.setPath(app.dir / "a.xopp");
    app.draw(10);
    app.control->getToolHandler()->selectTool(TOOL_VERTICAL_SPACE);
    app.view()->onButtonPressEvent(app.position(200, 50));
    app.view()->onMotionNotifyEvent(app.position(200, 80));
    ASSERT_FALSE(app.layer()->isAnnotated());

    // Another thread reads the document, like a render job or an export
    std::promise<void> locked;
    bool changedWhileReading = false;
    std::thread reader([&] {
        std::shared_lock lock(*app.doc());
        locked.set_value();
        g_usleep(200 * 1000);
        changedWhileReading = app.layer()->isAnnotated();
    });
    locked.get_future().wait();
    app.view()->onButtonReleaseEvent(app.position(200, 80));
    reader.join();
    EXPECT_FALSE(changedWhileReading);
    EXPECT_TRUE(app.layer()->isAnnotated());
}

SAVE_TEST(recoveredDocumentLeavesTheFolderOfTheRecoveryFile) {
    const auto folder = app.dir / "config";
    const auto recovery = folder / "emergencysave-1-2.xopp";
    fs::create_directories(folder);
    app.saveDocumentWithAttachedPdf(recovery);
    const auto recoveryPdf = SaveHandler::getAttachedPdfPath(recovery);
    ASSERT_TRUE(fs::exists(recoveryPdf));

    app.control->openFileWithoutSavingTheCurrentDocument(recovery, false, -1, [&](bool ok) {
        ASSERT_TRUE(ok);
        app.control->documentRecovered(recovery);
    });
    EXPECT_EQ(std::string(gtk_window_get_title(app.control->getGtkWindow())).find("emergencysave"), std::string::npos);
    EXPECT_EQ(app.doc()->createSaveFoldername(app.dir), app.dir);
    for (auto type: {Document::XOPP, Document::PDF}) {
        const auto name = app.doc()->createSaveFilename(type, u8"New note", u8"%{pdf_name}").u8string();
        EXPECT_EQ(name.find(u8"emergencysave"), std::u8string::npos) << char_cast(name.c_str());
    }

    auto exportPdf = [&](const char* name) {
        auto exporter = XojPdfExportFactory::createExport(app.doc(), nullptr);
#ifdef ENABLE_QPDF
        EXPECT_NE(dynamic_cast<QPdfExport*>(exporter.get()), nullptr);  // the other one loses the links of the PDF
#endif
        EXPECT_TRUE(exporter->createPdf(app.dir / name, false)) << exporter->getLastError();
    };
    exportPdf("before.pdf");

    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    EXPECT_TRUE(app.save());
    EXPECT_TRUE(fs::is_empty(folder));
    EXPECT_EQ(app.doc()->getPdfFilepath(), SaveHandler::getAttachedPdfPath(path));
    exportPdf("after.pdf");
    EXPECT_EQ(LoadHandler{}.loadDocument(path)->getPdfPageCount(), 1U);
}

SAVE_TEST(recoveredDocumentCanBeSavedOverItsRecoveryFile) {
    const auto recovery = app.dir / "emergencysave-1-2.xopp";
    app.setPath(recovery);
    app.draw(10);
    ASSERT_TRUE(app.save());
    app.control->openFileWithoutSavingTheCurrentDocument(recovery, false, -1, [&](bool ok) {
        ASSERT_TRUE(ok);
        app.control->documentRecovered(recovery);
    });
    app.setPath(recovery);
    app.doc()->setFileStamp(xoj::util::FileStamp::of(recovery));
    EXPECT_TRUE(app.save());
    ASSERT_TRUE(fs::exists(recovery));
    EXPECT_EQ(strokesIn(recovery), Xs{10});
}

SAVE_TEST(asksBeforeOverwritingAnAttachedPdfThatWasChanged) {
    enum { OVERWRITE = 1 };
    const auto path = app.dir / "a.xopp";
    app.saveDocumentWithAttachedPdf(path);
    const auto pdf = SaveHandler::getAttachedPdfPath(path);
    fs::remove(pdf);
    std::ofstream(pdf, std::ios::binary) << "changed by a PDF editor";
    app.draw(20);

    std::optional<bool> result;
    app.control->save([&](bool ok) { result = ok; });
    App::respond(GTK_RESPONSE_DELETE_EVENT);
    ASSERT_TRUE(result.has_value());
    EXPECT_FALSE(*result);
    EXPECT_EQ(read(pdf), "changed by a PDF editor");

    result.reset();
    app.control->save([&](bool ok) { result = ok; });
    App::respond(OVERWRITE);
    ASSERT_TRUE(App::pumpUntil([&] { return result.has_value(); }));
    EXPECT_TRUE(*result);
    EXPECT_EQ(LoadHandler{}.loadDocument(path)->getPdfPageCount(), 1U);

    // It asks only once
    app.draw(30);
    EXPECT_TRUE(app.save());
}

SAVE_TEST(asksAboutWhatWasDrawnWhileChoosingAFile) {
    enum { DISCARD = 2 };
    const auto other = app.dir / "other.xopp";
    app.setPath(other);
    app.draw(77);
    ASSERT_TRUE(app.save());

    auto choose = [&](auto&& whileOpen) {
        app.control->askToOpenFile();
        GtkFileChooser* chooser = nullptr;
        ASSERT_TRUE(App::pumpUntil([&] { return (chooser = App::findFileChooser()) != nullptr; }));
        whileOpen();
        // The dialog reads the folder in the background, and forgets the choice until that is done
        ASSERT_TRUE(App::pumpUntil([&] {
            const auto name = xoj::util::OwnedCString::assumeOwnership(gtk_file_chooser_get_filename(chooser));
            if (name && other == name.get()) {
                return true;
            }
            gtk_file_chooser_set_filename(chooser, char_cast(other.u8string().c_str()));
            App::pump(20);
            return false;
        }));
        gtk_dialog_response(GTK_DIALOG(chooser), GTK_RESPONSE_ACCEPT);
        App::pump(50);
    };

    const auto path = app.dir / "a.xopp";
    app.setPath(path);
    app.draw(10);
    ASSERT_TRUE(app.save());

    // Cancelling keeps the document
    choose([&] { app.draw(20); });
    App::respond(GTK_RESPONSE_DELETE_EVENT);
    EXPECT_EQ(app.doc()->getFilepath(), path);
    EXPECT_EQ(app.layer()->getElementsView().size(), 3U);
    EXPECT_TRUE(app.changed());

    // Nothing to ask about
    ASSERT_TRUE(app.save());
    choose([] {});
    EXPECT_EQ(App::findDialog(), nullptr);
    ASSERT_TRUE(App::pumpUntil([&] { return app.doc()->getFilepath() == other; }));
}

#ifndef _WIN32
SAVE_TEST(doesNotAskAboutThePdfThatItReplacedItself) {
    enum { OVERWRITE = 1 };
    const auto path = app.dir / "a.xopp";
    app.saveDocumentWithAttachedPdf(path);
    BackgroundImage image;
    image.loadFile(GET_TESTFILE(u8"load/pages.xopp.bg_1.png"), nullptr);
    image.setAttach(true);
    auto page = std::make_shared<XojPage>(100, 100);
    page->setBackgroundImage(image);
    page->setBackgroundType(PageType(PageTypeFormat::Image));
    app.control->insertPage(page, 1);

    const auto pdf = SaveHandler::getAttachedPdfPath(path);
    // As if it was saved some time ago, since stamps that are only seconds apart count as the same
    fs::last_write_time(pdf, fs::file_time_type::clock::now() - std::chrono::hours(1));
    app.doc()->addPdfCopy(pdf, xoj::util::FileStamp::of(pdf));
    fs::remove(pdf);
    std::ofstream(pdf, std::ios::binary) << "changed by a PDF editor";

    // The job waits until somebody reads the image. In the meantime the note becomes a folder, which cannot be
    // replaced.
    const auto pipe = fs::path(path) += ".bg_1.png";
    ASSERT_EQ(mkfifo(pipe.c_str(), 0600), 0);
    std::optional<bool> result;
    app.control->save([&](bool ok) { result = ok; });
    App::respond(OVERWRITE);
    std::ifstream reader(pipe, std::ios::binary);  // waits for the writer
    const auto original = app.dir / "original";
    fs::rename(path, original);
    fs::create_directories(path / "child");
    EXPECT_FALSE((std::string{std::istreambuf_iterator<char>(reader), {}}).empty());
    ASSERT_TRUE(App::pumpUntil([&] { return result.has_value(); }));
    EXPECT_FALSE(*result);
    App::respond(GTK_RESPONSE_OK);  // error message
    EXPECT_NE(read(pdf), "changed by a PDF editor");

    fs::remove_all(path);
    fs::rename(original, path);
    fs::remove(pipe);
    result.reset();
    app.control->save([&](bool ok) { result = ok; });
    EXPECT_EQ(App::findDialog(), nullptr);
    ASSERT_TRUE(App::pumpUntil([&] { return result.has_value(); }));
    EXPECT_TRUE(*result);
}
#endif

#ifdef __linux__
namespace {
constexpr int CALLED_EXIT = 55;

/// Runs the function in a copy of this process that has the crash handlers. Returns how it ended, as waitpid() does.
int runWithCrashHandlers(const fs::path& output, const std::function<void()>& crash) {
    const pid_t pid = fork();
    if (pid == 0) {
        const int fd = open(output.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        dup2(fd, STDERR_FILENO);
        std::atexit([] { _exit(CALLED_EXIT); });  // The other functions would delete the files of this process
        installCrashHandlers();
        crash();
        _exit(77);
    }
    int status = -1;
    bool ended = false;
    EXPECT_TRUE(App::pumpUntil([&] { return ended = ended || waitpid(pid, &status, WNOHANG) == pid; }));
    return status;
}

__attribute__((noinline)) int overflowTheStack(volatile char* previous) {
    volatile char buffer[4096];
    buffer[0] = previous ? previous[0] : 'x';
    return overflowTheStack(buffer) + buffer[0];
}
}  // namespace

SAVE_TEST(crashesSaveTheDocument) {
    const auto recovery = app.dir / "emergencysave-1-2.xopp";
    const auto output = app.dir / "output.txt";
    app.draw(10);
    app.control->documentRecovered(recovery);

    auto check = [&](const char* name, int signal, const std::function<void()>& crash) {
        SCOPED_TRACE(name);
        fs::remove(recovery);
        const int status = runWithCrashHandlers(output, crash);
        ASSERT_TRUE(WIFSIGNALED(status)) << status;
        EXPECT_EQ(WTERMSIG(status), signal);
        const auto log = read(output);
        ASSERT_TRUE(fs::exists(recovery)) << log;
        EXPECT_EQ(strokesIn(recovery), Xs{10});
        EXPECT_NE(log.find("Successfully saved document to \"" + recovery.string() + "\""), std::string::npos) << log;
        EXPECT_LT(log.find("Successfully saved"), log.find("Try to get a stacktrace")) << log;
    };
    check("SIGSEGV", SIGSEGV, [] { raise(SIGSEGV); });
    check("SIGABRT", SIGABRT, [] { std::abort(); });
    check("SIGABRT on a worker", SIGABRT, [] { std::thread([] { std::abort(); }).join(); });
    check("SIGSEGV on a worker", SIGSEGV, [] { std::thread([] { raise(SIGSEGV); }).join(); });
    check("Stack overflow", SIGSEGV, [] { overflowTheStack(nullptr); });

    fs::remove(recovery);
    for (int signal: {SIGTERM, SIGINT}) {
        const int status = runWithCrashHandlers(output, [signal] { raise(signal); });
        ASSERT_TRUE(WIFEXITED(status)) << status;
        EXPECT_EQ(WEXITSTATUS(status), CALLED_EXIT);
        EXPECT_EQ(strokesIn(recovery), Xs{10}) << read(output);
        fs::remove(recovery);
    }
}

SAVE_TEST(crashWhileSavingStillShowsWhereItHappened) {
    app.draw(10);
    app.control->documentRecovered(app.dir / "emergencysave-1-2.xopp");
    const auto output = app.dir / "output.txt";
    const int status = runWithCrashHandlers(output, [&] {
        setEmergencyControl(reinterpret_cast<const Control*>(alignof(Control)));  // the save crashes because of it
        std::abort();
    });
    ASSERT_TRUE(WIFSIGNALED(status)) << status;
    EXPECT_NE(read(output).find("Try to get a stacktrace"), std::string::npos) << read(output);
    EXPECT_EQ(WTERMSIG(status), SIGABRT) << read(output);
}
#endif

#ifndef _WIN32
namespace {
/// Whether another window could offer this recovery file
bool isUnclaimed(const fs::path& file) {
    const int fd = open(file.c_str(), O_RDONLY | O_CLOEXEC);
    const bool res = fd != -1 && flock(fd, LOCK_EX | LOCK_NB) == 0;
    close(fd);
    return res;
}

/// A recovery file that is offered before any other one
fs::path makeRecoveryFile(const fs::path& content) {
    const auto file = Util::getConfigFile("emergencysave-test-" + std::to_string(g_random_int()) + ".xopp");
    fs::copy_file(content, file);
    fs::last_write_time(file, fs::file_time_type::clock::now() + std::chrono::hours(1));
    return file;
}
}  // namespace

SAVE_TEST(recoveryFileIsLeftToOtherWindowsUnlessItIsOpen) {
    enum { RESTORE = 2, DISCARD = 2 };
    EXPECT_FALSE(claimRecoveryFile(app.dir / "missing.xopp"));

    app.setPath(app.dir / "a.xopp");
    app.draw(10);
    ASSERT_TRUE(app.save());
    const auto good = makeRecoveryFile(app.dir / "a.xopp");
    XournalMain::checkForEmergencySave(app.control.get());
    EXPECT_FALSE(isUnclaimed(good));
    App::respond(GTK_RESPONSE_DELETE_EVENT);
    EXPECT_TRUE(isUnclaimed(good));

    const auto folder = app.dir / "last";
    app.control->getSettings()->setLastSavePath(folder);
    XournalMain::checkForEmergencySave(app.control.get());
    App::respond(RESTORE);
    EXPECT_TRUE(app.changed());
    EXPECT_FALSE(isUnclaimed(good));
    EXPECT_EQ(app.control->getSettings()->getLastSavePath(), folder);
    fs::remove(good);

    std::ofstream(app.dir / "damaged.xopp") << "not a document";
    const auto damaged = makeRecoveryFile(app.dir / "damaged.xopp");
    XournalMain::checkForEmergencySave(app.control.get());
    App::respond(RESTORE);
    App::respond(DISCARD);          // the document that was restored before
    App::respond(GTK_RESPONSE_OK);  // error message
    EXPECT_TRUE(isUnclaimed(damaged));
    fs::remove(damaged);
}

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
