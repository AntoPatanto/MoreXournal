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
#include <fstream>
#include <iterator>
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

/// The window of the test, and another window that is only its Settings object, use the same settings file
class SettingsDialogTwoWindowsTest: public GtkTest {
protected:
    static auto findPreferences() -> GtkWidget* {
        GtkWidget* found = nullptr;
        GList* toplevels = gtk_window_list_toplevels();
        for (GList* it = toplevels; it != nullptr; it = it->next) {
            if (findWidgetByName(GTK_WIDGET(it->data), "spPairsOffset")) {
                found = GTK_WIDGET(it->data);
            }
        }
        g_list_free(toplevels);
        return found;
    }

    static void waitUntilClosed() {
        const auto end = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
        while (findPreferences() && g_get_monotonic_time() < end) {
            if (!g_main_context_iteration(nullptr, FALSE)) {
                g_usleep(1000);
            }
        }
        ASSERT_EQ(findPreferences(), nullptr);
    }

    static void confirm(GtkWidget* prefs) {
        gtk_button_clicked(GTK_BUTTON(gtk_window_get_default_widget(GTK_WINDOW(prefs))));
        waitUntilClosed();
    }

    static void cancel(GtkWidget* prefs) {
        gtk_window_close(GTK_WINDOW(prefs));  // what the Cancel button does
        waitUntilClosed();
    }

    static auto readBytes(const fs::path& p) -> std::string {
        std::ifstream in(p, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    static void writeBytes(const fs::path& p, const std::string& bytes) { std::ofstream(p, std::ios::binary) << bytes; }

    static auto pairs(GtkWidget* prefs) -> GtkSpinButton* {
        return GTK_SPIN_BUTTON(findWidgetByName(prefs, "spPairsOffset"));
    }

    void runTest(GtkApplication* app) override {
        GladeSearchpath gladeSearchPath = makeGladeSearchpath();
        Control control(G_APPLICATION(app), &gladeSearchPath);
        MainWindow window(&gladeSearchPath, &control, app);
        control.initWindow(&window, true);
        window.populate(&gladeSearchPath);

        Settings* settings = control.getSettings();
        const fs::path file = settings->getSettingsFile();
        settings->transactionStart();
        settings->setPairsOffset(1);
        settings->setBorderColor(Color(0xff112233U));
        settings->setMainWndSize(810, 610);
        settings->setSnapGrid(true);
        settings->getButtonConfig(BUTTON_TOUCH)->device = "";
        settings->transactionEnd();
        const std::string originalBytes = readBytes(file);

        Settings other(file);
        ASSERT_TRUE(other.load());
        other.transactionStart();
        other.setPairsOffset(5);
        other.setBorderColor(Color(0xff445566U));
        other.setPreferredLocale("");
        other.setDeviceClassForDevice("Other Touch", GDK_SOURCE_PEN, InputDeviceTypeOption::Eraser);
        other.getButtonConfig(BUTTON_TOUCH)->device = "Other Touch";
        other.getCustomElement("touch").setString("cmdEnable", "from-other");
        other.setMainWndSize(910, 710);
        other.setSnapGrid(false);
        other.transactionEnd();

        // The dialog shows the file, and closing it without saving changes nothing
        const std::string otherBytes = readBytes(file);
        control.showSettings();
        GtkWidget* prefs = findPreferences();
        ASSERT_NE(prefs, nullptr);
        EXPECT_EQ(gtk_spin_button_get_value_as_int(pairs(prefs)), 5);
        EXPECT_STREQ(gtk_entry_get_text(GTK_ENTRY(findWidgetByName(prefs, "txtEnableTouchCommand"))), "from-other");
        cancel(prefs);
        EXPECT_EQ(settings->getPairsOffset(), 1);
        EXPECT_EQ(settings->getBorderColor(), Color(0xff112233U));
        EXPECT_EQ(settings->getButtonConfig(BUTTON_TOUCH)->device, "");
        EXPECT_EQ(readBytes(file), otherBytes);

        // Saving makes the shown values effective here, but not those that Preferences doesn't show
        control.showSettings();
        prefs = findPreferences();
        ASSERT_NE(prefs, nullptr);
        confirm(prefs);
        EXPECT_EQ(settings->getPairsOffset(), 5);
        EXPECT_EQ(settings->getBorderColor(), Color(0xff445566U));
        EXPECT_EQ(settings->getButtonConfig(BUTTON_TOUCH)->device, "Other Touch");
        EXPECT_EQ(settings->getDeviceClassForDevice("Other Touch", GDK_SOURCE_PEN), InputDeviceTypeOption::Eraser);
        GVariant* state =
                g_action_get_state(G_ACTION(control.getActionDatabase()->getAction(Action::PAIRED_PAGES_OFFSET).get()));
        EXPECT_EQ(g_variant_get_int32(state), 5);
        g_variant_unref(state);
        EXPECT_EQ(settings->getMainWndWidth(), 810);
        EXPECT_TRUE(settings->isSnapGrid());
        {
            Settings saved(file);
            ASSERT_TRUE(saved.load());
            EXPECT_EQ(saved.getPairsOffset(), 5);
            EXPECT_EQ(saved.getBorderColor(), Color(0xff445566U));
            EXPECT_EQ(saved.getButtonConfig(BUTTON_TOUCH)->device, "Other Touch");
            EXPECT_EQ(saved.getMainWndWidth(), 910);
            EXPECT_FALSE(saved.isSnapGrid());
        }

        // The user goes back to the value that this window has all along
        other.setPairsOffset(6);
        control.showSettings();
        prefs = findPreferences();
        ASSERT_NE(prefs, nullptr);
        EXPECT_EQ(gtk_spin_button_get_value_as_int(pairs(prefs)), 6);
        gtk_spin_button_set_value(pairs(prefs), 5);
        // and the other window saves again before this one
        other.setBorderColor(Color(0xff778899U));
        confirm(prefs);
        {
            Settings saved(file);
            ASSERT_TRUE(saved.load());
            EXPECT_EQ(saved.getPairsOffset(), 5);
            EXPECT_EQ(saved.getBorderColor(), Color(0xff445566U));
        }

        // A file that can't be used changes nothing, and opening Preferences leaves it alone
        writeBytes(file, "<settings");
        control.showSettings();
        prefs = findPreferences();
        ASSERT_NE(prefs, nullptr);
        EXPECT_EQ(gtk_spin_button_get_value_as_int(pairs(prefs)), 5);
        cancel(prefs);
        EXPECT_EQ(readBytes(file), "<settings");
        EXPECT_EQ(settings->getPairsOffset(), 5);

        writeBytes(file, originalBytes);
        XojMsgBox::setDefaultWindow(nullptr);
    }
};
TEST_F(SettingsDialogTwoWindowsTest, preferencesShowAndSaveWhatAnotherWindowSaved) {}
