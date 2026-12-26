/*
 * MoreXournal
 *
 * GTK integration tests for OverflowScroller.
 *
 * @license GNU GPLv2 or later
 */

#include <vector>

#include <gtk/gtk.h>

#include "dialog/GtkTest.h"
#include "gui/OverflowScroller.h"

namespace {

void pumpEvents() {
    for (int i = 0; i < 20; i++) {
        while (gtk_events_pending()) {
            gtk_main_iteration();
        }
        g_usleep(5000);
    }
}

void collectButtons(GtkWidget* w, gpointer list) {
    if (GTK_IS_BUTTON(w)) {
        static_cast<std::vector<GtkWidget*>*>(list)->push_back(w);
    } else if (GTK_IS_CONTAINER(w)) {
        gtk_container_foreach(GTK_CONTAINER(w), collectButtons, list);
    }
}

struct Pill {
    GtkWidget* box = nullptr;
    OverflowScroller* scroller = nullptr;
    int available = 0;
};

/// Places the pill as FloatingTools does
gboolean placePill(GtkOverlay*, GtkWidget*, GdkRectangle* allocation, gpointer d) {
    auto* pill = static_cast<Pill*>(d);
    pill->scroller->fit(pill->box, pill->available);
    GtkRequisition minimum;
    GtkRequisition natural;
    gtk_widget_get_preferred_size(pill->box, &minimum, &natural);
    EXPECT_LE(minimum.width, pill->available);
    *allocation = {0, 0, MIN(natural.width, pill->available), natural.height};
    return true;
}

/// Whether the whole control lies inside the pill's visible scrolled area
bool isInView(GtkWidget* control, GtkWidget* view) {
    int x = 0;
    gtk_widget_translate_coordinates(control, view, 0, 0, &x, nullptr);
    return x >= 0 && x + gtk_widget_get_allocated_width(control) <= gtk_widget_get_allocated_width(view);
}

}  // namespace

class OverflowScrollerTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        GtkWidget* win = gtk_application_window_new(app);
        gtk_window_set_default_size(GTK_WINDOW(win), 900, 200);
        GtkWidget* overlay = gtk_overlay_new();
        gtk_container_add(GTK_CONTAINER(win), overlay);

        OverflowScroller scroller;
        Pill pill{gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0), &scroller, 800};
        gtk_box_pack_start(GTK_BOX(pill.box), scroller.getWidget(), true, true, 0);
        GtkWidget* content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        std::vector<GtkWidget*> controls;
        for (int i = 0; i < 10; i++) {
            controls.push_back(gtk_button_new());
            gtk_widget_set_size_request(controls.back(), 60, 30);
            gtk_box_pack_start(GTK_BOX(content), controls.back(), false, false, 0);
        }
        scroller.setContent(content);
        gtk_overlay_add_overlay(GTK_OVERLAY(overlay), pill.box);
        g_signal_connect(overlay, "get-child-position", G_CALLBACK(placePill), &pill);
        gtk_widget_show_all(win);
        pumpEvents();

        std::vector<GtkWidget*> buttons;
        collectButtons(pill.box, &buttons);
        ASSERT_EQ(buttons.size(), 12U);
        GtkWidget* back = buttons.front();
        GtkWidget* forward = buttons.back();
        GtkWidget* view = gtk_widget_get_ancestor(content, GTK_TYPE_SCROLLED_WINDOW);

        // With enough room: as wide as the content, no arrows
        EXPECT_FALSE(gtk_widget_get_visible(back));
        EXPECT_FALSE(gtk_widget_get_visible(forward));
        EXPECT_EQ(gtk_widget_get_allocated_width(pill.box), 600);

        // Too narrow: it stays inside, and the arrows reach every control
        auto resize = [&](int width) {
            pill.available = width;
            gtk_widget_queue_resize(overlay);
            pumpEvents();
        };
        resize(300);
        EXPECT_EQ(gtk_widget_get_allocated_width(pill.box), 300);
        ASSERT_TRUE(gtk_widget_get_visible(forward));
        EXPECT_FALSE(gtk_widget_get_sensitive(back));
        EXPECT_TRUE(isInView(controls.front(), view));
        EXPECT_FALSE(isInView(controls.back(), view));
        std::vector<bool> seen(controls.size(), false);
        for (int click = 0; click < 10; click++) {
            for (size_t i = 0; i < controls.size(); i++) {
                seen[i] = seen[i] || isInView(controls[i], view);
            }
            gtk_button_clicked(GTK_BUTTON(forward));
            pumpEvents();
        }
        for (size_t i = 0; i < seen.size(); i++) {
            EXPECT_TRUE(seen[i]) << "control " << i;
        }
        EXPECT_FALSE(gtk_widget_get_sensitive(forward));
        EXPECT_TRUE(gtk_widget_get_sensitive(back));

        // No overlay scroll bar, whose input window covers the controls after a scroll
        EXPECT_FALSE(gtk_scrolled_window_get_overlay_scrolling(GTK_SCROLLED_WINDOW(view)));

        // The keyboard focus scrolls too
        gtk_widget_grab_focus(controls.back());
        gtk_widget_grab_focus(controls.front());
        pumpEvents();
        EXPECT_TRUE(isInView(controls.front(), view));

        // The arrows go away as soon as the content alone fits again
        resize(600);
        EXPECT_FALSE(gtk_widget_get_visible(forward));
        EXPECT_EQ(gtk_widget_get_allocated_width(pill.box), 600);

        gtk_widget_destroy(win);
    }
};

TEST_F(OverflowScrollerTest, everyControlCanBeReached) {}

class OverflowScrollerRtlTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        gtk_widget_set_default_direction(GTK_TEXT_DIR_RTL);
        GtkWidget* win = gtk_application_window_new(app);
        gtk_window_set_default_size(GTK_WINDOW(win), 900, 200);
        GtkWidget* overlay = gtk_overlay_new();
        gtk_container_add(GTK_CONTAINER(win), overlay);

        OverflowScroller scroller;
        Pill pill{gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0), &scroller, 300};
        gtk_box_pack_start(GTK_BOX(pill.box), scroller.getWidget(), true, true, 0);
        gtk_overlay_add_overlay(GTK_OVERLAY(overlay), pill.box);
        g_signal_connect(overlay, "get-child-position", G_CALLBACK(placePill), &pill);

        // The second content replaces one that overflows already
        GtkWidget* content = nullptr;
        for (const char* round: {"first content", "second content"}) {
            if (content) {
                gtk_widget_destroy(content);
            }
            content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
            GtkWidget* first = nullptr;
            for (int i = 0; i < 10; i++) {
                GtkWidget* button = gtk_button_new();
                gtk_widget_set_size_request(button, 60, 30);
                gtk_box_pack_start(GTK_BOX(content), button, false, false, 0);
                first = first ? first : button;
            }
            scroller.setContent(content);
            gtk_widget_show_all(win);
            pumpEvents();
            GtkWidget* view = gtk_widget_get_ancestor(content, GTK_TYPE_SCROLLED_WINDOW);
            EXPECT_LT(gtk_widget_get_allocated_width(view), 300);
            EXPECT_TRUE(isInView(first, view)) << round;
        }
        gtk_widget_destroy(win);
        gtk_widget_set_default_direction(GTK_TEXT_DIR_LTR);
    }
};

TEST_F(OverflowScrollerRtlTest, startsAtTheFirstControl) {}
