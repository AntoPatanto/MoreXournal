/*
 * MoreXournal
 *
 * Geometry queries on elements: distance to a stroke
 *
 * @license GNU GPLv2 or later
 */

#include <gtest/gtest.h>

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
