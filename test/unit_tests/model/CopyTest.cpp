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
