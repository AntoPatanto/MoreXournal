/*
 * MoreXournal
 *
 * Clamping a window size to the monitor work area
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>  // for clamp, max, min

namespace xoj::gui {

/// Minimum main window height allowed by the geometry hints in MainWindow
constexpr int MIN_WINDOW_HEIGHT = 400;

struct WindowPoint {
    int x = 0;
    int y = 0;

    bool operator==(const WindowPoint&) const = default;
};

struct WindowSize {
    int width = 0;
    int height = 0;

    bool operator==(const WindowSize&) const = default;
};

struct WindowRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    bool operator==(const WindowRect&) const = default;
};

/**
 * Clamp a requested window size so it fits inside the monitor work area without shrinking below the window's minimum
 * size. If the work area itself is smaller than the minimum on an axis, that axis uses the work area size.
 * Leaves the requested size unchanged when the work area is unknown (width or height <= 0).
 */
constexpr WindowSize clampWindowSizeToWorkarea(WindowSize requested, WindowSize workarea, WindowSize minimum) {
    if (workarea.width <= 0 || workarea.height <= 0) {
        return requested;
    }

    auto clampAxis = [](int value, int maxVal, int minVal) -> int {
        const int floorVal = std::min(minVal, maxVal);
        return std::clamp(value, floorVal, maxVal);
    };

    return {
            clampAxis(requested.width, workarea.width, minimum.width),
            clampAxis(requested.height, workarea.height, minimum.height),
    };
}

/**
 * Compute an initial top-left position that centres a window inside `workarea` while staying strictly inside its
 * left and top edges (by at least 1 px when `workarea` is wider/taller than 1 px) so macOS GDK Quartz screen lookup
 * does not match an adjacent monitor sharing that border.
 */
constexpr WindowPoint initialWindowOriginInWorkarea(WindowSize size, WindowRect workarea) {
    auto centerAxis = [](int origin, int span, int sizeVal) -> int {
        if (span <= 1) {
            return origin;
        }
        return origin + std::max(1, (span - sizeVal) / 2);
    };

    return {
            centerAxis(workarea.x, workarea.width, size.width),
            centerAxis(workarea.y, workarea.height, size.height),
    };
}

}  // namespace xoj::gui
