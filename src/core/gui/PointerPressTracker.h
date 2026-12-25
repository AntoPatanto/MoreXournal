/*
 * MoreXournal
 *
 * Tells when a pointer press anywhere in a window starts, and when it is over
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function

#include <gtk/gtk.h>  // for GtkWidget, GtkGesture, GdkEvent

#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

/**
 * Changes that move widgets around must not happen while a mouse button, pen or finger is down: a button that moves
 * or goes away before the release gets no click, and a stroke in progress bends. Request such changes in the
 * press callback and make them in the settled callback.
 */
class PointerPressTracker {
public:
    /**
     * @param onPress Called at the start of a press, before the pressed widget gets the event
     * @param onSettled Called from the main loop when the press is over, the pressed widget has handled the release,
     * and no menu or popover it may have opened is left
     */
    PointerPressTracker(GtkWidget* window, std::function<void(const GdkEvent*)> onPress,
                        std::function<void()> onSettled);
    ~PointerPressTracker();

    PointerPressTracker(const PointerPressTracker&) = delete;
    PointerPressTracker& operator=(const PointerPressTracker&) = delete;

    /// From the press until the settled callback
    bool isUnsettled() const;

private:
    void scheduleSettle();
    void trySettle();

private:
    GtkWidget* window;
    std::function<void(const GdkEvent*)> onPress;
    std::function<void()> onSettled;
    xoj::util::GObjectSPtr<GtkGesture> gesture;
    gulong grabHandler = 0;
    guint settleId = 0;
    bool unsettled = false;
};
