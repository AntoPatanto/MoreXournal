/*
 * MoreXournal
 *
 * Copies of pages, layers and elements keep all their properties
 *
 * @license GNU GPLv2 or later
 */

#include <memory>

#include <gtest/gtest.h>

#include "model/Layer.h"
#include "model/Link.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "model/XojPage.h"

TEST(ModelCopy, layerKeepsNameAndVisibility) {
    Layer layer;
    layer.setName("Solutions");
    layer.setVisible(false);
    std::unique_ptr<Layer> copy(layer.clone());
    EXPECT_EQ(copy->getName(), "Solutions");
    EXPECT_FALSE(copy->isVisible());
}

TEST(ModelCopy, pageKeepsBackgroundNameAndHiddenLayers) {
    struct TestPage: public XojPage {
        using XojPage::setLayerVisible;
        using XojPage::XojPage;
    } page(100, 100);
    page.setBackgroundName("Paper");
    page.getSelectedLayer()->setVisible(false);
    page.setLayerVisible(0, false);
    XojPage copy(page);
    EXPECT_TRUE(copy.backgroundHasName());
    EXPECT_EQ(copy.getBackgroundName(), "Paper");
    EXPECT_FALSE(copy.isLayerVisible(1));
    EXPECT_FALSE(copy.isLayerVisible(0));
}

TEST(ModelCopy, linkKeepsAlignment) {
    Link link;
    link.setText("one\ntwo");
    link.setAlignment(TextAlignment::RIGHT);
    auto copy = link.clone();
    EXPECT_EQ(dynamic_cast<Link&>(*copy).getAlignment(), TextAlignment::RIGHT);
}

TEST(ModelCopy, copyOfATextBeingEditedIsNotHidden) {
    Text text;
    text.setInEditing(true);
    EXPECT_FALSE(text.cloneText()->isInEditing());
}

TEST(ModelCopy, aTextIsMeasuredBeforeItsSizeIsUsed) {
    struct Corner: ShapeContainer {
        bool contains(double x, double y) const override { return x < 1 && y < 1; }
    } corner;
    Text text;
    text.setText("Some text");
    // Neither has been drawn yet
    const auto copy = text.cloneText();
    EXPECT_FALSE(copy->isInSelection(&corner));
    EXPECT_FALSE(text.isInSelection(&corner));
    EXPECT_EQ(copy->getNaturalSize(), text.getNaturalSize());
    EXPECT_GT(copy->getNaturalSize().width, 1);

    // A copy of a measured text
    const auto second = text.cloneText();
    EXPECT_EQ(second->getNaturalSize(), text.getNaturalSize());
    EXPECT_EQ(second->getBoundingBox(), text.getBoundingBox());
}

TEST(ModelCopy, aCopiedStrokeHasTheSameBounds) {
    Stroke s;
    s.setWidth(2);
    s.setPointVector({Point(10, 20), Point(40, 60)});
    const auto notMeasured = s.cloneStroke();
    const auto expected = s.getBoundingBox();
    EXPECT_EQ(notMeasured->getBoundingBox(), expected);
    EXPECT_EQ(s.cloneStroke()->getBoundingBox(), expected);
}

TEST(StrokePressure, scalingKeepsPointsWithoutPressure) {
    Stroke s;
    s.setPointVector({Point(0, 0, 2), Point(10, 0, 3), Point(20, 0, Point::NO_PRESSURE)});
    s.scalePressure(2);
    EXPECT_EQ(s.getPoint(0).z, 4);
    EXPECT_EQ(s.getPoint(1).z, 6);
    EXPECT_EQ(s.getPoint(2).z, Point::NO_PRESSURE);
}

TEST(StrokeBounds, strokeOutsideTheTopLeftCornerOfThePage) {
    Stroke s;
    s.setWidth(2);
    s.addPoint(Point(-50, -40));
    s.addPoint(Point(-40, -35));
    EXPECT_EQ(s.getBoundingBox(), xoj::util::Rectangle<double>(-51, -41, 12, 7));
    EXPECT_EQ(s.getSnappedBounds(), xoj::util::Rectangle<double>(-50, -40, 10, 5));
}

TEST(StrokeBounds, strokeWithoutPointsIsEmpty) {
    Stroke s;
    EXPECT_EQ(s.getBoundingBox(), xoj::util::Rectangle<double>());
}
