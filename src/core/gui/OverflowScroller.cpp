#include "OverflowScroller.h"

#include <cmath>  // for abs, pow

#include "util/i18n.h"  // for _

#include "ChromeUtil.h"  // for newChromeIcon

namespace {
constexpr int ICON_SIZE = 18;
/// Less than a whole page, so that a control cut off at the edge is complete after the step
constexpr double ARROW_STEP = 0.7;
}  // namespace

OverflowScroller::OverflowScroller(): box(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0), xoj::util::refsink) {
    scrolled = gtk_scrolled_window_new(nullptr, nullptr);
    GtkScrolledWindow* sw = GTK_SCROLLED_WINDOW(scrolled);
    // A scroll bar would lie over the buttons
    gtk_scrolled_window_set_policy(sw, GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
    // Its invisible input window would take the wheel and the clicks after the first scroll
    gtk_scrolled_window_set_overlay_scrolling(sw, false);
    gtk_scrolled_window_set_propagate_natural_width(sw, true);
    gtk_scrolled_window_set_kinetic_scrolling(sw, false);
    gtk_widget_set_can_focus(scrolled, false);
    adjustment = gtk_scrolled_window_get_hadjustment(sw);

    viewport = gtk_viewport_new(adjustment, nullptr);
    gtk_viewport_set_shadow_type(GTK_VIEWPORT(viewport), GTK_SHADOW_NONE);
    gtk_container_set_focus_hadjustment(GTK_CONTAINER(viewport), adjustment);
    gtk_container_add(GTK_CONTAINER(scrolled), viewport);

    backArrow = newArrow("mx-prev-symbolic", _("Scroll left"), G_CALLBACK(+[](GtkButton*, gpointer self) {
                             static_cast<OverflowScroller*>(self)->scrollBy(-ARROW_STEP);
                         }));
    forwardArrow = newArrow("mx-next-symbolic", _("Scroll right"), G_CALLBACK(+[](GtkButton*, gpointer self) {
                                static_cast<OverflowScroller*>(self)->scrollBy(ARROW_STEP);
                            }));

    // The arrows point left and right in every language
    gtk_widget_set_direction(box.get(), GTK_TEXT_DIR_LTR);
    gtk_box_pack_start(GTK_BOX(box.get()), backArrow, false, false, 0);
    gtk_box_pack_start(GTK_BOX(box.get()), scrolled, true, true, 0);
    gtk_box_pack_start(GTK_BOX(box.get()), forwardArrow, false, false, 0);
    gtk_widget_show_all(box.get());

    g_signal_connect(scrolled, "scroll-event", G_CALLBACK(OverflowScroller::onScroll), this);
    for (const char* signal: {"value-changed", "changed"}) {
        g_signal_connect_swapped(adjustment, signal, G_CALLBACK(+[](OverflowScroller* self) { self->updateArrows(); }),
                                 this);
    }
}

OverflowScroller::~OverflowScroller() {
    if (updateId != 0) {
        g_source_remove(updateId);
    }
    gtk_widget_destroy(box.get());
}

GtkWidget* OverflowScroller::newArrow(const char* iconName, const char* tooltip, GCallback callback) {
    GtkWidget* btn = gtk_button_new();
    gtk_button_set_image(GTK_BUTTON(btn), xoj::chrome::newChromeIcon(iconName, ICON_SIZE));
    gtk_style_context_add_class(gtk_widget_get_style_context(btn), "flat");
    gtk_widget_set_tooltip_text(btn, tooltip);
    // Moving the focus scrolls by itself
    gtk_widget_set_can_focus(btn, false);
    gtk_widget_set_no_show_all(btn, true);
    g_signal_connect(btn, "clicked", callback, this);
    return btn;
}

GtkWidget* OverflowScroller::getWidget() const { return box.get(); }

void OverflowScroller::setContent(GtkWidget* content) {
    gtk_container_add(GTK_CONTAINER(viewport), content);
    // Right to left, the viewport keeps the distance from the right end when the content gets its size
    gtk_adjustment_set_value(adjustment,
                             gtk_widget_get_direction(viewport) == GTK_TEXT_DIR_RTL ?
                                     gtk_adjustment_get_upper(adjustment) - gtk_adjustment_get_page_size(adjustment) :
                                     0);
}

void OverflowScroller::fit(GtkWidget* pill, int available) {
    int natural = 0;
    gtk_widget_get_preferred_width(pill, nullptr, &natural);
    // Compare the width without the arrows, or they would never go away again
    for (GtkWidget* arrow: {backArrow, forwardArrow}) {
        int arrowWidth = 0;
        gtk_widget_get_preferred_width(arrow, nullptr, &arrowWidth);  // 0 if hidden
        natural -= arrowWidth;
    }
    wantedOverflowing = natural > available;
    if (wantedOverflowing != overflowing && updateId == 0) {
        updateId = g_idle_add_full(
                G_PRIORITY_HIGH_IDLE,
                +[](gpointer d) -> gboolean {
                    auto* self = static_cast<OverflowScroller*>(d);
                    self->updateId = 0;
                    self->setOverflowing(self->wantedOverflowing);
                    return G_SOURCE_REMOVE;
                },
                this, nullptr);
    }
}

void OverflowScroller::setOverflowing(bool value) {
    if (overflowing == value) {
        return;
    }
    overflowing = value;
    gtk_widget_set_visible(backArrow, value);
    gtk_widget_set_visible(forwardArrow, value);
    gtk_scrolled_window_set_kinetic_scrolling(GTK_SCROLLED_WINDOW(scrolled), value);
    updateArrows();
}

void OverflowScroller::updateArrows() {
    const double value = gtk_adjustment_get_value(adjustment);
    const double end = gtk_adjustment_get_upper(adjustment) - gtk_adjustment_get_page_size(adjustment);
    gtk_widget_set_sensitive(backArrow, value > gtk_adjustment_get_lower(adjustment));
    gtk_widget_set_sensitive(forwardArrow, value < end);
}

void OverflowScroller::scrollBy(double pages) {
    gtk_adjustment_set_value(adjustment,
                             gtk_adjustment_get_value(adjustment) + pages * gtk_adjustment_get_page_size(adjustment));
}

gboolean OverflowScroller::onScroll(GtkWidget*, GdkEvent* event, OverflowScroller* self) {
    if (!self->overflowing) {
        return false;
    }
    double dx = 0;
    double dy = 0;
    if (!gdk_event_get_scroll_deltas(event, &dx, &dy)) {
        GdkScrollDirection direction{};
        gdk_event_get_scroll_direction(event, &direction);
        dy = direction == GDK_SCROLL_UP || direction == GDK_SCROLL_LEFT ? -1 : 1;
    }
    // A plain mouse wheel only scrolls up and down. The step per notch is the one of GtkScrolledWindow.
    const double delta = std::abs(dx) > std::abs(dy) ? dx : dy;
    gtk_adjustment_set_value(self->adjustment,
                             gtk_adjustment_get_value(self->adjustment) +
                                     delta * std::pow(gtk_adjustment_get_page_size(self->adjustment), 2.0 / 3.0));
    return true;
}
