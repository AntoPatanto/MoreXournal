/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <array>
#include <fstream>
#include <memory>
#include <string>

#include <glib.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/settings/LatexSettings.h"
#include "gui/GladeSearchpath.h"
#include "gui/dialog/LatexSettingsPanel.h"

#include "GtkTest.h"
#include "config-features.h"
#include "config-test.h"
#include "filesystem.h"

#ifdef ENABLE_GTK_SOURCEVIEW
#include <gtksourceview/gtksource.h>

namespace {
void useDefaultStyleSchemeSearchPath(GtkSourceStyleSchemeManager* manager) {
    gtk_source_style_scheme_manager_set_search_path(manager, nullptr);
    gtk_source_style_scheme_manager_force_rescan(manager);
}

auto makeGladeSearchpath() -> GladeSearchpath {
    GladeSearchpath gladeSearchPath{};
    gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
    return gladeSearchPath;
}
}  // namespace

class MissingLatexStyleTest: public GtkTest {
protected:
    void runTest(GtkApplication* app) override {
        GtkSourceStyleSchemeManager* manager = gtk_source_style_scheme_manager_get_default();
        const auto emptyDir = fs::temp_directory_path() / "xournalpp-empty-gtksourceview-styles";
        fs::create_directories(emptyDir);
        std::string emptyDirString = emptyDir.string();
        std::array<gchar*, 2> searchPath{emptyDirString.data(), nullptr};
        gtk_source_style_scheme_manager_set_search_path(manager, searchPath.data());
        gtk_source_style_scheme_manager_force_rescan(manager);

        EXPECT_EQ(gtk_source_style_scheme_manager_get_scheme(manager, "classic"), nullptr);

        GladeSearchpath gladeSearchPath = makeGladeSearchpath();
        LatexSettings settings;
        settings.sourceViewThemeId = "unavailable-style";

        LatexSettingsPanel panel(&gladeSearchPath);
        panel.load(settings);
        panel.save(settings);

        EXPECT_EQ(settings.sourceViewThemeId, "unavailable-style");

        useDefaultStyleSchemeSearchPath(manager);
    }
};
TEST_F(MissingLatexStyleTest, savingWithoutAvailableStylePreservesConfiguredStyle) {}

class ValidLatexStyleTest: public GtkTest {
protected:
    void runTest(GtkApplication* app) override {
        GtkSourceStyleSchemeManager* manager = gtk_source_style_scheme_manager_get_default();
        useDefaultStyleSchemeSearchPath(manager);

        GladeSearchpath gladeSearchPath = makeGladeSearchpath();
        LatexSettings settings;
        settings.sourceViewThemeId = "cobalt";

        LatexSettingsPanel panel(&gladeSearchPath);
        panel.load(settings);

        LatexSettings savedSettings;
        panel.save(savedSettings);

        EXPECT_EQ(savedSettings.sourceViewThemeId, "cobalt");
    }
};
TEST_F(ValidLatexStyleTest, savingValidStyleSelectionPreservesSelectedStyle) {}
#endif

#ifndef _WIN32
class LatexCheckDepsLargeOutputTest: public GtkTest {
protected:
    void runTest(GtkApplication* app) override {
        const fs::path tmplPath = fs::temp_directory_path() / "morexournal-test-latex-large-output.tex";
        {
            std::ofstream out(tmplPath, std::ios::binary);
            out << "%%XPP_TOOL_INPUT%%\n";
        }

        GladeSearchpath gladeSearchPath{};
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);

        LatexSettings settings;
        settings.globalTemplatePath = tmplPath;
        settings.defaultText = "x^2";
        settings.genCmd = "sh -c \"head -c 100000 /dev/zero | tr '\\0' 'a'\"";

        {
            GtkWidget* win = gtk_application_window_new(app);
            LatexSettingsPanel panel(&gladeSearchPath);
            gtk_container_add(GTK_CONTAINER(win), panel.getPanel());
            panel.load(settings);

            GtkWidget* testBtn = panel.getRowWidget("latexSettingsTestBtn");
            ASSERT_NE(testBtn, nullptr);
            gtk_button_clicked(GTK_BUTTON(testBtn));
            EXPECT_TRUE(panel.isTesting());

            const gint64 deadline = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
            while (panel.isTesting() && g_get_monotonic_time() < deadline) {
                while (g_main_context_iteration(nullptr, FALSE)) {}
                g_usleep(10000);
            }
            EXPECT_FALSE(panel.isTesting());
            EXPECT_TRUE(gtk_widget_get_sensitive(testBtn));

            // Close any message box created by the test so GtkApplication exits cleanly
            GList* toplevels = gtk_window_list_toplevels();
            for (GList* it = toplevels; it != nullptr; it = it->next) {
                if (GTK_WIDGET(it->data) != win) {
                    gtk_widget_destroy(GTK_WIDGET(it->data));
                }
            }
            g_list_free(toplevels);
            gtk_widget_destroy(win);
        }

        // Also verify destroying the panel mid-test cancels cleanly without crashing
        {
            LatexSettings slow = settings;
            slow.genCmd = "sh -c \"sleep 10\"";
            auto panel = std::make_unique<LatexSettingsPanel>(&gladeSearchPath);
            panel->load(slow);
            gtk_button_clicked(GTK_BUTTON(panel->getRowWidget("latexSettingsTestBtn")));
            EXPECT_TRUE(panel->isTesting());
            panel.reset();
            for (int i = 0; i < 10; ++i) {
                while (g_main_context_iteration(nullptr, FALSE)) {}
                g_usleep(10000);
            }
        }

        std::error_code ec;
        fs::remove(tmplPath, ec);
    }
};
TEST_F(LatexCheckDepsLargeOutputTest, testConfigurationDoesNotFreezeOnLargeOutputOrCancel) {}
#endif
