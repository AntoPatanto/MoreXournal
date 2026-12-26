/*
 * MoreXournal
 *
 * Geometry queries on elements: distance to a stroke, size cache
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <future>
#include <memory>
#include <thread>

#include <gtest/gtest.h>

#include "model/Element.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "pdf/base/XojPdfPage.h"
#include "util/Matrix.h"
#include "util/Rectangle.h"

TEST(ElementGeometry, distanceToADotOrARepeatedPoint) {
    Stroke dot;
    dot.setWidth(2);
    dot.setPointVector({Point(100, 100), Point(100, 100)});
    EXPECT_EQ(dot.distanceTo(100, 100), 0);
    EXPECT_NEAR(dot.distanceTo(110, 100), 9, 1e-9);

    // The repeated point must not hide the distance to the first segment
    Stroke s;
    s.setWidth(2);
    s.setPointVector({Point(100, 100), Point(150, 100), Point(150, 100), Point(150, 150)});
    EXPECT_EQ(s.distanceTo(120, 100), 0);
}

namespace {
/// Takes a while to compute its size, like a text that is laid out by Pango
class SlowElement: public Element {
public:
    explicit SlowElement(std::promise<void>& started): Element(ELEMENT_TEXT), started(started) {}

    const xoj::util::Point<double>& getOrigin() const override { return origin; }
    void move(double, double) override {}
    void scale(double, double, double, double, double, bool) override {}
    void rotate(double, double, double) override {}
    double distanceTo(double, double) const override { return 0; }
    bool isInSelection(ShapeContainer*) const override { return false; }
    ElementPtr clone() const override { return nullptr; }

private:
    void calcSize() const override {
        started.set_value();  // throws if the size is computed twice
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        this->boundingBox = {10, 20, 30, 40};
        this->snappedBounds = this->boundingBox;
    }

    std::promise<void>& started;
    xoj::util::Point<double> origin;
};
}  // namespace

TEST(ElementGeometry, theSizeIsCompleteForEveryThread) {
    std::promise<void> started;
    const SlowElement e(started);
    auto renderThread = std::async(std::launch::async, [&e] { return e.getBoundingBox(); });
    started.get_future().wait();
    EXPECT_EQ(e.getBoundingBox(), xoj::util::Rectangle<double>(10, 20, 30, 40));
    EXPECT_EQ(renderThread.get(), xoj::util::Rectangle<double>(10, 20, 30, 40));
}

TEST(ElementGeometry, searchMarksFollowTheTransformationOfTheText) {
    using xoj::util::Matrix;
    Text plain;
    plain.setText("Hello");
    plain.setTransformation(Matrix::TRANSLATION(100, 100));
    const auto marks = plain.findText("hello");
    ASSERT_EQ(marks.size(), 1U);
    const double width = marks[0].x2 - marks[0].x1;
    const double height = marks[0].y2 - marks[0].y1;
    EXPECT_NEAR(marks[0].x1, 100, 1);
    EXPECT_NEAR(marks[0].y1, 100, 1);
    ASSERT_GT(width, height);

    Text scaled;
    scaled.setText("Hello");
    scaled.setTransformation(Matrix{3, 0, 0, 3, {100, 100}});
    const auto big = scaled.findText("hello");
    ASSERT_EQ(big.size(), 1U);
    EXPECT_NEAR(big[0].x1, 100, 1);
    EXPECT_NEAR(big[0].x2 - big[0].x1, 3 * width, 1);
    EXPECT_NEAR(big[0].y2 - big[0].y1, 3 * height, 1);

    // A quarter turn: the word runs downwards, to the left of the origin
    Text rotated;
    rotated.setText("Hello");
    rotated.setTransformation(Matrix{0, 1, -1, 0, {100, 100}});
    const auto turned = rotated.findText("hello");
    ASSERT_EQ(turned.size(), 1U);
    EXPECT_NEAR(turned[0].x1, 100 - height, 1);
    EXPECT_NEAR(turned[0].x2, 100, 1);
    EXPECT_NEAR(turned[0].y1, 100, 1);
    EXPECT_NEAR(turned[0].y2, 100 + width, 1);
}

TEST(ElementGeometry, searchMarksStayAlignedWhenLowerCaseChangesLength) {
    auto expectedRect = [](const Text& t, size_t startByte, size_t lastCharByte) {
        auto layout = t.createPangoLayout();
        pango_layout_set_text(layout.get(), t.getText().c_str(), static_cast<int>(t.getText().size()));
        PangoRectangle r1 = {0};
        pango_layout_index_to_pos(layout.get(), static_cast<int>(startByte), &r1);
        PangoRectangle r2 = {0};
        pango_layout_index_to_pos(layout.get(), static_cast<int>(lastCharByte), &r2);
        return XojPdfRectangle(static_cast<double>(r1.x) / PANGO_SCALE, static_cast<double>(r1.y) / PANGO_SCALE,
                               (static_cast<double>(r2.x) + r2.width) / PANGO_SCALE,
                               (static_cast<double>(r2.y) + r2.height) / PANGO_SCALE);
    };
    auto expectRectNear = [](const XojPdfRectangle& actual, const XojPdfRectangle& expected, const char* label) {
        EXPECT_NEAR(actual.x1, expected.x1, 0.5) << label;
        EXPECT_NEAR(actual.y1, expected.y1, 0.5) << label;
        EXPECT_NEAR(actual.x2, expected.x2, 0.5) << label;
        EXPECT_NEAR(actual.y2, expected.y2, 0.5) << label;
    };

    // Characters whose UTF-8 byte length changes in lower case:
    // U+0130 'İ' (2 -> 3 bytes), U+1E9E 'ẞ' (3 -> 2 bytes), U+212A 'K' Kelvin sign (3 -> 1 byte)
    for (const std::string& prefix: {"\u0130 ", "\u1E9E ", "\u212A "}) {
        Text t;
        t.setText(prefix + "abc");
        const auto marks = t.findText("abc");
        ASSERT_EQ(marks.size(), 1U) << prefix;
        expectRectNear(marks[0], expectedRect(t, prefix.size(), prefix.size() + 2), prefix.c_str());
    }

    // Match containing such a character
    {
        Text t;
        t.setText("a\u0130b");
        const auto marks = t.findText("a\u0130b");
        ASSERT_EQ(marks.size(), 1U);
        expectRectNear(marks[0], expectedRect(t, 0, t.getText().size() - 1), "contains I-dot");
    }
    {
        Text t;
        t.setText("a\u1E9Eb");
        const auto marks = t.findText("a\u00DFb");
        ASSERT_EQ(marks.size(), 1U);
        expectRectNear(marks[0], expectedRect(t, 0, t.getText().size() - 1), "contains sharp-S");
    }
    {
        Text t;
        t.setText("a\u212Ab");
        const auto marks = t.findText("akb");
        ASSERT_EQ(marks.size(), 1U);
        expectRectNear(marks[0], expectedRect(t, 0, t.getText().size() - 1), "contains Kelvin");
    }

    // Several matches in one text separated by length-changing characters
    {
        Text t;
        const std::string s = "\u0130 x \u1E9E x \u212A x";
        t.setText(s);
        const auto marks = t.findText("x");
        ASSERT_EQ(marks.size(), 3U);
        size_t pos = 0;
        for (size_t i = 0; i < 3; ++i) {
            pos = s.find('x', pos);
            ASSERT_NE(pos, std::string::npos);
            expectRectNear(marks[i], expectedRect(t, pos, pos), "multiple matches");
            ++pos;
        }
    }
}

TEST(ElementGeometry, searchFindsEveryFormOfTheGreekSigma) {
    Text t;
    t.setText("ΟΔΟΣ ΣΑΣ οδός σας");
    EXPECT_EQ(t.findText("οδος").size(), 1U);
    EXPECT_EQ(t.findText("ΟΔΟΣ").size(), 1U);
    EXPECT_EQ(t.findText("σας").size(), 2U);
    EXPECT_EQ(t.findText("ΣΑ").size(), 2U);
    EXPECT_EQ(t.findText("Σ").size(), 6U);
}
