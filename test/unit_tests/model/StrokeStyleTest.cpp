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

#include <cairo.h>
#include <config-test.h>
#include <gtest/gtest.h>

#include "model/LineStyle.h"
#include "model/StrokeStyle.h"
#include "util/Util.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

namespace {
constexpr double dashLinePattern[] = {6, 3};
constexpr double dashDotLinePattern[] = {6, 3, 0.5, 3};
constexpr double dotLinePattern[] = {0.5, 3};
constexpr double custPattern[] = {0.01, -1.0, 0.005};
}  // namespace

TEST(StrokeStyle, testParseStyle) {
    EXPECT_EQ(StrokeStyle::parseStyle("random"), LineStyle());
    EXPECT_EQ(StrokeStyle::parseStyle("cust: "), LineStyle());

    LineStyle l1;
    double testData[] = {100, 200, 300};
    l1.setDashes(std::vector<double>(testData, testData + 3));
    EXPECT_EQ(StrokeStyle::parseStyle("cust: 100 200 300"), l1);
}

TEST(StrokeStyle, testFormatStyle) {
    LineStyle dashLine;
    dashLine.setDashes(std::vector<double>(dashLinePattern, dashLinePattern + 2));
    EXPECT_EQ(StrokeStyle::formatStyle(dashLine), "dash");

    LineStyle dashDot;
    dashDot.setDashes(std::vector<double>(dashDotLinePattern, dashDotLinePattern + 4));
    EXPECT_EQ(StrokeStyle::formatStyle(dashDot), "dashdot");

    LineStyle dotLine;
    dotLine.setDashes(std::vector<double>(dotLinePattern, dotLinePattern + 2));
    EXPECT_EQ(StrokeStyle::formatStyle(dotLine), "dot");

    LineStyle custLine;
    custLine.setDashes(std::vector<double>(custPattern, custPattern + 3));
    EXPECT_EQ(StrokeStyle::formatStyle(custLine), "cust: 0.01 -1.00 0.01");
}

TEST(StrokeStyle, testInvalidDashPatternsFallBackToSolid) {
    // Reproduces MODEL-10 / FILES-24: zero, negative, tiny, or non-finite dash patterns must fall back to solid.
    EXPECT_EQ(StrokeStyle::parseStyle("cust: 0"), LineStyle());
    EXPECT_EQ(StrokeStyle::parseStyle("cust: 0 0"), LineStyle());
    EXPECT_EQ(StrokeStyle::parseStyle("cust: 5 -5"), LineStyle());
    EXPECT_EQ(StrokeStyle::parseStyle("cust: -1 2"), LineStyle());
    EXPECT_EQ(StrokeStyle::parseStyle("cust: 0.001"), LineStyle());
    EXPECT_EQ(StrokeStyle::parseStyle("cust: nan"), LineStyle());
    EXPECT_EQ(StrokeStyle::parseStyle("cust: inf"), LineStyle());

    // Valid non-negative pattern with positive sum still parses.
    const LineStyle ok = StrokeStyle::parseStyle("cust: 0 5");
    EXPECT_TRUE(ok.hasDashes());
    EXPECT_EQ(ok.getDashes(), (std::vector<double>{0.0, 5.0}));

    // Applying a parsed zero-dash style must not put Cairo into an error state.
    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 32, 32);
    cairo_t* cr = cairo_create(surf);
    const LineStyle parsedZero = StrokeStyle::parseStyle("cust: 0 0");
    Util::cairo_set_dash_from_vector(cr, parsedZero.getDashes(), 0.0);
    EXPECT_EQ(cairo_status(cr), CAIRO_STATUS_SUCCESS);
    cairo_destroy(cr);
    cairo_surface_destroy(surf);

    // Serialized clipboard LineStyle with zero dashes is sanitized on read.
    LineStyle bad;
    bad.setDashes({0.0, 0.0});
    ObjectOutputStream out(new BinObjectEncoding);
    bad.serialize(out);
    auto gstr = out.stealData();
    std::string bytes(gstr->str, gstr->len);
    g_string_free(gstr, true);

    ObjectInputStream in;
    ASSERT_TRUE(in.read(bytes.data(), bytes.size()));
    LineStyle decoded;
    decoded.readSerialized(in);
    EXPECT_FALSE(decoded.hasDashes());
}
