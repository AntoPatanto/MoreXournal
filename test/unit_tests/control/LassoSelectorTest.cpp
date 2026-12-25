/*
 * MoreXournal
 *
 * Lasso selections that reach the edges of the page
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

#include "control/tools/Selector.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"

TEST(LassoSelector, fastLoopAroundAPageCornerSelectsInBothDirections) {
    constexpr double W = 600;
    constexpr double H = 800;
    DocumentHandler handler;
    Document doc(&handler);

    for (bool right: {false, true}) {
        for (bool bottom: {false, true}) {
            const auto at = [&](double x, double y) {
                return Selector::BoundaryPoint(right ? W - x : x, bottom ? H - y : y);
            };
            auto page = std::make_shared<XojPage>(W, H);
            const auto addStroke = [&](double x, double y) {
                auto s = std::make_unique<Stroke>();
                const auto p = at(x, y);
                const auto q = at(x + 10, y + 10);
                s->setPointVector({Point(p.x, p.y), Point(q.x, q.y)});
                const Element* res = s.get();
                page->getSelectedLayer()->addElement(std::move(s));
                return res;
            };
            const std::vector<const Element*> inside{addStroke(50, 50), addStroke(120, 120), addStroke(-80, -80)};
            addStroke(400, 400);
            addStroke(60, 400);
            addStroke(400, 60);

            // Leaves the page through one edge and comes back through the other one, without a point at the corner
            std::vector<Selector::BoundaryPoint> loop{at(200, 200), at(100, 190), at(-20, 180),
                                                      at(180, -20), at(190, 100), at(198, 195)};
            for (bool reversed: {false, true}) {
                if (reversed) {
                    std::reverse(loop.begin(), loop.end());
                }
                LassoSelector lasso(loop.front().x, loop.front().y);
                for (size_t i = 1; i < loop.size(); i++) {
                    lasso.currentPos(loop[i].x, loop[i].y);
                }
                lasso.finalize(page, false, &doc);
                std::vector<const Element*> selected;
                for (const auto& p: lasso.releaseElements()) {
                    selected.push_back(p.e);
                }
                EXPECT_EQ(selected, inside) << "right " << right << " bottom " << bottom << " reversed " << reversed;
            }
        }
    }
}
