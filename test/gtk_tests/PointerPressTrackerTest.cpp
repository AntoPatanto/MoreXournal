/*
 * MoreXournal
 *
 * GTK integration tests for PointerPressTracker.
 *
 * @license GNU GPLv2 or later
 */

#include <functional>

#include <gtk/gtk.h>

#include "dialog/GtkTest.h"
#include "gui/PointerPressTracker.h"

namespace {

void pumpEvents() {
    for (int i = 0; i < 20; i++) {
        while (gtk_events_pending()) {
            gtk_main_iteration();
        }
        g_usleep(5000);
    }
}

/// The input window of a button is a child of the window it is drawn on
GdkWindow* findEventWindow(GtkWidget* button) {
    for (GList* l = gdk_window_peek_children(gtk_widget_get_window(button)); l != nullptr; l = l->next) {
        gpointer owner = nullptr;
        gdk_window_get_user_data(GDK_WINDOW(l->data), &owner);
        if (owner == button) {
            return GDK_WINDOW(l->data);
        }
    }
    return nullptr;
}

void sendTouch(GdkEventType type, GdkWindow* window) {
    GdkDevice* device = gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default()));
    GdkEvent* ev = gdk_event_new(type);
    ev->touch.window = GDK_WINDOW(g_object_ref(window));
    ev->touch.time = static_cast<guint32>(g_get_monotonic_time() / 1000);
    ev->touch.x = 5;
    ev->touch.y = 5;
    ev->touch.sequence = reinterpret_cast<GdkEventSequence*>(0x42);
    ev->touch.emulating_pointer = TRUE;  // As for the first finger on a real screen
    ev->touch.device = device;
    gdk_event_set_device(ev, device);
    gdk_event_set_source_device(ev, device);
    gtk_main_do_event(ev);
    gdk_event_free(ev);
}

}  // namespace

class PointerPressTrackerTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        GtkWidget* win = gtk_application_window_new(app);
        GtkWidget* button = gtk_button_new_with_label("Button");
        gtk_container_add(GTK_CONTAINER(win), button);
        gtk_widget_show_all(win);
        pumpEvents();
        GdkWindow* target = findEventWindow(button);
        ASSERT_NE(target, nullptr);

        int clicks = 0;
        int presses = 0;
        int settled = 0;
        int clicksWhenSettled = -1;
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton*, gpointer n) { (*static_cast<int*>(n))++; }),
                         &clicks);
        {
            PointerPressTracker tracker(
                    win, [&](const GdkEvent*) { presses++; },
                    [&]() {
                        settled++;
                        clicksWhenSettled = clicks;
                    });

            // Nothing may change while the finger is down, however long that is
            sendTouch(GDK_TOUCH_BEGIN, target);
            EXPECT_EQ(presses, 1);
            pumpEvents();
            EXPECT_EQ(settled, 0);
            EXPECT_TRUE(tracker.isUnsettled());

            // The button gets its click before the layout may change
            sendTouch(GDK_TOUCH_END, target);
            EXPECT_EQ(settled, 0);
            pumpEvents();
            EXPECT_EQ(clicks, 1);
            EXPECT_EQ(settled, 1);
            EXPECT_EQ(clicksWhenSettled, 1);
            EXPECT_FALSE(tracker.isUnsettled());

            // A second press right after the first one also holds the change back
            sendTouch(GDK_TOUCH_BEGIN, target);
            sendTouch(GDK_TOUCH_END, target);
            sendTouch(GDK_TOUCH_BEGIN, target);
            pumpEvents();
            EXPECT_EQ(settled, 1);
            sendTouch(GDK_TOUCH_END, target);
            pumpEvents();
            EXPECT_EQ(settled, 2);

            // A popover opened with the click stays usable: wait until it is closed
            GtkWidget* popover = gtk_popover_new(button);
            const gulong id = g_signal_connect(
                    button, "clicked", G_CALLBACK(+[](GtkButton*, gpointer p) { gtk_widget_show(GTK_WIDGET(p)); }),
                    popover);
            sendTouch(GDK_TOUCH_BEGIN, target);
            sendTouch(GDK_TOUCH_END, target);
            pumpEvents();
            EXPECT_TRUE(gtk_widget_get_visible(popover));
            EXPECT_EQ(settled, 2);
            gtk_widget_hide(popover);
            pumpEvents();
            EXPECT_EQ(settled, 3);
            g_signal_handler_disconnect(button, id);

            // Destroying the tracker with a change pending must not leave a callback behind
            sendTouch(GDK_TOUCH_BEGIN, target);
            sendTouch(GDK_TOUCH_END, target);
        }
        pumpEvents();
        EXPECT_EQ(settled, 3);
        gtk_widget_destroy(win);
    }
};

TEST_F(PointerPressTrackerTest, settlesAfterReleaseAndPopover) {}
