/*
 * MoreXournal
 *
 * Background jobs in the real application: rendering, previews and exports while the user interface goes on
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <cairo-pdf.h>
#include <glib.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/ScrollHandler.h"
#include "control/actions/ActionDatabase.h"
#include "control/jobs/BaseExportJob.h"
#include "control/jobs/CustomExportJob.h"
#include "control/jobs/ExportParameters.h"
#include "control/jobs/SaveJob.h"
#include "control/jobs/XournalScheduler.h"
#include "control/layer/LayerController.h"
#include "control/settings/Settings.h"
#include "control/zoom/ZoomControl.h"
#include "dialog/GtkTest.h"
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/PositionInputData.h"
#include "gui/sidebar/previews/layer/SidebarPreviewLayerEntry.h"
#include "gui/sidebar/previews/layer/SidebarPreviewLayers.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/PathUtil.h"
#include "util/Range.h"
#include "util/XojMsgBox.h"
#include "util/raii/CairoWrappers.h"
#include "util/raii/GObjectSPtr.h"
#include "view/overlays/OverlayView.h"

#include "config-test.h"
#include "filesystem.h"

namespace {

/// A throwaway profile, so that the tests neither read nor write the settings of the user who runs them. GLib looks
/// these folders up once per process, so it must be set before the first test.
struct TemporaryProfile {
    fs::path dir;
    TemporaryProfile() {
        gchar* d = g_dir_make_tmp("morexournal-test-XXXXXX", nullptr);
        dir = Util::fromGFilename(d);
        for (const char* var: {"XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME"}) {
            g_setenv(var, d, TRUE);
        }
        g_free(d);
    }
    ~TemporaryProfile() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};
const TemporaryProfile profile;

template <class F>
bool pumpUntil(F condition, int64_t ms) {
    const int64_t end = g_get_monotonic_time() + ms * 1000;
    while (g_get_monotonic_time() < end) {
        if (condition()) {
            return true;
        }
        if (!gtk_main_iteration_do(FALSE)) {
            g_usleep(200);
        }
    }
    return condition();
}
void pump(int64_t ms) {
    pumpUntil([] { return false; }, ms);
}

/// Closes the message dialogs and returns how many there were
int closeMessages() {
    std::vector<GtkWidget*> dialogs;
    GList* toplevels = gtk_window_list_toplevels();
    for (GList* l = toplevels; l; l = l->next) {
        if (GTK_IS_MESSAGE_DIALOG(l->data)) {
            dialogs.push_back(GTK_WIDGET(l->data));
        }
    }
    g_list_free(toplevels);
    for (auto* d: dialogs) {
        gtk_widget_destroy(d);
    }
    pump(50);
    return static_cast<int>(dialogs.size());
}

struct App {
    GladeSearchpath glade;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> win;

    explicit App(GtkApplication* app) {
        glade.addSearchDirectory(GET_UI_FOLDER);
        control = std::make_unique<Control>(G_APPLICATION(app), &glade);
        win = std::make_unique<MainWindow>(&glade, control.get(), app);
        control->initWindow(win.get(), true);
        win->populate(&glade);
        win->show(nullptr);
        control->newFile();
        control->getScheduler()->start();
        gtk_application_add_window(app, control->getGtkWindow());
        pump(100);
        view()->layoutPages();
        pump(100);
        closeMessages();  // About the resources which are not installed for the tests
    }
    ~App() {
        control->getScheduler()->stop();
        XojMsgBox::setDefaultWindow(nullptr);  // Else the next App shows its first messages on the deleted window
        win.reset();
        control.reset();
    }

    XournalView* view() { return win->getXournal(); }
    XojPageView* view(size_t n) { return view()->getViewFor(n); }
    Document* doc() { return control->getDocument(); }
    void openPdf(const fs::path& path) {
        control->openFileWithoutSavingTheCurrentDocument(path, false, -1, [](bool) {});
        pump(100);
        view()->layoutPages();
    }
    void goTo(size_t page) {
        control->getScrollHandler()->scrollToPage(page);
        control->firePageSelected(page);
    }
    /// Render the page once more, without what the caches contain
    void startRendering(size_t n) {
        ASSERT_TRUE(pumpUntil([&] { return view(n)->hasBuffer() && !view(n)->hasPendingRender(); }, 20000));
        control->getScheduler()->lock();  // The page may be being rendered a second time
        view()->recreatePdfCache();
        view(n)->deleteViewBuffer();
        view(n)->rerenderPage();
        control->getScheduler()->unlock();
        // No main loop here: drawing a page without buffer schedules one more rendering
        for (int i = 0; i < 20000 && !isRendering(n); i++) {
            g_usleep(1000);
        }
        ASSERT_TRUE(isRendering(n));
        g_usleep(20000);  // The job reads the document when it starts
    }
    /// The job of this page has started and has not ended yet
    bool isRendering(size_t n) { return !view(n)->hasPendingRender() && !view(n)->hasBuffer(); }
};

void addStrokes(Layer* layer, int strokes, double height = 842) {
    for (int i = 0; i < strokes; i++) {
        auto s = std::make_unique<Stroke>();
        s->setWidth(1.5);
        const double x = 60 + (i * 37) % 450;
        const double y = 40 + std::fmod(i * 53, height - 80);
        for (int k = 0; k < 60; k++) {
            s->addPoint(Point(x + 40 * std::sin(k * .7 + i), y + 15 * std::cos(k * .9 + i), 0.5 + (k % 7) / 7.));
        }
        layer->addElement(std::move(s));
    }
}

PageRef makePage(int strokes, double height = 842) {
    auto page = std::make_shared<XojPage>(595, height);
    addStrokes(page->getSelectedLayer(), strokes, height);
    return page;
}

/// A PDF whose pages take a while to render
fs::path makePdf(const char* name, int pages, int curves) {
    const fs::path path = profile.dir / name;
    auto* surface = cairo_pdf_surface_create(Util::toGFilename(path).c_str(), 595, 842);
    auto* cr = cairo_create(surface);
    for (int p = 0; p < pages; p++) {
        for (int i = 0; i < curves; i++) {
            cairo_move_to(cr, (i * 37 + p) % 595, (i * 53) % 842);
            cairo_curve_to(cr, (i * 91) % 595, (i * 17) % 842, (i * 7) % 595, (i * 71) % 842, (i * 13) % 595,
                           (i * 29) % 842);
            cairo_stroke(cr);
        }
        cairo_show_page(cr);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    return path;
}

}  // namespace

#define JOBS_TEST(name)                                \
    class Jobs_##name: public GtkTest {                \
        void runTest(GtkApplication* gtkApp) override; \
    };                                                 \
    TEST_F(Jobs_##name, test) {}                       \
    void Jobs_##name::runTest(GtkApplication* gtkApp)

JOBS_TEST(deletePageWhileTheNextOneRenders) {
    App app(gtkApp);
    for (size_t i = 1; i <= 8; i++) {
        app.control->insertPage(makePage(1500), i, false);
    }
    for (size_t current = 5; current > 1; current--) {
        app.goTo(current);
        app.startRendering(current + 1);
        app.control->deletePage();
        pump(20);
    }
    EXPECT_EQ(app.doc()->getPageCount(), 5);
    EXPECT_TRUE(pumpUntil([&] { return app.view(app.control->getCurrentPageNo())->hasBuffer(); }, 20000));
}

JOBS_TEST(theDocumentIsFreeWhileAPdfPageRenders) {
    const auto pdf = makePdf("slow.pdf", 1, 6000);
    App app(gtkApp);
    app.openPdf(pdf);
    app.startRendering(0);
    int locked = 0;
    while (app.isRendering(0)) {
        if (app.doc()->try_lock()) {
            app.doc()->unlock();
            locked++;
        }
        g_usleep(1000);
    }
    EXPECT_GT(locked, 5);
}

JOBS_TEST(replacePdfCacheWhileAPageRenders) {
    const auto pdf = makePdf("slow.pdf", 1, 6000);
    App app(gtkApp);
    app.openPdf(pdf);
    app.startRendering(0);
    const std::weak_ptr<PdfCache> old = app.view()->getCache();
    app.view()->recreatePdfCache();
    EXPECT_TRUE(app.isRendering(0));
    EXPECT_FALSE(old.expired());  // Still used by the job
    EXPECT_TRUE(pumpUntil([&] { return app.view(0)->hasBuffer(); }, 20000));
    EXPECT_TRUE(pumpUntil([&] { return old.expired(); }, 5000));
}

JOBS_TEST(deleteALayerPreviewWhileItsJobWaits) {
    App app(gtkApp);
    const auto page = app.doc()->getPage(0);
    pumpUntil([&] { return app.view(0)->hasBuffer(); }, 10000);

    SidebarPreviewLayers sidebar(app.control.get(), false);
    xoj::util::WidgetSPtr container(gtk_fixed_new(), xoj::util::adopt);
    for (Layer::Index id: {Layer::Index(1), Layer::Index(5)}) {  // The layer 5 does not exist any more
        auto entry = std::make_unique<SidebarPreviewLayerEntry>(&sidebar, page, id, "layer", false);
        gtk_fixed_put(GTK_FIXED(container.get()), entry->getWidget(), 0, 0);

        // The job has started, but can't read the document until the entry is being destroyed
        std::promise<void> held;
        std::thread writer([&] {
            app.doc()->lock();
            held.set_value();
            g_usleep(150000);
            app.doc()->unlock();
        });
        held.get_future().wait();
        entry->repaint();
        g_usleep(50000);
        entry.reset();
        writer.join();
    }
}

JOBS_TEST(exportsDoNotOverwriteTheBackgroundPdf) {
    const auto pdf = makePdf("background.pdf", 1, 10);
    App app(gtkApp);
    app.openPdf(pdf);
    ASSERT_EQ(app.doc()->getPdfPageCount(), 1);

    auto accepted = [&](const fs::path& p) { return BaseExportJob::testFilepath(app.control.get(), p); };
    EXPECT_FALSE(accepted(pdf));
    EXPECT_EQ(closeMessages(), 1);

    const auto link = profile.dir / "link.pdf";
    std::error_code ec;
    fs::create_hard_link(pdf, link, ec);
    if (!ec) {
        EXPECT_FALSE(accepted(link));
        EXPECT_EQ(closeMessages(), 1);
    }

    EXPECT_FALSE(accepted(profile.dir / "missing-folder" / "new.pdf"));
    EXPECT_EQ(closeMessages(), 1);

    EXPECT_TRUE(accepted(profile.dir / "new.pdf"));
    EXPECT_TRUE(accepted(makePdf("other.pdf", 1, 10)));
    EXPECT_EQ(closeMessages(), 0);
}

JOBS_TEST(aFailedExportShowsOneMessage) {
    App app(gtkApp);
    for (ExportFormat format: {EXPORT_GRAPHICS_PDF, EXPORT_GRAPHICS_PNG, EXPORT_GRAPHICS_SVG, EXPORT_XOJ}) {
        auto params = std::make_unique<ExportParameters>();
        params->progressiveMode = false;
        params->backgroundType = EXPORT_BACKGROUND_ALL;
        params->pdfExportBackend = PdfExportBackend::CAIRO;
        params->pageRanges = {PageRangeEntry(0, 0)};
        params->format = format;
        auto* job = new CustomExportJob(app.control.get(), profile.dir / "missing-folder" / "out", std::move(params));
        app.control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
        app.control->getScheduler()->finishTask();
        pump(200);
        EXPECT_EQ(closeMessages(), 1) << "format " << format;
    }
}

JOBS_TEST(pagesCannotBeDeletedDuringAnExport) {
    App app(gtkApp);
    auto enabled = [&](Action a) { return app.control->getActionDatabase()->isActionEnabled(a); };
    app.control->insertPage(makePage(5), 1, false);
    ASSERT_TRUE(enabled(Action::DELETE_PAGE));
    ASSERT_TRUE(enabled(Action::UNDO));
    ASSERT_FALSE(enabled(Action::GOTO_PREVIOUS));

    app.control->block("Export");
    app.goTo(1);                     // The user scrolls
    app.control->undoRedoChanged();  // The user draws
    EXPECT_FALSE(enabled(Action::DELETE_PAGE));
    EXPECT_FALSE(enabled(Action::UNDO));
    app.control->unblock();

    EXPECT_TRUE(enabled(Action::DELETE_PAGE));
    EXPECT_TRUE(enabled(Action::UNDO));
    EXPECT_TRUE(enabled(Action::GOTO_PREVIOUS));
}

JOBS_TEST(theThumbnailOmitsAHiddenPdfBackground) {
    const auto pdf = makePdf("hidden.pdf", 1, 200);
    App app(gtkApp);
    app.openPdf(pdf);
    auto cornerIsPainted = [&] {
        SaveJob::updatePreview(app.control.get());
        const auto preview = app.doc()->getPreview();
        cairo_surface_flush(preview.get());
        return *reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(preview.get())) != 0;
    };
    EXPECT_TRUE(cornerIsPainted());
    app.control->getLayerController()->setLayerVisible(0, false);
    EXPECT_FALSE(cornerIsPainted());
}

JOBS_TEST(aVeryTallPageIsDrawn) {
    App app(gtkApp);
    app.control->insertPage(makePage(2000, 60000), 1, false);
    app.goTo(1);
    ASSERT_TRUE(pumpUntil([&] { return app.view(1)->hasBuffer(); }, 20000));

    auto paint = [&] {
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 500, 500),
                                            xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        app.view(1)->paintPage(cr.get(), nullptr);
        EXPECT_STREQ(cairo_status_to_string(cairo_status(cr.get())), "no error has occurred");
        cairo_surface_flush(surface.get());
        const auto* px = reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(surface.get()));
        int painted = 0;
        for (int i = 0; i < 500 * 500; i++) {
            painted += px[i] != 0;
        }
        return painted;
    };
    EXPECT_EQ(paint(), 500 * 500);

    // A partial update: only a part of the page is rendered again
    app.view(1)->rerenderRect(100, 100, 50, 50);
    ASSERT_TRUE(pumpUntil([&] { return !app.view(1)->hasPendingRender(); }, 20000));
    app.control->getScheduler()->lock();
    EXPECT_EQ(paint(), 500 * 500);
    EXPECT_FALSE(app.view(1)->hasPendingRender());  // The buffer is the expected one: no endless rendering
    app.control->getScheduler()->unlock();
}

JOBS_TEST(visiblePagesKeepTheirBuffer) {
    App app(gtkApp);
    app.control->getSettings()->setEagerPageCleanup(true);
    for (size_t i = 1; i < 24; i++) {
        app.control->insertPage(makePage(5), i, false);
    }
    app.control->setViewColumns(6);
    app.control->getZoomControl()->setZoomFitMode(false);
    app.control->getZoomControl()->setZoom(0.1);
    pump(200);
    app.goTo(0);

    // Not isVisible() nor getVisiblePart(): the flag they use is only updated by scrolling
    auto countOnScreen = [&](bool buffered) {
        size_t n = 0;
        Layout* layout = app.view()->getLayout();
        layout->forEachEntriesIntersectingRange(
                Range(layout->getVisibleRect()),
                [&](size_t i, const Range&, xoj::util::Point<int>) { n += !buffered || app.view(i)->hasBuffer(); });
        return n;
    };
    ASSERT_TRUE(pumpUntil([&] { return countOnScreen(true) == countOnScreen(false); }, 20000));
    ASSERT_GT(countOnScreen(false), 8);  // More than the preloaded pages

    app.control->firePageSelected(1);  // Cleans the buffers of the other pages up
    EXPECT_EQ(countOnScreen(true), countOnScreen(false));
}

namespace {
/// As xoj::view::LaserPointerView: the damaged range belongs to the view
struct ViewWithRange: xoj::view::OverlayView {
    ViewWithRange(XojPageView* page): OverlayView(page), page(page) {}
    void draw(cairo_t*) const override {}
    bool isViewOf(const OverlayBase*) const override { return false; }
    void remove() { page->deleteOverlayView(this, this->range); }

    XojPageView* page;
    Range range{10, 10, 60, 60};
};
}  // namespace

JOBS_TEST(deleteAnOverlayViewWhichOwnsTheRange) {
    App app(gtkApp);
    pumpUntil([&] { return app.view(0)->hasBuffer(); }, 10000);
    auto view = std::make_unique<ViewWithRange>(app.view(0));
    auto* ptr = view.get();
    app.view(0)->addOverlayView(std::move(view));
    ptr->remove();  // Reads freed memory if the range is not copied: seen by the address sanitizer
}

JOBS_TEST(closingTheWindowFreesThePageWidget) {
    const auto pdf = makePdf("closing.pdf", 3, 2000);
    for (bool whileRendering: {false, true}) {
        std::thread::id freedBy;
        {
            App app(gtkApp);
            app.openPdf(pdf);
            if (whileRendering) {
                app.startRendering(0);  // The job leaves a callback behind, which refers to the widget
            } else {
                ASSERT_TRUE(pumpUntil([&] { return app.view(0)->hasBuffer(); }, 20000));
            }
            // Not a weak pointer: those are cleared when the widget is destroyed, before it is freed
            g_object_set_data_full(G_OBJECT(app.view()->getWidget()), "freed-by", &freedBy, [](gpointer id) {
                *static_cast<std::thread::id*>(id) = std::this_thread::get_id();
            });
        }
        pump(100);
        EXPECT_EQ(freedBy, std::this_thread::get_id()) << "while rendering: " << whileRendering;
    }
}

JOBS_TEST(closingTheWindowWithAnOpenText) {
    App app(gtkApp);
    ASSERT_TRUE(pumpUntil([&] { return app.view(0)->hasBuffer(); }, 20000));
    app.control->selectTool(TOOL_TEXT);
    PositionInputData pos{};
    pos.x = pos.y = 100;
    pos.pressure = -1;
    app.view(0)->onButtonPressEvent(pos);
    pump(100);
    ASSERT_NE(app.view()->getTextEditor(), nullptr);
    // The pages, and so the text editor, go after the widget: a use of freed memory is seen by the address sanitizer
}
