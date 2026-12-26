/*
 * MoreXournal
 *
 * GTK integration tests for FloatingTools (tooltips, RTL layout) and ShapeToolbox F6 focus cycling
 *
 * @license GNU GPLv2 or later
 */

#include <cstring>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/layer/LayerController.h"
#include "control/tools/EditSelection.h"
#include "control/zoom/ZoomControl.h"
#include "dialog/GtkTest.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/ShapeToolbox.h"
#include "gui/XournalView.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/ShapeInfo.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/PathUtil.h"

#include "config-test.h"

namespace {

void pump(int64_t ms) {
    const int64_t deadline = g_get_monotonic_time() + ms * 1000;
    do {
        while (g_main_context_iteration(nullptr, FALSE)) {}
        g_usleep(500);
    } while (g_get_monotonic_time() < deadline);
}

GtkWidget* findByName(GtkWidget* root, const char* name) {
    if (!root) {
        return nullptr;
    }
    if (const char* n = gtk_widget_get_name(root); n && std::strcmp(n, name) == 0) {
        return root;
    }
    if (GTK_IS_CONTAINER(root)) {
        GList* children = gtk_container_get_children(GTK_CONTAINER(root));
        GtkWidget* found = nullptr;
        for (GList* l = children; l && !found; l = l->next) {
            found = findByName(GTK_WIDGET(l->data), name);
        }
        g_list_free(children);
        return found;
    }
    return nullptr;
}

void collectButtons(GtkWidget* root, std::vector<GtkWidget*>& out) {
    if (!root) {
        return;
    }
    if (GTK_IS_BUTTON(root)) {
        out.push_back(root);
        return;
    }
    if (GTK_IS_CONTAINER(root)) {
        GList* children = gtk_container_get_children(GTK_CONTAINER(root));
        for (GList* l = children; l; l = l->next) {
            collectButtons(GTK_WIDGET(l->data), out);
        }
        g_list_free(children);
    }
}

bool isDescendantOrSelf(GtkWidget* w, GtkWidget* ancestor) {
    return w && ancestor && (w == ancestor || gtk_widget_is_ancestor(w, ancestor));
}

struct FloatingApp {
    GladeSearchpath gladeSearchPath;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    GtkTextDirection savedDir;

    FloatingApp(GtkApplication* app, GtkTextDirection dir = GTK_TEXT_DIR_LTR, int width = 1400, int height = 900):
            savedDir(gtk_widget_get_default_direction()) {
        gtk_widget_set_default_direction(dir);
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
        gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        control = std::make_unique<Control>(G_APPLICATION(app), &gladeSearchPath);
        window = std::make_unique<MainWindow>(&gladeSearchPath, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&gladeSearchPath);
        gtk_window_set_default_size(GTK_WINDOW(window->getWindow()), width, height);
        gtk_window_resize(GTK_WINDOW(window->getWindow()), width, height);
        window->show(nullptr);
        control->newFile();
        pump(150);
    }

    ~FloatingApp() {
        window->getXournal()->clearSelection();
        window.reset();
        control.reset();
        gtk_widget_set_default_direction(savedDir);
    }

    GtkWidget* overlay() { return window->get("mainOverlay"); }

    void sendKey(guint keyval, GdkModifierType state = static_cast<GdkModifierType>(0)) {
        GtkWidget* win = window->getWindow();
        GdkEvent* ev = gdk_event_new(GDK_KEY_PRESS);
        ev->key.window = GDK_WINDOW(g_object_ref(gtk_widget_get_window(win)));
        ev->key.send_event = TRUE;
        ev->key.time = GDK_CURRENT_TIME;
        ev->key.state = state;
        ev->key.keyval = keyval;
        gtk_widget_event(win, ev);
        gdk_event_free(ev);
        pump(20);
    }
};

}  // namespace

// Item 4: zoom buttons inside the overlay need an EventBox window so GTK 3 shows their tooltips
class ZoomButtonsTooltipWindowTest: public GtkTest {
    void runTest(GtkApplication* gtkApp) override {
        FloatingApp app(gtkApp);
        GtkWidget* zoom = findByName(app.overlay(), "zoomFloat");
        ASSERT_NE(zoom, nullptr);

        std::vector<GtkWidget*> buttons;
        collectButtons(zoom, buttons);
        ASSERT_EQ(buttons.size(), 4U);

        for (GtkWidget* btn: buttons) {
            GtkWidget* eventBox = gtk_widget_get_ancestor(btn, GTK_TYPE_EVENT_BOX);
            EXPECT_NE(eventBox, nullptr) << "zoom button must be wrapped in a GtkEventBox";
            if (eventBox) {
                EXPECT_TRUE(isDescendantOrSelf(eventBox, zoom));
                EXPECT_TRUE(gtk_widget_get_has_window(eventBox));
                EXPECT_NE(gtk_widget_get_window(eventBox), gtk_widget_get_window(app.overlay()));
            }
            char* tip = gtk_widget_get_tooltip_text(btn);
            EXPECT_NE(tip, nullptr);
            if (tip) {
                EXPECT_GT(std::strlen(tip), 0U);
                g_free(tip);
            }
        }

        // Clicking zoom in still works through the EventBox wrapper
        const double zoomBefore = app.control->getZoomControl()->getZoom();
        gtk_button_clicked(GTK_BUTTON(buttons[2]));
        pump(50);
        EXPECT_GT(app.control->getZoomControl()->getZoom(), zoomBefore);
    }
};
TEST_F(ZoomButtonsTooltipWindowTest, zoomButtonsHaveOwnEventBoxWindowAndStayClickable) {}

// Item 5: ShapeToolbox must participate in the F6 / Shift+F6 focus cycle when visible and return focus on Escape
class ShapeToolboxFocusCycleTest: public GtkTest {
    void runTest(GtkApplication* gtkApp) override {
        FloatingApp app(gtkApp);
        GtkWidget* shapeBar = findByName(app.overlay(), "shapeToolbox");
        ASSERT_NE(shapeBar, nullptr);
        ASSERT_FALSE(gtk_widget_get_visible(shapeBar));

        // Add and select a rectangle shape so ShapeToolbox becomes visible
        auto shape = std::make_unique<Stroke>();
        shape->setWidth(2);
        shape->setShape(ShapeInfo{ShapeType::RECTANGLE, {{200, 200}, {200, 300}, {320, 200}}});
        const Stroke* raw = shape.get();
        PageRef page = app.control->getDocument()->getPage(0);
        page->getSelectedLayer()->addElement(std::move(shape));
        auto sel = SelectionFactory::createFromElementOnActiveLayer(app.control.get(), page,
                                                                    app.window->getXournal()->getViewFor(0), raw);
        app.window->getXournal()->setSelection(sel.release());
        pump(100);
        ASSERT_TRUE(gtk_widget_get_visible(shapeBar));

        GtkWidget* win = app.window->getWindow();
        GtkWidget* pageWidget = app.window->getXournal()->getWidget();
        gtk_widget_grab_focus(pageWidget);
        pump(20);
        ASSERT_EQ(gtk_window_get_focus(GTK_WINDOW(win)), pageWidget);

        // Forward F6 must visit ShapeToolbox before wrapping back to page
        bool reachedShapeForward = false;
        for (int i = 0; i < 6; i++) {
            app.sendKey(GDK_KEY_F6);
            GtkWidget* focused = gtk_window_get_focus(GTK_WINDOW(win));
            if (isDescendantOrSelf(focused, shapeBar)) {
                reachedShapeForward = true;
                break;
            }
        }
        EXPECT_TRUE(reachedShapeForward) << "F6 cycle never focused ShapeToolbox";

        // Escape from ShapeToolbox returns focus to the page
        if (reachedShapeForward) {
            app.sendKey(GDK_KEY_Escape);
            EXPECT_EQ(gtk_window_get_focus(GTK_WINDOW(win)), pageWidget);
        }

        // Backward Shift+F6 must also visit ShapeToolbox
        gtk_widget_grab_focus(pageWidget);
        pump(20);
        bool reachedShapeBackward = false;
        for (int i = 0; i < 6; i++) {
            app.sendKey(GDK_KEY_F6, GDK_SHIFT_MASK);
            GtkWidget* focused = gtk_window_get_focus(GTK_WINDOW(win));
            if (isDescendantOrSelf(focused, shapeBar)) {
                reachedShapeBackward = true;
                break;
            }
        }
        EXPECT_TRUE(reachedShapeBackward) << "Shift+F6 cycle never focused ShapeToolbox";

        // When hidden, F6 must skip ShapeToolbox and still wrap back to page
        app.window->getXournal()->clearSelection();
        pump(100);
        ASSERT_FALSE(gtk_widget_get_visible(shapeBar));
        gtk_widget_grab_focus(pageWidget);
        pump(20);
        bool wrappedBackToPage = false;
        for (int i = 0; i < 6; i++) {
            app.sendKey(GDK_KEY_F6);
            GtkWidget* focused = gtk_window_get_focus(GTK_WINDOW(win));
            EXPECT_FALSE(isDescendantOrSelf(focused, shapeBar));
            if (focused == pageWidget) {
                wrappedBackToPage = true;
                break;
            }
        }
        EXPECT_TRUE(wrappedBackToPage);
    }
};
TEST_F(ShapeToolboxFocusCycleTest, shapeBarIsReachableWithF6AndShiftF6WhenVisible) {}

// Item 6: FloatingTools mirrors layer and zoom corners in RTL without overlapping
class FloatingToolsRtlLayoutTest: public GtkTest {
    static std::pair<int, int> horizontalBoundsInOverlay(GtkWidget* child, GtkWidget* overlay) {
        int x = 0;
        int y = 0;
        EXPECT_TRUE(gtk_widget_translate_coordinates(child, overlay, 0, 0, &x, &y));
        GtkAllocation alloc{};
        gtk_widget_get_allocation(child, &alloc);
        return {x, x + alloc.width};
    }

    void runTest(GtkApplication* gtkApp) override {
        // LTR baseline: layer on the left, zoom on the right
        {
            FloatingApp app(gtkApp, GTK_TEXT_DIR_LTR, 1400, 900);
            GtkWidget* layer = findByName(app.overlay(), "layerFloat");
            GtkWidget* zoom = findByName(app.overlay(), "zoomFloat");
            ASSERT_NE(layer, nullptr);
            ASSERT_NE(zoom, nullptr);

            const auto [layerLeft, layerRight] = horizontalBoundsInOverlay(layer, app.overlay());
            const auto [zoomLeft, zoomRight] = horizontalBoundsInOverlay(zoom, app.overlay());
            EXPECT_LT(layerLeft, zoomLeft);
            EXPECT_LE(layerRight, zoomLeft);
            EXPECT_LE(zoomRight, gtk_widget_get_allocated_width(app.overlay()));
        }

        // RTL: zoom on the left, layer on the right, both in wide and narrow windows
        {
            FloatingApp app(gtkApp, GTK_TEXT_DIR_RTL, 1400, 900);
            GtkWidget* layer = findByName(app.overlay(), "layerFloat");
            GtkWidget* zoom = findByName(app.overlay(), "zoomFloat");
            ASSERT_NE(layer, nullptr);
            ASSERT_NE(zoom, nullptr);

            auto [layerLeft, layerRight] = horizontalBoundsInOverlay(layer, app.overlay());
            auto [zoomLeft, zoomRight] = horizontalBoundsInOverlay(zoom, app.overlay());
            EXPECT_LT(zoomLeft, layerLeft);
            EXPECT_LE(zoomRight, layerLeft);
            EXPECT_LE(layerRight, gtk_widget_get_allocated_width(app.overlay()));

            // Narrow window with a long layer name must still keep zoom on the left and layer on the right without
            // overlap
            app.control->getLayerController()->setCurrentLayerName("A very long layer name for narrow RTL window test");
            gtk_window_resize(GTK_WINDOW(app.window->getWindow()), 520, 700);
            pump(150);

            std::tie(layerLeft, layerRight) = horizontalBoundsInOverlay(layer, app.overlay());
            std::tie(zoomLeft, zoomRight) = horizontalBoundsInOverlay(zoom, app.overlay());
            EXPECT_LT(zoomLeft, layerLeft);
            EXPECT_LE(zoomRight, layerLeft);
            EXPECT_LE(layerRight, gtk_widget_get_allocated_width(app.overlay()));
        }
    }
};
TEST_F(FloatingToolsRtlLayoutTest, mirrorsLayerAndZoomInRtlWithoutOverlap) {}
