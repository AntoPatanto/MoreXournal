/*
 * MoreXournal
 *
 * Selections in the real application: which page and layer the elements land on, what undo restores, what is copied
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/actions/ActionDatabase.h"
#include "control/jobs/XournalScheduler.h"
#include "control/layer/LayerController.h"
#include "control/settings/ButtonConfig.h"
#include "control/settings/Settings.h"
#include "control/settings/SettingsEnums.h"
#include "control/tools/CursorSelectionType.h"
#include "control/tools/EditSelection.h"
#include "control/tools/TextEditor.h"
#include "control/xojfile/SaveHandler.h"
#include "control/zoom/ZoomControl.h"
#include "dialog/GtkTest.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/inputdevices/MouseInputHandler.h"
#include "gui/inputdevices/StylusInputHandler.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Document.h"
#include "model/Font.h"
#include "model/Layer.h"
#include "model/ShapeInfo.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/PathUtil.h"
#include "util/raii/GObjectSPtr.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "config-test.h"

namespace {

void pump(int64_t ms) {
    const int64_t deadline = g_get_monotonic_time() + ms * 1000;
    do {
        while (g_main_context_iteration(nullptr, FALSE)) {}
        g_usleep(500);
    } while (g_get_monotonic_time() < deadline);
}

using P = xoj::util::Point<double>;

struct App {
    GladeSearchpath gladeSearchPath;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;

    App(GtkApplication* app, size_t pages) {
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
        gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        control = std::make_unique<Control>(G_APPLICATION(app), &gladeSearchPath);
        window = std::make_unique<MainWindow>(&gladeSearchPath, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&gladeSearchPath);
        window->show(nullptr);
        control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        control->getScheduler()->start();
        while (doc()->getPageCount() < pages) {
            control->insertNewPage(doc()->getPageCount());
        }
        undoStack()->clearContents();
        pump(100);
        xournal()->layoutPages();
        control->getScrollHandler()->scrollToPage(0);
        pump(50);
    }

    ~App() {
        xournal()->clearSelection();
        control->getScheduler()->stop();
        window.reset();
        control.reset();
    }

    Document* doc() { return control->getDocument(); }
    XournalView* xournal() { return window->getXournal(); }
    UndoRedoHandler* undoStack() { return control->getUndoRedoHandler(); }
    EditSelection* sel() { return xournal()->getSelection(); }
    PageRef page(size_t n) { return doc()->getPage(n); }
    Layer* layer(size_t pageNo, size_t layerNo = 0) { return page(pageNo)->getLayers().at(layerNo); }
    std::vector<const Element*> elements(size_t pageNo, size_t layerNo = 0) {
        return layer(pageNo, layerNo)->getElementsView().clone();
    }

    template <class T>
    T* add(size_t pageNo, std::unique_ptr<T> e) {
        T* res = e.get();
        std::lock_guard lock(*doc());
        page(pageNo)->getSelectedLayer()->addElement(std::move(e));
        return res;
    }
    Stroke* addStroke(size_t pageNo, std::vector<Point> points, double width = 2, int fill = -1) {
        auto s = std::make_unique<Stroke>();
        s->setWidth(width);
        s->setFill(fill);
        s->setPointVector(std::move(points));
        return add(pageNo, std::move(s));
    }
    Stroke* addRect(size_t pageNo, double x, double y, double w = 50, double h = 40, int fill = -1) {
        return addStroke(pageNo, {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, {x, y}}, 2, fill);
    }
    Text* addText(size_t pageNo, double x, double y, const char* contents) {
        auto t = std::make_unique<Text>();
        t->setText(contents);
        t->move(x, y);
        return add(pageNo, std::move(t));
    }

    void select(size_t pageNo, const Element* e) {
        auto s = SelectionFactory::createFromElementOnActiveLayer(control.get(), page(pageNo),
                                                                  xournal()->getViewFor(pageNo), e);
        xournal()->setSelection(s.release());
    }

    /// Drags the selection or one of its handles. The positions are relative to the page of the selection.
    void drag(CursorSelectionType type, P from, P to) {
        const double zoom = xournal()->getZoom();
        const bool noSnapping = control->getSettings()->isSnapGrid();
        sel()->mouseDown(type, from.x * zoom, from.y * zoom);
        sel()->mouseMove(to.x * zoom, to.y * zoom, noSnapping);
        sel()->mouseUp();
    }
    void dragBottomRight(double dx, double dy) {
        const auto r = sel()->getRect();
        const P corner(r.x + r.width, r.y + r.height);
        drag(CURSOR_SELECTION_BOTTOM_RIGHT, corner, corner + P(dx, dy));
    }

    /// Rotate the selection by the given angle, starting from an unrotated selection
    void rotateTo(double angle) {
        const auto r = sel()->getSnappedBounds();
        const P c(r.x + r.width / 2, r.y + r.height / 2);
        drag(CURSOR_SELECTION_ROTATE, c + P(100, 0), c + P(100 * std::cos(angle), 100 * std::sin(angle)));
    }

    void undo() { UndoRedoController::undo(control.get()); }
    void redo() { UndoRedoController::redo(control.get()); }
    void deselect() { xournal()->clearSelection(); }
    void action(Action a) { control->getActionDatabase()->fireActivateAction(a); }

    /// What Ctrl+C and Ctrl+V do, without the clipboard
    void copyAndPaste() {
        ObjectOutputStream out(new BinObjectEncoding());
        out.writeString("test");
        sel()->serialize(out);
        GString* data = out.stealData();
        paste(std::string(data->str, data->len));
        g_string_free(data, true);
    }
    void paste(const std::string& data) {
        ObjectInputStream in;
        ASSERT_TRUE(in.read(data.data(), data.size()));
        control->clipboardPasteXournal(in);
    }
};

using Elements = std::vector<const Element*>;

void expectSamePoints(const Stroke* a, const Stroke* b) {
    ASSERT_EQ(a->getPointCount(), b->getPointCount());
    for (size_t i = 0; i < a->getPointCount(); i++) {
        EXPECT_NEAR(a->getPoint(i).x, b->getPoint(i).x, 1e-6);
        EXPECT_NEAR(a->getPoint(i).y, b->getPoint(i).y, 1e-6);
    }
}

void expectPoint(const Stroke* s, size_t n, double x, double y) {
    EXPECT_NEAR(s->getPoint(n).x, x, 1e-6);
    EXPECT_NEAR(s->getPoint(n).y, y, 1e-6);
}

}  // namespace

/// A test that runs in the real application with a new document of PAGES pages
#define SELECTION_TEST(NAME, PAGES)                     \
    class SelectionTest_##NAME: public GtkTest {        \
        void runTest(GtkApplication* gtkApp) override { \
            App app(gtkApp, PAGES);                     \
            body(app);                                  \
        }                                               \
        void body(App& app);                            \
    };                                                  \
    TEST_F(SelectionTest_##NAME, works) {}              \
    void SelectionTest_##NAME::body(App& app)

SELECTION_TEST(undoAfterScrollingAwayKeepsThePage, 3) {
    const Stroke* s = app.addRect(0, 100, 100);
    app.select(0, s);
    app.sel()->moveSelection(5, 0, true);
    app.control->getScrollHandler()->scrollToPage(2);
    pump(50);
    ASSERT_EQ(app.control->getCurrentPageNo(), 2U);

    app.undo();
    ASSERT_TRUE(app.sel());
    EXPECT_EQ(app.sel()->getSourcePage(), app.page(0));
    app.deselect();
    EXPECT_EQ(app.elements(0), Elements{s});
    EXPECT_TRUE(app.elements(2).empty());
    expectPoint(s, 0, 100, 100);
}

SELECTION_TEST(undoingALayerChangeLeavesTheSelectedElementsOnTheirLayer, 1) {
    const Stroke* bottom = app.addRect(0, 100, 100);
    const auto top = [&] {
        app.control->getLayerController()->addNewLayer(false);
        return app.addRect(0, 200, 100);
    }();
    app.control->getLayerController()->addNewLayer(false);
    app.control->getLayerController()->switchToLay(1);
    app.select(0, bottom);

    app.undo();  // removes the third layer and selects the second one
    app.deselect();
    EXPECT_EQ(app.elements(0, 0), Elements{bottom});
    EXPECT_EQ(app.elements(0, 1), Elements{top});
}

SELECTION_TEST(deletingAMovedSelectionCanBeUndone, 1) {
    const Stroke* a = app.addRect(0, 100, 100);
    const Stroke* b = app.addRect(0, 200, 100);
    const Stroke* c = app.addRect(0, 300, 100);
    InsertionOrderRef elts{InsertionPositionRef{a, 0}, InsertionPositionRef{c, 2}};
    app.xournal()->setSelection(SelectionFactory::createFromElementsOnActiveLayer(app.control.get(), app.page(0),
                                                                                  app.xournal()->getViewFor(0), elts)
                                        .release());
    app.drag(CURSOR_SELECTION_MOVE, {110, 110}, {130, 310});
    app.control->deleteSelection();
    EXPECT_EQ(app.elements(0), Elements{b});

    app.undo();
    app.deselect();
    EXPECT_EQ(app.elements(0), (Elements{a, b, c}));
    expectPoint(a, 0, 120, 300);
    expectPoint(c, 0, 320, 300);

    app.undo();
    expectPoint(a, 0, 100, 100);
    app.redo();
    app.redo();
    EXPECT_EQ(app.elements(0), Elements{b});
}

SELECTION_TEST(deletingAScaledAndRotatedSelectionCanBeUndone, 1) {
    const Stroke* s = app.addRect(0, 200, 200);
    app.select(0, s);
    app.dragBottomRight(30, 30);
    app.rotateTo(G_PI / 2);
    app.control->deleteSelection();
    app.undo();
    app.undo();
    app.undo();
    app.deselect();
    EXPECT_FALSE(app.undoStack()->canUndo());
    expectPoint(s, 0, 200, 200);
    expectPoint(s, 2, 250, 240);
    EXPECT_NEAR(s->getWidth(), 2, 1e-9);
}

SELECTION_TEST(deselectingDoesNotMoveElements, 2) {
    // Sticks out of the top of the second page, over the first one
    const Stroke* tall = app.addRect(1, 100, -80, 100, 300);
    app.select(1, tall);
    app.deselect();
    EXPECT_TRUE(app.elements(0).empty());
    EXPECT_EQ(app.elements(1), Elements{tall});
    EXPECT_FALSE(app.undoStack()->canUndo());

    // The last press was on a handle that lies outside of the page
    const double pageWidth = app.page(0)->getWidth();
    const Stroke* s = app.addRect(0, pageWidth - 52, 100);
    app.select(0, s);
    app.drag(CURSOR_SELECTION_MOVE, {pageWidth - 40, 120}, {pageWidth - 40, 420});
    const auto r = app.sel()->getRect();
    ASSERT_GT(r.x + r.width, pageWidth);
    const P handle(r.x + r.width + 2, r.y + r.height / 2);
    app.drag(CURSOR_SELECTION_RIGHT, handle, handle - P(20, 0));
    app.deselect();
    EXPECT_NEAR(s->getPoint(0).y, 400, 1e-6);
}

SELECTION_TEST(arrowKeysCanMoveTheTopOffThePage, 1) {
    const Stroke* s = app.addRect(0, 100, 20, 100, 300);
    app.select(0, s);
    for (int i = 0; i < 40; i++) {
        app.sel()->moveSelection(0, -1, true);
    }
    app.deselect();
    expectPoint(s, 0, 100, -20);
}

SELECTION_TEST(arrowKeysAcrossPagesKeepUndoAndDeleteConsistent, 2) {
    const double pageHeight = app.page(0)->getHeight();
    const Stroke* s = app.addRect(0, 100, pageHeight - 50);
    app.select(0, s);
    app.sel()->moveSelection(0, 100, true);
    EXPECT_EQ(app.sel()->getSourcePage(), app.page(1));
    app.control->deleteSelection();
    app.undo();
    app.deselect();
    EXPECT_EQ(app.elements(1), Elements{s});
    app.undo();
    app.deselect();
    EXPECT_EQ(app.elements(0), Elements{s});
    EXPECT_TRUE(app.elements(1).empty());
    expectPoint(s, 0, 100, pageHeight - 50);
}

SELECTION_TEST(selectionsDroppedOffThePageComeBackInside, 1) {
    const Stroke* s = app.addRect(0, 100, 100);
    app.select(0, s);
    app.drag(CURSOR_SELECTION_MOVE, {110, 110}, {-390, 210});
    app.deselect();
    EXPECT_EQ(app.elements(0), Elements{s});
    expectPoint(s, 0, 0, 200);
    app.undo();
    app.undo();
    app.deselect();
    expectPoint(s, 0, 100, 100);
}

SELECTION_TEST(undoRestoresTheFill, 1) {
    const Stroke* filled = app.addRect(0, 100, 100, 50, 40, 128);
    const Stroke* empty = app.addRect(0, 200, 100);
    app.control->selectTool(TOOL_SELECT_OBJECT);
    app.select(0, filled);
    app.control->setFill(false);
    EXPECT_EQ(filled->getFill(), -1);
    app.undo();
    EXPECT_EQ(filled->getFill(), 128);
    app.select(0, empty);
    app.control->setFill(true);
    ASSERT_NE(empty->getFill(), -1);
    app.undo();
    EXPECT_EQ(empty->getFill(), -1);
}

SELECTION_TEST(pastedElementsStayOnTop, 1) {
    const Stroke* a = app.addRect(0, 100, 100);
    const Stroke* b = app.addRect(0, 200, 100);
    app.select(0, a);
    app.copyAndPaste();
    ASSERT_TRUE(app.sel());
    const Element* pasted = app.sel()->getElementsView().clone().front();

    app.control->reorderSelection(EditSelection::OrderChange::BringForward);
    app.deselect();
    EXPECT_EQ(app.elements(0), (Elements{a, b, pasted}));

    app.undo();
    app.undo();
    app.deselect();
    EXPECT_EQ(app.elements(0), (Elements{a, b}));
    app.redo();
    app.deselect();
    EXPECT_EQ(app.elements(0), (Elements{a, b, pasted}));

    // "Send backward" goes below one element, not nowhere
    app.undo();
    app.redo();
    app.select(0, pasted);
    app.control->reorderSelection(EditSelection::OrderChange::BringToFront);
    app.control->reorderSelection(EditSelection::OrderChange::SendBackward);
    app.deselect();
    EXPECT_EQ(app.elements(0), (Elements{a, pasted, b}));
}

SELECTION_TEST(undoingAMoveToAnotherPageRestoresTheOrder, 2) {
    const Stroke* a = app.addRect(0, 100, 600);
    const Stroke* b = app.addRect(0, 120, 610);
    app.select(0, a);
    const double zoom = app.xournal()->getZoom();
    const auto offset =
            app.xournal()->getViewFor(1)->getPixelPosition() - app.xournal()->getViewFor(0)->getPixelPosition();
    app.drag(CURSOR_SELECTION_MOVE, {110, 610}, P(110 + offset.x / zoom, 110 + offset.y / zoom));
    app.deselect();
    ASSERT_EQ(app.elements(1), Elements{a});
    expectPoint(a, 0, 100, 100);

    app.undo();
    app.deselect();
    EXPECT_EQ(app.elements(0), (Elements{a, b}));
    expectPoint(a, 0, 100, 600);
    app.redo();
    app.deselect();
    EXPECT_EQ(app.elements(1), Elements{a});
}

SELECTION_TEST(undoAfterRotatingAPastedSelectionKeepsItsRotation, 1) {
    const Stroke* s = app.addRect(0, 200, 200, 100, 40);
    app.select(0, s);
    app.rotateTo(G_PI / 2);
    app.copyAndPaste();
    ASSERT_NEAR(app.sel()->getRotation(), G_PI / 2, 1e-6);
    const auto* pasted = static_cast<const Stroke*>(app.sel()->getElementsView().clone().front());
    app.rotateTo(G_PI);
    app.undo();
    app.deselect();
    // The first side is still vertical
    EXPECT_NEAR(pasted->getPoint(0).x, pasted->getPoint(1).x, 1e-6);
    EXPECT_NEAR(std::abs(pasted->getPoint(0).y - pasted->getPoint(1).y), 100, 1e-6);
}

SELECTION_TEST(aRotatedSelectionDoesNotRepaintWhenIdle, 1) {
    app.select(0, app.addRect(0, 200, 200, 100, 40));
    app.rotateTo(G_PI / 4);
    pump(500);

    int draws = 0;
    const auto id = g_signal_connect(app.xournal()->getWidget(), "draw",
                                     G_CALLBACK(+[](GtkWidget*, cairo_t*, gpointer d) -> gboolean {
                                         ++*static_cast<int*>(d);
                                         return FALSE;
                                     }),
                                     &draws);
    pump(500);
    EXPECT_LE(draws, 2);
    gtk_widget_queue_draw(app.xournal()->getWidget());
    pump(200);
    EXPECT_GE(draws, 1) << "the widget is not drawn at all, so this test proves nothing";
    g_signal_handler_disconnect(app.xournal()->getWidget(), id);
}

SELECTION_TEST(theCopiedImageShowsTheTransformedElements, 1) {
    app.select(0, app.addRect(0, 200, 200, 50, 40, 255));
    GtkClipboard* clipboard = gtk_widget_get_clipboard(app.xournal()->getWidget(), GDK_SELECTION_CLIPBOARD);

    // The drawing is a filled rectangle with a margin of 12 pt
    const auto expectFilledImage = [&](const char* what) {
        ASSERT_TRUE(app.control->copy()) << what;
        xoj::util::GObjectSPtr<GdkPixbuf> image(gtk_clipboard_wait_for_image(clipboard), xoj::util::adopt);
        ASSERT_TRUE(image) << what;
        const auto isInk = [&](double x, double y) {
            const auto* p = gdk_pixbuf_get_pixels(image.get()) +
                            static_cast<int>(y) * gdk_pixbuf_get_rowstride(image.get()) +
                            static_cast<int>(x) * gdk_pixbuf_get_n_channels(image.get());
            return gdk_pixbuf_get_has_alpha(image.get()) ? p[3] > 128 : p[0] < 128;
        };
        const double w = gdk_pixbuf_get_width(image.get());
        const double h = gdk_pixbuf_get_height(image.get());
        const double margin = 12 * 300. / 72;
        // The corners of the outline are round
        for (double x: {margin + 12, w - margin - 12}) {
            for (double y: {margin + 12, h - margin - 12}) {
                EXPECT_TRUE(isInk(x, y)) << what << " at " << x << "," << y << " of " << w << "x" << h;
            }
        }
        EXPECT_FALSE(isInk(margin - 5, margin - 5)) << what;
        EXPECT_FALSE(isInk(w - margin + 5, h - margin + 5)) << what;
    };
    expectFilledImage("plain");
    app.dragBottomRight(100, 100);
    expectFilledImage("scaled");
    app.rotateTo(G_PI / 2);
    expectFilledImage("rotated");
    app.undo();
    app.undo();
    const auto r = app.sel()->getRect();
    app.drag(CURSOR_SELECTION_LEFT, {r.x, r.y + r.height / 2}, {r.x + 3 * r.width, r.y + r.height / 2});
    ASSERT_LT(app.sel()->getWidth(), 0);
    expectFilledImage("mirrored");
}

SELECTION_TEST(movingToAnotherLayerUsesThePageOfTheSelection, 3) {
    auto* layers = app.control->getLayerController();
    for (size_t p: {size_t{0}, size_t{2}}) {
        app.control->getScrollHandler()->scrollToPage(p);
        pump(50);
        layers->addNewLayer(false);
        layers->switchToLay(1);
    }
    app.control->getScrollHandler()->scrollToPage(0);
    pump(50);
    const Stroke* s = app.addRect(0, 100, 100);
    app.select(0, s);
    app.control->getScrollHandler()->scrollToPage(2);
    pump(50);
    app.action(Action::MOVE_SELECTION_LAYER_UP);
    app.deselect();
    EXPECT_TRUE(app.elements(0, 0).empty());
    EXPECT_EQ(app.elements(0, 1), Elements{s});
    EXPECT_EQ(app.page(2)->getSelectedLayerId(), 1U);

    app.undo();
    app.deselect();
    EXPECT_EQ(app.elements(0, 0), Elements{s});
    EXPECT_EQ(app.page(0)->getSelectedLayerId(), 1U);
    EXPECT_EQ(app.page(2)->getSelectedLayerId(), 1U);
}

SELECTION_TEST(undoOfAMoveToAnotherLayerRestoresTheOrder, 1) {
    const Stroke* a = app.addRect(0, 100, 100);
    const Stroke* b = app.addRect(0, 200, 100);
    const Stroke* c = app.addRect(0, 300, 100);
    app.control->getLayerController()->addNewLayer(false);
    const Stroke* x = app.addRect(0, 100, 300);
    const Stroke* y = app.addRect(0, 200, 300);
    app.control->getLayerController()->switchToLay(1);
    app.select(0, b);
    app.action(Action::MOVE_SELECTION_LAYER_UP);
    app.deselect();
    const auto afterMove = app.elements(0, 1);
    EXPECT_EQ(app.elements(0, 0), (Elements{a, c}));
    ASSERT_EQ(afterMove.size(), 3U);

    app.undo();
    app.deselect();
    EXPECT_EQ(app.elements(0, 0), (Elements{a, b, c}));
    EXPECT_EQ(app.elements(0, 1), (Elements{x, y}));
    app.redo();
    app.deselect();
    EXPECT_EQ(app.elements(0, 0), (Elements{a, c}));
    EXPECT_EQ(app.elements(0, 1), afterMove);

    // Deleting right after the move must bring the element back on the new layer
    app.undo();
    app.deselect();
    app.select(0, b);
    app.action(Action::MOVE_SELECTION_LAYER_UP);
    app.control->deleteSelection();
    app.undo();
    app.deselect();
    EXPECT_EQ(app.elements(0, 1), afterMove);
    app.undo();
    app.deselect();
    EXPECT_EQ(app.elements(0, 0), (Elements{a, b, c}));
}

SELECTION_TEST(penSizeAfterAResizeIsWhatWasPickedAndCanBeUndone, 1) {
    const Stroke* plain = app.addStroke(0, {{100, 100}, {200, 180}}, 3);
    const Stroke* pressure = app.addStroke(0, {{100, 300, 2}, {150, 320, 4}, {200, 380, Point::NO_PRESSURE}}, 3);
    app.control->selectTool(TOOL_SELECT_OBJECT);
    for (const Stroke* s: {plain, pressure}) {
        const double originalPressure = s->getPoint(0).z;
        app.select(0, s);
        app.dragBottomRight(-40, -40);
        app.undoStack()->addUndoAction(app.sel()->setSize(5, 5, 5));
        app.deselect();
        EXPECT_NEAR(s->getWidth(), 5, 1e-6);
        app.undo();
        app.undo();
        app.deselect();
        EXPECT_NEAR(s->getWidth(), 3, 1e-6);
        EXPECT_NEAR(s->getPoint(0).z, originalPressure, 1e-6);
        app.redo();
        app.redo();
        app.deselect();
        EXPECT_NEAR(s->getWidth(), 5, 1e-6);
        app.undo();
        app.undo();
        app.deselect();
    }
}

SELECTION_TEST(undoOfResizingAHorizontalLineRestoresItsWidth, 1) {
    const Stroke* s = app.addStroke(0, {{100, 200}, {300, 200}}, 4);
    app.select(0, s);
    app.dragBottomRight(150, 30);
    app.deselect();
    ASSERT_GT(s->getWidth(), 4.1);
    const double scaledWidth = s->getWidth();
    app.undo();
    app.deselect();
    EXPECT_NEAR(s->getWidth(), 4, 1e-6);
    expectPoint(s, 1, 300, 200);
    app.redo();
    app.deselect();
    EXPECT_NEAR(s->getWidth(), scaledWidth, 1e-6);

    // Only the padding of the frame is resized here, but that changes the width of the stroke too
    app.undo();
    app.deselect();
    app.select(0, s);
    const auto r = app.sel()->getRect();
    app.drag(CURSOR_SELECTION_BOTTOM, {200, r.y + r.height}, {200, r.y + r.height + 20});
    app.deselect();
    ASSERT_GT(s->getWidth(), 4.1);
    app.undo();
    app.deselect();
    EXPECT_NEAR(s->getWidth(), 4, 1e-6);
}

SELECTION_TEST(shapeHandlesDoNotJumpToThePointer, 1) {
    auto shape = std::make_unique<Stroke>();
    shape->setWidth(2);
    shape->setShape(ShapeInfo{ShapeType::RECTANGLE, {{200, 200}, {200, 300}, {320, 200}}});
    const Stroke* s = app.add(0, std::move(shape));
    app.select(0, s);
    const double px = 1 / app.xournal()->getZoom();
    const P press(200 - 5 * px, 200 - 5 * px);
    app.drag(CURSOR_SELECTION_SHAPE_HANDLE, press, press + P(px, 0));
    app.deselect();
    ASSERT_TRUE(s->getShape());
    double minX = 1e9;
    double minY = 1e9;
    for (const auto& p: s->getPointVector()) {
        minX = std::min(minX, p.x);
        minY = std::min(minY, p.y);
    }
    EXPECT_NEAR(minX, 200 + px, 1e-6);
    EXPECT_NEAR(minY, 200, 1e-6);
}

SELECTION_TEST(unreadableClipboardDataIsRefused, 1) {
    // The data stops before the first element
    ObjectOutputStream cut(new BinObjectEncoding());
    cut.writeString("test");
    GString* cutData = cut.stealData();
    app.paste(std::string(cutData->str, cutData->len));
    g_string_free(cutData, true);
    EXPECT_FALSE(app.sel());

    // The second element has an unknown type
    app.addRect(0, 100, 100);
    app.addText(0, 300, 100, "text");
    app.control->selectAllOnPage();
    ObjectOutputStream out(new BinObjectEncoding());
    out.writeString("test");
    app.sel()->serialize(out);
    app.deselect();
    GString* gdata = out.stealData();
    std::string data(gdata->str, gdata->len);
    g_string_free(gdata, true);
    const auto pos = data.find("Text");
    ASSERT_NE(pos, std::string::npos);
    data.replace(pos, 4, "Xext");
    app.paste(data);
    EXPECT_FALSE(app.sel());
    EXPECT_EQ(app.elements(0).size(), 2U);
    EXPECT_FALSE(app.undoStack()->canUndo());
}

SELECTION_TEST(theFrameFollowsANewFontSize, 1) {
    const Text* t = app.addText(0, 100, 100, "Some text");
    app.select(0, t);
    app.sel()->moveSelection(20, 30, true);
    XojFont font = t->getFont();
    font.setSize(48);
    app.undoStack()->addUndoAction(app.sel()->setFont(font));
    const auto box = t->getBoundingBox();
    const auto frame = app.sel()->getRect();
    EXPECT_NEAR(frame.x, box.x - 12, 1e-6);
    EXPECT_NEAR(frame.y, box.y - 12, 1e-6);
    EXPECT_NEAR(frame.width, box.width + 24, 1e-6);
    EXPECT_NEAR(frame.height, box.height + 24, 1e-6);
    app.deselect();
    EXPECT_NEAR(t->getOrigin().x, 120, 1e-6);
    app.undo();
    app.undo();
    app.deselect();
    EXPECT_NEAR(t->getFontSize(), 12, 1e-6);
    EXPECT_NEAR(t->getOrigin().x, 100, 1e-6);
    EXPECT_NEAR(t->getOrigin().y, 100, 1e-6);
}

SELECTION_TEST(duplicatingAPageCopiesTheSelection, 1) {
    app.select(0, app.addRect(0, 100, 100));
    app.control->duplicatePage();
    app.deselect();
    EXPECT_EQ(app.elements(0).size(), 1U);
    EXPECT_EQ(app.elements(1).size(), 1U);
}

namespace {
/// A pen that sends its events directly to the input handler of the application
class Pen {
public:
    explicit Pen(App& app): app(app), handler(GTK_XOURNAL(app.xournal()->getWidget())->input) {}

    /// Press and release, faster than the longest tap of the stroke filter
    void tap(size_t pageNo, P p, GdkModifierType modifiers = {}) {
        send(BUTTON_PRESS_EVENT, INPUT_DEVICE_PEN, pageNo, p, modifiers);
        send(BUTTON_RELEASE_EVENT, INPUT_DEVICE_PEN, pageNo, p, modifiers);
    }

    void stroke(InputDeviceClass deviceClass, size_t pageNo, P from, P to, GdkModifierType modifiers = {}) {
        send(BUTTON_PRESS_EVENT, deviceClass, pageNo, from, modifiers);
        for (int i = 1; i <= 4; i++) {
            send(MOTION_EVENT, deviceClass, pageNo, from + (to - from) * (i / 4.),
                 static_cast<GdkModifierType>(modifiers | GDK_BUTTON1_MASK));
        }
        send(BUTTON_RELEASE_EVENT, deviceClass, pageNo, to, modifiers);
    }

private:
    void send(InputEventType type, InputDeviceClass deviceClass, size_t pageNo, P p, GdkModifierType state) {
        InputEvent e;
        e.device = gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default()));
        e.type = type;
        e.deviceClass = deviceClass;
        e.deviceName = "pen";
        const auto pagePos = app.xournal()->getViewFor(pageNo)->getPixelPosition();
        e.relative = P(pagePos.x, pagePos.y) + p * app.xournal()->getZoom();
        e.absolute = e.relative;
        e.button = 1;
        e.state = state;
        e.pressure = 0.5;
        e.timestamp = (clock += 100);
        e.deviceId = DeviceId(e.device);
        handler.handle(e);
    }

    App& app;
    StylusInputHandler handler;
    guint32 clock = 1000;
};
}  // namespace

SELECTION_TEST(theEraserTipErasesAShapeThatWasJustDrawn, 1) {
    app.control->selectTool(TOOL_PEN);
    app.control->getToolHandler()->setDrawingType(DRAWING_TYPE_RECTANGLE);
    Pen pen(app);
    pen.stroke(INPUT_DEVICE_PEN, 0, {100, 100}, {200, 180});
    ASSERT_TRUE(app.sel());
    ASSERT_TRUE(app.sel()->isTransient());
    const auto before = app.sel()->getElementsView().clone().front()->getBoundingBox();

    pen.stroke(INPUT_DEVICE_ERASER, 0, {150, 100}, {150, 130});
    app.deselect();
    ASSERT_EQ(app.elements(0).size(), 1U);
    const auto* s = static_cast<const Stroke*>(app.elements(0).front());
    EXPECT_FALSE(s->getShape()) << "the rectangle was not erased";
    EXPECT_NEAR(s->getBoundingBox().x, before.x, 1);
    EXPECT_NEAR(s->getBoundingBox().y, before.y, 1);
    app.control->getToolHandler()->setDrawingType(DRAWING_TYPE_DEFAULT);
}

SELECTION_TEST(rightClickMappedToEraserErasesATransientShapeButCopiesAnOrdinarySelection, 1) {
    Settings* settings = app.control->getSettings();
    *settings->getButtonConfig(Button::BUTTON_MOUSE_RIGHT) =
            ButtonConfig(TOOL_ERASER, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_DEFAULT);
    app.control->getToolHandler()->loadButtonSettings();

    MouseInputHandler mouse(GTK_XOURNAL(app.xournal()->getWidget())->input);
    guint32 clock = 1000;
    auto sendMouse = [&](InputEventType type, P p, guint button, GdkModifierType state = {}) {
        InputEvent e;
        e.device = gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default()));
        e.type = type;
        e.deviceClass = INPUT_DEVICE_MOUSE;
        e.deviceName = "mouse";
        const auto pagePos = app.xournal()->getViewFor(0)->getPixelPosition();
        e.relative = P(pagePos.x, pagePos.y) + p * app.xournal()->getZoom();
        e.absolute = e.relative;
        e.button = button;
        e.state = state;
        e.pressure = Point::NO_PRESSURE;
        e.timestamp = (clock += 100);
        e.deviceId = DeviceId(e.device);
        mouse.handle(e);
    };
    auto dragMouse = [&](guint button, P from, P to) {
        const auto mask = button == 3 ? GDK_BUTTON3_MASK : GDK_BUTTON1_MASK;
        sendMouse(BUTTON_PRESS_EVENT, from, button);
        for (int i = 1; i <= 4; i++) {
            sendMouse(MOTION_EVENT, from + (to - from) * (i / 4.), button, mask);
        }
        sendMouse(BUTTON_RELEASE_EVENT, to, button);
    };

    // Draw a rectangle with the mouse left button: leaves a transient selection
    app.control->selectTool(TOOL_PEN);
    app.control->getToolHandler()->setDrawingType(DRAWING_TYPE_RECTANGLE);
    dragMouse(1, {100, 100}, {200, 180});
    ASSERT_TRUE(app.sel());
    ASSERT_TRUE(app.sel()->isTransient());
    const auto before = app.sel()->getElementsView().clone().front()->getBoundingBox();

    // Right click mapped to Eraser must erase the just-drawn shape instead of duplicating it
    dragMouse(3, {150, 100}, {150, 130});
    app.deselect();
    ASSERT_EQ(app.elements(0).size(), 1U);
    const auto* erased = static_cast<const Stroke*>(app.elements(0).front());
    EXPECT_FALSE(erased->getShape()) << "the rectangle was not erased";
    EXPECT_NEAR(erased->getBoundingBox().x, before.x, 1);
    EXPECT_NEAR(erased->getBoundingBox().y, before.y, 1);

    // Right click on an ordinary (non-transient) selection must still duplicate and drag it
    app.control->getToolHandler()->setDrawingType(DRAWING_TYPE_DEFAULT);
    const Stroke* ordinary = app.addRect(0, 260, 100, 80, 60);
    app.select(0, ordinary);
    ASSERT_TRUE(app.sel());
    ASSERT_FALSE(app.sel()->isTransient());
    dragMouse(3, {300, 130}, {340, 170});
    app.deselect();
    EXPECT_EQ(app.elements(0).size(), 3U);
}

SELECTION_TEST(shiftClickOnAnotherPageStartsANewSelection, 2) {
    const Stroke* first = app.addRect(0, 100, 600);
    const Stroke* second = app.addRect(1, 100, 60);
    app.control->selectTool(TOOL_SELECT_OBJECT);
    app.select(0, first);
    Pen(app).stroke(INPUT_DEVICE_PEN, 1, {100, 80}, {100, 80}, GDK_SHIFT_MASK);
    ASSERT_TRUE(app.sel());
    EXPECT_EQ(app.sel()->getElementsView().clone(), std::vector<const Element*>{second});
    app.deselect();
    EXPECT_EQ(app.elements(0), Elements{first});
    EXPECT_EQ(app.elements(1), Elements{second});
}

SELECTION_TEST(shiftTapWithThePenSelectsWithoutAPreviousSelection, 1) {
    const Stroke* first = app.addRect(0, 100, 100);
    const Stroke* second = app.addRect(0, 300, 100);
    Settings* settings = app.control->getSettings();
    settings->setStrokeFilterEnabled(true);
    settings->setStrokeFilter(200, 1, 0);
    settings->setTrySelectOnStrokeFiltered(true);
    settings->setDoActionOnStrokeFiltered(false);
    app.control->selectTool(TOOL_PEN);
    Pen pen(app);
    pen.tap(0, {100, 120}, GDK_SHIFT_MASK);
    ASSERT_TRUE(app.sel());
    EXPECT_EQ(app.sel()->getElementsView().clone(), Elements{first});
    pen.tap(0, {300, 120}, GDK_SHIFT_MASK);
    ASSERT_TRUE(app.sel());
    EXPECT_EQ(app.sel()->getElementsView().clone(), (Elements{first, second}));
    app.deselect();
    EXPECT_EQ(app.elements(0), (Elements{first, second}));
}

SELECTION_TEST(aDotCanBeSelected, 1) {
    const Stroke* dot = app.addStroke(0, {{200, 200}, {200, 200}});
    app.control->selectTool(TOOL_SELECT_OBJECT);
    Pen(app).stroke(INPUT_DEVICE_PEN, 0, {200, 200}, {200, 200});
    ASSERT_TRUE(app.sel());
    EXPECT_EQ(app.sel()->getElementsView().clone(), std::vector<const Element*>{dot});
}

SELECTION_TEST(undoOfErasingStrokesRestoresTheOrder, 1) {
    const Stroke* a = app.addStroke(0, {{100, 100}, {100, 200}});
    const Stroke* b = app.addStroke(0, {{120, 300}, {120, 400}});
    const Stroke* c = app.addStroke(0, {{140, 100}, {140, 200}});
    const Stroke* d = app.addStroke(0, {{120, 100}, {120, 200}});
    app.control->selectTool(TOOL_ERASER);
    app.control->getToolHandler()->setEraserType(ERASER_TYPE_DELETE_STROKE);
    Pen(app).stroke(INPUT_DEVICE_PEN, 0, {90, 150}, {150, 150});
    ASSERT_EQ(app.elements(0), Elements{b});
    app.undo();
    EXPECT_EQ(app.elements(0), (Elements{a, b, c, d}));
    app.redo();
    EXPECT_EQ(app.elements(0), Elements{b});
    app.undo();
    EXPECT_EQ(app.elements(0), (Elements{a, b, c, d}));
}

SELECTION_TEST(undoOfATextEditRestoresTheOrder, 1) {
    const Text* t = app.addText(0, 100, 100, "Some text");
    const Stroke* s = app.addRect(0, 90, 90);
    app.control->selectTool(TOOL_TEXT);
    Pen(app).stroke(INPUT_DEVICE_PEN, 0, {105, 105}, {105, 105});
    ASSERT_TRUE(t->isInEditing());
    EXPECT_FALSE(t->cloneText()->isInEditing());
    app.control->clearSelectionEndText();
    const auto edited = app.elements(0);
    ASSERT_EQ(edited.size(), 2U);
    ASSERT_NE(edited.front(), t);
    ASSERT_EQ(edited.back(), s);
    app.undo();
    EXPECT_EQ(app.elements(0), (Elements{t, s}));
    app.redo();
    EXPECT_EQ(app.elements(0), edited);
    app.undo();
    EXPECT_EQ(app.elements(0), (Elements{t, s}));
}

SELECTION_TEST(savingWhileAHandleIsDraggedSavesWhatIsShown, 1) {
    const Stroke* s = app.addRect(0, 200, 200, 100, 40);
    const auto original = s->cloneStroke();
    const double zoom = app.xournal()->getZoom();
    const bool noSnapping = app.control->getSettings()->isSnapGrid();
    // The autosave job gets these copies
    const auto saved = [&] {
        auto elements = app.control->getFloatingElements().elements;
        EXPECT_EQ(elements.size(), 1U);
        return static_cast<const Stroke&>(*elements.at(0).e).cloneStroke();
    };

    // Rotate back to 0 degrees, without releasing the handle
    app.select(0, s);
    app.rotateTo(G_PI / 2);
    const auto r = app.sel()->getSnappedBounds();
    const P c(r.x + r.width / 2, r.y + r.height / 2);
    app.sel()->mouseDown(CURSOR_SELECTION_ROTATE, c.x * zoom, (c.y + 100) * zoom);
    app.sel()->mouseMove((c.x + 100) * zoom, c.y * zoom, noSnapping);
    pump(50);
    expectSamePoints(saved().get(), original.get());
    app.sel()->mouseUp();

    // Scale a rotated selection
    app.rotateTo(G_PI / 2);
    const auto frame = app.sel()->getRect();
    const P center(frame.x + frame.width / 2, frame.y + frame.height / 2);
    // The bottom right corner of the frame is at the bottom left once rotated
    const P corner = center + P(-frame.height / 2, frame.width / 2);
    app.sel()->mouseDown(CURSOR_SELECTION_BOTTOM_RIGHT, corner.x * zoom, corner.y * zoom);
    app.sel()->mouseMove((corner.x - 40) * zoom, (corner.y + 40) * zoom, noSnapping);
    pump(50);
    ASSERT_GT(app.sel()->getWidth(), frame.width + 10);
    const auto whileDragging = saved();
    app.sel()->mouseUp();
    app.deselect();
    expectSamePoints(whileDragging.get(), s);
}

SELECTION_TEST(movingToAnotherLayerDependsOnTheLayersAroundTheSelection, 2) {
    auto* layers = app.control->getLayerController();
    const auto enabled = [&](Action a) {
        GAction* action = g_action_map_lookup_action(G_ACTION_MAP(app.window->getWindow()), Action_toString(a));
        return g_action_get_enabled(action);
    };
    layers->addNewLayer(false);
    layers->switchToLay(1);
    const Stroke* s = app.addRect(0, 100, 600);
    app.select(0, s);
    app.control->getScrollHandler()->scrollToPage(1);
    pump(50);
    ASSERT_EQ(app.control->getCurrentPageNo(), 1U);
    EXPECT_TRUE(enabled(Action::MOVE_SELECTION_LAYER_UP));
    EXPECT_FALSE(enabled(Action::MOVE_SELECTION_LAYER_DOWN));

    app.action(Action::MOVE_SELECTION_LAYER_UP);
    EXPECT_FALSE(enabled(Action::MOVE_SELECTION_LAYER_UP));
    EXPECT_TRUE(enabled(Action::MOVE_SELECTION_LAYER_DOWN));
    app.action(Action::MOVE_SELECTION_LAYER_DOWN);
    EXPECT_TRUE(enabled(Action::MOVE_SELECTION_LAYER_UP));

    // The second page has one layer
    app.sel()->moveSelection(0, app.page(0)->getHeight() - 400, true);
    ASSERT_EQ(app.sel()->getSourcePage(), app.page(1));
    EXPECT_FALSE(enabled(Action::MOVE_SELECTION_LAYER_UP));
    EXPECT_FALSE(enabled(Action::MOVE_SELECTION_LAYER_DOWN));
    app.deselect();
    EXPECT_EQ(app.elements(1), Elements{s});
}

SELECTION_TEST(anElementPastedOnTheBackgroundCanChangeLayer, 1) {
    auto* layers = app.control->getLayerController();
    layers->addNewLayer(false);
    layers->switchToLay(1);
    const Stroke* s = app.addRect(0, 100, 100);
    app.select(0, s);
    ObjectOutputStream out(new BinObjectEncoding());
    out.writeString("test");
    app.sel()->serialize(out);
    GString* data = out.stealData();
    layers->switchToLay(0);
    app.paste(std::string(data->str, data->len));
    g_string_free(data, true);
    ASSERT_TRUE(app.sel());
    const Element* pasted = app.sel()->getElementsView().clone().front();

    app.action(Action::MOVE_SELECTION_LAYER_UP);
    app.deselect();
    EXPECT_EQ(app.elements(0, 0), Elements{s});
    EXPECT_EQ(app.elements(0, 1), Elements{pasted});

    app.undo();
    app.deselect();
    EXPECT_EQ(app.elements(0, 0), (Elements{s, pasted}));
    EXPECT_TRUE(app.elements(0, 1).empty());
    EXPECT_EQ(app.page(0)->getSelectedLayerId(), 1U);
}

SELECTION_TEST(aTextOffThePageComesBackAfterAFontChange, 1) {
    const Text* t = app.addText(0, 100, 100, "Some text");
    app.select(0, t);
    app.drag(CURSOR_SELECTION_MOVE, {110, 110}, {-490, 110});
    XojFont font = t->getFont();
    font.setSize(24);
    app.undoStack()->addUndoAction(app.sel()->setFont(font));
    app.deselect();
    EXPECT_NEAR(t->getOrigin().x, 0, 1e-6);

    app.undo();
    app.undo();
    app.undo();
    app.deselect();
    EXPECT_NEAR(t->getFontSize(), 12, 1e-6);
    EXPECT_NEAR(t->getOrigin().x, 100, 1e-6);
}

SELECTION_TEST(clipboardDataWithoutElementsIsRefused, 1) {
    const Range bounds(100, 100, 200, 200);
    std::string data;
    {
        EditSelection empty(app.control.get(), InsertionOrder{}, app.page(0), app.layer(0),
                            app.xournal()->getViewFor(0), bounds, bounds);
        ObjectOutputStream out(new BinObjectEncoding());
        out.writeString("test");
        empty.serialize(out);
        GString* gdata = out.stealData();
        data.assign(gdata->str, gdata->len);
        g_string_free(gdata, true);
    }
    app.paste(data);
    EXPECT_FALSE(app.sel());
    EXPECT_FALSE(app.undoStack()->canUndo());

    // The data ends with the number of elements: make it negative
    data.replace(data.size() - sizeof(int), sizeof(int), sizeof(int), '\xff');
    app.paste(data);
    EXPECT_FALSE(app.sel());
    EXPECT_FALSE(app.undoStack()->canUndo());
}

SELECTION_TEST(undoingAnArrangementKeepsTheOrderOfTheSelection, 1) {
    const Stroke* a = app.addRect(0, 100, 100);
    const Stroke* b = app.addRect(0, 200, 100);
    const Stroke* c = app.addRect(0, 300, 100);
    const Stroke* d = app.addRect(0, 400, 100);
    app.select(0, c);
    app.control->reorderSelection(EditSelection::OrderChange::SendToBack);
    app.deselect();
    ASSERT_EQ(app.elements(0), (Elements{c, a, b, d}));

    InsertionOrderRef elts{InsertionPositionRef{c, 0}, InsertionPositionRef{b, 2}};
    app.xournal()->setSelection(SelectionFactory::createFromElementsOnActiveLayer(app.control.get(), app.page(0),
                                                                                  app.xournal()->getViewFor(0), elts)
                                        .release());
    app.undo();
    app.deselect();
    EXPECT_EQ(app.elements(0), (Elements{a, b, c, d}));
}

SELECTION_TEST(aMoveToTheSamePlaceOnAnotherPageCanBeUndone, 2) {
    app.control->getZoomControl()->setZoom(1);  // whole pixels, so that the coordinates are exactly the same
    pump(50);
    const Stroke* s = app.addRect(0, 100, 600);
    app.select(0, s);
    const auto offset =
            app.xournal()->getViewFor(1)->getPixelPosition() - app.xournal()->getViewFor(0)->getPixelPosition();
    app.drag(CURSOR_SELECTION_MOVE, {110, 610}, P(110 + offset.x, 610 + offset.y));
    ASSERT_EQ(app.sel()->getSourcePage(), app.page(1));
    ASSERT_EQ(app.sel()->getSnappedBounds().y, 600);
    app.deselect();
    ASSERT_EQ(app.elements(1), Elements{s});

    ASSERT_TRUE(app.undoStack()->canUndo());
    app.undo();
    app.deselect();
    EXPECT_EQ(app.elements(0), Elements{s});
    EXPECT_TRUE(app.elements(1).empty());
    app.redo();
    app.deselect();
    EXPECT_EQ(app.elements(1), Elements{s});
}

SELECTION_TEST(droppingASelectionOffThePageIsOneUndoStep, 1) {
    const Stroke* s = app.addRect(0, 100, 100);
    for (bool deselectFirst: {true, false}) {
        app.select(0, s);
        app.drag(CURSOR_SELECTION_MOVE, {110, 110}, {-390, 210});
        if (deselectFirst) {
            app.deselect();
        }
        app.undo();
        app.deselect();
        expectPoint(s, 0, 100, 100);
        EXPECT_FALSE(app.undoStack()->canUndo());
        app.redo();
        app.deselect();
        expectPoint(s, 0, 0, 200);
        EXPECT_FALSE(app.undoStack()->canRedo());
        app.undo();
        app.deselect();
    }

    // A change made after the drop is undone alone, and the elements stay on the page
    app.select(0, s);
    app.drag(CURSOR_SELECTION_MOVE, {110, 110}, {-390, 210});
    app.undoStack()->addUndoAction(app.sel()->setColor(Colors::red));
    app.deselect();
    app.undo();
    expectPoint(s, 0, 0, 200);
    app.undo();
    expectPoint(s, 0, 100, 100);
    EXPECT_FALSE(app.undoStack()->canUndo());
}

SELECTION_TEST(resizingASelectionOffThePageIsOneUndoStep, 1) {
    // Only the right end is on the page, and the left side stays where it is
    const Stroke* s = app.addRect(0, -100, 100, 110, 40);
    app.select(0, s);
    const auto r = app.sel()->getRect();
    const P handle(r.x + r.width, r.y + r.height / 2);
    app.drag(CURSOR_SELECTION_RIGHT, handle, handle - P(60, 0));
    app.deselect();
    EXPECT_NEAR(s->getPoint(0).x, 0, 1e-6);
    const auto dropped = s->cloneStroke();
    app.undo();
    expectPoint(s, 0, -100, 100);
    expectPoint(s, 2, 10, 140);
    EXPECT_FALSE(app.undoStack()->canUndo());
    app.redo();
    expectSamePoints(s, dropped.get());
}

SELECTION_TEST(arrowKeysOffThePageAreUndoneOneByOne, 1) {
    const Stroke* s = app.addRect(0, 5, 100);
    app.select(0, s);
    app.sel()->moveSelection(-30, 0, true);
    app.sel()->moveSelection(-30, 0, true);
    app.deselect();
    expectPoint(s, 0, 0, 100);
    app.undo();
    expectPoint(s, 0, -25, 100);
    app.undo();
    expectPoint(s, 0, 5, 100);
    EXPECT_FALSE(app.undoStack()->canUndo());
    app.redo();
    app.redo();
    expectPoint(s, 0, 0, 100);
}

SELECTION_TEST(endingASelectionDuringADragCanBeUndone, 1) {
    const Stroke* s = app.addRect(0, 200, 200, 100, 40);
    // An earlier step: it must stay, and the undo action is disabled without one
    app.select(0, s);
    app.sel()->moveSelection(10, 0, true);
    app.deselect();
    const auto earlierStep = app.undoStack()->currentState();
    const auto original = s->cloneStroke();
    const auto startDrag = [&](CursorSelectionType type) {
        const double zoom = app.xournal()->getZoom();
        app.select(0, s);
        const auto r = app.sel()->getRect();
        const P from = type == CURSOR_SELECTION_BOTTOM_RIGHT ? P(r.x + r.width, r.y + r.height) :
                                                               P(r.x + r.width / 2 + 40, r.y + r.height / 2);
        app.sel()->mouseDown(type, from.x * zoom, from.y * zoom);
        app.sel()->mouseMove((from.x + 25) * zoom, (from.y + 50) * zoom, app.control->getSettings()->isSnapGrid());
    };
    for (auto type: {CURSOR_SELECTION_MOVE, CURSOR_SELECTION_BOTTOM_RIGHT, CURSOR_SELECTION_ROTATE}) {
        SCOPED_TRACE(static_cast<int>(type));
        // Ctrl+Z puts the elements back, and keeps them selected
        startDrag(type);
        app.action(Action::UNDO);
        ASSERT_TRUE(app.sel());
        EXPECT_FALSE(app.sel()->isMoving());
        app.sel()->mouseUp();  // the button is released later
        app.deselect();
        expectSamePoints(s, original.get());
        EXPECT_EQ(app.undoStack()->currentState(), earlierStep);
        ASSERT_TRUE(app.undoStack()->canRedo());
        app.redo();
        const auto dragged = s->cloneStroke();
        EXPECT_GT(dragged->getPoint(2).lineLengthTo(original->getPoint(2)), 10);
        app.undo();
        expectSamePoints(s, original.get());

        // Anything else that ends the selection keeps what is shown, and that is one step
        startDrag(type);
        app.control->clearSelectionEndText();
        expectSamePoints(s, dragged.get());
        ASSERT_NE(app.undoStack()->currentState(), earlierStep);
        app.undo();
        expectSamePoints(s, original.get());
        EXPECT_EQ(app.undoStack()->currentState(), earlierStep);

        // Deleting drops the drag
        startDrag(type);
        app.control->deleteSelection();
        EXPECT_TRUE(app.elements(0).empty());
        app.undo();
        app.deselect();
        expectSamePoints(s, original.get());
        EXPECT_EQ(app.undoStack()->currentState(), earlierStep);
    }
}

SELECTION_TEST(undoDuringTheDragOfAShapeHandleUndoesOnlyTheDrag, 1) {
    auto shape = std::make_unique<Stroke>();
    shape->setWidth(2);
    shape->setShape(ShapeInfo{ShapeType::RECTANGLE, {{200, 200}, {200, 300}, {320, 200}}});
    const Stroke* s = app.add(0, std::move(shape));
    const auto original = s->cloneStroke();
    app.select(0, s);
    app.sel()->moveSelection(10, 0, true);
    const double zoom = app.xournal()->getZoom();
    app.sel()->mouseDown(CURSOR_SELECTION_SHAPE_HANDLE, 210 * zoom, 200 * zoom);
    app.sel()->mouseMove(180 * zoom, 170 * zoom, app.control->getSettings()->isSnapGrid());
    app.action(Action::UNDO);
    ASSERT_TRUE(app.sel());
    EXPECT_EQ(app.sel()->getElementsView().clone(), Elements{s});
    app.deselect();
    ASSERT_TRUE(app.undoStack()->canUndo());
    ASSERT_TRUE(app.undoStack()->canRedo());
    EXPECT_NEAR(s->getBoundingBox().x, original->getBoundingBox().x + 10, 1e-6);
    EXPECT_NEAR(s->getBoundingBox().width, original->getBoundingBox().width, 1e-6);
    app.undo();
    expectSamePoints(s, original.get());
}

SELECTION_TEST(changingTheFontDuringADragKeepsTheDragUndoable, 1) {
    const Text* t = app.addText(0, 100, 100, "Some text");
    app.select(0, t);
    const double zoom = app.xournal()->getZoom();
    app.sel()->mouseDown(CURSOR_SELECTION_MOVE, 105 * zoom, 105 * zoom);
    app.sel()->mouseMove(155 * zoom, 185 * zoom, app.control->getSettings()->isSnapGrid());
    XojFont font = t->getFont();
    font.setSize(24);
    app.control->fontChanged(font);
    app.deselect();
    app.undo();
    app.undo();
    app.deselect();
    EXPECT_NEAR(t->getFontSize(), 12, 1e-6);
    EXPECT_NEAR(t->getOrigin().x, 100, 1e-6);
    EXPECT_NEAR(t->getOrigin().y, 100, 1e-6);
}

SELECTION_TEST(redoOfACopyRestoresTheOrder, 1) {
    const Stroke* a = app.addRect(0, 100, 100);
    const Stroke* b = app.addRect(0, 110, 110);
    const Stroke* c = app.addRect(0, 120, 120);
    InsertionOrderRef elts{InsertionPositionRef{a, 0}, InsertionPositionRef{b, 1}};
    app.xournal()->setSelection(SelectionFactory::createFromElementsOnActiveLayer(app.control.get(), app.page(0),
                                                                                  app.xournal()->getViewFor(0), elts)
                                        .release());
    app.sel()->copySelection();  // what a press with Ctrl does
    app.drag(CURSOR_SELECTION_MOVE, {105, 105}, {110, 110});
    app.deselect();
    const auto copied = app.elements(0);
    ASSERT_EQ(copied.size(), 5U);

    for (int i = 0; i < 2; i++) {
        app.undo();
        app.undo();
        EXPECT_EQ(app.elements(0), (Elements{a, b, c}));
        app.redo();
        app.redo();
        EXPECT_EQ(app.elements(0), copied);
    }
}

SELECTION_TEST(editingATextKeepsItsPlaceInTheLayer, 1) {
    const Text* back = app.addText(0, 100, 100, "Back");
    const Text* front = app.addText(0, 100, 100, "Front");
    const Stroke* s = app.addRect(0, 90, 90);
    app.control->selectTool(TOOL_TEXT);
    // The one that is edited is in front of the other one, and stays there
    for (size_t length: {4, 3}) {
        Pen(app).stroke(INPUT_DEVICE_PEN, 0, {105, 105}, {105, 105});
        TextEditor* editor = app.control->getTextEditor();
        ASSERT_TRUE(editor);
        editor->deleteFromCursor(GTK_DELETE_CHARS, 1);
        app.control->clearSelectionEndText();

        const auto elements = app.elements(0);
        ASSERT_EQ(elements.size(), 3U);
        EXPECT_EQ(elements[0], back);
        ASSERT_EQ(elements[1]->getType(), ELEMENT_TEXT);
        EXPECT_EQ(static_cast<const Text*>(elements[1])->getText().size(), length);
        EXPECT_EQ(elements[2], s);
    }
    const auto edited = app.elements(0);
    app.undo();
    app.undo();
    EXPECT_EQ(app.elements(0), (Elements{back, front, s}));
    app.redo();
    app.redo();
    EXPECT_EQ(app.elements(0), edited);
}
