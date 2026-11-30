/*
 * MoreXournal
 *
 * Tests for clamping the main window size to the monitor work area
 *
 * @license GNU GPLv2 or later
 */

#include <gtest/gtest.h>

#include "gui/TopBarLogic.h"
#include "gui/WindowSizeLogic.h"

using xoj::gui::clampWindowSizeToWorkarea;
using xoj::gui::initialWindowOriginInWorkarea;
using xoj::gui::MIN_WINDOW_HEIGHT;
using xoj::gui::WindowPoint;
using xoj::gui::WindowRect;
using xoj::gui::WindowSize;
using xoj::topbar::MIN_WINDOW_WIDTH;

namespace {
constexpr WindowSize MAIN_MIN{MIN_WINDOW_WIDTH, MIN_WINDOW_HEIGHT};
}  // namespace

TEST(WindowSizeLogicTest, testFitsUnchanged) {
    constexpr WindowSize workarea{1920, 983};
    EXPECT_EQ(clampWindowSizeToWorkarea({1200, 800}, workarea, MAIN_MIN), (WindowSize{1200, 800}));
    EXPECT_EQ(clampWindowSizeToWorkarea({1920, 983}, workarea, MAIN_MIN), (WindowSize{1920, 983}));
    EXPECT_EQ(clampWindowSizeToWorkarea(MAIN_MIN, workarea, MAIN_MIN), MAIN_MIN);
}

TEST(WindowSizeLogicTest, testTooTallClampedToWorkareaHeight) {
    EXPECT_EQ(clampWindowSizeToWorkarea({1800, 1062}, {1920, 983}, MAIN_MIN), (WindowSize{1800, 983}));
}

TEST(WindowSizeLogicTest, testTooWideClampedToWorkareaWidth) {
    EXPECT_EQ(clampWindowSizeToWorkarea({2560, 800}, {1920, 983}, MAIN_MIN), (WindowSize{1920, 800}));
    EXPECT_EQ(clampWindowSizeToWorkarea({1800, 1062}, {1280, 800}, MAIN_MIN), (WindowSize{1280, 800}));
}

TEST(WindowSizeLogicTest, testTooSmallClampedToMinimum) {
    EXPECT_EQ(clampWindowSizeToWorkarea({300, 200}, {1920, 983}, MAIN_MIN), MAIN_MIN);
}

TEST(WindowSizeLogicTest, testUnknownWorkareaUnchanged) {
    constexpr WindowSize requested{1800, 1062};
    EXPECT_EQ(clampWindowSizeToWorkarea(requested, {0, 0}, MAIN_MIN), requested);
    EXPECT_EQ(clampWindowSizeToWorkarea(requested, {0, 983}, MAIN_MIN), requested);
    EXPECT_EQ(clampWindowSizeToWorkarea(requested, {1920, 0}, MAIN_MIN), requested);
    EXPECT_EQ(clampWindowSizeToWorkarea(requested, {-1, 983}, MAIN_MIN), requested);
    EXPECT_EQ(clampWindowSizeToWorkarea(requested, {1920, -10}, MAIN_MIN), requested);
}

TEST(WindowSizeLogicTest, testWorkareaSmallerThanMinimumUsesWorkarea) {
    EXPECT_EQ(clampWindowSizeToWorkarea({800, 600}, {500, 350}, MAIN_MIN), (WindowSize{500, 350}));
    EXPECT_EQ(clampWindowSizeToWorkarea({300, 200}, {500, 350}, MAIN_MIN), (WindowSize{500, 350}));
    EXPECT_EQ(clampWindowSizeToWorkarea({800, 900}, {500, 800}, MAIN_MIN), (WindowSize{500, 800}));
}

TEST(WindowSizeLogicTest, testInitialOriginCentersInsidePrimaryWorkarea) {
    constexpr WindowRect lgPrimary{1800, 25, 1920, 983};
    EXPECT_EQ(initialWindowOriginInWorkarea({1200, 800}, lgPrimary), (WindowPoint{2160, 116}));
    EXPECT_EQ(initialWindowOriginInWorkarea({1800, 983}, lgPrimary), (WindowPoint{1860, 26}));
}

TEST(WindowSizeLogicTest, testInitialOriginStaysStrictlyInsideSharedMonitorEdge) {
    constexpr WindowRect lgPrimary{1800, 25, 1920, 983};
    EXPECT_EQ(initialWindowOriginInWorkarea({1920, 983}, lgPrimary), (WindowPoint{1801, 26}));
    EXPECT_EQ(initialWindowOriginInWorkarea({2000, 1100}, lgPrimary), (WindowPoint{1801, 26}));
}

TEST(WindowSizeLogicTest, testInitialOriginWithDegenerateWorkarea) {
    EXPECT_EQ(initialWindowOriginInWorkarea({800, 600}, {0, 0, 0, 0}), (WindowPoint{0, 0}));
    EXPECT_EQ(initialWindowOriginInWorkarea({800, 600}, {100, 50, 1, 1}), (WindowPoint{100, 50}));
}
