/*
 * MoreXournal
 *
 * A row of controls that scrolls sideways when it is wider than the space it gets
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gtk/gtk.h>  // for GtkWidget, GtkAdjustment

#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr

/**
 * Holds the content of a floating pill. With enough room it looks and measures like the content alone. Otherwise an
 * arrow appears at each end; the wheel, a finger and the keyboard focus scroll it too. A pen has none of
 * these, so the arrows are the only way for it.
 */
class OverflowScroller {
public:
    OverflowScroller();
    ~OverflowScroller();

    OverflowScroller(const OverflowScroller&) = delete;
    OverflowScroller& operator=(const OverflowScroller&) = delete;

    /// Pack this widget in the pill
    GtkWidget* getWidget() const;

    /// Shows `content` from its start. A previous content must be destroyed before.
    void setContent(GtkWidget* content);

    /**
     * Shows or hides the arrows. Safe to call while the pill is being allocated: the change is made afterwards.
     * @param pill The widget that contains this one and nothing else
     * @param available Width the pill can take
     */
    void fit(GtkWidget* pill, int available);

private:
    GtkWidget* newArrow(const char* iconName, const char* tooltip, GCallback callback);
    void setOverflowing(bool overflowing);
    void updateArrows();
    /// @param pages Part of the visible width, negative to go back
    void scrollBy(double pages);

    static gboolean onScroll(GtkWidget*, GdkEvent* event, OverflowScroller* self);

private:
    xoj::util::WidgetSPtr box;
    GtkWidget* backArrow = nullptr;
    GtkWidget* forwardArrow = nullptr;
    GtkWidget* scrolled = nullptr;
    GtkWidget* viewport = nullptr;
    GtkAdjustment* adjustment = nullptr;  ///< Owned by scrolled

    bool overflowing = false;
    bool wantedOverflowing = false;
    guint updateId = 0;
};
