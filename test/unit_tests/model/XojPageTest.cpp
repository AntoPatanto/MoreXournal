#include <limits>

#include <cairo.h>
#include <gtest/gtest.h>

#include "model/BackgroundConfig.h"
#include "model/PageType.h"
#include "model/XojPage.h"
#include "util/Color.h"
#include "view/background/DottedBackgroundView.h"
#include "view/background/GraphBackgroundView.h"
#include "view/background/IsoDottedBackgroundView.h"
#include "view/background/IsoGraphBackgroundView.h"
#include "view/background/LinedBackgroundView.h"
#include "view/background/PlainBackgroundView.h"

namespace {

TEST(XojPageHighlighterOperatorTest, DefaultPageUsesLightBackgroundOperator) {
    // XojPage defaults bgType to Lined and backgroundColor to Colors::white
    const XojPage page(500.0, 700.0);
    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_MULTIPLY);
}

TEST(XojPageHighlighterOperatorTest, StandardBackgroundColorSelectsOperatorByLuminance) {
    XojPage page(500.0, 700.0);
    page.setBackgroundType(PageType(PageTypeFormat::Plain));

    page.setBackgroundColor(Colors::black);
    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_SCREEN);

    page.setBackgroundColor(Colors::white);
    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_MULTIPLY);
}

TEST(XojPageHighlighterOperatorTest, PdfBackgroundForcesMultiplyEvenWithDarkColor) {
    XojPage page(500.0, 700.0);
    page.setBackgroundColor(Colors::black);
    page.setBackgroundPdfPageNr(0);

    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_MULTIPLY);
}

TEST(XojPageHighlighterOperatorTest, ImageBackgroundForcesMultiplyEvenWithDarkColor) {
    XojPage page(500.0, 700.0);
    page.setBackgroundColor(Colors::black);
    page.setBackgroundType(PageType(PageTypeFormat::Image));

    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_MULTIPLY);
}

TEST(XojPageHighlighterOperatorTest, SwitchingBackgroundTypesUpdatesOperator) {
    XojPage page(500.0, 700.0);
    page.setBackgroundColor(Colors::black);
    page.setBackgroundType(PageType(PageTypeFormat::Plain));
    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_SCREEN);

    page.setBackgroundType(PageType(PageTypeFormat::Image));
    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_MULTIPLY);

    page.setBackgroundType(PageType(PageTypeFormat::Graph));
    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_SCREEN);
}

struct PlainBackgroundViewAccessor: xoj::view::PlainBackgroundView {
    using PlainBackgroundView::getIndexBounds;
};

TEST(BackgroundViewTest, TinyLineSpacingDoesNotFreeze) {
    // Reproduces PDFV-14: step < 1 pt or non-finite must return an empty range.
    const auto tiny = PlainBackgroundViewAccessor::getIndexBounds(0.0, 842.0, 0.00001, 0.0, 842.0);
    EXPECT_GT(tiny.first, tiny.second);

    const auto zero = PlainBackgroundViewAccessor::getIndexBounds(0.0, 842.0, 0.0, 0.0, 842.0);
    EXPECT_GT(zero.first, zero.second);

    const auto neg = PlainBackgroundViewAccessor::getIndexBounds(0.0, 842.0, -5.0, 0.0, 842.0);
    EXPECT_GT(neg.first, neg.second);

    const auto nanStep = PlainBackgroundViewAccessor::getIndexBounds(
            0.0, 842.0, std::numeric_limits<double>::quiet_NaN(), 0.0, 842.0);
    EXPECT_GT(nanStep.first, nanStep.second);

    BackgroundConfig cfg("r1=0.00001");
    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64);
    cairo_t* cr = cairo_create(surf);

    xoj::view::LinedBackgroundView(595.0, 842.0, Colors::white, cfg).draw(cr);
    xoj::view::GraphBackgroundView(595.0, 842.0, Colors::white, cfg).draw(cr);
    xoj::view::DottedBackgroundView(595.0, 842.0, Colors::white, cfg).draw(cr);
    xoj::view::IsoGraphBackgroundView(595.0, 842.0, Colors::white, cfg).draw(cr);
    xoj::view::IsoDottedBackgroundView(595.0, 842.0, Colors::white, cfg).draw(cr);

    EXPECT_EQ(cairo_status(cr), CAIRO_STATUS_SUCCESS);
    cairo_destroy(cr);
    cairo_surface_destroy(surf);
}

}  // namespace
