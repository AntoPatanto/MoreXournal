/*
 * MoreXournal
 *
 * Tests of the smaller dialogs, the menus and the sidebar
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <functional>
#include <locale>
#include <memory>
#include <string>
#include <vector>

#include <cairo.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/LatexController.h"
#include "control/settings/LatexSettings.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/dialog/IntEdLatexDialog.h"
#include "gui/dialog/LinkDialog.h"
#include "gui/dialog/SettingsDialogPaletteTab.h"
#include "gui/menus/menubar/RecentDocumentsSubmenu.h"
#include "gui/sidebar/indextree/SidebarIndexPage.h"
#include "gui/toolbarMenubar/FontButton.h"
#include "model/Document.h"
#include "util/PathUtil.h"
#include "util/gtk4_helper.h"
#include "util/raii/GObjectSPtr.h"

#include "GtkTest.h"
#include "config-test.h"

using xoj::util::GObjectSPtr;

namespace {
void forEachWidget(GtkWidget* root, const std::function<void(GtkWidget*)>& f) {
    f(root);
    if (GTK_IS_CONTAINER(root)) {
        GList* children = gtk_container_get_children(GTK_CONTAINER(root));
        for (GList* l = children; l; l = l->next) {
            forEachWidget(GTK_WIDGET(l->data), f);
        }
        g_list_free(children);
    }
}

/// What the user can read
std::vector<std::string> getLabels(GtkWidget* root) {
    std::vector<std::string> res;
    forEachWidget(root, [&](GtkWidget* w) {
        if (GTK_IS_LABEL(w)) {
            res.emplace_back(gtk_label_get_text(GTK_LABEL(w)));
        }
    });
    return res;
}

GtkWidget* findByName(GtkWidget* root, const char* name) {
    GtkWidget* res = nullptr;
    forEachWidget(root, [&](GtkWidget* w) {
        if (g_strcmp0(gtk_buildable_get_name(GTK_BUILDABLE(w)), name) == 0 ||
            g_strcmp0(gtk_widget_get_name(w), name) == 0) {
            res = w;
        }
    });
    return res;
}

struct CommaPunct: std::numpunct<char> {
    char do_decimal_point() const override { return ','; }
};
}  // namespace

class DialogsTest: public GtkTest {
protected:
    void runTest(GtkApplication* app) override {
        glade.addSearchDirectory(GET_UI_FOLDER);
        Control control(G_APPLICATION(app), &glade);
        body(app, control);
    }
    virtual void body(GtkApplication* app, Control& control) = 0;
    GladeSearchpath glade;
};

#define DIALOGS_TEST(NAME)                                         \
    class DialogsTest_##NAME: public DialogsTest {                 \
        void body(GtkApplication* app, Control& control) override; \
    };                                                             \
    TEST_F(DialogsTest_##NAME, run) {}                             \
    void DialogsTest_##NAME::body(GtkApplication* app, Control& control)

DIALOGS_TEST(customLinkIsSavedAsTyped) {
    std::string url;
    LinkDialog dlg(&control, [&](LinkDialog* d) { url = d->getURL(); }, []() {});
    auto* combo = GTK_COMBO_BOX_TEXT(findByName(GTK_WIDGET(dlg.getWindow()), "cbLinkPrefix"));
    auto* entry = GTK_EDITABLE(findByName(GTK_WIDGET(dlg.getWindow()), "inpLinkEditURL"));
    ASSERT_TRUE(combo && entry);

    // As in the Italian translation
    GtkTreeModel* model = gtk_combo_box_get_model(GTK_COMBO_BOX(combo));
    ASSERT_TRUE(gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), "0"));
    GtkTreeIter iter;
    ASSERT_TRUE(gtk_combo_box_get_active_iter(GTK_COMBO_BOX(combo), &iter));
    gtk_list_store_set(GTK_LIST_STORE(model), &iter, gtk_combo_box_get_entry_text_column(GTK_COMBO_BOX(combo)),
                       "<personalizzato>", -1);

    gtk_editable_set_text(entry, "ftp://example.com");
    dlg.okButtonPressed();
    EXPECT_EQ(url, "ftp://example.com");

    for (const char* full: {"http://a.b", "https://a.b", "mailto:a@b.c", "file:///a", "obsidian://a"}) {
        dlg.preset(XojFont("Sans 12"), "text", full);
        dlg.okButtonPressed();
        EXPECT_EQ(url, full);
    }
}

DIALOGS_TEST(paletteTabShowsSpecialCharacters) {
    const auto dir = Util::getTmpDirSubfolder("palettes & <co>");
    std::ofstream(dir / "Black & White.gpl") << "GIMP Palette\nName: Black & White <1>\n#\n\n0 0 0 Black\n";
    std::ofstream(dir / "Broken & Co.gpl") << "GIMP Palette\nName: Broken\n#\nno & color <here>\n";
    std::ofstream(dir / "Latin1.gpl") << "GIMP Palette\nName: Caf\xe9\n#\n0 0 0 Black\n";

    SettingsDialogPaletteTab tab(&glade, {dir});
    tab.renderPaletteTab(dir / "Black & White.gpl");
    // With broken markup, a label shows its raw text
    forEachWidget(tab.getPanel(), [](GtkWidget* w) {
        if (GTK_IS_LABEL(w) && gtk_label_get_use_markup(GTK_LABEL(w))) {
            const std::string markup = gtk_label_get_label(GTK_LABEL(w));
            if (markup.find("<a href") != std::string::npos) {
                return;  // GtkLabel understands links, but Pango does not
            }
            EXPECT_TRUE(pango_parse_markup(markup.c_str(), -1, 0, nullptr, nullptr, nullptr, nullptr)) << markup;
        }
    });

    const auto labels = getLabels(tab.getPanel());
    auto count = [&](const std::string& part) {
        return std::count_if(labels.begin(), labels.end(),
                             [&](const std::string& l) { return l.find(part) != std::string::npos; });
    };
    EXPECT_EQ(count("Black & White <1>"), 1);
    EXPECT_EQ(count("Black & White.gpl"), 1);
    EXPECT_EQ(count("Broken & Co.gpl"), 1);
    EXPECT_EQ(count("Caf"), 1);
    EXPECT_EQ(std::count(labels.begin(), labels.end(), ""), 0);
}

DIALOGS_TEST(fontButtonShowsSpecialCharacters) {
    GObjectSPtr<GSimpleAction> action(
            g_simple_action_new_stateful("font", nullptr, g_variant_new_string("B&H \"Lucida\" <1> 12")),
            xoj::util::adopt);
    GObjectSPtr<GtkWidget> btn(FontButton::makeButton(G_ACTION(action.get())), xoj::util::adopt);
    EXPECT_EQ(getLabels(btn.get()).at(0), "B&H \"Lucida\" <1>");
}

DIALOGS_TEST(latexEditorFontWithDecimalComma) {
    auto& settings = control.getSettings()->latexSettings;
    settings.useCustomEditorFont = true;
    settings.editorFont = XojFont("Monospace 20.5");

    const auto previous = std::locale::global(std::locale(std::locale(), new CommaPunct));
    IntEdLatexDialog dlg(&glade, std::make_unique<LatexController>(&control));
    std::locale::global(previous);

    GtkWidget* texBox = findByName(GTK_WIDGET(dlg.getWindow()), "texBox");
    ASSERT_TRUE(texBox);
    PangoFontDescription* font = nullptr;
    gtk_style_context_get(gtk_widget_get_style_context(texBox), GTK_STATE_FLAG_NORMAL, GTK_STYLE_PROPERTY_FONT, &font,
                          nullptr);
    EXPECT_STREQ(pango_font_description_get_family(font), "Monospace");
    EXPECT_NEAR(pango_font_description_get_size(font) / static_cast<double>(PANGO_SCALE), 20.5, 0.1);
    pango_font_description_free(font);
}

DIALOGS_TEST(recentFilesWithStaleIndex) {
    GtkWidget* win = gtk_application_window_new(app);
    {
        RecentDocumentsSubmenu menu(&control, GTK_APPLICATION_WINDOW(win));
        for (const char* name: {"open-file-at", "remove-file-at"}) {
            GAction* action = g_action_map_lookup_action(G_ACTION_MAP(win), name);
            ASSERT_TRUE(action);
            g_action_activate(action, g_variant_new_uint64(0));  // must not crash: the list is empty
            g_action_activate(action, g_variant_new_uint64(1000));
            menu.setDisabled(true);
            EXPECT_FALSE(g_action_get_enabled(action)) << name;
            menu.setDisabled(false);
            EXPECT_TRUE(g_action_get_enabled(action)) << name;
        }
    }
    gtk_widget_destroy(win);
}

DIALOGS_TEST(searchInTableOfContents) {
    SidebarIndexPage page(&control);
    GtkWidget* tree = nullptr;
    forEachWidget(page.getWidget(), [&](GtkWidget* w) {
        if (GTK_IS_TREE_VIEW(w)) {
            tree = w;
        }
    });
    ASSERT_TRUE(tree);
    auto search = gtk_tree_view_get_search_equal_func(GTK_TREE_VIEW(tree));

    static_assert(DOCUMENT_LINKS_COLUMN_NAME == 0);
    GObjectSPtr<GtkListStore> store(gtk_list_store_new(1, G_TYPE_STRING), xoj::util::adopt);
    auto matches = [&](const char* title, const char* key) {
        GtkTreeIter iter;
        gtk_list_store_append(store.get(), &iter);
        gtk_list_store_set(store.get(), &iter, 0, title, -1);
        // Like strcmp(), it returns false upon a match
        return !search(GTK_TREE_MODEL(store.get()), 0, key, &iter, &page);
    };
    EXPECT_TRUE(matches("Second Chapter", "sec"));
    EXPECT_TRUE(matches("Second Chapter", "CHAP"));
    EXPECT_FALSE(matches("Second Chapter", "apter"));
    EXPECT_TRUE(matches("Appendix B", "b"));
    EXPECT_FALSE(matches("", "b"));
    EXPECT_FALSE(matches("\xff\xfe", "b"));
}

DIALOGS_TEST(shortcutFolderOfFileChooser) {
    const auto dir = Util::getTmpDirSubfolder("short cut");
    GtkWidget* chooser = gtk_file_chooser_widget_new(GTK_FILE_CHOOSER_ACTION_OPEN);
    g_object_ref_sink(chooser);
    GError* err = nullptr;
    EXPECT_TRUE(gtk_file_chooser_add_shortcut_folder(GTK_FILE_CHOOSER(chooser), Util::toGFile(dir).get(), &err));
    EXPECT_EQ(err, nullptr);
    GSList* list = gtk_file_chooser_list_shortcut_folders(GTK_FILE_CHOOSER(chooser));
    ASSERT_EQ(g_slist_length(list), 1);
    EXPECT_EQ(Util::fromGFilename(static_cast<const char*>(list->data)), dir);
    g_slist_free_full(list, g_free);
    g_object_unref(chooser);
}

DIALOGS_TEST(drawFuncLetsOtherHandlersRun) {
    GtkWidget* area = gtk_drawing_area_new();
    g_object_ref_sink(area);
    int drawn = 0;
    gtk_drawing_area_set_draw_func(
            GTK_DRAWING_AREA(area),
            [](GtkDrawingArea*, cairo_t*, int, int, gpointer drawn) { ++*static_cast<int*>(drawn); }, &drawn, nullptr);

    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    cairo_t* cr = cairo_create(surface);
    gboolean handled = TRUE;
    g_signal_emit_by_name(area, "draw", cr, &handled);
    EXPECT_EQ(drawn, 1);
    EXPECT_FALSE(handled);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    g_object_unref(area);
}
