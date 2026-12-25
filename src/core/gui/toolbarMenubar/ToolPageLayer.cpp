#include "ToolPageLayer.h"

#include <algorithm>  // for max
#include <utility>    // for move

#include <glib-object.h>  // for G_CALLBACK, g_signa...
#include <glib.h>         // for g_warning
#include <pango/pango.h>  // for pango_attr_list_insert

#include "control/layer/LayerController.h"        // for LayerController
#include "enums/Action.enum.h"                    // for Action
#include "gui/ChromeUtil.h"                       // for hideTooltipWhilePopupOpen
#include "gui/IconNameHelper.h"                   // for IconNameHelper
#include "gui/toolbarMenubar/AbstractToolItem.h"  // for AbstractToolItem
#include "model/PageRef.h"                        // for PageRef
#include "model/XojPage.h"                        // for XojPage
#include "util/GtkUtil.h"                         // for setRadioButtonActionName
#include "util/glib_casts.h"                      // for closure_notify_cb
#include "util/gtk4_helper.h"                     // for gtk_box_append
#include "util/i18n.h"                            // for _
#include "util/raii/PangoSPtr.h"                  // for PangoAttrListSPtr


class ShowLayerEntry final {
public:
    ShowLayerEntry(LayerController* lc, Layer::Index id) noexcept;
    ShowLayerEntry(const ShowLayerEntry&) = delete;  // No copies, otherwise we'll get an issue with the signals
    ShowLayerEntry& operator=(const ShowLayerEntry&) = delete;
    ShowLayerEntry(ShowLayerEntry&& e) noexcept;
    ShowLayerEntry& operator=(ShowLayerEntry&&) noexcept;
    ~ShowLayerEntry() noexcept;
    GtkWidget* checkButton;
    gulong callbackHandler;
};

ShowLayerEntry::ShowLayerEntry(LayerController* lc, Layer::Index id) noexcept: checkButton(gtk_check_button_new()) {
    gtk_widget_set_can_focus(checkButton, false);  // todo(gtk4) not necessary anymore
    struct Data {
        LayerController* lc;
        Layer::Index id;
    };
    this->callbackHandler =
            g_signal_connect_data(checkButton, "toggled", G_CALLBACK(+[](GtkToggleButton* btn, gpointer data) {
                                      Data* d = reinterpret_cast<Data*>(data);
                                      d->lc->setLayerVisible(d->id, gtk_toggle_button_get_active(btn));
                                  }),
                                  new Data{lc, id}, xoj::util::closure_notify_cb<Data>, GConnectFlags(0));
    gtk_widget_set_margin_end(checkButton, 4);
}

ShowLayerEntry::ShowLayerEntry(ShowLayerEntry&& e) noexcept:
        checkButton(std::move(e.checkButton)), callbackHandler(std::exchange(e.callbackHandler, 0U)) {}

auto ShowLayerEntry::operator=(ShowLayerEntry&& e) noexcept -> ShowLayerEntry& {
    checkButton = std::move(e.checkButton);
    callbackHandler = std::exchange(e.callbackHandler, 0U);
    return *this;
}

ShowLayerEntry::~ShowLayerEntry() noexcept = default;

/// Longer names are cut with an ellipsis
constexpr int MAX_CHIP_CHARS = 24;
constexpr int MAX_LIST_CHARS = 40;

/// Limits the width of `label` and shows its whole text in the tooltip of `widget` while it is cut
static void limitWidth(GtkWidget* widget, GtkLabel* label, int maxChars) {
    gtk_label_set_ellipsize(label, PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(label, maxChars);
    gtk_widget_set_has_tooltip(widget, true);
    g_signal_connect_object(
            widget, "query-tooltip",
            G_CALLBACK(+[](GtkWidget*, gint, gint, gboolean, GtkTooltip* tooltip, gpointer l) -> gboolean {
                if (!pango_layout_is_ellipsized(gtk_label_get_layout(GTK_LABEL(l)))) {
                    return false;  // Shows the tooltip text of the widget, if any
                }
                gtk_tooltip_set_text(tooltip, gtk_label_get_text(GTK_LABEL(l)));
                return true;
            }),
            label, GConnectFlags(0));
}

/// @return The GtkWidget* is a floating ref
static std::tuple<GtkWidget*, std::vector<ShowLayerEntry>, std::vector<std::pair<GtkWidget*, gulong>>> createGrid(
        LayerController* lc, GtkPopover* popover) {

#if GTK_MAJOR_VERSION == 3
    GtkRadioButton* group = nullptr;
    auto createLayerRadioButton = [&group, popover](const std::string& layerName,
                                                    Layer::Index id) -> std::pair<GtkWidget*, gulong> {
        GtkWidget* btn = gtk_radio_button_new_with_label_from_widget(group, layerName.c_str());
        gtk_widget_set_can_focus(btn, false);
        limitWidth(btn, GTK_LABEL(gtk_bin_get_child(GTK_BIN(btn))), MAX_LIST_CHARS);
        group = GTK_RADIO_BUTTON(btn);

        gtk_actionable_set_action_target_value(GTK_ACTIONABLE(btn), xoj::util::makeGVariantSPtr(id).get());
        /**
         * RadioButton's and GAction don't work as expected in GTK3
         * To circumvent this, we have our own GAction/RadioButton interactions
         */
        xoj::util::gtk::setRadioButtonActionName(GTK_RADIO_BUTTON(btn), "win", Action_toString(Action::LAYER_ACTIVE));

        // Callback to hide the popover when a new layer is selected
        auto sig = g_signal_connect_object(btn, "toggled", G_CALLBACK(+[](GtkToggleButton*, gpointer popover) {
                                               gtk_popover_popdown(GTK_POPOVER(popover));
                                           }),
                                           popover, GConnectFlags(0));
        // Block this callback for now, otherwise it is called when the grid is added to the popover
        g_signal_handler_block(btn, sig);

        return {btn, sig};
    };

    auto createBackgroundRadioButton = [](LayerController* lc) {
        GtkWidget* btn = gtk_radio_button_new_with_label(nullptr, lc->getLayerNameById(0U).c_str());
        gtk_widget_set_can_focus(btn, false);
        gtk_widget_add_css_class(btn, "invisible");
        gtk_widget_set_hexpand(btn, true);
        return btn;
    };
#else  // GTK4
    std::string actionName = std::string("win.") + Action_toString(Action::LAYER_ACTIVE);  // Todo(cpp20) constexpr
    auto createLayerRadioButton = [&actionName, popover](const std::string& layerName,
                                                         Layer::Index id) -> std::pair<GtkWidget*, gulong> {
        GtkWidget* btn = gtk_check_button_new_with_label(layerName.c_str());
        gtk_actionable_set_action_name(GTK_ACTIONABLE(btn), actionName.c_str());
        gtk_actionable_set_action_target_value(GTK_ACTIONABLE(btn), xoj::util::makeGVariantSPtr(id).get());
        // Callback to hide the popover when a new layer is selected
        auto sig = g_signal_connect_object(btn, "toggled", G_CALLBACK(+[](GtkToggleButton*, gpointer popover) {
            gtk_popover_popdown(GTK_POPOVER(popover)); }), popover, GConnectFlags(0));
        // Block this callback for now, otherwise it is called when the grid is added to the popover
        g_signal_handler_block(btn, sig);

        return {btn, sig};
    };
    auto createBackgroundRadioButton = [](LayerController* lc) {
        GtkWidget* btn = gtk_check_button_new_with_label(lc->getLayerNameById(0U).c_str());
        // Todo(gtk4): adapt the css class
        gtk_widget_add_css_class(btn, "invisible");
        gtk_widget_set_hexpand(btn, true);
        return btn;
    };
#endif

    GtkGrid* grid = GTK_GRID(gtk_grid_new());

    auto layerCount = lc->getLayerCount();
    std::vector<ShowLayerEntry> entries;
    entries.reserve(layerCount + 1);
    std::vector<std::pair<GtkWidget*, gulong>> radioButtons;
    radioButtons.reserve(layerCount);
    // Handle the background separately, as it cannot be selected
    gtk_grid_attach(grid, createBackgroundRadioButton(lc), 0, static_cast<int>(layerCount), 1, 1);
    gtk_grid_attach(grid, entries.emplace_back(lc, 0).checkButton, 1, static_cast<int>(layerCount), 1, 1);
    // Then the other layers
    for (Layer::Index id = 1; id <= layerCount; id++) {
        int y = static_cast<int>(layerCount - id);
        auto [btn, _] = radioButtons.emplace_back(createLayerRadioButton(lc->getLayerNameById(id), id));
        gtk_grid_attach(grid, btn, 0, y, 1, 1);
        gtk_grid_attach(grid, entries.emplace_back(lc, id).checkButton, 1, y, 1, 1);
    }

    gtk_widget_show_all(GTK_WIDGET(grid));
    return {GTK_WIDGET(grid), std::move(entries), std::move(radioButtons)};
}

/// @return floating ref
static GtkLabel* makeLabel() {
    auto* label = GTK_LABEL(gtk_label_new(_("Loading...")));
    xoj::util::PangoAttrListSPtr attrs(pango_attr_list_new(), xoj::util::adopt);
    pango_attr_list_insert(attrs.get(), pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    gtk_label_set_attributes(label, attrs.get());
    return label;
}

/// @brief Appends to `box` a button with label `name` activating the Action `action`
static void addSpecialButton(GtkBox* box, const std::string& name, Action action) {
    GtkWidget* btn = gtk_button_new();
    gtk_widget_set_can_focus(btn, false);  // todo(gtk4) not necessary anymore
    GtkWidget* lb = gtk_label_new(name.c_str());
    gtk_widget_set_halign(lb, GTK_ALIGN_START);

    gtk_button_set_child(GTK_BUTTON(btn), lb);
    std::string fullActionName = std::string("win.") + Action_toString(action);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(btn), fullActionName.c_str());
    gtk_box_append(box, btn);
}

/// @return floating ref
static GtkBox* makePopoverContent() {
    GtkBox* box = GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0));
    addSpecialButton(box, _("Show all"), Action::LAYER_SHOW_ALL);
    addSpecialButton(box, _("Hide all"), Action::LAYER_HIDE_ALL);
    gtk_box_append(box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    addSpecialButton(box, _("Add a layer above the active layer"), Action::LAYER_NEW_ABOVE_CURRENT);
    addSpecialButton(box, _("Add a layer below the active layer"), Action::LAYER_NEW_BELOW_CURRENT);
    gtk_box_append(box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    gtk_widget_show_all(GTK_WIDGET(box));
    return box;
}

/// @return floating ref
static GtkPopover* makePopover(GtkBox* content) {
    auto popover = GTK_POPOVER(gtk_popover_new());
    gtk_widget_add_css_class(GTK_WIDGET(popover), "toolbar");
    gtk_popover_set_child(popover, GTK_WIDGET(content));
    return popover;
}

class InstanceData: public LayerCtrlListener {
public:
    InstanceData(LayerController* lc):
            lc(lc),
            label(makeLabel()),
            popoverBox(makePopoverContent()),
            popover(makePopover(popoverBox)),
            grid(nullptr) {}
    ~InstanceData() = default;

    xoj::util::WidgetSPtr makeWidget(bool horizontal, bool chip) {
        xoj::util::WidgetSPtr item(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 1), xoj::util::adopt);
        GtkBox* hbox = GTK_BOX(item.get());
        GtkWidget* menuButton = gtk_menu_button_new();
        if (chip) {
            // The whole chip opens the menu
            GtkWidget* content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
            gtk_box_append(GTK_BOX(content), GTK_WIDGET(this->label));
            GtkWidget* chevron = gtk_image_new_from_icon_name("mx-down-symbolic", GTK_ICON_SIZE_BUTTON);
            gtk_image_set_pixel_size(GTK_IMAGE(chevron), 16);
            gtk_box_append(GTK_BOX(content), chevron);
            gtk_widget_show_all(content);
            gtk_container_add(GTK_CONTAINER(menuButton), content);
            gtk_widget_set_can_focus(menuButton, true);
            gtk_widget_set_focus_on_click(menuButton, false);
            gtk_style_context_add_class(gtk_widget_get_style_context(menuButton), "flat");
            gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(this->popover)), "mx-popover");
            gtk_widget_set_tooltip_text(menuButton, _("Layer"));
            limitWidth(menuButton, this->label, MAX_CHIP_CHARS);
            xoj::chrome::hideTooltipWhilePopupOpen(menuButton, GTK_WIDGET(this->popover));
            gtk_box_append(hbox, menuButton);
            gtk_menu_button_set_direction(GTK_MENU_BUTTON(menuButton), GTK_ARROW_UP);
        } else {
            GtkWidget* lbl = gtk_label_new(_("Layer"));
            gtk_widget_set_margin_start(lbl, 7);
            gtk_widget_set_margin_end(lbl, 7);
            gtk_box_append(hbox, lbl);
#if GTK_MAJOR_VERSION == 3
            gtk_widget_set_can_focus(menuButton, false);
            gtk_box_append(hbox, GTK_WIDGET(this->label));
#else
            gtk_menu_button_set_child(GTK_MENU_BUTTON(menuButton), GTK_WIDGET(this->label));
            gtk_menu_button_set_always_show_arrow(GTK_MENU_BUTTON(menuButton), true);
#endif
            gtk_box_append(hbox, menuButton);
            // TODO: fix orientation
            gtk_menu_button_set_direction(GTK_MENU_BUTTON(menuButton), horizontal ? GTK_ARROW_DOWN : GTK_ARROW_RIGHT);
        }
        gtk_menu_button_set_popover(GTK_MENU_BUTTON(menuButton), GTK_WIDGET(this->popover));

        LayerCtrlListener::registerListener(lc);

        // *this is destroyed once the widget (hence *popover) has been destroyed. No need to disconnect those signals
        g_signal_connect(popover, "show", xoj::util::wrap_for_g_callback_v<popoverShown>, this);
        g_signal_connect(popover, "hide", xoj::util::wrap_for_g_callback_v<popoverHidden>, this);

        updateSelectedLayer();

        return item;
    }

    static void popoverShown(GtkWidget*, InstanceData* data) {
        xoj_assert(!data->grid && data->showLayerItems.empty());
        data->setupLayersGrid();
    }
    static void popoverHidden(GtkWidget*, InstanceData* data) {
        if (data->grid) {
            data->showLayerItems.clear();
            gtk_box_remove(data->popoverBox, data->grid);
            data->grid = nullptr;
        }
    }

private:
    /// The height left for the list of layers when the popover has to fit in the window
    int getMaxListHeight() const {
        constexpr int MARGIN = 16;  // Shadow and arrow of the popover
        constexpr int MIN_HEIGHT = 80;
        GtkWidget* button = gtk_popover_get_relative_to(popover);
        GtkWidget* window = gtk_widget_get_toplevel(button);
        GtkWidget* content = GTK_IS_WINDOW(window) ? gtk_bin_get_child(GTK_BIN(window)) : nullptr;
        int y = 0;
        if (!content || !gtk_widget_translate_coordinates(button, content, 0, 0, nullptr, &y)) {
            return MIN_HEIGHT;
        }
        int space = gtk_widget_get_allocated_height(content);
        const GtkPositionType side = gtk_popover_get_position(popover);
        if (side == GTK_POS_TOP || side == GTK_POS_BOTTOM) {
            // The popover flips to the other side if there is more room
            space = std::max(y, space - y - gtk_widget_get_allocated_height(button));
        }
        int others = 0;
        gtk_widget_get_preferred_height(GTK_WIDGET(popover), nullptr, &others);
        return std::max(MIN_HEIGHT, space - others - MARGIN);
    }

    /// Puts the list of layers in a scrolled window that shows the current layer first
    /// @return floating ref
    GtkWidget* makeScrollable(GtkWidget* list) {
        GtkWidget* scrolled = gtk_scrolled_window_new(nullptr, nullptr);
        GtkScrolledWindow* sw = GTK_SCROLLED_WINDOW(scrolled);
        gtk_scrolled_window_set_policy(sw, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        // An overlay scroll bar would lie over the visibility check boxes
        gtk_scrolled_window_set_overlay_scrolling(sw, false);
        gtk_scrolled_window_set_propagate_natural_height(sw, true);
        gtk_scrolled_window_set_max_content_height(sw, getMaxListHeight());
        gtk_container_add(GTK_CONTAINER(scrolled), list);

        g_signal_connect(list, "size-allocate", G_CALLBACK(+[](GtkWidget* l, GtkAllocation* alloc, gpointer d) {
                             auto* self = static_cast<InstanceData*>(d);
                             g_signal_handlers_disconnect_by_data(l, d);
                             const auto count = static_cast<double>(self->lc->getLayerCount());
                             const double row = alloc->height / (count + 1);
                             const double top = (count - static_cast<double>(self->lc->getCurrentLayerId())) * row;
                             GtkWidget* parent = gtk_widget_get_ancestor(l, GTK_TYPE_SCROLLED_WINDOW);
                             GtkAdjustment* adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(parent));
                             gtk_adjustment_set_value(adj, top + row / 2 - gtk_adjustment_get_page_size(adj) / 2);
                         }),
                         this);
        gtk_widget_show_all(scrolled);
        return scrolled;
    }

    void setupLayersGrid() {
        auto [grid, entries, radioButtons] = createGrid(lc, popover);
        this->grid = makeScrollable(grid);
        gtk_box_append(this->popoverBox, this->grid);
        this->showLayerItems = std::move(entries);
        for (auto [btn, sig]: radioButtons) {
            g_signal_handler_unblock(btn, sig);
        }

        layerVisibilityChanged();
    }

    void rebuildLayerMenu() override {
        if (grid) {
            // Only rebuild if the popover is shown
            showLayerItems.clear();
            gtk_box_remove(popoverBox, grid);
            grid = nullptr;

            setupLayersGrid();
        }
        updateSelectedLayer();
    }

    void layerVisibilityChanged() override {
        PageRef page = lc->getCurrentPage();
        if (page) {
            Layer::Index n = 0;
            for (auto& e: showLayerItems) {
                g_signal_handler_block(e.checkButton, e.callbackHandler);
                gtk_check_button_set_active(GTK_CHECK_BUTTON(e.checkButton), page->isLayerVisible(n++));
                g_signal_handler_unblock(e.checkButton, e.callbackHandler);
            }
        }
    }

    void updateSelectedLayer() override { gtk_label_set_text(label, lc->getCurrentLayerName().c_str()); }

private:
    LayerController* lc;
    GtkLabel* label;
    GtkBox* popoverBox;
    GtkPopover* popover;
    GtkWidget* grid;  ///< Scrolled window with the list of layers, while the popover is shown

    std::vector<ShowLayerEntry> showLayerItems;  ///< Widgets for the layer menu. Index = 0 is for background.
};


ToolPageLayer::ToolPageLayer(std::string id, LayerController* lc, IconNameHelper iconNameHelper, bool chip):
        AbstractToolItem(std::move(id), Category::NAVIGATION),
        lc(lc),
        iconName(iconNameHelper.iconName("combo-layer")),
        chip(chip) {}

ToolPageLayer::~ToolPageLayer() = default;

auto ToolPageLayer::getToolDisplayName() const -> std::string { return _("Layer Combo"); }

auto ToolPageLayer::getNewToolIcon() const -> GtkWidget* {
    return gtk_image_new_from_icon_name(this->iconName.c_str(), GTK_ICON_SIZE_SMALL_TOOLBAR);
}

auto ToolPageLayer::createItem(bool horizontal) -> xoj::util::WidgetSPtr {
    auto data = std::make_unique<InstanceData>(lc);
    auto item = data->makeWidget(horizontal, chip);

    // Destroy *data if the widget is destroyed
    g_object_weak_ref(
            G_OBJECT(item.get()), +[](gpointer d, GObject*) { delete static_cast<InstanceData*>(d); }, data.release());

    return item;
}
