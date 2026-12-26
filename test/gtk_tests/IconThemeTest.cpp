#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "util/PathUtil.h"
#include "util/raii/GObjectSPtr.h"

#include "config-test.h"
#include "filesystem.h"

// MainWindow puts these folders before the ones of the system. The first index.theme of "hicolor" is then the only one
// that counts, and GTK aborts if it finds neither the icon of a switch nor "image-missing".
TEST(IconTheme, theIconsOfGtkAreFound) {
    ASSERT_TRUE(gtk_init_check(nullptr, nullptr));
    for (const char* folder:
         {"iconsColor-dark", "iconsColor-light", "iconsLucide-dark", "iconsLucide-light", "iconsMore"}) {
        const auto path = Util::toGFilename(fs::path(GET_UI_FOLDER) / folder);
        const char* paths[] = {path.c_str()};
        const xoj::util::GObjectSPtr<GtkIconTheme> theme(gtk_icon_theme_new(), xoj::util::adopt);
        gtk_icon_theme_set_search_path(theme.get(), paths, 1);
        gtk_icon_theme_set_custom_theme(theme.get(), "hicolor");  // No other theme helps out
        for (const char* icon: {"image-missing", "switch-on-symbolic", "switch-off-symbolic", "caps-lock-symbolic"}) {
            EXPECT_TRUE(gtk_icon_theme_has_icon(theme.get(), icon)) << folder << ": " << icon;
            const xoj::util::GObjectSPtr<GtkIconInfo> info(
                    gtk_icon_theme_lookup_icon(theme.get(), icon, 16, static_cast<GtkIconLookupFlags>(0)),
                    xoj::util::adopt);
            EXPECT_NE(info.get(), nullptr) << folder << ": " << icon;
        }
    }
}
