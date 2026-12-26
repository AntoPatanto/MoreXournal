/*
 * MoreXournal
 *
 * The state of the audio buttons, the search bar, the recent files, the clipboard and a few commands, run on the real
 * Control and main window. None of it needs a sound card.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/ClipboardHandler.h"
#include "control/Control.h"
#include "control/LatexController.h"
#include "control/RecentManager.h"
#include "control/ScrollHandler.h"
#include "control/actions/ActionDatabase.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/settings/ViewModes.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/Matrix.h"
#include "util/PathUtil.h"
#include "util/Util.h"
#include "util/XojMsgBox.h"

#include "config-features.h"  // for ENABLE_AUDIO
#include "config-test.h"
#include "filesystem.h"

#ifdef ENABLE_AUDIO
#include <portaudiocpp/PortAudioCpp.hxx>
#include <sndfile.h>

#include "audio/AudioPlayer.h"
#include "audio/AudioQueue.h"
#include "audio/PortAudioConsumer.h"
#include "audio/SNDFileCpp.h"
#include "audio/VorbisProducer.h"
#include "control/AudioController.h"
#endif
#ifdef G_OS_UNIX
#include <csignal>

#include <sys/types.h>
#endif

namespace {

void pump(int ms = 50) {
    const auto end = g_get_monotonic_time() + ms * 1000;
    while (g_get_monotonic_time() < end) {
        if (!gtk_main_iteration_do(FALSE)) {
            g_usleep(1000);
        }
    }
}
template <class F>
bool pumpUntil(F&& condition, int seconds = 20) {
    const auto end = g_get_monotonic_time() + seconds * G_USEC_PER_SEC;
    while (!condition() && g_get_monotonic_time() < end) {
        pump(5);
    }
    return condition();
}

struct App {
    GtkApplication* gtkApp = nullptr;
    GladeSearchpath glade;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> win;

    App() {
        gtkApp = gtk_application_new("io.github.antopatanto.morexournal.commandstest", G_APPLICATION_NON_UNIQUE);
        g_application_register(G_APPLICATION(gtkApp), nullptr, nullptr);
        glade.addSearchDirectory(GET_UI_FOLDER);
        control = std::make_unique<Control>(G_APPLICATION(gtkApp), &glade);
        win = std::make_unique<MainWindow>(&glade, control.get(), gtkApp);
        control->initWindow(win.get(), true);
        win->populate(&glade);
        win->show(nullptr);
        control->newFile();
        control->getScheduler()->start();
        gtk_application_add_window(gtkApp, control->getGtkWindow());
    }
    ~App() {
        win->getXournal()->clearSelection();
        control->getScheduler()->stop();
        XojMsgBox::setDefaultWindow(nullptr);
        win.reset();
        control.reset();
        g_object_unref(gtkApp);
    }
};
std::unique_ptr<App> app;

/// Depth first search in a widget tree
GtkWidget* findWidget(GtkWidget* root, const std::function<bool(GtkWidget*)>& pred) {
    if (pred(root)) {
        return root;
    }
    GtkWidget* found = nullptr;
    if (GTK_IS_CONTAINER(root)) {
        GList* children = gtk_container_get_children(GTK_CONTAINER(root));
        for (GList* l = children; l && !found; l = l->next) {
            found = findWidget(GTK_WIDGET(l->data), pred);
        }
        g_list_free(children);
    }
    return found;
}
/// Search in all visible windows
GtkWidget* findWidget(const std::function<bool(GtkWidget*)>& pred) {
    GtkWidget* found = nullptr;
    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l && !found; l = l->next) {
        if (gtk_widget_get_visible(GTK_WIDGET(l->data))) {
            found = findWidget(GTK_WIDGET(l->data), pred);
        }
    }
    g_list_free(list);
    return found;
}
}  // namespace

class AudioSearchCommands: public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        ASSERT_TRUE(gtk_init_check(nullptr, nullptr));
        app = std::make_unique<App>();
    }
    static void TearDownTestSuite() { app.reset(); }

    void SetUp() override {
        control = app->control.get();
        control->getUndoRedoHandler()->clearContents();  // no question about unsaved changes
        control->newFile();
        pump();
        ASSERT_EQ(doc()->getPageCount(), 1);
        dir = Util::getTmpDirSubfolder() / ("commands-test-" + std::to_string(g_random_int()));
        fs::create_directories(dir);
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    Document* doc() { return control->getDocument(); }
    ActionDatabase* actions() { return control->getActionDatabase(); }
    bool state(Action a) {
        GVariant* v = g_action_get_state(G_ACTION(actions()->getAction(a).get()));
        const bool res = g_variant_get_boolean(v);
        g_variant_unref(v);
        return res;
    }
    void fire(Action a) {
        actions()->fireActivateAction(a);
        pump();
    }

    Text* write(size_t page, const std::string& content, double y = 100) {
        auto t = std::make_unique<Text>();
        t->setText(content);
        t->setTransformation(xoj::util::Matrix::TRANSLATION(100, y));
        Text* res = t.get();
        PageRef p = doc()->getPage(page);
        doc()->lock();
        p->getSelectedLayer()->addElement(std::move(t));
        doc()->unlock();
        p->fireElementChanged(res);
        return res;
    }

    void openSearch(const char* word) {
        fire(Action::SEARCH);
        // The entry searches a while after its text has changed
        for (const char* text: {"", word}) {
            gtk_entry_set_text(GTK_ENTRY(app->win->get("searchTextField")), text);
            pump(300);
        }
    }
    void closeSearch() { click("buttonCloseSearch"); }
    void click(const char* button) {
        gtk_button_clicked(GTK_BUTTON(app->win->get(button)));
        pump();
    }
    std::string searchResult() { return gtk_label_get_text(GTK_LABEL(app->win->get("lbSearchState"))); }

    Control* control = nullptr;
    fs::path dir;
};

TEST_F(AudioSearchCommands, searchGoesOnAfterItsPageWasDeleted) {
    for (const char* button: {"btSearchForward", "btSearchBack"}) {
        for (int i = 0; i < 2; ++i) {
            fire(Action::NEW_PAGE_AT_END);
        }
        control->getScrollHandler()->scrollToPage(2);
        pump();
        ASSERT_EQ(control->getCurrentPageNo(), 2);
        openSearch("nowhere");
        ASSERT_EQ(searchResult(), "Text not found");
        fire(Action::DELETE_PAGE);
        ASSERT_EQ(doc()->getPageCount(), 2);
        click(button);  // This used to run forever
        EXPECT_EQ(searchResult(), "Text not found, searched on all pages") << button;

        write(0, "nowhere");
        click(button);
        EXPECT_EQ(searchResult(), "Text found once on page 1") << button;
        closeSearch();
        TearDown();
        SetUp();
    }
}

TEST_F(AudioSearchCommands, searchVisitsEveryMatchInBothDirections) {
    fire(Action::NEW_PAGE_AT_END);
    write(0, "word word");
    write(1, "word");
    control->getScrollHandler()->scrollToPage(0);
    pump();
    openSearch("word");
    auto results = [&](const char* button, int n) {
        std::vector<std::string> res;
        for (int i = 0; i < n; ++i) {
            click(button);
            res.push_back(searchResult());
        }
        return res;
    };
    const std::string first = "Text found 2 times on page 1 (1 of 2)";
    const std::string second = "Text found 2 times on page 1 (2 of 2)";
    const std::string third = "Text found once on page 2";
    EXPECT_EQ(results("btSearchForward", 4), (std::vector<std::string>{first, second, third, first}));
    EXPECT_EQ(results("btSearchBack", 4), (std::vector<std::string>{third, second, first, third}));

    // The first page has lost a match since the search
    click("btSearchBack");
    ASSERT_EQ(searchResult(), second);
    Layer* layer = doc()->getPage(0)->getSelectedLayer();
    doc()->lock();
    auto removed = layer->removeElement(layer->getElementsView().front());
    doc()->unlock();
    doc()->getPage(0)->fireElementChanged(removed.e.get());
    click("btSearchForward");
    EXPECT_EQ(searchResult(), third);
    closeSearch();
}

TEST_F(AudioSearchCommands, searchFindsWhatWasWrittenLater) {
    openSearch("hello");
    EXPECT_EQ(searchResult(), "Text not found");
    closeSearch();
    write(0, "Hello world");
    openSearch("hello");
    EXPECT_EQ(searchResult(), "Text found once on this page");

    // While the search bar is open
    write(0, "hello again", 200);
    click("btSearchForward");
    EXPECT_EQ(searchResult(), "Text found 2 times on page 1 (1 of 2)");
    closeSearch();
}

TEST_F(AudioSearchCommands, searchBarCountRefreshesWhenTextChanges) {
    openSearch("hello");
    EXPECT_EQ(searchResult(), "Text not found");

    write(0, "hello");
    pump(300);
    EXPECT_EQ(searchResult(), "Text found once on this page");

    Text* second = write(0, "hello again", 200);
    pump(300);
    EXPECT_EQ(searchResult(), "Text found 2 times on this page");

    click("btSearchForward");
    EXPECT_EQ(searchResult(), "Text found 2 times on page 1 (1 of 2)");

    Layer* layer = doc()->getPage(0)->getSelectedLayer();
    doc()->lock();
    auto removedSecond = layer->removeElement(second);
    doc()->unlock();
    doc()->getPage(0)->fireElementChanged(removedSecond.e.get());
    pump(300);
    EXPECT_EQ(searchResult(), "Text found once on page 1");

    doc()->lock();
    auto removedFirst = layer->removeElement(layer->getElementsView().front());
    doc()->unlock();
    doc()->getPage(0)->fireElementChanged(removedFirst.e.get());
    pump(300);
    EXPECT_EQ(searchResult(), "Text not found");
    closeSearch();
}

TEST_F(AudioSearchCommands, searchMarksFollowTheText) {
    auto markedPixels = [&] {
        pump(300);  // Rendered in the background
        GtkWidget* w = app->win->getXournal()->getWidget();
        cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1200, 800);
        cairo_t* cr = cairo_create(s);
        gtk_widget_draw(w, cr);
        cairo_destroy(cr);
        cairo_surface_flush(s);
        const auto* data = cairo_image_surface_get_data(s);
        const int stride = cairo_image_surface_get_stride(s);
        size_t n = 0;
        for (int y = 0; y < 800; ++y) {
            const auto* row = reinterpret_cast<const uint32_t*>(data + y * stride);
            n += static_cast<size_t>(std::count_if(row, row + 1200, [](uint32_t p) {
                const int r = (p >> 16) & 0xff;
                const int b = p & 0xff;
                return b - r > 20;  // The accent colour is blue
            }));
        }
        cairo_surface_destroy(s);
        return n;
    };
    openSearch("hello");
    const size_t before = markedPixels();
    write(0, "hello");
    ASSERT_GT(markedPixels(), before + 100) << "a text written while the search bar is open is not marked";

    Layer* layer = doc()->getPage(0)->getSelectedLayer();
    doc()->lock();
    auto removed = layer->removeElement(layer->getElementsView().front());
    doc()->unlock();
    doc()->getPage(0)->fireElementChanged(removed.e.get());
    EXPECT_LT(markedPixels(), before + 100);
    closeSearch();
}

TEST_F(AudioSearchCommands, actionsAreBackAsTheyWereAfterAnExport) {
    actions()->enableAction(Action::NAVIGATE_BACK, true);
    actions()->enableAction(Action::AUDIO_STOP_PLAYBACK, true);
    ASSERT_FALSE(actions()->isActionEnabled(Action::GOTO_PREVIOUS));  // On the first page
    ASSERT_TRUE(actions()->isActionEnabled(Action::SELECT_TOOL));

    control->block("Export");
    EXPECT_FALSE(actions()->isActionEnabled(Action::NAVIGATE_BACK));
    EXPECT_FALSE(actions()->isActionEnabled(Action::SELECT_TOOL));
    actions()->enableAction(Action::AUDIO_STOP_PLAYBACK, false);  // The recording ends in the meantime
    actions()->enableAction(Action::NAVIGATE_FORWARD, true);
    EXPECT_FALSE(actions()->isActionEnabled(Action::NAVIGATE_FORWARD));
    control->unblock();

    EXPECT_TRUE(actions()->isActionEnabled(Action::NAVIGATE_BACK));
    EXPECT_TRUE(actions()->isActionEnabled(Action::NAVIGATE_FORWARD));
    EXPECT_FALSE(actions()->isActionEnabled(Action::AUDIO_STOP_PLAYBACK));
    EXPECT_FALSE(actions()->isActionEnabled(Action::GOTO_PREVIOUS));
    EXPECT_TRUE(actions()->isActionEnabled(Action::SELECT_TOOL));
}

TEST_F(AudioSearchCommands, fullscreenKeepsWhatIsHiddenAndShown) {
    const Settings* settings = control->getSettings();
    auto expectView = [&](bool menubar, bool toolbar, bool sidebar) {
#ifndef __APPLE__
        EXPECT_EQ(state(Action::SHOW_MENUBAR), menubar);
        EXPECT_EQ(settings->isMenubarVisible(), menubar);
#endif
        EXPECT_EQ(state(Action::SHOW_TOOLBAR), toolbar);
        EXPECT_EQ(settings->isToolbarVisible(), toolbar);
        EXPECT_EQ(state(Action::SHOW_SIDEBAR), sidebar);
        EXPECT_EQ(settings->isSidebarVisible(), sidebar);
    };
    control->setShowSidebar(false);
    control->setShowMenubar(true);
    control->setShowToolbar(false);
    for (auto setMode: {&Control::setViewFullscreenMode, &Control::setViewPresentationMode}) {
        (control->*setMode)(true);
        pump();
        EXPECT_FALSE(state(Action::SHOW_SIDEBAR));
        (control->*setMode)(false);
        pump();
        expectView(true, false, false);
    }
    // A change in fullscreen is for fullscreen only
    control->setViewFullscreenMode(true);
    control->setShowToolbar(false);
    control->setViewFullscreenMode(false);
    control->setShowMenubar(false);
    control->setShowToolbar(true);
    control->setViewFullscreenMode(true);
    control->setViewFullscreenMode(false);
    expectView(false, true, false);
}

TEST_F(AudioSearchCommands, onlyAVerticalScrollWithControlZooms) {
    ZoomControl* zoom = control->getZoomControl();
    GtkWidget* target = gtk_widget_get_ancestor(app->win->getXournal()->getWidget(), GTK_TYPE_SCROLLED_WINDOW);
    ASSERT_NE(target, nullptr);
    auto scroll = [&](GdkScrollDirection direction, double dx = 0, double dy = 0) {
        GdkEvent* e = gdk_event_new(GDK_SCROLL);
        e->scroll.window = GDK_WINDOW(g_object_ref(gtk_widget_get_window(target)));
        e->scroll.state = GDK_CONTROL_MASK;
        e->scroll.direction = direction;
        e->scroll.delta_x = dx;
        e->scroll.delta_y = dy;
        const double before = zoom->getZoom();
        gboolean handled = false;
        g_signal_emit_by_name(target, "scroll-event", e, &handled);
        gdk_event_free(e);
        EXPECT_TRUE(handled);
        return zoom->getZoom() - before;
    };
    EXPECT_GT(scroll(GDK_SCROLL_UP), 0);
    EXPECT_LT(scroll(GDK_SCROLL_DOWN), 0);
    EXPECT_GT(scroll(GDK_SCROLL_SMOOTH, 0, -1), 0);
    EXPECT_LT(scroll(GDK_SCROLL_SMOOTH, 0, 1), 0);
    EXPECT_EQ(scroll(GDK_SCROLL_LEFT), 0);
    EXPECT_EQ(scroll(GDK_SCROLL_RIGHT), 0);
    EXPECT_EQ(scroll(GDK_SCROLL_SMOOTH, 1, 0), 0);
    EXPECT_EQ(scroll(GDK_SCROLL_SMOOTH, 0, 0), 0);  // The end of a touchpad gesture
}

TEST_F(AudioSearchCommands, reopenedFileIsBackInTheRecentFiles) {
    std::vector<fs::path> files;
    for (int i = 0; i <= RecentManager::MAX_RECENT; ++i) {
        files.push_back(dir / ("note" + std::to_string(i) + ".xopp"));
        RecentManager::addRecentFileFilename(files.back());
    }
    g_usleep(1100 * 1000);  // The dates are in seconds
    RecentManager::addRecentFileFilename(files.front());

    const auto recent = RecentManager::getRecentFiles();
    EXPECT_EQ(recent.recentXoppFiles.size(), static_cast<size_t>(RecentManager::MAX_RECENT));
    EXPECT_EQ(Util::fromUri(gtk_recent_info_get_uri(recent.recentXoppFiles.front().get())), files.front());
    for (const auto& f: files) {
        RecentManager::removeRecentFileFilename(f);
    }
}

#if defined(G_OS_UNIX) && !defined(__APPLE__)
TEST_F(AudioSearchCommands, clipboardReplyAfterTheHandlerIsGone) {
    struct Listener: ClipboardListener {
        int replies = 0;
        void clipboardCutCopyEnabled(bool) override {}
        void clipboardPasteEnabled(bool) override { ++replies; }
        void clipboardPasteText(std::string) override {}
        void clipboardPasteImage(GdkPixbuf*) override {}
        void clipboardPasteXournal(ObjectInputStream&) override {}
        void deleteSelection() override {}
    };
    // The application itself would answer at once
    gtk_clipboard_clear(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
    pump();

    Listener listener;
    auto handler = std::make_unique<ClipboardHandler>(&listener, app->win->getWindow());
    ASSERT_EQ(listener.replies, 0) << "the clipboard has answered before the test could destroy the handler";
    pump();
    EXPECT_GT(listener.replies, 0);

    handler->paste();
    const int before = listener.replies;
    handler.reset();
    pump();
    EXPECT_EQ(listener.replies, before);
}

TEST_F(AudioSearchCommands, everyOfferedClipboardFormatIsDelivered) {
    const std::string content = "Gr\u00fc\u00dfe";
    write(0, content);
    control->selectAllOnPage();
    pump();
    fire(Action::COPY);
    GtkClipboard* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    GdkAtom* targets = nullptr;
    gint n = 0;
    ASSERT_TRUE(gtk_clipboard_wait_for_targets(clipboard, &targets, &n));
    const std::vector<std::string> ofTheSystem = {"TARGETS", "TIMESTAMP", "MULTIPLE", "SAVE_TARGETS"};
    size_t checked = 0;
    for (int i = 0; i < n; ++i) {
        gchar* name = gdk_atom_name(targets[i]);
        if (std::find(ofTheSystem.begin(), ofTheSystem.end(), name) == ofTheSystem.end()) {
            GtkSelectionData* data = gtk_clipboard_wait_for_contents(clipboard, targets[i]);
            EXPECT_TRUE(data != nullptr && gtk_selection_data_get_length(data) > 0) << name;
            if (data) {
                gtk_selection_data_free(data);
            }
            ++checked;
        }
        g_free(name);
    }
    g_free(targets);
    EXPECT_GT(checked, 10U);
    for (const char* target: {"UTF8_STRING", "text/plain;charset=utf-8"}) {
        GtkSelectionData* data = gtk_clipboard_wait_for_contents(clipboard, gdk_atom_intern(target, false));
        ASSERT_NE(data, nullptr) << target;
        guchar* text = gtk_selection_data_get_text(data);
        EXPECT_EQ(reinterpret_cast<const char*>(text), content) << target;
        g_free(text);
        gtk_selection_data_free(data);
    }
    app->win->getXournal()->clearSelection();
}
#endif

#ifdef G_OS_UNIX
TEST_F(AudioSearchCommands, latexCommandThatNeverEndsIsStopped) {
    std::ofstream(dir / "template.tex") << "%%XPP_TOOL_INPUT%%";
    LatexSettings& settings = control->getSettings()->latexSettings;
    const LatexSettings saved = settings;
    settings.globalTemplatePath = dir / "template.tex";
    settings.defaultText = "endless";
    settings.useExternalEditor = false;
    // Writes its process id. Like a TeX program with an endless macro, it does not end for the text "endless".
    settings.genCmd = "sh -c 'echo $$ > \"$0.tmp\"; mv \"$0.tmp\" \"$0\"; grep -q endless tex.tex && exec sleep 1000; "
                      "exit 1' \"" +
                      (dir / "pid").string() + "\"";
    auto waitForProcess = [&]() -> pid_t {
        pid_t pid = 0;
        pumpUntil([&] {
            std::ifstream(dir / "pid") >> pid;
            return pid != 0;
        });
        fs::remove(dir / "pid");
        return pid;
    };
    auto ended = [](pid_t pid) { return kill(pid, 0) != 0; };

    LatexController::insertLatex(doc()->getPage(0), control, 100, 100);
    const pid_t first = waitForProcess();
    ASSERT_GT(first, 0);
    pump(200);
    EXPECT_FALSE(ended(first));

    GtkWidget* editor = findWidget([](GtkWidget* w) {
        return GTK_IS_TEXT_VIEW(w) && gtk_text_view_get_editable(GTK_TEXT_VIEW(w)) && gtk_widget_get_mapped(w);
    });
    ASSERT_NE(editor, nullptr);
    GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(editor));

    // A change that is taken back must not shorten the time of the first run
    gtk_text_buffer_insert_at_cursor(buffer, "y", -1);
    gtk_text_buffer_set_text(buffer, "endless", -1);
    pump(6000);
    EXPECT_FALSE(ended(first));

    // Correct the formula: it must be compiled although the first run would never end
    gtk_text_buffer_set_text(buffer, "x", -1);
    const pid_t second = waitForProcess();
    EXPECT_GT(second, 0);
    EXPECT_TRUE(ended(first));
    ASSERT_TRUE(pumpUntil([&] { return ended(second); }));
    pump(100);

    // Cancel during a run
    gtk_text_buffer_insert_at_cursor(buffer, " endless", -1);
    const pid_t third = waitForProcess();
    ASSERT_GT(third, 0);
    EXPECT_FALSE(ended(third));
    GtkWidget* cancel = findWidget([](GtkWidget* w) {
        return GTK_IS_BUTTON(w) && g_strcmp0(gtk_buildable_get_name(GTK_BUILDABLE(w)), "btCancel") == 0;
    });
    ASSERT_NE(cancel, nullptr);
    gtk_button_clicked(GTK_BUTTON(cancel));
    EXPECT_TRUE(pumpUntil([&] { return ended(third); }, 5));
    settings = saved;
}
#endif

#ifdef ENABLE_AUDIO
struct AudioPlayerTestAccess {
    static void setStartOutputHook(AudioPlayer& player, std::function<bool()> hook) {
        player.startOutputHook = std::move(hook);
    }
    static bool isProducerRunning(const AudioPlayer& player) { return player.vorbisProducer->isRunning(); }
};

struct PortAudioConsumerTestAccess {
    static void setUnopenedStream(PortAudioConsumer& consumer) {
        consumer.outputStream = std::make_unique<portaudio::MemFunCallbackStream<PortAudioConsumer>>();
    }
};

struct AudioControllerTestAccess {
    static void triggerWriteError(AudioController& controller) { controller.handleWriteError(); }
};

TEST_F(AudioSearchCommands, playbackButtonsFollowThePlayback) {
    const fs::path file = dir / "silence.wav";
    {
        SF_INFO info{};
        info.samplerate = 44100;
        info.channels = 1;
        info.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
        auto out = xoj::audio::make_snd_file(file, SFM_WRITE, &info);
        ASSERT_TRUE(out);
        const std::vector<float> silence(44100 * 30);
        sf_writef_float(out.get(), silence.data(), static_cast<sf_count_t>(silence.size()));
    }
    const std::vector<Action> buttons = {Action::AUDIO_PAUSE_PLAYBACK, Action::AUDIO_STOP_PLAYBACK,
                                         Action::AUDIO_SEEK_FORWARDS, Action::AUDIO_SEEK_BACKWARDS};
    auto enabled = [&] {
        return std::count_if(buttons.begin(), buttons.end(), [&](Action a) { return actions()->isActionEnabled(a); });
    };
    portaudio::AutoSystem autoSys;
    AudioPlayer player(*control, *control->getSettings());
    // Simulate an available output device so start() succeeds without a sound card
    AudioPlayerTestAccess::setStartOutputHook(player, [] { return true; });
    auto play = [&] {
        player.stop();
        ASSERT_TRUE(player.start(file, 0));
        for (Action a: buttons) {
            actions()->enableAction(a, true);
        }
    };
    auto endInAudioThread = [&] { std::thread([&] { player.playbackEnded(); }).join(); };
    // Runs after everything that was sent to the main thread before
    auto waitForMainThread = [] {
        bool reached = false;
        Util::execInUiThread([&] { reached = true; });
        return pumpUntil([&] { return reached; }, 60);
    };

    play();
    actions()->setActionState(Action::AUDIO_PAUSE_PLAYBACK, true);
    player.stop();
    EXPECT_EQ(enabled(), 0);
    EXPECT_FALSE(state(Action::AUDIO_PAUSE_PLAYBACK));

    play();
    endInAudioThread();
    EXPECT_EQ(enabled(), 4) << "GTK was used from the audio thread";
    ASSERT_TRUE(waitForMainThread());
    EXPECT_EQ(enabled(), 0);

    // The end of the last playback must not disable the buttons of the next one
    play();
    endInAudioThread();
    play();
    ASSERT_TRUE(waitForMainThread());
    EXPECT_EQ(enabled(), 4);
    player.stop();
}

TEST_F(AudioSearchCommands, failedPlaybackStartStopsProducerAndDisablesButtons) {
    const fs::path file = dir / "silence.wav";
    {
        SF_INFO info{};
        info.samplerate = 44100;
        info.channels = 1;
        info.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
        auto out = xoj::audio::make_snd_file(file, SFM_WRITE, &info);
        ASSERT_TRUE(out);
        const std::vector<float> silence(44100 * 5);
        sf_writef_float(out.get(), silence.data(), static_cast<sf_count_t>(silence.size()));
    }
    const std::vector<Action> buttons = {Action::AUDIO_PAUSE_PLAYBACK, Action::AUDIO_STOP_PLAYBACK,
                                         Action::AUDIO_SEEK_FORWARDS, Action::AUDIO_SEEK_BACKWARDS};
    auto enabled = [&] {
        return std::count_if(buttons.begin(), buttons.end(), [&](Action a) { return actions()->isActionEnabled(a); });
    };
    for (Action a: buttons) {
        actions()->enableAction(a, true);
    }
    actions()->setActionState(Action::AUDIO_PAUSE_PLAYBACK, true);

    portaudio::AutoSystem autoSys;
    AudioPlayer player(*control, *control->getSettings());
    AudioPlayerTestAccess::setStartOutputHook(player, [] { return false; });

    EXPECT_FALSE(player.start(file, 0));
    EXPECT_FALSE(AudioPlayerTestAccess::isProducerRunning(player));
    EXPECT_FALSE(player.isPlaying());
    EXPECT_EQ(enabled(), 0);
    EXPECT_FALSE(state(Action::AUDIO_PAUSE_PLAYBACK));
}

TEST_F(AudioSearchCommands, portAudioConsumerIsPlayingCatchesPaException) {
    portaudio::AutoSystem autoSys;
    AudioPlayer player(*control, *control->getSettings());
    AudioQueue<float> queue;
    PortAudioConsumer consumer(player, queue);
    PortAudioConsumerTestAccess::setUnopenedStream(consumer);
    EXPECT_NO_THROW(EXPECT_FALSE(consumer.isPlaying()));
}

TEST_F(AudioSearchCommands, audioWriteErrorStopsRecordingOnceOnUiThread) {
    auto countVisibleDialogs = [] {
        size_t n = 0;
        GList* list = gtk_window_list_toplevels();
        for (GList* l = list; l; l = l->next) {
            GtkWidget* w = GTK_WIDGET(l->data);
            if (GTK_IS_MESSAGE_DIALOG(w) && gtk_widget_get_visible(w)) {
                ++n;
            }
        }
        g_list_free(list);
        return n;
    };
    const size_t dialogsBefore = countVisibleDialogs();

    AudioController audio(*control->getSettings(), *control);
    actions()->setActionState(Action::AUDIO_RECORD, true);

    std::thread([&] {
        AudioControllerTestAccess::triggerWriteError(audio);
        AudioControllerTestAccess::triggerWriteError(audio);
    }).join();
    EXPECT_TRUE(state(Action::AUDIO_RECORD)) << "GTK was used from the worker thread";

    bool reached = false;
    Util::execInUiThread([&] { reached = true; });
    ASSERT_TRUE(pumpUntil([&] { return reached; }, 10));
    EXPECT_FALSE(state(Action::AUDIO_RECORD));
    EXPECT_EQ(countVisibleDialogs(), dialogsBefore + 1);

    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l; l = l->next) {
        GtkWidget* w = GTK_WIDGET(l->data);
        if (GTK_IS_MESSAGE_DIALOG(w) && gtk_widget_get_visible(w)) {
            gtk_widget_destroy(w);
        }
    }
    g_list_free(list);
    pump();
}
#endif
