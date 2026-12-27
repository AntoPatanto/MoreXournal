/*
 * MoreXournal
 *
 * Undo/redo, page and layer operations, run on the real Control and main window
 *
 * @license GNU GPLv2 or later
 */

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <cairo-pdf.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"
#include "control/actions/ActionDatabase.h"
#include "control/jobs/XournalScheduler.h"
#include "control/layer/LayerController.h"
#include "control/layer/LayerCtrlListener.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "control/tools/TextEditor.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/PositionInputData.h"
#include "gui/sidebar/previews/base/SidebarPreviewBaseEntry.h"
#include "gui/sidebar/previews/page/SidebarPreviewPages.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/LinkDestination.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "undo/InsertUndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "util/Color.h"
#include "util/PathUtil.h"
#include "util/XojMsgBox.h"
#include "util/raii/CairoWrappers.h"

#include "config-test.h"
#include "filesystem.h"

#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>  // last, as the macros of X11 break other headers
#endif

namespace {

/// A throwaway profile, so that the tests neither read nor write the settings of the user who runs them. It must be set
/// before anything asks GLib for these folders, which are looked up once per process.
struct TemporaryProfile {
    fs::path dir;
    TemporaryProfile() {
        gchar* d = g_dir_make_tmp("morexournal-test-XXXXXX", nullptr);
        dir = Util::fromGFilename(d);
        for (const char* var: {"XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME"}) {
            g_setenv(var, d, TRUE);
        }
        // Stay off the session bus of the user too. There, the application of these tests also gets in the way of the
        // ones that other tests of this process register later (crash in g_application_run()).
        g_setenv("DBUS_SESSION_BUS_ADDRESS", "disabled:", TRUE);
        g_free(d);
    }
    ~TemporaryProfile() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};
const TemporaryProfile profile;

void pump(int ms = 50) {
    const auto end = g_get_monotonic_time() + ms * 1000;
    while (g_get_monotonic_time() < end) {
        if (!gtk_main_iteration_do(FALSE)) {
            g_usleep(1000);
        }
    }
}

struct App {
    GtkApplication* gtkApp = nullptr;
    GladeSearchpath glade;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> win;

    App() {
        gtkApp = gtk_application_new("io.github.antopatanto.morexournal.undotest", G_APPLICATION_NON_UNIQUE);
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
        pump();  // let pending clipboard requests finish, they refer to the control
        win->getXournal()->clearSelection();
        control->getScheduler()->stop();
        XojMsgBox::setDefaultWindow(nullptr);
        win.reset();
        control.reset();
        g_object_unref(gtkApp);
    }
};
std::unique_ptr<App> app;

struct MenuCounter: LayerCtrlListener {
    int rebuilt = 0;
    void rebuildLayerMenu() override { rebuilt++; }
    void layerVisibilityChanged() override {}
    void updateSelectedLayer() override {}
};

/// Depth first search in a widget tree
GtkWidget* findWidget(GtkWidget* root, const std::function<bool(GtkWidget*)>& pred) {
    if (pred(root)) {
        return root;
    }
    if (!GTK_IS_CONTAINER(root)) {
        return nullptr;
    }
    GtkWidget* found = nullptr;
    GList* children = gtk_container_get_children(GTK_CONTAINER(root));
    for (GList* l = children; l && !found; l = l->next) {
        found = findWidget(GTK_WIDGET(l->data), pred);
    }
    g_list_free(children);
    return found;
}
GtkWidget* findById(GtkWidget* root, const char* id) {
    return findWidget(root, [id](GtkWidget* w) {
        return GTK_IS_BUILDABLE(w) && g_strcmp0(gtk_buildable_get_name(GTK_BUILDABLE(w)), id) == 0;
    });
}
GtkWidget* findToplevel(const std::function<bool(GtkWidget*)>& pred) {
    GtkWidget* found = nullptr;
    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l && !found; l = l->next) {
        if (pred(GTK_WIDGET(l->data))) {
            found = GTK_WIDGET(l->data);
        }
    }
    g_list_free(list);
    return found;
}
}  // namespace

class UndoPagesLayers: public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        ASSERT_TRUE(gtk_init_check(nullptr, nullptr));
        app = std::make_unique<App>();
    }
    static void TearDownTestSuite() { app.reset(); }

    void SetUp() override {
        control = app->control.get();
        undo()->clearContents();  // no question about unsaved changes
        control->newFile();
        pump();
        view()->layoutPages();
        pump();
        ASSERT_EQ(doc()->getPageCount(), 1);
    }

    XournalView* view() { return app->win->getXournal(); }
    Document* doc() { return control->getDocument(); }
    UndoRedoHandler* undo() { return control->getUndoRedoHandler(); }
    LayerController* layers() { return control->getLayerController(); }
    PageRef page() { return control->getCurrentPage(); }
    size_t pageNo() { return control->getCurrentPageNo(); }

    void fire(Action a) {
        control->getActionDatabase()->fireActivateAction(a);
        pump();
    }
    void goTo(size_t n) {
        control->getScrollHandler()->scrollToPage(n);
        pump();
        ASSERT_EQ(pageNo(), n);
    }
    bool isOn(const char* action) {
        GVariant* state = g_action_group_get_action_state(G_ACTION_GROUP(app->win->getWindow()), action);
        const bool on = state && g_variant_get_boolean(state);
        g_variant_unref(state);
        return on;
    }

    Element* insert(std::unique_ptr<Element> e) {
        Element* p = e.get();
        PageRef pg = page();
        Layer* l = pg->getSelectedLayer();
        doc()->lock();
        l->addElement(std::move(e));
        doc()->unlock();
        undo()->addUndoAction(std::make_unique<InsertUndoAction>(pg, l, p));
        pg->fireElementChanged(p);
        return p;
    }
    Element* draw(double x = 100, double y = 100) {
        auto s = std::make_unique<Stroke>();
        s->setWidth(3);
        s->addPoint(Point(x, y));
        s->addPoint(Point(x + 200, y));
        return insert(std::move(s));
    }
    static std::vector<const Element*> elements(const Layer* l) {
        std::vector<const Element*> res;
        for (const Element* e: l->getElementsView()) {
            res.emplace_back(e);
        }
        return res;
    }

    /// Load a pdf with three pages, without adding pages to the document
    void loadPdf() {
        const fs::path pdf = profile.dir / "three-pages.pdf";
        cairo_surface_t* surface = cairo_pdf_surface_create(Util::toGFilename(pdf).c_str(), 200, 300);
        cairo_t* cr = cairo_create(surface);
        for (int i = 0; i < 3; i++) {
            cairo_show_page(cr);
        }
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        ASSERT_TRUE(doc()->readPdf(pdf, false, false));
    }

    /// The current page is a page of the document, and everything that shows it agrees
    void expectConsistent(size_t expectedPage) {
        ASSERT_EQ(pageNo(), expectedPage);
        ASSERT_NE(page(), nullptr);
        ASSERT_EQ(view()->getViewPages().size(), doc()->getPageCount());
        for (size_t i = 0; i < doc()->getPageCount(); i++) {
            EXPECT_EQ(view()->getViewFor(i)->getPage(), doc()->getPage(i)) << "page " << i;
            EXPECT_EQ(view()->getViewFor(i)->isSelected(), i == expectedPage) << "page " << i;
        }
        EXPECT_EQ(layers()->getCurrentPage(), page());
        const std::string counter = std::to_string(expectedPage + 1) + " / " + std::to_string(doc()->getPageCount());
        EXPECT_NE(findWidget(
                          app->win->getWindow(),
                          [&](GtkWidget* w) { return GTK_IS_LABEL(w) && gtk_label_get_text(GTK_LABEL(w)) == counter; }),
                  nullptr)
                << "the page counter doesn't show " << counter;
    }

    Control* control = nullptr;
};

TEST_F(UndoPagesLayers, movingAPageDropsTheSelectionOnIt) {
    fire(Action::NEW_PAGE_AFTER);
    goTo(0);
    const Element* a = draw();
    PageRef moved = page();
    for (auto [move, target]: {std::pair{Action::MOVE_PAGE_TOWARDS_END, size_t(1)},
                               std::pair{Action::MOVE_PAGE_TOWARDS_BEGINNING, size_t(0)}}) {
        fire(Action::SELECT_ALL);
        ASSERT_NE(view()->getSelection(), nullptr);
        fire(move);
        EXPECT_EQ(view()->getSelection(), nullptr);
        EXPECT_EQ(doc()->getPage(target), moved);
        EXPECT_EQ(elements(moved->getSelectedLayer()), std::vector<const Element*>{a});
        expectConsistent(target);
    }
}

TEST_F(UndoPagesLayers, geometryToolGoesAwayWithTheViewOfItsPage) {
    fire(Action::NEW_PAGE_AFTER);
    ASSERT_EQ(pageNo(), 1);

    fire(Action::SETSQUARE);
    ASSERT_TRUE(isOn("setsquare"));
    fire(Action::MOVE_PAGE_TOWARDS_BEGINNING);
    EXPECT_FALSE(isOn("setsquare"));

    fire(Action::COMPASS);
    ASSERT_TRUE(isOn("compass"));
    fire(Action::UNDO);  // of the move
    EXPECT_FALSE(isOn("compass"));

    goTo(1);
    fire(Action::COMPASS);
    fire(Action::UNDO);  // of the insertion
    EXPECT_FALSE(isOn("compass"));
    fire(Action::REDO);

    goTo(1);
    fire(Action::COMPASS);
    fire(Action::DELETE_PAGE);
    EXPECT_FALSE(isOn("compass"));
    fire(Action::COMPASS);  // one click is enough to get it back
    EXPECT_TRUE(isOn("compass"));

    // On another page, it stays
    fire(Action::NEW_PAGE_AFTER);
    ASSERT_EQ(pageNo(), 1);
    fire(Action::DELETE_PAGE);
    EXPECT_TRUE(isOn("compass"));
    fire(Action::COMPASS);
    EXPECT_FALSE(isOn("compass"));
}

TEST_F(UndoPagesLayers, undoingTheInsertionOfTheLastPage) {
    draw();
    PageRef first = page();
    fire(Action::NEW_PAGE_AFTER);
    draw();
    PageRef second = page();
    fire(Action::NEW_PAGE_AT_END);
    expectConsistent(2);
    fire(Action::UNDO);
    expectConsistent(1);
    EXPECT_EQ(page(), second);

    // The page that is shown is the one that gets deleted, and it can be restored
    fire(Action::DELETE_PAGE);
    expectConsistent(0);
    EXPECT_EQ(page(), first);
    fire(Action::UNDO);
    expectConsistent(1);
    EXPECT_EQ(page(), second);
    fire(Action::REDO);  // deletes the last page again
    expectConsistent(0);

    fire(Action::LAYER_HIDE_ALL);
    EXPECT_FALSE(first->isLayerVisible(1));
}

TEST_F(UndoPagesLayers, insertingBeforeTheCurrentPage) {
    fire(Action::NEW_PAGE_AFTER);
    fire(Action::NEW_PAGE_AFTER);
    goTo(1);
    fire(Action::NEW_PAGE_BEFORE);
    expectConsistent(1);
    fire(Action::UNDO);
    expectConsistent(1);
}

TEST_F(UndoPagesLayers, insertingAPageWithoutGoingToIt) {
    // What the add_page tool of the MCP server does
    control->insertPage(std::make_shared<XojPage>(595, 842), 1, false);
    expectConsistent(0);
    goTo(1);
    PageRef current = page();
    control->insertPage(std::make_shared<XojPage>(595, 842), 0, false);
    const size_t now = pageNo();  // the page at the same scroll position may take over
    EXPECT_TRUE(page() == current || now == 1);
    expectConsistent(now);
}

TEST_F(UndoPagesLayers, layerListFollowsThePageAtTheSameIndex) {
    fire(Action::NEW_PAGE_AFTER);
    fire(Action::NEW_PAGE_AFTER);
    goTo(1);
    fire(Action::LAYER_NEW_ABOVE_CURRENT);
    fire(Action::LAYER_NEW_ABOVE_CURRENT);
    ASSERT_EQ(layers()->getCurrentLayerId(), 3);

    MenuCounter menu;
    menu.registerListener(layers());
    fire(Action::DELETE_PAGE);
    expectConsistent(1);
    EXPECT_GT(menu.rebuilt, 0);
    menu.unregisterListener();

    ASSERT_EQ(page()->getLayerCount(), 1);
    layers()->switchToLay(3);  // from a list that shows the old page
    EXPECT_EQ(page()->getSelectedLayerId(), 1);
}

TEST_F(UndoPagesLayers, mergeLayerDown) {
    const Element* a = draw(100, 100);
    fire(Action::LAYER_NEW_ABOVE_CURRENT);
    const Element* b = draw(100, 200);
    fire(Action::LAYER_NEW_ABOVE_CURRENT);
    const Element* c = draw(100, 300);
    const std::vector<Layer*> before = page()->getLayers();
    layers()->switchToLay(2);

    for (int i = 0; i < 2; i++) {
        fire(i == 0 ? Action::LAYER_MERGE_DOWN : Action::REDO);
        ASSERT_EQ(page()->getLayerCount(), 2);
        EXPECT_EQ(elements(page()->getLayers()[0]), (std::vector<const Element*>{a, b}));
        fire(Action::UNDO);
        EXPECT_EQ(page()->getLayers(), before);
        EXPECT_EQ(elements(before[1]), std::vector<const Element*>{b});
        EXPECT_EQ(elements(before[2]), std::vector<const Element*>{c});
        EXPECT_EQ(page()->getSelectedLayerId(), 2);
    }

    // The layer menu shows the layer that is selected afterwards
    struct SelectedLayer: LayerCtrlListener {
        void rebuildLayerMenu() override { updateSelectedLayer(); }
        void layerVisibilityChanged() override {}
        void updateSelectedLayer() override { id = app->control->getLayerController()->getCurrentLayerId(); }
        Layer::Index id = 0;
    } menu;
    menu.registerListener(layers());
    fire(Action::REDO);
    EXPECT_EQ(menu.id, 1);
    EXPECT_EQ(page()->getSelectedLayerId(), 1);
    fire(Action::UNDO);
    EXPECT_EQ(menu.id, 2);
    fire(Action::REDO);  // leaves the action with the merged layer
    menu.unregisterListener();
}

TEST_F(UndoPagesLayers, deletingTheOnlyLayer) {
    const Element* a = draw();
    const std::vector<Layer*> before = page()->getLayers();
    fire(Action::LAYER_DELETE);
    ASSERT_EQ(page()->getLayerCount(), 1);
    const std::vector<Layer*> after = page()->getLayers();
    const Element* b = draw();

    fire(Action::UNDO);
    fire(Action::UNDO);
    EXPECT_EQ(page()->getLayers(), before);
    EXPECT_EQ(elements(before[0]), std::vector<const Element*>{a});

    // The stroke must come back in the layer that it was drawn on
    fire(Action::REDO);
    fire(Action::REDO);
    EXPECT_EQ(page()->getLayers(), after);
    EXPECT_EQ(elements(after[0]), std::vector<const Element*>{b});

    fire(Action::UNDO);
    fire(Action::UNDO);
    draw();  // drops the redo list
    EXPECT_EQ(page()->getLayers(), before);
}

TEST_F(UndoPagesLayers, newLayerNextToTheBackground) {
    fire(Action::LAYER_NEW_ABOVE_CURRENT);
    for (Action a: {Action::LAYER_NEW_BELOW_CURRENT, Action::LAYER_NEW_ABOVE_CURRENT}) {
        const std::vector<Layer*> before = page()->getLayers();
        layers()->switchToLay(0);
        fire(a);
        EXPECT_EQ(page()->getSelectedLayerId(), 1);
        ASSERT_EQ(page()->getLayerCount(), before.size() + 1);
        EXPECT_EQ(std::vector<Layer*>(page()->getLayers().begin() + 1, page()->getLayers().end()), before);
    }
}

TEST_F(UndoPagesLayers, renamingTheBackgroundAndALayer) {
    auto rename = [this](const char* name) {
        fire(Action::LAYER_RENAME);
        GtkWidget* dialog = findToplevel([](GtkWidget* w) { return findById(w, "layerNameEntry") != nullptr; });
        ASSERT_NE(dialog, nullptr);
        gtk_entry_set_text(GTK_ENTRY(findById(dialog, "layerNameEntry")), name);
        gtk_button_clicked(GTK_BUTTON(findById(dialog, "btOk")));
        pump();
    };
    const std::string background = page()->getBackgroundName();
    const std::string layerName = layers()->getLayerNameById(1);
    layers()->switchToLay(0);
    rename("Paper");
    EXPECT_EQ(page()->getBackgroundName(), "Paper");
    fire(Action::UNDO);
    EXPECT_EQ(page()->getBackgroundName(), background);
    EXPECT_FALSE(page()->backgroundHasName());  // the default name must not be saved as a custom one
    EXPECT_EQ(layers()->getLayerNameById(1), layerName);
    fire(Action::REDO);
    EXPECT_EQ(page()->getBackgroundName(), "Paper");

    layers()->switchToLay(1);
    rename("Notes");
    fire(Action::UNDO);
    EXPECT_EQ(layers()->getLayerNameById(1), layerName);
    EXPECT_EQ(page()->getBackgroundName(), "Paper");
    const Layer* layer = page()->getLayers()[0];
    EXPECT_FALSE(layer->hasName());

    fire(Action::REDO);
    rename("Exercises");
    fire(Action::UNDO);
    EXPECT_EQ(layer->getName(), "Notes");
    fire(Action::UNDO);
    EXPECT_FALSE(layer->hasName());
}

TEST_F(UndoPagesLayers, backgroundColorIsAChangeThatCanBeUndone) {
    auto choose = [this](Color c) {
        fire(Action::PAPER_BACKGROUND_COLOR);
        GtkWidget* dialog = findToplevel([](GtkWidget* w) { return GTK_IS_COLOR_CHOOSER_DIALOG(w); });
        ASSERT_NE(dialog, nullptr);
        GdkRGBA rgba = Util::rgb_to_GdkRGBA(c);
        gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(dialog), &rgba);
        gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);
        pump();
    };
    const Color before = page()->getBackgroundColor();
    choose(Colors::red);
    const Color after = page()->getBackgroundColor();
    EXPECT_NE(after, before);
    EXPECT_TRUE(undo()->isChanged());
    fire(Action::UNDO);
    EXPECT_EQ(page()->getBackgroundColor(), before);
    EXPECT_FALSE(undo()->isChanged());
    fire(Action::REDO);
    EXPECT_EQ(page()->getBackgroundColor(), after);
}

TEST_F(UndoPagesLayers, undoOfAnEmptiedText) {
    auto t = std::make_unique<Text>();
    t->setText("Hello");
    t->move(100, 100);
    auto* text = dynamic_cast<Text*>(insert(std::move(t)));
    {
        TextEditor editor(control, page(), view()->getWidget(), 105, 105);
        ASSERT_TRUE(text->isInEditing());
        editor.selectAtCursor(TextEditor::SelectType::ALL);
        editor.deleteFromCursor(GTK_DELETE_CHARS, 1);
        ASSERT_TRUE(editor.bufferEmpty());
    }
    EXPECT_TRUE(elements(page()->getSelectedLayer()).empty());
    fire(Action::UNDO);
    ASSERT_EQ(elements(page()->getSelectedLayer()), std::vector<const Element*>{text});
    EXPECT_FALSE(text->isInEditing());  // a text in edition is not drawn
}

TEST_F(UndoPagesLayers, undoWhileErasing) {
    for (EraserType type: {ERASER_TYPE_DELETE_STROKE, ERASER_TYPE_DEFAULT}) {
        SetUp();
        const Element* a = draw(100, 100);
        const Element* b = draw(100, 300);
        control->selectTool(TOOL_ERASER);
        control->getToolHandler()->setEraserType(type);
        control->getToolHandler()->fireToolChanged();

        XojPageView* v = view()->getViewFor(0);
        const double zoom = view()->getZoom();
        PositionInputData pos{};
        pos.x = 150 * zoom;
        pos.y = 100 * zoom;
        v->onButtonPressEvent(pos);
        ASSERT_TRUE(undo()->canUndo());
        fire(Action::UNDO);  // with the button still down
        EXPECT_EQ(elements(page()->getSelectedLayer()), (std::vector<const Element*>{a, b}));
        pos.x = 160 * zoom;
        v->onMotionNotifyEvent(pos);
        v->onButtonReleaseEvent(pos);
        pump();
        const auto erased = elements(page()->getSelectedLayer());
        EXPECT_NE(erased, (std::vector<const Element*>{a, b}));

        fire(Action::UNDO);
        EXPECT_EQ(elements(page()->getSelectedLayer()), (std::vector<const Element*>{a, b}));
        fire(Action::REDO);
        EXPECT_EQ(elements(page()->getSelectedLayer()), erased);
        fire(Action::UNDO);
        EXPECT_EQ(elements(page()->getSelectedLayer()), (std::vector<const Element*>{a, b}));
    }
}

TEST_F(UndoPagesLayers, appendingPdfPagesOfAMissingPdf) {
    page()->setBackgroundPdfPageNr(2);
    fire(Action::APPEND_NEW_PDF_PAGES);
    EXPECT_EQ(doc()->getPageCount(), 1);
    GtkWidget* error = findToplevel([](GtkWidget* w) { return GTK_IS_MESSAGE_DIALOG(w); });
    ASSERT_NE(error, nullptr);
    gtk_dialog_response(GTK_DIALOG(error), GTK_RESPONSE_OK);
    pump();
}

namespace {
struct PagePreviews: SidebarPreviewPages {
    using SidebarPreviewPages::SidebarPreviewPages;

    /// The colour in the middle of the preview, as the user sees it
    uint32_t colorOfPage(size_t n) {
        auto& entry = this->previews.at(n);
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1, 1), xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        cairo_translate(cr.get(), -entry->getWidth() / 2, -entry->getHeight() / 2);
        gboolean handled = FALSE;
        g_signal_emit_by_name(entry->getWidget(), "draw", cr.get(), &handled);
        cairo_surface_flush(surface.get());
        return *reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(surface.get())) & 0xffffff;
    }
};
}  // namespace

TEST_F(UndoPagesLayers, thePreviewsFollowTheReplacementOfAMissingPdf) {
    const fs::path pdf = profile.dir / "red.pdf";
    cairo_surface_t* surface = cairo_pdf_surface_create(Util::toGFilename(pdf).c_str(), 595, 842);
    cairo_t* cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 1, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);

    page()->setBackgroundPdfPageNr(0);  // Of a PDF which is not there
    PagePreviews previews(control);
    previews.updatePreviews();
    auto isRed = [&](bool expected) {
        for (int i = 0; i < 100 && (previews.colorOfPage(0) == 0xff0000) != expected; i++) {
            pump(20);
        }
        return previews.colorOfPage(0) == 0xff0000;
    };

    control->getPageBackgroundChangeController()->changePdfPagesBackground(pdf, false);
    EXPECT_TRUE(isRed(true));
    fire(Action::UNDO);
    EXPECT_FALSE(isRed(false));
    fire(Action::REDO);
    EXPECT_TRUE(isRed(true));
}

TEST_F(UndoPagesLayers, appendingPdfPagesToReorderedPages) {
    loadPdf();
    page()->setBackgroundPdfPageNr(1);
    fire(Action::NEW_PAGE_AFTER);
    page()->setBackgroundPdfPageNr(0);
    // The highest page number counts, not the last page of the document
    fire(Action::APPEND_NEW_PDF_PAGES);
    ASSERT_EQ(doc()->getPageCount(), 3);
    EXPECT_EQ(doc()->getPage(2)->getPdfPageNr(), 2);
}

TEST_F(UndoPagesLayers, pdfPageIndexFollowsTheBackgrounds) {
    loadPdf();
    auto page = std::make_shared<XojPage>(200, 300);
    page->setBackgroundPdfPageNr(0);
    control->insertPage(page, 1);
    ASSERT_EQ(pageNo(), 1);
    EXPECT_EQ(doc()->findPdfPage(0), 1);
    control->getPageBackgroundChangeController()->changeCurrentPageBackground(PageType(PageTypeFormat::Plain));
    EXPECT_EQ(doc()->findPdfPage(0), npos);
    fire(Action::UNDO);
    EXPECT_EQ(doc()->findPdfPage(0), 1);
    fire(Action::REDO);
    EXPECT_EQ(doc()->findPdfPage(0), npos);
}

TEST_F(UndoPagesLayers, undoingABackgroundOfAllPagesRefreshesTheBookmarksOnce) {
    constexpr int PAGES = 5;
    const fs::path pdf = profile.dir / "bookmarks.pdf";
    cairo_surface_t* surface = cairo_pdf_surface_create(Util::toGFilename(pdf).c_str(), 200, 300);
    cairo_t* cr = cairo_create(surface);
    for (int i = 1; i <= PAGES; i++) {
        cairo_pdf_surface_add_outline(surface, CAIRO_PDF_OUTLINE_ROOT, "Bookmark",
                                      ("page=" + std::to_string(i)).c_str(), CAIRO_PDF_OUTLINE_FLAG_OPEN);
        cairo_show_page(cr);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    ASSERT_TRUE(doc()->readPdf(pdf, false, false));
    page()->setBackgroundPdfPageNr(0);
    for (size_t i = 1; i < PAGES; i++) {
        auto page = std::make_shared<XojPage>(200, 300);
        page->setBackgroundPdfPageNr(i);
        control->insertPage(page, i);
    }

    GtkTreeModel* bookmarks = doc()->getContentsModel();
    ASSERT_NE(bookmarks, nullptr);
    ASSERT_EQ(gtk_tree_model_iter_n_children(bookmarks, nullptr), PAGES);
    int refreshed = 0;
    const auto handler =
            g_signal_connect_swapped(bookmarks, "row-changed", G_CALLBACK(+[](int* n) { ++*n; }), &refreshed);
    auto expectIndex = [&](bool pdfPages) {
        for (int i = 0; i < PAGES; i++) {
            EXPECT_EQ(doc()->findPdfPage(static_cast<size_t>(i)), pdfPages ? static_cast<size_t>(i) : npos);
            GtkTreeIter iter;
            ASSERT_TRUE(gtk_tree_model_iter_nth_child(bookmarks, &iter, nullptr, i));
            gchar* label = nullptr;
            gtk_tree_model_get(bookmarks, &iter, DOCUMENT_LINKS_COLUMN_PAGE_NUMBER, &label, -1);
            EXPECT_EQ(label ? std::string(label) : "", pdfPages ? std::to_string(i + 1) : "");
            g_free(label);
        }
    };
    expectIndex(true);

    control->getPageBackgroundChangeController()->applyBackgroundToAllPages(PageType(PageTypeFormat::Plain));
    EXPECT_EQ(refreshed, PAGES);
    expectIndex(false);

    refreshed = 0;
    fire(Action::UNDO);
    EXPECT_EQ(refreshed, PAGES);
    expectIndex(true);

    refreshed = 0;
    fire(Action::REDO);
    EXPECT_EQ(refreshed, PAGES);
    expectIndex(false);

    g_signal_handler_disconnect(bookmarks, handler);
}

#ifdef GDK_WINDOWING_X11
TEST_F(UndoPagesLayers, theCanvasFollowsTheScaleOfTheScreen) {
    GdkDisplay* display = gdk_display_get_default();
    if (!GDK_IS_X11_DISPLAY(display)) {
        GTEST_SKIP() << "The scale can only be set on X11";
    }
    for (int scale: {2, 1}) {
        gdk_x11_display_set_window_scale(display, scale);
        pump();
        EXPECT_EQ(gtk_widget_get_scale_factor(view()->getWidget()), scale);
        EXPECT_EQ(view()->getDpiScaleFactor(), scale);
    }
}
#endif

TEST_F(UndoPagesLayers, openingAnImageLaysOutItsSize) {
    const fs::path png = profile.dir / "large.png";
    GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 3000, 2000);
    gdk_pixbuf_fill(pixbuf, 0xff0000ff);
    ASSERT_TRUE(gdk_pixbuf_save(pixbuf, Util::toGFilename(png).c_str(), "png", nullptr, nullptr));
    g_object_unref(pixbuf);

    bool opened = false;
    control->openFile(png, [&opened](bool success) { opened = success; });
    ASSERT_TRUE(opened);
    ASSERT_EQ(page()->getWidth(), 3000);
    EXPECT_GE(view()->getLayout()->getTotalPixelWidth(), 3000 * view()->getZoom());
    EXPECT_GE(view()->getLayout()->getTotalPixelHeight(), 2000 * view()->getZoom());
}

TEST_F(UndoPagesLayers, undoAndRedoDoNotAddPages) {
    fire(Action::NEW_PAGE_AFTER);
    fire(Action::NEW_PAGE_AFTER);
    fire(Action::MOVE_PAGE_TOWARDS_BEGINNING);
    ASSERT_EQ(pageNo(), 1);
    // A whole page fits in the window, so scrolling to the last one reaches the end of the document
    struct AppendOnScroll {
        explicit AppendOnScroll(Control* c): control(c), zoom(c->getZoomControl()->getZoom()) {
            const double height = control->getWindow()->getXournal()->getLayout()->getVisibleRect().height;
            control->getZoomControl()->setZoom(0.9 * height / control->getCurrentPage()->getHeight());
            // The new size is allocated later, and that selects the page in view
            pump(300);
            for (int i = 0; i < 50 && control->getCurrentPageNo() != 1; i++) {
                control->getScrollHandler()->scrollToPage(1);
                pump(100);
            }
            control->getSettings()->setEmptyLastPageAppend(EmptyLastPageAppendType::OnScrollToEndOfLastPage);
        }
        ~AppendOnScroll() {
            control->getSettings()->setEmptyLastPageAppend(EmptyLastPageAppendType::Disabled);
            control->getZoomControl()->setZoom(zoom);
        }
        Control* control;
        double zoom;
    } appendOnScroll(control);
    ASSERT_EQ(pageNo(), 1);

    const PageRef moved = page();
    const std::string undoText = undo()->undoDescription();
    fire(Action::UNDO);
    EXPECT_EQ(doc()->getPageCount(), 3);
    EXPECT_EQ(doc()->getPage(2), moved);
    ASSERT_TRUE(undo()->canRedo());
    fire(Action::REDO);
    EXPECT_EQ(doc()->getPageCount(), 3);
    EXPECT_EQ(doc()->getPage(1), moved);
    EXPECT_EQ(undo()->undoDescription(), undoText);

    // Scrolling there by hand still adds one
    goTo(2);
    ASSERT_EQ(doc()->getPageCount(), 3);
    for (int i = 0; i < 50 && doc()->getPageCount() == 3; i++) {
        view()->getLayout()->scrollRelative(0, -20);
        pump();
        view()->getLayout()->scrollRelative(0, 10000);
        pump();
    }
    EXPECT_EQ(doc()->getPageCount(), 4);
}
