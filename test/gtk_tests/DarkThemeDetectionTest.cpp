/*
 * MoreXournal
 *
 * Tests for the detection of dark GTK themes from their colors.
 *
 * @license GNU GPLv2 or later
 */

#include <gtk/gtk.h>

#include "dialog/GtkTest.h"
#include "gui/ChromeUtil.h"

class DarkThemeDetectionTest: public GtkTest {
    void runTest(GtkApplication*) override {
        auto isDark = [](const char* css) {
            GtkWidget* label = gtk_label_new(nullptr);
            g_object_ref_sink(label);
            GtkStyleContext* ctx = gtk_widget_get_style_context(label);
            GtkCssProvider* provider = gtk_css_provider_new();
            gtk_css_provider_load_from_data(provider, css, -1, nullptr);
            gtk_style_context_add_provider(ctx, GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_USER);
            const bool dark = xoj::chrome::hasDarkThemeColors(ctx);
            g_object_unref(provider);
            g_object_unref(label);
            return dark;
        };
        // Mint-Y-Dark-Aqua and HighContrastInverse
        EXPECT_TRUE(isDark("@define-color theme_bg_color #2e2e33; @define-color theme_fg_color #dadada;"));
        EXPECT_TRUE(isDark("@define-color theme_bg_color #000000; @define-color theme_fg_color #ffffff;"));
        // Light, and a medium grey background with dark text
        EXPECT_FALSE(isDark("@define-color theme_bg_color #f6f5f4; @define-color theme_fg_color #2e3436;"));
        EXPECT_FALSE(isDark("@define-color theme_bg_color #a0a0a0; @define-color theme_fg_color #101010;"));
    }
};

TEST_F(DarkThemeDetectionTest, usesThemeColors) {}
