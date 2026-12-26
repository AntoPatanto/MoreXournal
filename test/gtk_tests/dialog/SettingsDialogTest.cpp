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

#include <cstring>
#include <string>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/actions/ActionDatabase.h"
#include "control/settings/ButtonConfig.h"
#include "control/settings/Settings.h"
#include "control/shaperecognizer/ShapeSensitivityLogic.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "gui/dialog/ButtonConfigGui.h"
#include "gui/dialog/DeviceClassConfigGui.h"
#include "gui/dialog/SettingsDialog.h"
#include "gui/dialog/ShapeSettingsPanel.h"
#include "model/XojPage.h"
#include "util/PathUtil.h"
#include "util/XojMsgBox.h"

#include "GtkTest.h"
#include "config-features.h"
#include "config-test.h"
#include "filesystem.h"

namespace {
auto makeGladeSearchpath() -> GladeSearchpath {
    GladeSearchpath gladeSearchPath{};
    gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
    gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
    return gladeSearchPath;
}

auto findWidgetByName(GtkWidget* root, const char* targetName) -> GtkWidget* {
    if (!root) {
        return nullptr;
    }
    const char* name = gtk_widget_get_name(root);
    if (name && std::strcmp(name, targetName) == 0) {
        return root;
    }
    GtkWidget* found = nullptr;
    if (GTK_IS_CONTAINER(root)) {
        struct SearchCtx {
            const char* target;
            GtkWidget* result;
        } ctx{targetName, nullptr};
        gtk_container_forall(
                GTK_CONTAINER(root),
                +[](GtkWidget* child, gpointer data) {
                    auto* c = static_cast<SearchCtx*>(data);
                    if (!c->result) {
                        c->result = findWidgetByName(child, c->target);
                    }
                },
                &ctx);
        found = ctx.result;
    }
    return found;
}

void sendWheelScroll(GtkWidget* widget, GdkScrollDirection dir) {
    GdkEvent* event = gdk_event_new(GDK_SCROLL);
    event->scroll.direction = dir;
    event->scroll.delta_x = 0.0;
    event->scroll.delta_y = (dir == GDK_SCROLL_UP) ? -1.0 : 1.0;
    gboolean handled = FALSE;
    g_signal_emit_by_name(widget, "scroll-event", event, &handled);
    gdk_event_free(event);
}

struct ScopedTempFile {
    fs::path path;
    explicit ScopedTempFile(const char* name): path(fs::temp_directory_path() / name) {
        std::error_code ec;
        fs::remove(path, ec);
    }
    ~ScopedTempFile() {
        std::error_code ec;
        fs::remove(path, ec);
    }
};
}  // namespace

class ButtonConfigUnpluggedDeviceTest: public GtkTest {
protected:
    void runTest(GtkApplication* app) override {
        ScopedTempFile tmp{"morexournal-gtk-test-unplugged-device.xml"};
        Settings settings(tmp.path);
        settings.getButtonConfig(BUTTON_TOUCH)->device = "Wacom HID 1234 Finger";

        GladeSearchpath gladeSearchPath = makeGladeSearchpath();
        GtkWidget* win = gtk_application_window_new(app);
        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_container_add(GTK_CONTAINER(win), box);

        ButtonConfigGui gui(&gladeSearchPath, GTK_BOX(box), &settings, BUTTON_TOUCH, true);
        gui.saveSettings();

        EXPECT_EQ(settings.getButtonConfig(BUTTON_TOUCH)->device, "Wacom HID 1234 Finger");
        gtk_widget_destroy(win);
    }
};
TEST_F(ButtonConfigUnpluggedDeviceTest, savingPreservesUnpluggedTouchscreenDevice) {}

class DeviceClassEmptyNameTest: public GtkTest {
protected:
    void runTest(GtkApplication* app) override {
        ScopedTempFile tmp{"morexournal-gtk-test-empty-device-class.xml"};
        Settings settings(tmp.path);

        GladeSearchpath gladeSearchPath = makeGladeSearchpath();
        GtkWidget* win = gtk_application_window_new(app);
        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_container_add(GTK_CONTAINER(win), box);

        DeviceClassConfigGui gui(&gladeSearchPath, GTK_BOX(box), &settings, false);
        gui.saveSettings();

        EXPECT_TRUE(settings.getKnownInputDevices().empty());
        gtk_widget_destroy(win);
    }
};
TEST_F(DeviceClassEmptyNameTest, savingUntouchedDeviceClassDoesNotStoreNamelessDevice) {}

class ShapeSettingsRestoreThresholdsTest: public GtkTest {
protected:
    void runTest(GtkApplication* app) override {
        ScopedTempFile tmp{"morexournal-gtk-test-shape-restore.xml"};
        Settings settings(tmp.path);
        settings.transactionStart();
        settings.setHoldToShapeEnabled(false);
        settings.setHoldToShapeDelay(700);
        settings.setHoldToShapeTolerancePx(14.0);
        settings.setStrokeRecognizerMinSize(60.0);
        settings.setShapeSensitivity(80);
        ShapeRecognizerParams custom;
        custom.lineMaxDet = 0.04;
        settings.setShapeRecognizerParams(custom);
        settings.transactionEnd();

        GtkWidget* win = gtk_application_window_new(app);
        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_container_add(GTK_CONTAINER(win), box);
        ShapeSettingsPanel panel([]() { return 1.0; });
        gtk_box_pack_start(GTK_BOX(box), panel.getPanel(), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), panel.getAdvancedCard(), FALSE, FALSE, 0);
        panel.load(settings);
        panel.setHoldControlsSensitive(false);

        GtkWidget* restoreBtn = findWidgetByName(panel.getAdvancedCard(), "btnRestoreShapeDefaults");
        ASSERT_NE(restoreBtn, nullptr);
        gtk_button_clicked(GTK_BUTTON(restoreBtn));

        ScopedTempFile outTmp{"morexournal-gtk-test-shape-restore-out.xml"};
        Settings saved(outTmp.path);
        saved.transactionStart();
        panel.save(saved);
        saved.transactionEnd();

        EXPECT_EQ(saved.getShapeSensitivity(), xoj::shapes::SHAPE_SENSITIVITY_DEFAULT);
        EXPECT_EQ(saved.getShapeRecognizerParams(), ShapeRecognizerParams{});
        // Hold-to-shape and minimum stroke size controls must remain untouched
        EXPECT_EQ(saved.getHoldToShapeDelay(), 700);
        EXPECT_DOUBLE_EQ(saved.getHoldToShapeTolerancePx(), 14.0);
        EXPECT_DOUBLE_EQ(saved.getStrokeRecognizerMinSize(), 60.0);

        gtk_widget_destroy(win);
    }
};
TEST_F(ShapeSettingsRestoreThresholdsTest, restoreDefaultThresholdsKeepsHoldAndMinSizeControls) {}

class SettingsDialogBehaviorTest: public GtkTest {
protected:
    void runTest(GtkApplication* app) override {
        GladeSearchpath gladeSearchPath = makeGladeSearchpath();
        Control control(G_APPLICATION(app), &gladeSearchPath);
        MainWindow window(&gladeSearchPath, &control, app);
        control.initWindow(&window, true);
        window.populate(&gladeSearchPath);

        Settings* settings = control.getSettings();
        settings->transactionStart();
        settings->setShowPairedPages(true);
        settings->setPairsOffset(1);
#ifdef ENABLE_AUDIO
        const fs::path unavailableAudioDir =
                fs::temp_directory_path() / "morexournal-nonexistent-usb-drive" / "audio-notes";
        settings->setAudioFolder(unavailableAudioDir);
#endif
        settings->transactionEnd();

        // Test SETT-6 (wheel scroll does not change spin/combo/scale) and SETT-7 (unavailable audio folder kept)
        {
            bool callbackRan = false;
            SettingsDialog dlg(&gladeSearchPath, settings, &control,
                               std::vector<fs::path>{Util::getBuiltInPaletteDirectoryPath()},
                               [&callbackRan]() { callbackRan = true; });
            GtkWidget* dlgRoot = GTK_WIDGET(dlg.getWindow());

            GtkWidget* spin = findWidgetByName(dlgRoot, "spSnapGridTolerance");
            GtkWidget* combo = findWidgetByName(dlgRoot, "cbSidebarPageNumberStyle");
            GtkWidget* scale = findWidgetByName(dlgRoot, "scaleMinimumPressure");
            ASSERT_NE(spin, nullptr);
            ASSERT_NE(combo, nullptr);
            ASSERT_NE(scale, nullptr);
            GtkWidget* shapeScale = findWidgetByName(dlgRoot, "scaleShapeSensitivity");
            ASSERT_NE(shapeScale, nullptr);

            const double spinBefore = gtk_spin_button_get_value(GTK_SPIN_BUTTON(spin));
            const int comboBefore = gtk_combo_box_get_active(GTK_COMBO_BOX(combo));
            const double scaleBefore = gtk_range_get_value(GTK_RANGE(scale));
            const double shapeScaleBefore = gtk_range_get_value(GTK_RANGE(shapeScale));

            sendWheelScroll(spin, GDK_SCROLL_UP);
            sendWheelScroll(combo, GDK_SCROLL_DOWN);
            sendWheelScroll(scale, GDK_SCROLL_UP);
            sendWheelScroll(shapeScale, GDK_SCROLL_UP);

            EXPECT_DOUBLE_EQ(gtk_spin_button_get_value(GTK_SPIN_BUTTON(spin)), spinBefore);
            EXPECT_EQ(gtk_combo_box_get_active(GTK_COMBO_BOX(combo)), comboBefore);
            EXPECT_DOUBLE_EQ(gtk_range_get_value(GTK_RANGE(scale)), scaleBefore);
            EXPECT_DOUBLE_EQ(gtk_range_get_value(GTK_RANGE(shapeScale)), shapeScaleBefore);

            // Change pairsOffset to 2 and save via btOk
            GtkWidget* pairsSpin = findWidgetByName(dlgRoot, "spPairsOffset");
            ASSERT_NE(pairsSpin, nullptr);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(pairsSpin), 2.0);

            GtkWidget* okBtn = gtk_window_get_default_widget(GTK_WINDOW(dlgRoot));
            ASSERT_NE(okBtn, nullptr);
            gtk_button_clicked(GTK_BUTTON(okBtn));
            EXPECT_TRUE(callbackRan);
        }

#ifdef ENABLE_AUDIO
        EXPECT_EQ(settings->getAudioFolder(), unavailableAudioDir);
#endif
        EXPECT_EQ(settings->getPairsOffset(), 2);

        // Test SETT-8: Control::showSettings() callback updates Action::PAIRED_PAGES_OFFSET immediately
        settings->setPairsOffset(1);
        control.getActionDatabase()->setActionState(Action::PAIRED_PAGES_OFFSET, 1);
        control.showSettings();

        GtkWidget* prefsWin = nullptr;
        GList* toplevels = gtk_window_list_toplevels();
        for (GList* it = toplevels; it != nullptr; it = it->next) {
            auto* w = GTK_WIDGET(it->data);
            if (w != GTK_WIDGET(window.getWindow()) && findWidgetByName(w, "spPairsOffset")) {
                prefsWin = w;
                break;
            }
        }
        g_list_free(toplevels);
        ASSERT_NE(prefsWin, nullptr);

        GtkWidget* pairsSpin = findWidgetByName(prefsWin, "spPairsOffset");
        GtkWidget* okBtn = gtk_window_get_default_widget(GTK_WINDOW(prefsWin));
        ASSERT_NE(pairsSpin, nullptr);
        ASSERT_NE(okBtn, nullptr);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(pairsSpin), 3.0);
        gtk_button_clicked(GTK_BUTTON(okBtn));

        EXPECT_EQ(settings->getPairsOffset(), 3);
        auto action = control.getActionDatabase()->getAction(Action::PAIRED_PAGES_OFFSET);
        GVariant* state = g_action_get_state(G_ACTION(action.get()));
        ASSERT_NE(state, nullptr);
        EXPECT_EQ(g_variant_get_int32(state), 3);
        g_variant_unref(state);
        XojMsgBox::setDefaultWindow(nullptr);
    }
};
TEST_F(SettingsDialogBehaviorTest, wheelScrollAudioFolderAndPairsOffsetWork) {}
