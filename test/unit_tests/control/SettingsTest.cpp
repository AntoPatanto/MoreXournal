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

#include <atomic>
#include <clocale>  // for setlocale
#include <fstream>  // for ofstream
#include <thread>

#ifndef _WIN32
#include <csignal>

#include <sys/resource.h>
#include <sys/stat.h>
#endif

#include <gtest/gtest.h>

#include "control/DeviceListHelper.h"
#include "control/XournalMain.h"
#include "control/settings/ButtonConfig.h"
#include "control/settings/Settings.h"
#include "gui/LayoutMapper.h"

namespace {
struct ScopedTempSettingsFile {
    fs::path path;

    explicit ScopedTempSettingsFile(const char* name): path(fs::temp_directory_path() / name) {
        std::error_code ec;
        fs::remove(path, ec);
    }

    ~ScopedTempSettingsFile() {
        std::error_code ec;
        fs::remove(path, ec);
    }
};
}  // namespace

TEST(SettingsTest, testLoadDoesNotThrowForNonExistingFilePath) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_nonExisting.xml"};
    Settings settings{tmp.path};
    EXPECT_NO_THROW(settings.load());
}

// Rudimentary test for Settings save/load - very crude
TEST(SettingsTest, testReadWrite) {
    auto saveReloadTest = [&](const fs::path& dir) {
        std::cout << "Test saving in " << dir << std::endl;
        const fs::path outPath = dir / "xournalpp-test-units_Settings_testReadWrite.xml";
        if (fs::exists(outPath)) {
            std::cout << "Removing file (already exist): " << dir << std::endl;
            fs::remove(outPath);
        };

        Settings settings(outPath);
        settings.transactionStart();
        settings.setAudioDisabled(true);               // bool
        settings.setDefaultSaveName(u8"foo/bar€_%H");  // u8string
        settings.setPreferredLocale("es");             // string
        PageTemplateSettings tp;
        tp.parse("xoj/"
                 "template\ncopyLastPageSettings=false\ncopyLastPageSize=true\nsize=5.123x8.764\nbackgroundType="
                 "cµßtom\nbackgroundTypeConfig=m1=3,®ændomString=↓↓↓\nbackgroundColor=#abcdef\n");
        settings.setPageTemplateSettings(tp);                          // string
        settings.setDisplayDpi(123);                                   // int
        settings.setStabilizerDrag(3.1415);                            // double
        settings.setBackgroundColor(Color(123, 45, 67));               // Color
        settings.setColorPaletteSetting("foo/bar€_palette");           // path
        settings.setEraserVisibility(ERASER_VISIBILITY_HOVER);         // enum
        settings.setFont(XojFont{"myfontname italic 34"});             // Font
        settings.latexSettings.editorFont = XojFont{"myfonttest 52"};  // Font
        settings.setPreloadPagesAfter(145);                            // unsigned int
        settings.transactionEnd();                                     // calls save()

        Settings loaded(outPath);
        loaded.load();

        // For each type, we test one that has been changed and one that should be default
        EXPECT_EQ(settings.isAudioDisabled(), loaded.isAudioDisabled());                                    // bool
        EXPECT_EQ(settings.isAutoloadPdfXoj(), loaded.isAutoloadPdfXoj());                                  // bool
        EXPECT_EQ(settings.getDefaultSaveName(), loaded.getDefaultSaveName());                              // u8string
        EXPECT_EQ(settings.getDefaultPdfExportName(), loaded.getDefaultPdfExportName());                    // u8string
        EXPECT_EQ(settings.getPreferredLocale(), loaded.getPreferredLocale());                              // string
        EXPECT_EQ(settings.getPageTemplateSettings(), loaded.getPageTemplateSettings());                    // string
        EXPECT_EQ(settings.getDisplayDpi(), loaded.getDisplayDpi());                                        // int
        EXPECT_EQ(settings.getAddHorizontalSpaceAmountLeft(), loaded.getAddHorizontalSpaceAmountLeft());    // int
        EXPECT_EQ(settings.getStabilizerDrag(), loaded.getStabilizerDrag());                                // double
        EXPECT_EQ(settings.getCursorHighlightBorderWidth(), loaded.getCursorHighlightBorderWidth());        // double
        EXPECT_EQ(settings.getBackgroundColor(), loaded.getBackgroundColor());                              // Color
        EXPECT_EQ(settings.getActiveSelectionColor(), loaded.getActiveSelectionColor());                    // Color
        EXPECT_EQ(settings.getColorPaletteSetting(), loaded.getColorPaletteSetting());                      // path
        EXPECT_EQ(settings.getLastOpenPath(), loaded.getLastOpenPath());                                    // path
        EXPECT_EQ(settings.getEraserVisibility(), loaded.getEraserVisibility());                            // enum
        EXPECT_EQ(settings.getActiveViewMode(), loaded.getActiveViewMode());                                // enum
        EXPECT_EQ(settings.getFont().getName(), loaded.getFont().getName());                                // Font
        EXPECT_EQ(settings.getFont().getSize(), loaded.getFont().getSize());                                // Font
        EXPECT_EQ(settings.latexSettings.editorFont.getName(), loaded.latexSettings.editorFont.getName());  // Font
        EXPECT_EQ(settings.latexSettings.editorFont.getSize(), loaded.latexSettings.editorFont.getSize());  // Font
        EXPECT_EQ(settings.getPreloadPagesAfter(), loaded.getPreloadPagesAfter());    // unsigned int
        EXPECT_EQ(settings.getPreloadPagesBefore(), loaded.getPreloadPagesBefore());  // unsigned int

        fs::remove(outPath);
    };
    saveReloadTest(fs::temp_directory_path());
}

TEST(SettingsTest, testHoldToShapeDefaults) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_holdDefaults.xml"};
    Settings settings{tmp.path};
    EXPECT_TRUE(settings.isHoldToShapeEnabled());
    EXPECT_EQ(settings.getHoldToShapeDelay(), 400);
    EXPECT_DOUBLE_EQ(settings.getHoldToShapeTolerancePx(), 8.0);
    EXPECT_DOUBLE_EQ(settings.getStrokeRecognizerMinSize(), 40.0);
    EXPECT_EQ(settings.getShapeSensitivity(), 50);
    EXPECT_EQ(settings.getShapeRecognizerParams(), ShapeRecognizerParams{});
}

TEST(SettingsTest, testHoldToShapeDelayIsClamped) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_holdDelayClamp.xml"};
    Settings settings{tmp.path};
    settings.transactionStart();  // do not write the settings file
    settings.setHoldToShapeDelay(10);
    EXPECT_EQ(settings.getHoldToShapeDelay(), HOLD_TO_SHAPE_DELAY_MIN);
    settings.setHoldToShapeDelay(100000);
    EXPECT_EQ(settings.getHoldToShapeDelay(), HOLD_TO_SHAPE_DELAY_MAX);
    settings.setHoldToShapeDelay(750);
    EXPECT_EQ(settings.getHoldToShapeDelay(), 750);
}

TEST(SettingsTest, testShapeSensitivityReadWriteAndClamp) {
    const fs::path outPath = fs::temp_directory_path() / "xournalpp-test-units_Settings_testShapeSensitivity.xml";
    fs::remove(outPath);

    ShapeRecognizerParams custom;
    custom.lineMaxDet = 0.031;
    custom.segmentMaxDet = 0.072;
    custom.circleMinDet = 0.89;
    custom.circleMaxScore = 0.16;
    custom.rectangleAngleToleranceDeg = 22.0;
    custom.rectangleLinearTolerance = 0.31;
    custom.triangleLinearTolerance = 0.42;
    custom.slantToleranceDeg = 9.0;

    Settings settings(outPath);
    settings.transactionStart();
    settings.setHoldToShapeTolerancePx(14.0);
    settings.setStrokeRecognizerMinSize(75.0);
    settings.setShapeSensitivity(73);
    settings.setShapeRecognizerParams(custom);
    settings.transactionEnd();

    Settings loaded(outPath);
    ASSERT_TRUE(loaded.load());
    EXPECT_DOUBLE_EQ(loaded.getHoldToShapeTolerancePx(), 14.0);
    EXPECT_DOUBLE_EQ(loaded.getStrokeRecognizerMinSize(), 75.0);
    EXPECT_EQ(loaded.getShapeSensitivity(), 73);
    EXPECT_NEAR(loaded.getShapeRecognizerParams().lineMaxDet, custom.lineMaxDet, 1e-6);
    EXPECT_NEAR(loaded.getShapeRecognizerParams().segmentMaxDet, custom.segmentMaxDet, 1e-6);
    EXPECT_NEAR(loaded.getShapeRecognizerParams().circleMinDet, custom.circleMinDet, 1e-6);
    EXPECT_NEAR(loaded.getShapeRecognizerParams().circleMaxScore, custom.circleMaxScore, 1e-6);
    EXPECT_NEAR(loaded.getShapeRecognizerParams().rectangleAngleToleranceDeg, custom.rectangleAngleToleranceDeg, 1e-6);
    EXPECT_NEAR(loaded.getShapeRecognizerParams().rectangleLinearTolerance, custom.rectangleLinearTolerance, 1e-6);
    EXPECT_NEAR(loaded.getShapeRecognizerParams().triangleLinearTolerance, custom.triangleLinearTolerance, 1e-6);
    EXPECT_NEAR(loaded.getShapeRecognizerParams().slantToleranceDeg, custom.slantToleranceDeg, 1e-6);

    // Out-of-range values in XML are clamped on load
    {
        std::ofstream bad(outPath);
        bad << R"(<?xml version="1.0"?>
<settings>
  <property name="uiLayoutVersion" value="1"/>
  <property name="holdToShapeDelay" value="5"/>
  <property name="holdToShapeTolerancePx" value="99"/>
  <property name="strokeRecognizerMinSize" value="2"/>
  <property name="shapeSensitivity" value="250"/>
  <property name="shapeLineMaxDet" value="0.0001"/>
  <property name="shapeSegmentMaxDet" value="5.0"/>
  <property name="shapeCircleMinDet" value="0.5"/>
  <property name="shapeCircleMaxScore" value="0.9"/>
  <property name="shapeRectangleAngleTolerance" value="1"/>
  <property name="shapeRectangleLinearTolerance" value="2.0"/>
  <property name="shapeTriangleLinearTolerance" value="0.01"/>
  <property name="shapeSlantTolerance" value="45"/>
</settings>
)";
    }

    Settings clamped(outPath);
    ASSERT_TRUE(clamped.load());
    EXPECT_EQ(clamped.getHoldToShapeDelay(), 100);
    EXPECT_DOUBLE_EQ(clamped.getHoldToShapeTolerancePx(), 20.0);
    EXPECT_DOUBLE_EQ(clamped.getStrokeRecognizerMinSize(), 10.0);
    EXPECT_EQ(clamped.getShapeSensitivity(), 100);
    EXPECT_DOUBLE_EQ(clamped.getShapeRecognizerParams().lineMaxDet, 0.005);
    EXPECT_DOUBLE_EQ(clamped.getShapeRecognizerParams().segmentMaxDet, 0.10);
    EXPECT_DOUBLE_EQ(clamped.getShapeRecognizerParams().circleMinDet, 0.85);
    EXPECT_DOUBLE_EQ(clamped.getShapeRecognizerParams().circleMaxScore, 0.20);
    EXPECT_DOUBLE_EQ(clamped.getShapeRecognizerParams().rectangleAngleToleranceDeg, 6.0);
    EXPECT_DOUBLE_EQ(clamped.getShapeRecognizerParams().rectangleLinearTolerance, 0.40);
    EXPECT_DOUBLE_EQ(clamped.getShapeRecognizerParams().triangleLinearTolerance, 0.12);
    EXPECT_DOUBLE_EQ(clamped.getShapeRecognizerParams().slantToleranceDeg, 15.0);

    // Older settings file without the new keys gets defaults
    {
        std::ofstream older(outPath);
        older << R"(<?xml version="1.0"?>
<settings>
  <property name="uiLayoutVersion" value="1"/>
  <property name="holdToShapeDelay" value="600"/>
</settings>
)";
    }

    Settings fromOlder(outPath);
    ASSERT_TRUE(fromOlder.load());
    EXPECT_EQ(fromOlder.getHoldToShapeDelay(), 600);
    EXPECT_DOUBLE_EQ(fromOlder.getHoldToShapeTolerancePx(), 8.0);
    EXPECT_DOUBLE_EQ(fromOlder.getStrokeRecognizerMinSize(), 40.0);
    EXPECT_EQ(fromOlder.getShapeSensitivity(), 50);
    EXPECT_EQ(fromOlder.getShapeRecognizerParams(), ShapeRecognizerParams{});

    fs::remove(outPath);
}

TEST(SettingsTest, testHoldToShapeReadWrite) {
    const fs::path outPath = fs::temp_directory_path() / "xournalpp-test-units_Settings_testHoldToShape.xml";
    fs::remove(outPath);

    Settings settings(outPath);
    settings.transactionStart();
    settings.setHoldToShapeEnabled(false);
    settings.setHoldToShapeDelay(1250);
    settings.transactionEnd();  // calls save()

    Settings loaded(outPath);
    loaded.load();
    EXPECT_FALSE(loaded.isHoldToShapeEnabled());
    EXPECT_EQ(loaded.getHoldToShapeDelay(), 1250);

    fs::remove(outPath);
}

TEST(SettingsTest, testTopBarSettingsReadWrite) {
    const fs::path outPath = fs::temp_directory_path() / "xournalpp-test-units_Settings_testTopBar.xml";
    fs::remove(outPath);

    Settings settings(outPath);
    settings.transactionStart();
    settings.setUseClientSideDecorations(false);
    settings.setLastShapeType(DRAWING_TYPE_ELLIPSE);
    settings.setMenubarVisible(true);
    settings.transactionEnd();  // calls save()

    Settings loaded(outPath);
    ASSERT_TRUE(loaded.load());
    EXPECT_EQ(loaded.getUiLayoutVersion(), UI_LAYOUT_VERSION);
    EXPECT_FALSE(loaded.isUseClientSideDecorations());
    EXPECT_EQ(loaded.getLastShapeType(), DRAWING_TYPE_ELLIPSE);
    // A current file is not migrated: the user's choice to always show the menu bar stays
    EXPECT_TRUE(loaded.isMenubarVisible());
    EXPECT_FALSE(loaded.consumePendingToolbarMigration());

    fs::remove(outPath);
}

TEST(SettingsTest, testTouchModeReadWrite) {
    const fs::path outPath = fs::temp_directory_path() / "xournalpp-test-units_Settings_testTouchMode.xml";
    fs::remove(outPath);

    Settings settings(outPath);
    EXPECT_EQ(settings.getTouchMode(), TouchMode::AUTO);
    settings.setTouchMode(TouchMode::ON);

    Settings loaded(outPath);
    ASSERT_TRUE(loaded.load());
    EXPECT_EQ(loaded.getTouchMode(), TouchMode::ON);

    loaded.setTouchMode(TouchMode::OFF);
    Settings reloaded(outPath);
    ASSERT_TRUE(reloaded.load());
    EXPECT_EQ(reloaded.getTouchMode(), TouchMode::OFF);

    fs::remove(outPath);
}

TEST(SettingsTest, testLastShapeTypeOnlyAcceptsShapes) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_lastShapeType.xml"};
    Settings settings{tmp.path};
    settings.transactionStart();  // do not write the settings file
    EXPECT_EQ(settings.getLastShapeType(), DRAWING_TYPE_RECTANGLE);
    settings.setLastShapeType(DRAWING_TYPE_SHAPE_RECOGNIZER);
    EXPECT_EQ(settings.getLastShapeType(), DRAWING_TYPE_RECTANGLE);
    settings.setLastShapeType(DRAWING_TYPE_SPLINE);
    EXPECT_EQ(settings.getLastShapeType(), DRAWING_TYPE_SPLINE);
}

TEST(SettingsTest, testNewSettingsFileUsesTopBarDefaults) {
    const fs::path outPath = fs::temp_directory_path() / "xournalpp-test-units_Settings_testFresh.xml";
    fs::remove(outPath);

    Settings settings(outPath);
    ASSERT_TRUE(settings.load());  // writes the defaults, then reads them back
    EXPECT_EQ(settings.getUiLayoutVersion(), UI_LAYOUT_VERSION);
    EXPECT_FALSE(settings.isMenubarVisible());
    EXPECT_FALSE(settings.isSidebarVisible());
    EXPECT_TRUE(settings.isUseClientSideDecorations());
    EXPECT_EQ(settings.getSelectedToolbar(), "MoreXournal");
    const ViewMode& defaultMode = settings.getViewModes().at(PresetViewModeIds::VIEW_MODE_DEFAULT);
    EXPECT_FALSE(defaultMode.showMenubar);
    EXPECT_FALSE(defaultMode.showSidebar);
    EXPECT_TRUE(defaultMode.showToolbar);
    EXPECT_FALSE(settings.consumePendingToolbarMigration());

    fs::remove(outPath);
}

TEST(SettingsTest, testLegacySettingsAreMigratedOnce) {
    const fs::path outPath = fs::temp_directory_path() / "xournalpp-test-units_Settings_testLegacy.xml";
    {
        // Settings written before the top bar existed: no uiLayoutVersion
        std::ofstream legacy(outPath);
        legacy << R"(<?xml version="1.0"?>
<settings>
  <property name="menubarVisible" value="true"/>
  <property name="showSidebar" value="true"/>
  <property name="selectedToolbar" value="Portrait"/>
  <property name="defaultViewModeAttributes" value="showMenubar,showToolbar,showSidebar"/>
  <property name="sidebarWidth" value="222"/>
  <data name="buttonConfig">
    <data name="right">
      <attribute name="tool" type="string" value="hand"/>
    </data>
  </data>
  <data name="deviceClasses">
    <data name="Test Tablet">
      <attribute name="deviceClass" type="int" value="2"/>
      <attribute name="deviceSource" type="int" value="2"/>
    </data>
  </data>
</settings>
)";
    }

    Settings settings(outPath);
    ASSERT_TRUE(settings.load());
    EXPECT_EQ(settings.getUiLayoutVersion(), UI_LAYOUT_VERSION);
    EXPECT_FALSE(settings.isMenubarVisible());
    EXPECT_FALSE(settings.isSidebarVisible());
    const ViewMode& defaultMode = settings.getViewModes().at(PresetViewModeIds::VIEW_MODE_DEFAULT);
    EXPECT_FALSE(defaultMode.showMenubar);
    EXPECT_FALSE(defaultMode.showSidebar);
    EXPECT_TRUE(defaultMode.showToolbar);
    // Leaving fullscreen loads the default view mode: the menu bar must stay hidden
    ASSERT_TRUE(settings.loadViewMode(PresetViewModeIds::VIEW_MODE_DEFAULT));
    EXPECT_FALSE(settings.isMenubarVisible());
    // Other settings and the toolbar choice are kept; the window switches the toolbar once
    EXPECT_EQ(settings.getSidebarWidth(), 222);
    EXPECT_EQ(settings.getSelectedToolbar(), "Portrait");
    EXPECT_TRUE(settings.consumePendingToolbarMigration());
    EXPECT_FALSE(settings.consumePendingToolbarMigration());
    // The migration saves the file: user data loaded from it must not be replaced by defaults
    EXPECT_EQ(settings.getButtonConfig(BUTTON_MOUSE_RIGHT)->getAction(), TOOL_HAND);
    EXPECT_EQ(settings.getDeviceClassForDevice("Test Tablet", GDK_SOURCE_PEN), static_cast<InputDeviceTypeOption>(2));

    // The migration was saved: loading again does not migrate a second time
    Settings reloaded(outPath);
    ASSERT_TRUE(reloaded.load());
    EXPECT_EQ(reloaded.getUiLayoutVersion(), UI_LAYOUT_VERSION);
    EXPECT_FALSE(reloaded.isMenubarVisible());
    EXPECT_FALSE(reloaded.consumePendingToolbarMigration());
    EXPECT_EQ(reloaded.getButtonConfig(BUTTON_MOUSE_RIGHT)->getAction(), TOOL_HAND);
    EXPECT_EQ(reloaded.getDeviceClassForDevice("Test Tablet", GDK_SOURCE_PEN), static_cast<InputDeviceTypeOption>(2));

    fs::remove(outPath);
}

TEST(SettingsTest, testRecentColorsReadWrite) {
    const fs::path outPath = fs::temp_directory_path() / "xournalpp-test-units_Settings_testRecentColors.xml";
    fs::remove(outPath);

    Settings settings(outPath);
    settings.transactionStart();
    EXPECT_TRUE(settings.getRecentColors().get().empty());
    EXPECT_TRUE(settings.pushRecentColor(Color(0xffff0000U)));
    EXPECT_TRUE(settings.pushRecentColor(Color(0xffffff00U)));
    EXPECT_FALSE(settings.pushRecentColor(Colors::black));
    settings.transactionEnd();  // calls save()

    Settings loaded(outPath);
    ASSERT_TRUE(loaded.load());
    EXPECT_EQ(loaded.getRecentColors().get(), (std::vector<Color>{Color(0xffffff00U), Color(0xffff0000U)}));

    fs::remove(outPath);
}

TEST(SettingsTest, testPushRecentColorDebouncesSaveAndFlushes) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_recentColorDebounce.xml"};
    {
        Settings settings(tmp.path);
        EXPECT_FALSE(settings.hasPendingSave());
        settings.flushPendingSave();
        EXPECT_FALSE(fs::exists(tmp.path));

        ASSERT_TRUE(settings.pushRecentColor(Color(0xffff0000U)));
        // Pen-down must not write settings.xml synchronously
        EXPECT_TRUE(settings.hasPendingSave());
        EXPECT_FALSE(fs::exists(tmp.path));

        ASSERT_TRUE(settings.pushRecentColor(Color(0xff00ff00U)));
        EXPECT_TRUE(settings.hasPendingSave());
        EXPECT_FALSE(fs::exists(tmp.path));

        settings.flushPendingSave();
        EXPECT_FALSE(settings.hasPendingSave());
        ASSERT_TRUE(fs::exists(tmp.path));

        Settings midReload(tmp.path);
        ASSERT_TRUE(midReload.load());
        EXPECT_EQ(midReload.getRecentColors().get(), (std::vector<Color>{Color(0xff00ff00U), Color(0xffff0000U)}));

        // Another pending change is flushed on destruction/shutdown
        ASSERT_TRUE(settings.pushRecentColor(Color(0xff0000ffU)));
        EXPECT_TRUE(settings.hasPendingSave());
    }
    Settings reloaded(tmp.path);
    ASSERT_TRUE(reloaded.load());
    EXPECT_EQ(reloaded.getRecentColors().get(),
              (std::vector<Color>{Color(0xff0000ffU), Color(0xff00ff00U), Color(0xffff0000U)}));
}

TEST(SettingsTest, testPushRecentColorTimerSavesAfterDebounce) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_recentColorTimer.xml"};
    Settings settings(tmp.path);
    ASSERT_TRUE(settings.pushRecentColor(Color(0xffff0000U)));
    EXPECT_TRUE(settings.hasPendingSave());
    EXPECT_FALSE(fs::exists(tmp.path));

    const gint64 deadline = g_get_monotonic_time() + 4 * G_TIME_SPAN_SECOND;
    while (settings.hasPendingSave() && g_get_monotonic_time() < deadline) {
        while (g_main_context_iteration(nullptr, FALSE)) {}
        g_usleep(10000);
    }

    EXPECT_FALSE(settings.hasPendingSave());
    ASSERT_TRUE(fs::exists(tmp.path));
    Settings reloaded(tmp.path);
    ASSERT_TRUE(reloaded.load());
    EXPECT_EQ(reloaded.getRecentColors().get(), (std::vector<Color>{Color(0xffff0000U)}));
}

TEST(SettingsTest, testCanvasAidColorsDefaultAndMigration) {
    // Fresh settings use the new defaults
    ScopedTempSettingsFile freshTmp{"xournalpp-test-units_Settings_aidColorsFresh.xml"};
    Settings fresh{freshTmp.path};
    EXPECT_EQ(fresh.getBorderColor(), Colors::mx_accent);
    EXPECT_EQ(fresh.getActiveSelectionColor(), Colors::mx_search_current);

    ScopedTempSettingsFile outTmp{"xournalpp-test-units_Settings_testAidColorsMigration.xml"};
    const fs::path& outPath = outTmp.path;

    // Older settings file with old defaults gets migrated to the new accent/search defaults
    {
        std::ofstream v1Defaults(outPath);
        v1Defaults << R"(<?xml version="1.0"?>
<settings>
  <property name="uiLayoutVersion" value="1"/>
  <property name="selectionBorderColor" value="4294901760"/>
  <property name="selectionMarkerColor" value="4285702095"/>
  <property name="activeSelectionColor" value="4286381056"/>
</settings>
)";
    }

    Settings migrated(outPath);
    ASSERT_TRUE(migrated.load());
    EXPECT_EQ(migrated.getUiLayoutVersion(), UI_LAYOUT_VERSION);
    EXPECT_EQ(migrated.getBorderColor(), Colors::mx_accent);
    EXPECT_EQ(migrated.getActiveSelectionColor(), Colors::mx_search_current);

    // Older settings file with custom colours keeps the user's choices
    const Color customBorder{0xff123456U};
    const Color customSearch{0xff654321U};
    {
        std::ofstream v1Custom(outPath);
        v1Custom << "<?xml version=\"1.0\"?>\n<settings>\n"
                 << "  <property name=\"uiLayoutVersion\" value=\"1\"/>\n"
                 << "  <property name=\"selectionBorderColor\" value=\"" << std::to_string(uint32_t(customBorder))
                 << "\"/>\n"
                 << "  <property name=\"activeSelectionColor\" value=\"" << std::to_string(uint32_t(customSearch))
                 << "\"/>\n"
                 << "</settings>\n";
    }

    Settings keptCustom(outPath);
    ASSERT_TRUE(keptCustom.load());
    EXPECT_EQ(keptCustom.getUiLayoutVersion(), UI_LAYOUT_VERSION);
    EXPECT_EQ(keptCustom.getBorderColor(), customBorder);
    EXPECT_EQ(keptCustom.getActiveSelectionColor(), customSearch);

    // A current settings file where the user explicitly chose the old colours is not overwritten
    {
        std::ofstream v2Explicit(outPath);
        v2Explicit << "<?xml version=\"1.0\"?>\n<settings>\n"
                   << "  <property name=\"uiLayoutVersion\" value=\"" << std::to_string(UI_LAYOUT_VERSION) << "\"/>\n"
                   << "  <property name=\"selectionBorderColor\" value=\"" << std::to_string(uint32_t(Colors::red))
                   << "\"/>\n"
                   << "  <property name=\"activeSelectionColor\" value=\""
                   << std::to_string(uint32_t(Colors::lawngreen)) << "\"/>\n"
                   << "</settings>\n";
    }

    Settings keptExplicit(outPath);
    ASSERT_TRUE(keptExplicit.load());
    EXPECT_EQ(keptExplicit.getBorderColor(), Colors::red);
    EXPECT_EQ(keptExplicit.getActiveSelectionColor(), Colors::lawngreen);
}

TEST(SettingsTest, testSelectionColorDefaultAndMigration) {
    const fs::path outPath = fs::temp_directory_path() / "xournalpp-test-units_Settings_testSelectionColor.xml";
    fs::remove(outPath);

    // Fresh settings use the app accent #3563e9
    {
        ScopedTempSettingsFile freshTmp{"xournalpp-test-units_Settings_selectionColorFresh.xml"};
        Settings fresh{freshTmp.path};
        EXPECT_EQ(fresh.getSelectionColor(), DEFAULT_SELECTION_COLOR);
        EXPECT_EQ(fresh.getSelectionColor(), Color(0xff3563e9U));
    }

    // Stored v1 settings with the old default (#729fcf) are migrated once to #3563e9
    {
        std::ofstream v1(outPath);
        v1 << R"(<?xml version="1.0"?>
<settings>
  <property name="uiLayoutVersion" value="1"/>
  <property name="selectionMarkerColor" value="4285702095"/>
</settings>
)";
    }
    {
        Settings migrated(outPath);
        ASSERT_TRUE(migrated.load());
        EXPECT_EQ(migrated.getUiLayoutVersion(), UI_LAYOUT_VERSION);
        EXPECT_EQ(migrated.getSelectionColor(), Color(0xff3563e9U));
    }

    // Stored v1 settings with legacy RGB-only old default (0x00729fcf = 7512015) are also migrated
    {
        std::ofstream v1LegacyRgb(outPath);
        v1LegacyRgb << R"(<?xml version="1.0"?>
<settings>
  <property name="uiLayoutVersion" value="1"/>
  <property name="selectionMarkerColor" value="7512015"/>
</settings>
)";
    }
    {
        Settings migrated(outPath);
        ASSERT_TRUE(migrated.load());
        EXPECT_EQ(migrated.getSelectionColor(), Color(0xff3563e9U));
    }

    // Stored v1 settings with a custom selection colour are preserved
    {
        std::ofstream custom(outPath);
        custom << R"(<?xml version="1.0"?>
<settings>
  <property name="uiLayoutVersion" value="1"/>
  <property name="selectionMarkerColor" value="4294901930"/>
</settings>
)";
    }
    {
        Settings kept(outPath);
        ASSERT_TRUE(kept.load());
        EXPECT_EQ(kept.getUiLayoutVersion(), UI_LAYOUT_VERSION);
        EXPECT_EQ(kept.getSelectionColor(), Color(0xffff00aaU));
    }

    // Current-version settings explicitly set back to #729fcf are not overwritten
    {
        std::ofstream explicitOld(outPath);
        explicitOld << R"(<?xml version="1.0"?>
<settings>
  <property name="uiLayoutVersion" value="3"/>
  <property name="selectionMarkerColor" value="4285702095"/>
</settings>
)";
    }
    {
        Settings keptOld(outPath);
        ASSERT_TRUE(keptOld.load());
        EXPECT_EQ(keptOld.getSelectionColor(), Colors::xopp_cornflowerblue);
    }

    fs::remove(outPath);
}

TEST(ConfigMigrationTest, skipsEmergencySaveAndErrorLogs) {
    const fs::path baseDir = fs::temp_directory_path() / "morexournal-test-config-migration";
    std::error_code ec;
    fs::remove_all(baseDir, ec);
    const fs::path srcDir = baseDir / "xournalpp";
    const fs::path dstDir = baseDir / "morexournal";

    fs::create_directories(srcDir / "palettes");
    fs::create_directories(srcDir / "errorlogs");
    {
        std::ofstream(srcDir / "settings.xml") << "<settings/>";
        std::ofstream(srcDir / "toolbar.ini") << "[MoreXournal]\n";
        std::ofstream(srcDir / "palettes" / "custom.gpl") << "GIMP Palette\n";
        std::ofstream(srcDir / "emergencysave.xopp") << "stale crash save";
        std::ofstream(srcDir / "errorlogs" / "errorlog.20260101.log") << "crash trace";
    }

    XournalMain::copyMigratedConfigDirectory(srcDir, dstDir);

    EXPECT_TRUE(fs::exists(dstDir / "settings.xml"));
    EXPECT_TRUE(fs::exists(dstDir / "toolbar.ini"));
    EXPECT_TRUE(fs::exists(dstDir / "palettes" / "custom.gpl"));
    EXPECT_FALSE(fs::exists(dstDir / "emergencysave.xopp"));
    EXPECT_FALSE(fs::exists(dstDir / "errorlogs"));

    fs::remove_all(baseDir, ec);
}

TEST(ConfigMigrationTest, keepsPermissionsOfSubfolders) {
#ifdef _WIN32
    GTEST_SKIP() << "POSIX permissions test";
#else
    const fs::path baseDir = fs::temp_directory_path() / "morexournal-test-config-migration-modes";
    std::error_code ec;
    fs::remove_all(baseDir, ec);
    const fs::path srcDir = baseDir / "xournalpp";
    const fs::path dstDir = baseDir / "morexournal";
    for (const char* name: {"private", "read-only"}) {
        fs::create_directories(srcDir / name);
        std::ofstream(srcDir / name / "file") << "content";
    }
    ASSERT_EQ(::chmod((srcDir / "private").c_str(), 0700), 0);
    ASSERT_EQ(::chmod((srcDir / "read-only").c_str(), 0555), 0);

    EXPECT_NO_THROW(XournalMain::copyMigratedConfigDirectory(srcDir, dstDir));

    struct stat st{};
    ASSERT_EQ(::stat((dstDir / "private").c_str(), &st), 0);
    EXPECT_EQ(st.st_mode & 0777, 0700);
    ASSERT_EQ(::stat((dstDir / "read-only").c_str(), &st), 0);
    EXPECT_EQ(st.st_mode & 0777, 0555);
    EXPECT_TRUE(fs::exists(dstDir / "read-only" / "file"));

    ::chmod((srcDir / "read-only").c_str(), 0755);
    ::chmod((dstDir / "read-only").c_str(), 0755);
    fs::remove_all(baseDir, ec);
#endif
}

TEST(ConfigMigrationTest, keepsBrokenSymlinksAndCleansUpTempDir) {
#ifdef _WIN32
    GTEST_SKIP() << "Links are followed on Windows, where creating symlinks needs extra privileges";
#endif
    const fs::path baseDir = fs::temp_directory_path() / "morexournal-test-config-migration-symlink";
    std::error_code ec;
    fs::remove_all(baseDir, ec);
    const fs::path srcDir = baseDir / "xournalpp";
    const fs::path dstDir = baseDir / "morexournal";

    fs::create_directories(srcDir / "plugins");
    {
        std::ofstream(srcDir / "settings.xml") << "<settings/>";
        std::ofstream(srcDir / "plugins" / "real.lua") << "-- plugin\n";
    }

    std::error_code symlinkEc;
    fs::create_symlink(srcDir / "missing-target", srcDir / "plugins" / "broken.lua", symlinkEc);
    if (symlinkEc) {
        fs::remove_all(baseDir, ec);
        GTEST_SKIP() << "Symlinks are not supported in this environment: " << symlinkEc.message();
    }
    fs::create_symlink(srcDir / "missing-top", srcDir / "broken-top");
    fs::create_symlink(srcDir / "plugins" / "real.lua", srcDir / "plugins" / "valid-link.lua");

    EXPECT_NO_THROW(XournalMain::copyMigratedConfigDirectory(srcDir, dstDir));

    EXPECT_TRUE(fs::exists(dstDir / "settings.xml"));
    EXPECT_TRUE(fs::exists(dstDir / "plugins" / "real.lua"));
    EXPECT_TRUE(fs::exists(dstDir / "plugins" / "valid-link.lua"));
    // Broken links are copied as links instead of aborting the migration
    EXPECT_TRUE(fs::is_symlink(fs::symlink_status(dstDir / "plugins" / "broken.lua")));
    EXPECT_TRUE(fs::is_symlink(fs::symlink_status(dstDir / "broken-top")));
    // Valid symlink to a regular file is materialized as a regular file copy
    EXPECT_FALSE(fs::is_symlink(fs::symlink_status(dstDir / "plugins" / "valid-link.lua")));

    // No temporary sibling directory should remain
    for (const auto& entry: fs::directory_iterator(baseDir)) {
        const auto name = entry.path().filename().u8string();
        EXPECT_EQ(name.find(u8".migrating-"), std::u8string::npos);
    }

    fs::remove_all(baseDir, ec);
}

TEST(ConfigMigrationTest, copiesContentOfSymlinkedSettingsFileInsteadOfSymlink) {
#ifdef _WIN32
    GTEST_SKIP() << "Symlinks need extra privileges on Windows";
#else
    const fs::path baseDir = fs::temp_directory_path() / "morexournal-test-config-migration-dotfiles";
    std::error_code ec;
    fs::remove_all(baseDir, ec);
    const fs::path dotfilesDir = baseDir / "dotfiles";
    const fs::path srcDir = baseDir / "xournalpp";
    const fs::path dstDir = baseDir / "morexournal";

    fs::create_directories(dotfilesDir);
    fs::create_directories(srcDir);

    const fs::path dotSettings = dotfilesDir / "settings.xml";
    const std::string originalXml = R"(<?xml version="1.0" encoding="UTF-8"?>
<settings>
  <property name="menubarVisible" value="true"/>
  <property name="showSidebar" value="true"/>
  <property name="selectedToolbar" value="Portrait"/>
</settings>
)";
    { std::ofstream(dotSettings, std::ios::binary) << originalXml; }

    std::error_code symEc;
    fs::create_symlink(dotSettings, srcDir / "settings.xml", symEc);
    if (symEc) {
        fs::remove_all(baseDir, ec);
        GTEST_SKIP() << "Symlinks not supported: " << symEc.message();
    }

    XournalMain::copyMigratedConfigDirectory(srcDir, dstDir);

    const fs::path migratedFile = dstDir / "settings.xml";
    ASSERT_TRUE(fs::is_regular_file(fs::symlink_status(migratedFile)));
    EXPECT_FALSE(fs::is_symlink(fs::symlink_status(migratedFile)));

    // Loading and migrating MoreXournal settings must never touch the original dotfiles file
    Settings migrated(migratedFile);
    ASSERT_TRUE(migrated.load());
    EXPECT_FALSE(migrated.isMenubarVisible());

    std::ifstream in(dotSettings, std::ios::binary);
    const std::string dotBytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_EQ(dotBytes, originalXml);

    fs::remove_all(baseDir, ec);
#endif
}

TEST(ConfigMigrationTest, removesTempDirAndLeavesTargetAbsentOnFailure) {
    const fs::path baseDir = fs::temp_directory_path() / "morexournal-test-config-migration-failure";
    std::error_code ec;
    fs::remove_all(baseDir, ec);
    fs::create_directories(baseDir);

    const fs::path missingSrc = baseDir / "does-not-exist";
    const fs::path dstDir = baseDir / "morexournal";

    EXPECT_THROW(XournalMain::copyMigratedConfigDirectory(missingSrc, dstDir), fs::filesystem_error);
    EXPECT_FALSE(fs::exists(dstDir));

    for (const auto& entry: fs::directory_iterator(baseDir)) {
        const auto name = entry.path().filename().u8string();
        EXPECT_EQ(name.find(u8".migrating-"), std::u8string::npos);
    }

    fs::remove_all(baseDir, ec);
}

TEST(ConfigMigrationTest, resetsMissingOrXournalppLatexTemplatePath) {
    const fs::path baseDir = fs::temp_directory_path() / "morexournal-test-latex-template-migration";
    std::error_code ec;
    fs::remove_all(baseDir, ec);

    const fs::path customTemplate = baseDir / "custom" / "my_template.tex";
    const fs::path mxTemplate = baseDir / "share" / "morexournal" / "resources" / "default_template.tex";
    const fs::path xoppShareTemplate = baseDir / "share" / "xournalpp" / "resources" / "default_template.tex";
    const fs::path xoppMacTemplate =
            baseDir / "Xournal++.app" / "Contents" / "Resources" / "resources" / "default_template.tex";

    for (const fs::path& p: {customTemplate, mxTemplate, xoppShareTemplate, xoppMacTemplate}) {
        fs::create_directories(p.parent_path());
        std::ofstream(p) << "\\documentclass{standalone}\n";
    }

    EXPECT_TRUE(XournalMain::shouldResetLatexTemplatePath(fs::path{}));
    EXPECT_TRUE(XournalMain::shouldResetLatexTemplatePath(baseDir / "nonexistent" / "default_template.tex"));
    // A custom template that is missing (e.g. on an unmounted drive) is kept
    EXPECT_FALSE(XournalMain::shouldResetLatexTemplatePath(baseDir / "nonexistent" / "my_template.tex"));
    EXPECT_TRUE(XournalMain::shouldResetLatexTemplatePath(xoppShareTemplate));
    EXPECT_TRUE(XournalMain::shouldResetLatexTemplatePath(xoppMacTemplate));
    EXPECT_FALSE(XournalMain::shouldResetLatexTemplatePath(customTemplate));
    EXPECT_FALSE(XournalMain::shouldResetLatexTemplatePath(mxTemplate));

    fs::remove_all(baseDir, ec);
}

TEST(SettingsTest, testTabWidthDoesNotSaveOrResetLaterSettingsDuringLoad) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_tabWidthLoad.xml"};
    const std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<settings>
  <property name="uiLayoutVersion" value=")" +
                            std::to_string(UI_LAYOUT_VERSION) +
                            R"("/>
  <property name="useSpacesForTab" value="true"/>
  <property name="numberOfSpacesForTab" value="2"/>
  <property name="laserPointerFadeOutTime" value="1500"/>
  <property name="mcpEnabled" value="true"/>
  <property name="mcpAllowEdits" value="true"/>
  <property name="mcpPort" value="47999"/>
  <property name="stabilizerBuffersize" value="40"/>
  <property name="latexSettings.genCmd" value="lualatex {}"/>
  <property name="font" font="Serif" size="17"/>
</settings>
)";
    {
        std::ofstream out(tmp.path, std::ios::binary);
        out << xml;
    }

    Settings loaded(tmp.path);
    ASSERT_TRUE(loaded.load());
    EXPECT_TRUE(loaded.getUseSpacesAsTab());
    EXPECT_EQ(loaded.getNumberOfSpacesForTab(), 2U);
    EXPECT_EQ(loaded.getLaserPointerFadeOutTime(), 1500U);
    EXPECT_TRUE(loaded.isMcpEnabled());
    EXPECT_TRUE(loaded.isMcpAllowEdits());
    EXPECT_EQ(loaded.getMcpPort(), 47999);
    EXPECT_EQ(loaded.getStabilizerBuffersize(), 40U);
    EXPECT_EQ(loaded.latexSettings.genCmd, "lualatex {}");
    EXPECT_EQ(loaded.getFont().getName(), "Serif");
    EXPECT_DOUBLE_EQ(loaded.getFont().getSize(), 17.0);

    // Loading must not rewrite or truncate the file on disk
    std::ifstream in(tmp.path, std::ios::binary);
    const std::string afterLoad((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_EQ(afterLoad, xml);
}

TEST(SettingsTest, testLegacyVerticalSpaceAmountMigration) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_legacySpaceAmounts.xml"};
    {
        std::ofstream out(tmp.path, std::ios::binary);
        out << R"(<?xml version="1.0" encoding="UTF-8"?>
<settings>
  <property name="uiLayoutVersion" value="3"/>
  <property name="addHorizontalSpaceAmount" value="111"/>
  <property name="addVerticalSpaceAmount" value="222"/>
</settings>
)";
    }

    Settings loaded(tmp.path);
    ASSERT_TRUE(loaded.load());
    EXPECT_EQ(loaded.getAddHorizontalSpaceAmountLeft(), 111);
    EXPECT_EQ(loaded.getAddHorizontalSpaceAmountRight(), 111);
    EXPECT_EQ(loaded.getAddVerticalSpaceAmountAbove(), 222);
    EXPECT_EQ(loaded.getAddVerticalSpaceAmountBelow(), 222);
}

TEST(SettingsTest, testDamagedPropertyAndAttributeValuesDoNotAbortLoad) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_damagedValues.xml"};
    {
        std::ofstream out(tmp.path, std::ios::binary);
        out << R"(<?xml version="1.0" encoding="UTF-8"?>
<settings>
  <property name="uiLayoutVersion" value="3"/>
  <property name="sidebarWidth" value="234"/>
  <property name="sidebarNumberingStyle" value=""/>
  <property name="pageTemplate" value="xoj/template&#10;backgroundColor=&#10;size=axb&#10;"/>
  <property name="showPairedPages" value="true"/>
  <property name="numPairsOffset" value="-1"/>
  <data>
    <attribute name="orphan" type="int" value="1"/>
  </data>
  <data name="custom">
    <attribute name="missingType" value="1"/>
    <attribute type="int" value="2"/>
    <attribute name="missingValue" type="string"/>
    <attribute name="goodAttr" type="int" value="42"/>
    <data>
      <attribute name="nestedOrphan" type="string" value="x"/>
    </data>
  </data>
  <property name="autosaveTimeout" value="7"/>
</settings>
)";
    }

    Settings loaded(tmp.path);
    EXPECT_NO_THROW(ASSERT_TRUE(loaded.load()));
    EXPECT_EQ(loaded.getSidebarWidth(), 234);
    EXPECT_EQ(loaded.getSidebarNumberingStyle(), SidebarNumberingStyle::DEFAULT);
    EXPECT_EQ(loaded.getPairsOffset(), 0);
    EXPECT_EQ(loaded.getAutosaveTimeout(), 7);

    int goodAttr = 0;
    EXPECT_TRUE(loaded.getCustomElement("custom").getInt("goodAttr", goodAttr));
    EXPECT_EQ(goodAttr, 42);

    // Paired pages with clamped offset must not allocate gigabytes in LayoutMapper
    LayoutMapper mapper;
    EXPECT_NO_THROW(mapper.configureFromSettings(4, &loaded));

    // Also verify non-numeric and out-of-range sidebarNumberingStyle and oversized numPairsOffset
    {
        std::ofstream out(tmp.path, std::ios::binary);
        out << R"(<?xml version="1.0" encoding="UTF-8"?>
<settings>
  <property name="uiLayoutVersion" value="3"/>
  <property name="sidebarNumberingStyle" value="9999999999999999999999"/>
  <property name="numPairsOffset" value="500000"/>
</settings>
)";
    }
    Settings loaded2(tmp.path);
    EXPECT_NO_THROW(ASSERT_TRUE(loaded2.load()));
    EXPECT_EQ(loaded2.getSidebarNumberingStyle(), SidebarNumberingStyle::DEFAULT);
    EXPECT_EQ(loaded2.getPairsOffset(), 100);
}

TEST(SettingsTest, testNonUtf8AndControlCharPathsRoundTripWithoutCorruptingSettings) {
#ifdef _WIN32
    GTEST_SKIP() << "Non-UTF-8 raw byte filenames are POSIX-specific";
#else
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_nonUtf8Path.xml"};
    const fs::path latin1Dir(std::string("/tmp/caf\xE9-notes"));
    const fs::path ctrlDir(std::string("/tmp/bad\x01"
                                       "dir"));
    const fs::path utf8Dir("/tmp/valid-utf8-caf\xC3\xA9");

    {
        Settings s(tmp.path);
        s.transactionStart();
        s.setSnapGrid(false);
        s.setMcpPort(47999);
        s.latexSettings.genCmd = "lualatex {}";
        s.setLastSavePath(latin1Dir);
        s.setLastOpenPath(ctrlDir);
        s.setLastImagePath(utf8Dir);
        s.transactionEnd();
    }

    // Valid UTF-8 path stays plain (not URI-encoded) for backwards compatibility
    {
        std::ifstream in(tmp.path, std::ios::binary);
        const std::string xml((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        EXPECT_NE(xml.find("/tmp/valid-utf8-caf\xC3\xA9"), std::string::npos);
        EXPECT_NE(xml.find("file:///tmp/caf%E9-notes"), std::string::npos);
        EXPECT_NE(xml.find("file:///tmp/bad%01dir"), std::string::npos);
    }

    Settings loaded(tmp.path);
    ASSERT_TRUE(loaded.load());
    EXPECT_FALSE(loaded.isSnapGrid());
    EXPECT_EQ(loaded.getMcpPort(), 47999);
    EXPECT_EQ(loaded.latexSettings.genCmd, "lualatex {}");
    EXPECT_EQ(loaded.getLastSavePath(), latin1Dir);
    EXPECT_EQ(loaded.getLastOpenPath(), ctrlDir);
    EXPECT_EQ(loaded.getLastImagePath(), utf8Dir);
#endif
}

TEST(SettingsTest, testUnreadableSettingsFilesAreMovedToBrokenAndNotLost) {
    const fs::path baseDir = fs::temp_directory_path() / "morexournal-test-broken-settings";
    std::error_code ec;
    fs::remove_all(baseDir, ec);
    fs::create_directories(baseDir);

    const std::vector<std::pair<std::string, std::string>> cases = {
            {"truncated", "<?xml version=\"1.0\"?>\n<settings>\n  <property name=\"mcpPort\" val"},
            {"empty", ""},
            {"zeros", std::string(128, '\0')},
            {"wrong_root", "<?xml version=\"1.0\"?>\n<notsettings/>\n"},
    };

    for (const auto& [label, content]: cases) {
        const fs::path dir = baseDir / label;
        fs::create_directories(dir);
        const fs::path file = dir / "settings.xml";
        const fs::path broken = dir / "settings.xml.broken";
        {
            std::ofstream out(file, std::ios::binary);
            out.write(content.data(), static_cast<std::streamsize>(content.size()));
        }

        Settings s(file);
        EXPECT_FALSE(s.load()) << "case=" << label;
        auto notice = s.consumeLoadFailureNotice();
        ASSERT_TRUE(notice.has_value()) << "case=" << label;
        EXPECT_FALSE(notice->empty());
        EXPECT_FALSE(s.consumeLoadFailureNotice().has_value());

        ASSERT_TRUE(fs::exists(broken)) << "case=" << label;
        std::ifstream brokenIn(broken, std::ios::binary);
        const std::string savedBroken((std::istreambuf_iterator<char>(brokenIn)), std::istreambuf_iterator<char>());
        EXPECT_EQ(savedBroken, content) << "case=" << label;

        // A later save writes a fresh settings.xml without touching settings.xml.broken
        s.setSidebarWidth(240);
        ASSERT_TRUE(fs::exists(file));
        Settings reloaded(file);
        ASSERT_TRUE(reloaded.load());
        EXPECT_EQ(reloaded.getSidebarWidth(), 240);

        std::ifstream brokenAfter(broken, std::ios::binary);
        const std::string brokenBytesAfter((std::istreambuf_iterator<char>(brokenAfter)),
                                           std::istreambuf_iterator<char>());
        EXPECT_EQ(brokenBytesAfter, content) << "case=" << label;
    }

    fs::remove_all(baseDir, ec);
}

TEST(SettingsTest, testAtomicSavePreservesSymlinkAndMakesFilePrivate) {
#ifdef _WIN32
    GTEST_SKIP() << "POSIX permissions and symlinks test";
#else
    const fs::path baseDir = fs::temp_directory_path() / "morexournal-test-atomic-symlink-perms";
    std::error_code ec;
    fs::remove_all(baseDir, ec);
    const fs::path realDir = baseDir / "dotfiles";
    const fs::path cfgDir = baseDir / "config";
    fs::create_directories(realDir);
    fs::create_directories(cfgDir);

    const fs::path realFile = realDir / "settings.xml";
    const fs::path linkFile = cfgDir / "settings.xml";
    {
        Settings init(realFile);
        init.setSidebarWidth(180);
    }
    ASSERT_EQ(::chmod(realFile.c_str(), 0644), 0);

    std::error_code symEc;
    fs::create_symlink(realFile, linkFile, symEc);
    if (symEc) {
        fs::remove_all(baseDir, ec);
        GTEST_SKIP() << "Symlinks unsupported: " << symEc.message();
    }

    Settings s(linkFile);
    ASSERT_TRUE(s.load());
    EXPECT_EQ(s.getSidebarWidth(), 180);

    // The file may hold the MCP token. Loading is enough to make it private, as nothing may change afterwards.
    struct stat st{};
    ASSERT_EQ(::stat(realFile.c_str(), &st), 0);
    EXPECT_EQ(st.st_mode & 0777, 0600);
    ASSERT_EQ(::chmod(realFile.c_str(), 0640), 0);
    s.setSidebarWidth(260);

    // Symlink must still be a symlink pointing to realFile
    EXPECT_TRUE(fs::is_symlink(fs::symlink_status(linkFile)));
    EXPECT_EQ(fs::read_symlink(linkFile), realFile);

    ASSERT_EQ(::stat(realFile.c_str(), &st), 0);
    EXPECT_EQ(st.st_mode & 0777, 0600);

    // New value persisted
    Settings check(linkFile);
    ASSERT_TRUE(check.load());
    EXPECT_EQ(check.getSidebarWidth(), 260);

    // No stray .tmp files left behind
    for (const auto& entry: fs::directory_iterator(realDir)) {
        EXPECT_EQ(entry.path().filename().string().find(".tmp."), std::string::npos);
    }

    fs::remove_all(baseDir, ec);
#endif
}

TEST(SettingsTest, testFailedSaveKeepsExistingFileIntactAndReportsError) {
#ifdef _WIN32
    GTEST_SKIP() << "POSIX RLIMIT_FSIZE test";
#else
    const fs::path baseDir = fs::temp_directory_path() / "morexournal-test-save-error";
    std::error_code ec;
    fs::remove_all(baseDir, ec);
    fs::create_directories(baseDir);

    const fs::path file = baseDir / "settings.xml";
    {
        Settings init(file);
        init.setSidebarWidth(190);
        init.setMcpPort(47999);
    }

    std::string originalBytes;
    {
        std::ifstream in(file, std::ios::binary);
        originalBytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    ASSERT_GT(originalBytes.size(), 4096U);

    Settings s(file);
    ASSERT_TRUE(s.load());
    int errorCount = 0;
    s.setSaveErrorCallback([&](const std::string& msg) {
        ++errorCount;
        EXPECT_FALSE(msg.empty());
    });

    struct rlimit oldLimit{};
    ASSERT_EQ(::getrlimit(RLIMIT_FSIZE, &oldLimit), 0);
    auto oldSig = std::signal(SIGXFSZ, SIG_IGN);

    struct rlimit smallLimit = oldLimit;
    smallLimit.rlim_cur = 1024;
    const bool limitSet = (::setrlimit(RLIMIT_FSIZE, &smallLimit) == 0);
    if (limitSet) {
        s.setSidebarWidth(275);
        s.setSidebarWidth(280);
        ::setrlimit(RLIMIT_FSIZE, &oldLimit);
    }
    std::signal(SIGXFSZ, oldSig);

    if (!limitSet) {
        fs::remove_all(baseDir, ec);
        GTEST_SKIP() << "Could not set RLIMIT_FSIZE in this environment";
    }

    EXPECT_FALSE(s.getLastSaveError().empty());
    EXPECT_EQ(errorCount, 1);

    // Original settings.xml must be completely untouched and still loadable
    std::string afterBytes;
    {
        std::ifstream in(file, std::ios::binary);
        afterBytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    EXPECT_EQ(afterBytes, originalBytes);

    // No temp files left behind
    for (const auto& entry: fs::directory_iterator(baseDir)) {
        EXPECT_EQ(entry.path().filename().string().find(".tmp."), std::string::npos);
    }

    // Saving succeeds again once the limit is restored
    s.setSidebarWidth(290);
    EXPECT_TRUE(s.getLastSaveError().empty());
    Settings check(file);
    ASSERT_TRUE(check.load());
    EXPECT_EQ(check.getSidebarWidth(), 290);
    EXPECT_EQ(check.getMcpPort(), 47999);

    fs::remove_all(baseDir, ec);
#endif
}

TEST(SettingsTest, testTwoWindowsDoNotOverwriteEachOthersChanges) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_twoWindows.xml"};
    {
        Settings init(tmp.path);
        init.transactionStart();
        init.setSnapGrid(true);
        init.setSidebarWidth(150);
        init.setAutosaveTimeout(3);
        init.setMcpPort(47615);
        init.transactionEnd();
    }

    // Both windows load the same file
    Settings winA(tmp.path);
    Settings winB(tmp.path);
    ASSERT_TRUE(winA.load());
    ASSERT_TRUE(winB.load());

    // Window A changes settings and saves
    winA.transactionStart();
    winA.setSnapGrid(false);
    winA.setMcpPort(47999);
    winA.getButtonConfig(BUTTON_TOUCH)->device = "Wacom Touch";
    winA.setDeviceClassForDevice("Wacom Pen", GDK_SOURCE_PEN, InputDeviceTypeOption::Pen);
    winA.transactionEnd();

    // Window B saves with NO changes (e.g. closing an untouched window): must leave A's file intact
    winB.save();
    {
        Settings check(tmp.path);
        ASSERT_TRUE(check.load());
        EXPECT_FALSE(check.isSnapGrid());
        EXPECT_EQ(check.getMcpPort(), 47999);
        EXPECT_EQ(check.getButtonConfig(BUTTON_TOUCH)->device, "Wacom Touch");
        EXPECT_EQ(check.getDeviceClassForDevice("Wacom Pen", GDK_SOURCE_PEN), InputDeviceTypeOption::Pen);
    }

    // Window B now makes an unrelated change and saves, then makes a second change and saves
    winB.setSidebarWidth(260);
    winB.setAutosaveTimeout(7);

    // Final file must contain BOTH Window A's changes and Window B's changes
    Settings finalLoaded(tmp.path);
    ASSERT_TRUE(finalLoaded.load());
    EXPECT_FALSE(finalLoaded.isSnapGrid());
    EXPECT_EQ(finalLoaded.getMcpPort(), 47999);
    EXPECT_EQ(finalLoaded.getButtonConfig(BUTTON_TOUCH)->device, "Wacom Touch");
    EXPECT_EQ(finalLoaded.getDeviceClassForDevice("Wacom Pen", GDK_SOURCE_PEN), InputDeviceTypeOption::Pen);
    EXPECT_EQ(finalLoaded.getSidebarWidth(), 260);
    EXPECT_EQ(finalLoaded.getAutosaveTimeout(), 7);
}

TEST(SettingsTest, testLastSaverWinsWhenAValueGoesBackToWhatTheFirstWindowLoaded) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_aba.xml"};
    auto widthOnDisk = [&] {
        Settings check(tmp.path);
        EXPECT_TRUE(check.load());
        return check.getSidebarWidth();
    };
    {
        Settings init(tmp.path);
        init.setSidebarWidth(201);
    }
    Settings winA(tmp.path);
    Settings winB(tmp.path);
    ASSERT_TRUE(winA.load());
    ASSERT_TRUE(winB.load());

    winA.setSidebarWidth(202);
    EXPECT_EQ(widthOnDisk(), 202);
    winB.setSidebarWidth(203);
    EXPECT_EQ(widthOnDisk(), 203);
    winA.setSidebarWidth(201);
    EXPECT_EQ(widthOnDisk(), 201);
    winB.save();  // B changed nothing since its last save
    EXPECT_EQ(widthOnDisk(), 201);
}

TEST(SettingsTest, testTwoWindowsMergeAddedRemovedAndNestedEntries) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_mergeNested.xml"};
    {
        Settings init(tmp.path);
        init.transactionStart();
        init.setColorPaletteSetting(fs::path("some") / "palette.gpl");
        init.setFont(XojFont("Serif", 12));
        init.getCustomElement("custom").setInt("shared", 1);
        init.getCustomElement("custom").setInt("removed", 1);
        init.getCustomElement("custom").child("nested").setInt("shared", 1);
        init.getCustomElement("removed").setInt("x", 1);
        init.transactionEnd();
    }
    Settings winA(tmp.path);
    Settings winB(tmp.path);
    ASSERT_TRUE(winA.load());
    ASSERT_TRUE(winB.load());

    winA.transactionStart();
    winA.setColorPaletteSetting({});
    winA.setFont(XojFont("Serif", 20));
    winA.getCustomElement("custom").attributes().erase("removed");
    winA.getCustomElement("custom").child("nested").setInt("shared", 2);
    winA.getCustomElement("added").setInt("fromA", 1);
    winA.setDeviceClassForDevice("Pen A", GDK_SOURCE_PEN, InputDeviceTypeOption::Pen);
    winA.transactionEnd();

    winB.transactionStart();
    winB.getCustomElement("custom").child("nested").setInt("fromB", 3);
    winB.getCustomElement("added").setInt("fromB", 1);
    winB.setDeviceClassForDevice("Pen B", GDK_SOURCE_PEN, InputDeviceTypeOption::Eraser);
    winB.transactionEnd();

    Settings merged(tmp.path);
    ASSERT_TRUE(merged.load());
    EXPECT_EQ(merged.getColorPaletteSetting(), Settings(tmp.path).getColorPaletteSetting());  // the default again
    EXPECT_EQ(merged.getFont().getName(), "Serif");
    EXPECT_DOUBLE_EQ(merged.getFont().getSize(), 20);
    int value = 0;
    EXPECT_FALSE(merged.getCustomElement("custom").getInt("removed", value));
    EXPECT_TRUE(merged.getCustomElement("custom").getInt("shared", value));
    EXPECT_TRUE(merged.getCustomElement("custom").child("nested").getInt("shared", value));
    EXPECT_EQ(value, 2);
    EXPECT_TRUE(merged.getCustomElement("custom").child("nested").getInt("fromB", value));
    EXPECT_EQ(value, 3);
    EXPECT_TRUE(merged.getCustomElement("added").getInt("fromA", value));
    EXPECT_TRUE(merged.getCustomElement("added").getInt("fromB", value));
    EXPECT_EQ(merged.getDeviceClassForDevice("Pen A", GDK_SOURCE_PEN), InputDeviceTypeOption::Pen);
    EXPECT_EQ(merged.getDeviceClassForDevice("Pen B", GDK_SOURCE_PEN), InputDeviceTypeOption::Eraser);

    // Window B still has the element in memory, but did not change it
    winA.transactionStart();
    winA.getCustomElement("removed").attributes().clear();
    winA.transactionEnd();
    winB.setSidebarWidth(260);
    Settings afterRemoval(tmp.path);
    ASSERT_TRUE(afterRemoval.load());
    EXPECT_FALSE(afterRemoval.getCustomElement("removed").getInt("x", value));
    EXPECT_EQ(afterRemoval.getSidebarWidth(), 260);
}

TEST(SettingsTest, testReadFileReturnsNothingForUnusableFiles) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_readFile.xml"};
    Settings win(tmp.path);
    EXPECT_EQ(win.readFile(), nullptr);  // no file
    win.setAutosaveTimeout(8);
    {
        Settings other(tmp.path);
        ASSERT_TRUE(other.load());
        other.setAutosaveTimeout(9);
    }
    auto file = win.readFile();
    ASSERT_NE(file, nullptr);
    EXPECT_EQ(file->getAutosaveTimeout(), 9);
    EXPECT_EQ(win.getAutosaveTimeout(), 8);

    // Values that are missing are the defaults, not those of this window. Old files are left to load(), which migrates.
    auto write = [&](const std::string& content) { std::ofstream(tmp.path, std::ios::binary) << content; };
    write("<settings><property name=\"uiLayoutVersion\" value=\"" + std::to_string(UI_LAYOUT_VERSION) +
          "\"/></settings>");
    file = win.readFile();
    ASSERT_NE(file, nullptr);
    EXPECT_EQ(file->getAutosaveTimeout(), 3);
    for (const char* content: {"", "<settings", "<other/>", "<settings/>"}) {
        write(content);
        EXPECT_EQ(win.readFile(), nullptr) << content;
        EXPECT_EQ(fs::file_size(tmp.path), std::string(content).size());
    }
}

TEST(SettingsTest, testChangePreferencesWritesValuesThisWindowAlreadyHas) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_changePreferences.xml"};
    Settings winA(tmp.path);
    winA.setAutosaveTimeout(3);
    winA.setSidebarWidth(200);
    Settings winB(tmp.path);
    ASSERT_TRUE(winB.load());
    winB.setAutosaveTimeout(9);
    winB.setSidebarWidth(300);

    winA.changePreferences([](Settings& s) { s.setAutosaveTimeout(3); });
    EXPECT_EQ(winA.getSidebarWidth(), 200);
    Settings check(tmp.path);
    ASSERT_TRUE(check.load());
    EXPECT_EQ(check.getAutosaveTimeout(), 3);
    EXPECT_EQ(check.getSidebarWidth(), 300);
}

TEST(SettingsTest, testWindowStartedWithDamagedFileKeepsWhatAnotherWindowWrites) {
    const fs::path dir = fs::temp_directory_path() / "morexournal-test-damaged-two-windows";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    const fs::path file = dir / "settings.xml";
    {
        Settings init(file);
        init.setMcpPort(47999);
    }
    Settings winA(file);
    ASSERT_TRUE(winA.load());
    { std::ofstream(file, std::ios::binary) << "<settings"; }

    Settings winB(file);
    EXPECT_FALSE(winB.load());
    EXPECT_FALSE(fs::exists(file));
    winA.setSidebarWidth(300);

    winB.save();
    {
        Settings check(file);
        ASSERT_TRUE(check.load());
        EXPECT_EQ(check.getMcpPort(), 47999);
        EXPECT_EQ(check.getSidebarWidth(), 300);
    }
    winB.setAutosaveTimeout(9);
    Settings check(file);
    ASSERT_TRUE(check.load());
    EXPECT_EQ(check.getMcpPort(), 47999);
    EXPECT_EQ(check.getSidebarWidth(), 300);
    EXPECT_EQ(check.getAutosaveTimeout(), 9);

    fs::remove_all(dir, ec);
}

TEST(SettingsTest, testFolderNamedLikeTheSettingsFileIsLeftAlone) {
    const fs::path dir = fs::temp_directory_path() / "morexournal-test-settings-folder";
    std::error_code ec;
    fs::remove_all(dir, ec);
    const fs::path file = dir / "settings.xml";
    fs::create_directories(file);

    Settings s(file);
    EXPECT_NO_THROW(EXPECT_FALSE(s.load()));
    EXPECT_TRUE(s.consumeLoadFailureNotice().has_value());
    EXPECT_NO_THROW(s.setSidebarWidth(240));
    EXPECT_TRUE(fs::is_directory(file));
    EXPECT_FALSE(fs::exists(dir / "settings.xml.broken"));

    fs::remove_all(dir, ec);
}

#ifdef __linux__
TEST(SettingsTest, testReadErrorWhileSavingIsReported) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_readError.xml"};
    {
        Settings init(tmp.path);
        init.setSidebarWidth(200);
    }
    Settings s(tmp.path);
    ASSERT_TRUE(s.load());

    // A regular file that can be opened, but gives an I/O error when it is read
    fs::remove(tmp.path);
    fs::create_symlink("/proc/self/mem", tmp.path);
    EXPECT_NO_THROW(s.setSidebarWidth(240));
    EXPECT_FALSE(s.getLastSaveError().empty());
    EXPECT_TRUE(fs::is_symlink(fs::symlink_status(tmp.path)));
}
#endif

TEST(SettingsTest, testSettingsFileThatCannotBeOpenedIsNeitherMovedNorOverwritten) {
#ifdef _WIN32
    GTEST_SKIP() << "POSIX permissions test";
#else
    const fs::path dir = fs::temp_directory_path() / "morexournal-test-settings-no-permission";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    const fs::path file = dir / "settings.xml";
    {
        Settings init(file);
        init.setMcpPort(47999);
    }
    Settings loadedBefore(file);
    ASSERT_TRUE(loadedBefore.load());

    ASSERT_EQ(::chmod(file.c_str(), 0), 0);
    if (std::ifstream(file).is_open()) {
        fs::remove_all(dir, ec);
        GTEST_SKIP() << "This user can read every file";
    }

    Settings s(file);
    EXPECT_FALSE(s.load());
    EXPECT_TRUE(s.consumeLoadFailureNotice().has_value());
    s.setSidebarWidth(240);

    loadedBefore.setSidebarWidth(250);
    EXPECT_FALSE(loadedBefore.getLastSaveError().empty());

    EXPECT_FALSE(fs::exists(dir / "settings.xml.broken"));
    ASSERT_EQ(::chmod(file.c_str(), 0600), 0);
    {
        Settings check(file);
        ASSERT_TRUE(check.load());
        EXPECT_EQ(check.getMcpPort(), 47999);
        EXPECT_EQ(check.getSidebarWidth(), 150);
    }

    // Going back to what the file holds leaves nothing to save
    loadedBefore.setSidebarWidth(150);
    EXPECT_TRUE(loadedBefore.getLastSaveError().empty());

    fs::remove_all(dir, ec);
#endif
}

TEST(SettingsTest, testWindowsSavingAtTheSameTimeKeepBothChanges) {
#ifdef _WIN32
    GTEST_SKIP() << "Saving takes no lock on Windows";
#else
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_sameTime.xml"};
    {
        Settings init(tmp.path);
        init.setSidebarWidth(200);
    }
    Settings winA(tmp.path);
    Settings winB(tmp.path);
    ASSERT_TRUE(winA.load());
    ASSERT_TRUE(winB.load());
    for (int i = 1; i <= 40; ++i) {
        std::atomic<int> ready{0};
        auto together = [&ready](auto&& change) {
            ++ready;
            while (ready < 2) {}
            change();
        };
        std::thread a([&] { together([&] { winA.setSidebarWidth(200 + i); }); });
        std::thread b([&] { together([&] { winB.setAutosaveTimeout(100 + i); }); });
        a.join();
        b.join();
        Settings check(tmp.path);
        ASSERT_TRUE(check.load());
        ASSERT_EQ(check.getSidebarWidth(), 200 + i);
        ASSERT_EQ(check.getAutosaveTimeout(), 100 + i);
    }
#endif
}

TEST(SettingsTest, testResolveMovedPalettePath) {
    const fs::path baseDir = fs::temp_directory_path() / "morexournal-test-palette-resolve";
    std::error_code ec;
    fs::remove_all(baseDir, ec);

    const fs::path builtInDir = baseDir / "builtin" / "palettes";
    const fs::path customDir = baseDir / "custom" / "palettes";
    const fs::path otherDir = baseDir / "other";
    fs::create_directories(builtInDir);
    fs::create_directories(customDir);
    fs::create_directories(otherDir);

    const fs::path builtInPal = builtInDir / "xournalpp.gpl";
    const fs::path customPal = customDir / "mine.gpl";
    const fs::path existingOther = otherDir / "direct.gpl";
    {
        std::ofstream(builtInPal) << "GIMP Palette\n";
        std::ofstream(customPal) << "GIMP Palette\n";
        std::ofstream(existingOther) << "GIMP Palette\n";
    }

    // Stale AppImage mount path resolves to the current built-in palette directory
    const fs::path staleAppImage =
            baseDir / "old_mount" / "usr" / "share" / "morexournal" / "palettes" / "xournalpp.gpl";
    EXPECT_EQ(Settings::resolvePalettePath(staleAppImage, builtInDir, customDir), builtInPal);

    // Migrated Xournal++ path resolves to the current built-in palette directory
    const fs::path staleXopp = baseDir / "removed" / "share" / "xournalpp" / "palettes" / "xournalpp.gpl";
    EXPECT_EQ(Settings::resolvePalettePath(staleXopp, builtInDir, customDir), builtInPal);

    // Custom palette in moved palettes folder falls back to customDir
    const fs::path staleCustom = baseDir / "old_home" / "palettes" / "mine.gpl";
    EXPECT_EQ(Settings::resolvePalettePath(staleCustom, builtInDir, customDir), customPal);

    // Existing file stays untouched
    EXPECT_EQ(Settings::resolvePalettePath(existingOther, builtInDir, customDir), existingOther);

    // Missing file outside a "palettes" folder is left as-is
    const fs::path missingOther = baseDir / "missing_dir" / "xournalpp.gpl";
    EXPECT_EQ(Settings::resolvePalettePath(missingOther, builtInDir, customDir), missingOther);

    fs::remove_all(baseDir, ec);
}

TEST(SettingsTest, testEmptyDeviceClassEntryIsIgnoredAndCleanedUp) {
    ScopedTempSettingsFile tmp{"xournalpp-test-units_Settings_emptyDeviceClass.xml"};
    {
        std::ofstream out(tmp.path, std::ios::binary);
        out << R"(<?xml version="1.0" encoding="UTF-8"?>
<settings>
  <property name="uiLayoutVersion" value="3"/>
  <data name="deviceClasses">
    <data name="">
      <attribute name="deviceClass" type="int" value="0"/>
      <attribute name="deviceSource" type="int" value="0"/>
    </data>
    <data name="Real Stylus">
      <attribute name="deviceClass" type="int" value="2"/>
      <attribute name="deviceSource" type="int" value="1"/>
    </data>
  </data>
</settings>
)";
    }

    Settings s(tmp.path);
    ASSERT_TRUE(s.load());

    const auto devices = s.getKnownInputDevices();
    ASSERT_EQ(devices.size(), 1U);
    EXPECT_EQ(devices[0].getName(), "Real Stylus");

    // Attempting to store an empty device name must be ignored
    s.setDeviceClassForDevice("", GDK_SOURCE_MOUSE, InputDeviceTypeOption::Disabled);
    EXPECT_EQ(s.getKnownInputDevices().size(), 1U);

    // Next real save must not write back the empty device entry
    s.setSidebarWidth(230);
    std::ifstream in(tmp.path, std::ios::binary);
    const std::string savedXml((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_EQ(savedXml.find("<data name=\"\">"), std::string::npos);
}

TEST(SettingsTest, testPageTemplateParseRejectsMalformedNumbers) {
    PageTemplateSettings tpl;
    const PageTemplateSettings initial = tpl;

    EXPECT_FALSE(tpl.parse("xoj/template\nsize=A4\n"));
    EXPECT_EQ(tpl, initial);

    EXPECT_FALSE(tpl.parse("xoj/template\nsize=595\n"));
    EXPECT_EQ(tpl, initial);

    EXPECT_FALSE(tpl.parse("xoj/template\nsize=-10x100\n"));
    EXPECT_EQ(tpl, initial);

    EXPECT_FALSE(tpl.parse("xoj/template\nsize=nanx100\n"));
    EXPECT_EQ(tpl, initial);

    EXPECT_FALSE(tpl.parse("xoj/template\nbackgroundColor=\n"));
    EXPECT_EQ(tpl, initial);

    EXPECT_FALSE(tpl.parse("xoj/template\nbackgroundColor=#\n"));
    EXPECT_EQ(tpl, initial);

    EXPECT_FALSE(tpl.parse("xoj/template\nbackgroundColor=#zzzz\n"));
    EXPECT_EQ(tpl, initial);

    EXPECT_TRUE(tpl.parse("xoj/template\ncopyLastPageSettings=false\nsize=612x792\nbackgroundColor=#112233\n"));
    EXPECT_FALSE(tpl.isCopyLastPageSettings());
    EXPECT_DOUBLE_EQ(tpl.getPageWidth(), 612.0);
    EXPECT_DOUBLE_EQ(tpl.getPageHeight(), 792.0);
    EXPECT_EQ(tpl.getBackgroundColor(), Color(0x112233U));
}

TEST(SettingsTest, testViewModeMigration) {
    ScopedTempSettingsFile outTmp{"xournalpp-test-units_Settings_testViewModeMigration.xml"};
    auto load = [&](const char* showToolbar, const char* defaultMode) {
        std::ofstream(outTmp.path) << R"(<?xml version="1.0"?>
<settings>
  <property name="uiLayoutVersion" value="3"/>
  <property name="showToolbar" value=")"
                                   << showToolbar << R"("/>
  <property name="defaultViewModeAttributes" value=")"
                                   << defaultMode << R"("/>
  <property name="fullscreenViewModeAttributes" value="goFullscren,showToolbar,showSidebar"/>
</settings>
)";
        Settings settings(outTmp.path);
        EXPECT_TRUE(settings.load());
        return settings.getViewModes();
    };
    // The old defaults opened the sidebar in fullscreen
    auto modes = load("true", "showToolbar");
    EXPECT_FALSE(modes[VIEW_MODE_FULLSCREEN].showSidebar);
    EXPECT_TRUE(modes[VIEW_MODE_FULLSCREEN].showToolbar);
    EXPECT_TRUE(modes[VIEW_MODE_DEFAULT].showToolbar);

    // Someone who works with the sidebar keeps it
    modes = load("true", "showToolbar,showSidebar");
    EXPECT_TRUE(modes[VIEW_MODE_FULLSCREEN].showSidebar);

    // A hidden toolbar was not stored in the default view mode
    modes = load("false", "showToolbar");
    EXPECT_FALSE(modes[VIEW_MODE_DEFAULT].showToolbar);
}

TEST(SettingsTest, testPageTemplateDoesNotDependOnTheLocale) {
    const std::string previous = setlocale(LC_NUMERIC, nullptr);
    for (const char* name: {"it_IT.UTF-8", "de_DE.UTF-8", "fr_FR.UTF-8", "it-IT", "C"}) {
        if (!setlocale(LC_NUMERIC, name)) {
            continue;  // not installed
        }
        SCOPED_TRACE(name);
        PageTemplateSettings tpl;
        EXPECT_NE(tpl.toString().find("\nsize=595.275591x841.889764\n"), std::string::npos) << tpl.toString();
        EXPECT_TRUE(tpl.parse("xoj/template\nsize=612.25x792.5\n"));
        EXPECT_DOUBLE_EQ(tpl.getPageWidth(), 612.25);
        EXPECT_DOUBLE_EQ(tpl.getPageHeight(), 792.5);
        // Written by older versions
        EXPECT_TRUE(tpl.parse("xoj/template\nsize=595,275591x841,889764\n"));
        EXPECT_DOUBLE_EQ(tpl.getPageWidth(), 595.275591);
        EXPECT_DOUBLE_EQ(tpl.getPageHeight(), 841.889764);
    }
    setlocale(LC_NUMERIC, previous.c_str());
}
