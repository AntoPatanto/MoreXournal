/*
 * Xournal++
 *
 * Latex settings panel
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>

#include <gio/gio.h>  // for GCancellable, GSubprocess
#include <gtk/gtk.h>  // for GtkToggleButton, GtkFileChooser, GtkWidget

#include "gui/Builder.h"
#include "util/raii/GObjectSPtr.h"

#include "filesystem.h"

class GladeSearchpath;
class LatexSettings;

class LatexSettingsPanel {
public:
    explicit LatexSettingsPanel(GladeSearchpath*);
    ~LatexSettingsPanel();
    LatexSettingsPanel(const LatexSettingsPanel&) = delete;
    LatexSettingsPanel& operator=(const LatexSettingsPanel&) = delete;
    LatexSettingsPanel(const LatexSettingsPanel&&) = delete;
    LatexSettingsPanel& operator=(const LatexSettingsPanel&&) = delete;

    void load(const LatexSettings& settings);
    void save(LatexSettings& settings);

    inline GtkWidget* getPanel() const { return panel; }
    GtkWidget* getRowWidget(const char* id);
    bool isTesting() const { return activeTest != nullptr; }

private:
    struct TestRunState;

    void checkDeps();
    void cancelPendingTest();
    static void onCheckDepsFinished(GObject* sourceObj, GAsyncResult* res, gpointer userData);

    /**
     * @brief Update whether options accept input ("grayed-out" or not)
     *    based on the current panel state.
     */
    void updateWidgetSensitivity();

    void setTemplateFile(fs::path p);

    Builder builder;
    GtkWidget* panel;

    GtkSwitch* cbAutoDepCheck;
    GtkWidget* sourceViewThemeSelector;
    GtkSwitch* cbUseSystemFont;

    GtkButton* templateFileButton;
    fs::path latexTemplateFile;

    std::shared_ptr<TestRunState> activeTest;
    xoj::util::GObjectSPtr<GCancellable> testCancellable;
    xoj::util::GObjectSPtr<GSubprocess> testProcess;
};
