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

#include <cstdint>

#include <cairo.h>
#include <gtest/gtest.h>

#include "util/Range.h"
#include "util/raii/CairoWrappers.h"
#include "view/Mask.h"

using xoj::view::Mask;

namespace {

struct Target {
    Target(int width, int height):
            surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height), xoj::util::adopt),
            cr(cairo_create(surface.get()), xoj::util::adopt) {}

    auto pixel(int x, int y) const -> uint32_t {
        cairo_surface_flush(surface.get());
        const auto* row =
                cairo_image_surface_get_data(surface.get()) + y * cairo_image_surface_get_stride(surface.get());
        return reinterpret_cast<const uint32_t*>(row)[x];
    }

    xoj::util::CairoSurfaceSPtr surface;
    xoj::util::CairoSPtr cr;
};

}  // namespace

TEST(MaskTest, paintToAppliesTheFilter) {
    // Lines of one pixel, scaled down
    Mask mask(1, Range(0, 0, 200, 200), 1.0, CAIRO_CONTENT_COLOR_ALPHA);
    cairo_set_antialias(mask.get(), CAIRO_ANTIALIAS_NONE);
    cairo_set_source_rgb(mask.get(), 1, 1, 1);
    for (int i = 0; i < 200; i += 2) {
        cairo_rectangle(mask.get(), i, 0, 1, 200);
    }
    cairo_fill(mask.get());

    auto countBlended = [&](cairo_filter_t filter) {
        Target target(80, 80);
        cairo_scale(target.cr.get(), 0.4, 0.4);
        mask.paintTo(target.cr.get(), filter);
        int n = 0;
        for (int x = 1; x < 79; x++) {
            const auto p = target.pixel(x, 40);
            n += p != 0 && p != 0xffffffff;
        }
        return n;
    };
    EXPECT_EQ(countBlended(CAIRO_FILTER_FAST), 0);  // Each pixel is copied from one pixel of the mask
    EXPECT_GT(countBlended(CAIRO_FILTER_GOOD), 60);
}

TEST(MaskTest, aTooBigMaskDoesNotBreakTheTarget) {
    Mask mask(1, Range(0, 0, 10, 40000), 1.0, CAIRO_CONTENT_COLOR_ALPHA);
    Target target(10, 10);
    mask.paintTo(target.cr.get());
    mask.paintToWithAlpha(target.cr.get(), 100);
    mask.blitTo(target.cr.get());
    EXPECT_EQ(cairo_status(target.cr.get()), CAIRO_STATUS_SUCCESS);

    cairo_set_source_rgb(target.cr.get(), 1, 1, 1);
    cairo_paint(target.cr.get());
    EXPECT_EQ(target.pixel(5, 5), 0xffffffff);
}

TEST(MaskTest, limitZoomGivesTheBiggestPossibleMask) {
    EXPECT_EQ(Mask::limitZoom(3.0, 595, 842, 2), 3.0);

    for (int DPIScaling: {1, 2, 3}) {
        for (double height: {14000.0, 14000.3, 33000.0, 200000.7}) {
            const double zoom = Mask::limitZoom(10.0, 1, height, DPIScaling);
            EXPECT_GT(zoom * height * DPIScaling, 32767 - 3 * DPIScaling);
            Mask mask(DPIScaling, Range(0, 0, 1, height), zoom, CAIRO_CONTENT_ALPHA);
            EXPECT_EQ(cairo_status(mask.get()), CAIRO_STATUS_SUCCESS) << height << " at scale " << DPIScaling;
        }
    }
}
