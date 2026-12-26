#include "PointerPressTracker.h"

#include <utility>  // for move

namespace {
/// How often to look again while a button is still down after the gesture gave up
constexpr guint BUTTON_POLL_MS = 50;

/// Pressing a second button cancels the gesture although the first one is still down
bool isButtonDown(GtkWidget* window) {
    GdkWindow* gdkWindow = gtk_widget_get_window(window);
    GdkDevice* pointer = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(window)));
    if (!gdkWindow || !pointer) {
        return false;
    }
    GdkModifierType mask{};
    gdk_window_get_device_position(gdkWindow, pointer, nullptr, nullptr, &mask);
    return (mask & (GDK_BUTTON1_MASK | GDK_BUTTON2_MASK | GDK_BUTTON3_MASK)) != 0;
}
}  // namespace

PointerPressTracker::PointerPressTracker(GtkWidget* window, std::function<void(const GdkEvent*)> onPress,
                                         std::function<void()> onSettled):
        window(window),
        onPress(std::move(onPress)),
        onSettled(std::move(onSettled)),
        gesture(gtk_gesture_drag_new(window), xoj::util::adopt) {
    // Not a multi press gesture: that one ends only after the double click time
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(gesture.get()), 0);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(gesture.get()), GTK_PHASE_CAPTURE);
    g_signal_connect(gesture.get(), "begin", G_CALLBACK(+[](GtkGesture* g, GdkEventSequence* seq, gpointer d) {
                         auto* self = static_cast<PointerPressTracker*>(d);
                         self->unsettled = true;
                         if (const GdkEvent* ev = gtk_gesture_get_last_event(g, seq)) {
                             self->onPress(ev);
                         }
                     }),
                     this);
    // Also emitted when the gesture is cancelled
    g_signal_connect(gesture.get(), "end", G_CALLBACK(+[](GtkGesture*, GdkEventSequence*, gpointer d) {
                         static_cast<PointerPressTracker*>(d)->scheduleSettle();
                     }),
                     this);
    grabHandler = g_signal_connect(window, "grab-notify", G_CALLBACK(+[](GtkWidget*, gboolean wasGrabbed, gpointer d) {
                                       auto* self = static_cast<PointerPressTracker*>(d);
                                       if (wasGrabbed && self->unsettled) {
                                           self->scheduleSettle();
                                       }
                                   }),
                                   this);
}

PointerPressTracker::~PointerPressTracker() {
    if (settleId != 0) {
        g_source_remove(settleId);
    }
    g_signal_handler_disconnect(window, grabHandler);
    g_signal_handlers_disconnect_by_data(gesture.get(), this);
}

bool PointerPressTracker::isUnsettled() const { return unsettled; }

void PointerPressTracker::scheduleSettle() {
    if (settleId == 0) {
        settleId = g_idle_add_full(
                G_PRIORITY_HIGH_IDLE,
                +[](gpointer d) -> gboolean {
                    auto* self = static_cast<PointerPressTracker*>(d);
                    self->settleId = 0;
                    self->trySettle();
                    return G_SOURCE_REMOVE;
                },
                this, nullptr);
    }
}

void PointerPressTracker::trySettle() {
    if (!unsettled || gtk_gesture_is_active(gesture.get()) || gtk_grab_get_current() != nullptr) {
        // The end of the new press, or of the grab, comes back here
        return;
    }
    if (isButtonDown(window)) {
        settleId = g_timeout_add(
                BUTTON_POLL_MS,
                +[](gpointer d) -> gboolean {
                    auto* self = static_cast<PointerPressTracker*>(d);
                    self->settleId = 0;
                    self->trySettle();
                    return G_SOURCE_REMOVE;
                },
                this);
        return;
    }
    unsettled = false;
    onSettled();
}
