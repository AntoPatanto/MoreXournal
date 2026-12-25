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
