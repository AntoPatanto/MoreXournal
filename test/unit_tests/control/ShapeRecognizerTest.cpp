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

#include <cmath>   // for cos, sin, hypot, M_PI
#include <memory>  // for unique_ptr
#include <vector>  // for vector

#include <gtest/gtest.h>

#include "control/shaperecognizer/ShapeRecognizer.h"
#include "control/shaperecognizer/ShapeSensitivityLogic.h"
#include "model/Point.h"
#include "model/Stroke.h"

namespace {
constexpr double MIN_SIZE = 40.0;

/// Deterministic noise in [-amplitude, amplitude]
double noise(size_t i, double amplitude) { return amplitude * std::sin(static_cast<double>(i) * 12.9898); }

/// Build a stroke going through the given corners, sampling a point every `step` units, with some noise
std::unique_ptr<Stroke> makePolyline(const std::vector<Point>& corners, double amplitude, double step = 2.0) {
    auto s = std::make_unique<Stroke>();
    size_t n = 0;
    for (size_t c = 0; c + 1 < corners.size(); c++) {
        const Point& a = corners[c];
        const Point& b = corners[c + 1];
        const auto count = static_cast<int>(std::hypot(b.x - a.x, b.y - a.y) / step);
        for (int k = 0; k < count; k++, n++) {
            const double t = static_cast<double>(k) / count;
            s->addPoint(Point(a.x + t * (b.x - a.x) + noise(n, amplitude),
                              a.y + t * (b.y - a.y) + noise(n + 7, amplitude)));
        }
    }
    s->addPoint(corners.back());
    return s;
}

std::unique_ptr<Stroke> makeCircle(double cx, double cy, double r, double amplitude) {
    auto s = std::make_unique<Stroke>();
    const int count = 120;
    for (int i = 0; i <= count; i++) {
        const double angle = 2 * M_PI * i / count;
        const double rr = r + noise(static_cast<size_t>(i), amplitude);
        s->addPoint(Point(cx + rr * std::cos(angle), cy + rr * std::sin(angle)));
    }
    return s;
}

bool isClosed(const Stroke& s) {
    const auto& pts = s.getPointVector();
    return pts.size() > 2 && pts.front().lineLengthTo(pts.back()) < 1e-9;
}
}  // namespace

TEST(ShapeRecognizerTest, noisyLineGivesTwoPoints) {
    auto stroke = makePolyline({Point(10, 10), Point(210, 120)}, 0.5);
    ShapeRecognizer reco;
    auto result = reco.recognizePatterns(stroke.get(), MIN_SIZE);
    ASSERT_NE(result, nullptr);
    ASSERT_EQ(result->getPointCount(), 2U);
    EXPECT_NEAR(result->getPoint(0).x, 10, 3);
    EXPECT_NEAR(result->getPoint(0).y, 10, 3);
    EXPECT_NEAR(result->getPoint(1).x, 210, 3);
    EXPECT_NEAR(result->getPoint(1).y, 120, 3);
}

TEST(ShapeRecognizerTest, rectangleGivesFiveClosedPoints) {
    auto stroke = makePolyline({Point(0, 0), Point(200, 0), Point(200, 100), Point(0, 100), Point(0, 0)}, 0.5);
    ShapeRecognizer reco;
    auto result = reco.recognizePatterns(stroke.get(), MIN_SIZE);
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->getPointCount(), 5U);
    EXPECT_TRUE(isClosed(*result));
}

TEST(ShapeRecognizerTest, triangleGivesFourClosedPoints) {
    auto stroke = makePolyline({Point(0, 0), Point(200, 0), Point(100, 150), Point(0, 0)}, 0.5);
    ShapeRecognizer reco;
    auto result = reco.recognizePatterns(stroke.get(), MIN_SIZE);
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->getPointCount(), 4U);
    EXPECT_TRUE(isClosed(*result));
}

TEST(ShapeRecognizerTest, noisyCircleGivesClosedStroke) {
    auto stroke = makeCircle(100, 100, 60, 1.0);
    ShapeRecognizer reco;
    auto result = reco.recognizePatterns(stroke.get(), MIN_SIZE);
    ASSERT_NE(result, nullptr);
    EXPECT_GT(result->getPointCount(), 5U);
    EXPECT_TRUE(isClosed(*result));
    for (const auto& p: result->getPointVector()) {
        EXPECT_NEAR(std::hypot(p.x - 100, p.y - 100), 60, 3);
    }
}

TEST(ShapeRecognizerTest, scribbleIsNotRecognized) {
    auto stroke = makePolyline({Point(0, 0), Point(80, 60), Point(10, 90), Point(120, 10), Point(30, 30),
                                Point(140, 100), Point(60, 0), Point(100, 120)},
                               2.0);
    ShapeRecognizer reco;
    EXPECT_EQ(reco.recognizePatterns(stroke.get(), MIN_SIZE), nullptr);
}

TEST(ShapeRecognizerTest, strokeBelowMinSizeIsNotRecognized) {
    auto stroke = makePolyline({Point(10, 10), Point(30, 20)}, 0.0, 1.0);
    ShapeRecognizer reco;
    EXPECT_EQ(reco.recognizePatterns(stroke.get(), MIN_SIZE), nullptr);
    // The same line is recognized with a smaller minimum size
    ShapeRecognizer reco2;
    EXPECT_NE(reco2.recognizePatterns(stroke.get(), 10.0), nullptr);
}

TEST(ShapeRecognizerTest, recognizedStrokesArePlainStrokes) {
    ShapeRecognizer reco;

    auto line = reco.recognizePatterns(makePolyline({Point(10, 10), Point(210, 120)}, 0.5).get(), MIN_SIZE);
    ASSERT_NE(line, nullptr);
    EXPECT_FALSE(line->getShape());

    ShapeRecognizer reco2;
    auto rect = reco2.recognizePatterns(
            makePolyline({Point(0, 0), Point(200, 0), Point(200, 100), Point(0, 100), Point(0, 0)}, 0.5).get(),
            MIN_SIZE);
    ASSERT_NE(rect, nullptr);
    EXPECT_FALSE(rect->getShape());

    ShapeRecognizer reco3;
    auto triangle = reco3.recognizePatterns(
            makePolyline({Point(0, 0), Point(200, 0), Point(100, 150), Point(0, 0)}, 0.5).get(), MIN_SIZE);
    ASSERT_NE(triangle, nullptr);
    EXPECT_FALSE(triangle->getShape());

    ShapeRecognizer reco4;
    auto circle = reco4.recognizePatterns(makeCircle(100, 100, 60, 1.0).get(), MIN_SIZE);
    ASSERT_NE(circle, nullptr);
    EXPECT_FALSE(circle->getShape());
}

TEST(ShapeRecognizerTest, wobblyLineRespondsToStrictAndTolerantParams) {
    // Gently bowed stroke: curvature det around 0.025 (rejected at strict 0.005, accepted at tolerant 0.045)
    auto stroke = std::make_unique<Stroke>();
    for (int i = 0; i <= 100; i++) {
        const double t = static_cast<double>(i) / 100.0;
        const double x = 200.0 * t;
        const double y = 14.0 * std::sin(M_PI * t);
        stroke->addPoint(Point(x, y));
    }

    ShapeRecognizer strictReco(xoj::shapes::paramsForSensitivity(0));
    ShapeRecognizerDiagnostics strictDiag;
    EXPECT_EQ(strictReco.recognizePatterns(stroke.get(), MIN_SIZE, &strictDiag), nullptr);
    EXPECT_EQ(strictDiag.shape, RecognizedShapeKind::None);
    EXPECT_FALSE(strictDiag.reasons.empty());

    ShapeRecognizer tolerantReco(xoj::shapes::paramsForSensitivity(100));
    ShapeRecognizerDiagnostics tolerantDiag;
    auto recognized = tolerantReco.recognizePatterns(stroke.get(), MIN_SIZE, &tolerantDiag);
    ASSERT_NE(recognized, nullptr);
    EXPECT_EQ(recognized->getPointCount(), 2U);
    EXPECT_EQ(tolerantDiag.shape, RecognizedShapeKind::Line);
}

TEST(ShapeRecognizerTest, imperfectCircleRespondsToStrictAndTolerantParams) {
    // Slightly oval circle (rx=60, ry=48): det is around 0.90 (below strict 0.985, above tolerant 0.85)
    auto stroke = std::make_unique<Stroke>();
    for (int i = 0; i <= 120; i++) {
        const double angle = 2.0 * M_PI * i / 120.0;
        stroke->addPoint(Point(100.0 + 60.0 * std::cos(angle), 100.0 + 48.0 * std::sin(angle)));
    }

    ShapeRecognizer strictReco(xoj::shapes::paramsForSensitivity(0));
    ShapeRecognizerDiagnostics strictDiag;
    EXPECT_EQ(strictReco.recognizePatterns(stroke.get(), MIN_SIZE, &strictDiag), nullptr);
    EXPECT_EQ(strictDiag.shape, RecognizedShapeKind::None);
    EXPECT_FALSE(strictDiag.reasons.empty());

    ShapeRecognizer tolerantReco(xoj::shapes::paramsForSensitivity(100));
    ShapeRecognizerDiagnostics tolerantDiag;
    auto recognized = tolerantReco.recognizePatterns(stroke.get(), MIN_SIZE, &tolerantDiag);
    ASSERT_NE(recognized, nullptr);
    EXPECT_EQ(tolerantDiag.shape, RecognizedShapeKind::Circle);
}

TEST(ShapeRecognizerTest, slantToleranceControlsAxisStraightening) {
    // Line slanted by ~7 degrees from horizontal
    const double angleRad = 7.0 * M_PI / 180.0;
    auto stroke = makePolyline({Point(0, 0), Point(200.0 * std::cos(angleRad), 200.0 * std::sin(angleRad))}, 0.0);

    ShapeRecognizerParams noSlant;
    noSlant.slantToleranceDeg = 0.0;
    ShapeRecognizer recoNoSlant(noSlant);
    auto slanted = recoNoSlant.recognizePatterns(stroke.get(), MIN_SIZE);
    ASSERT_NE(slanted, nullptr);
    ASSERT_EQ(slanted->getPointCount(), 2U);
    EXPECT_GT(std::fabs(slanted->getPoint(1).y - slanted->getPoint(0).y), 10.0);

    ShapeRecognizerParams wideSlant;
    wideSlant.slantToleranceDeg = 10.0;
    ShapeRecognizer recoWideSlant(wideSlant);
    auto straightened = recoWideSlant.recognizePatterns(stroke.get(), MIN_SIZE);
    ASSERT_NE(straightened, nullptr);
    ASSERT_EQ(straightened->getPointCount(), 2U);
    EXPECT_NEAR(straightened->getPoint(1).y, straightened->getPoint(0).y, 1e-6);
}

TEST(ShapeRecognizerTest, diagnosticsReportTooSmallStroke) {
    auto stroke = makePolyline({Point(0, 0), Point(15, 0)}, 0.0, 1.0);
    ShapeRecognizer reco;
    ShapeRecognizerDiagnostics diag;
    EXPECT_EQ(reco.recognizePatterns(stroke.get(), MIN_SIZE, &diag), nullptr);
    EXPECT_EQ(diag.shape, RecognizedShapeKind::None);
    ASSERT_EQ(diag.reasons.size(), 1U);
    EXPECT_NE(diag.reasons[0].find("15"), std::string::npos);
    EXPECT_NE(diag.reasons[0].find("40"), std::string::npos);
}

TEST(ShapeRecognizerTest, lowBoxesDoNotBecomeGiantTriangles) {
    // Low boxes whose long sides absorb a short side must never collapse into a triangle with a far-off vertex
    const std::vector<std::pair<double, double>> boxSizes = {{200.0, 50.0}, {200.0, 40.0}, {200.0, 30.0},
                                                             {150.0, 50.0}, {60.0, 20.0},  {400.0, 60.0}};

    for (const auto& [w, h]: boxSizes) {
        auto stroke = makePolyline(
                {Point(100, 100), Point(100 + w, 100), Point(100 + w, 100 + h), Point(100, 100 + h), Point(100, 100)},
                0.8);
        ShapeRecognizer reco;
        auto result = reco.recognizePatterns(stroke.get(), MIN_SIZE);
        if (result) {
            for (const auto& p: result->getPointVector()) {
                EXPECT_TRUE(std::isfinite(p.x) && std::isfinite(p.y)) << "box " << w << "x" << h;
                EXPECT_GE(p.x, 100.0 - 40.0) << "box " << w << "x" << h;
                EXPECT_LE(p.x, 100.0 + w + 40.0) << "box " << w << "x" << h;
                EXPECT_GE(p.y, 100.0 - 40.0) << "box " << w << "x" << h;
                EXPECT_LE(p.y, 100.0 + h + 40.0) << "box " << w << "x" << h;
            }
        }
    }
}

TEST(ShapeRecognizerTest, ordinaryTrianglesRectanglesAndLinesStillRecognized) {
    // Equilateral, right, acute, obtuse and reversed-winding triangles
    const std::vector<std::vector<Point>> triangles = {
            {Point(0, 0), Point(200, 0), Point(100, 173), Point(0, 0)},
            {Point(0, 0), Point(180, 0), Point(0, 140), Point(0, 0)},
            {Point(0, 0), Point(100, 220), Point(200, 0), Point(0, 0)},
            {Point(0, 0), Point(220, 0), Point(110, 75), Point(0, 0)},
            {Point(0, 0), Point(100, 150), Point(200, 0), Point(0, 0)},
    };
    for (size_t i = 0; i < triangles.size(); i++) {
        auto stroke = makePolyline(triangles[i], 0.5);
        ShapeRecognizer reco;
        ShapeRecognizerDiagnostics diag;
        auto result = reco.recognizePatterns(stroke.get(), MIN_SIZE, &diag);
        ASSERT_NE(result, nullptr) << "triangle #" << i;
        EXPECT_EQ(diag.shape, RecognizedShapeKind::Triangle) << "triangle #" << i;
        EXPECT_EQ(result->getPointCount(), 4U) << "triangle #" << i;
        EXPECT_TRUE(isClosed(*result)) << "triangle #" << i;
    }

    // Square, 2:1, portrait and rotated rectangles
    const std::vector<std::vector<Point>> rectangles = {
            {Point(0, 0), Point(100, 0), Point(100, 100), Point(0, 100), Point(0, 0)},
            {Point(0, 0), Point(150, 0), Point(150, 75), Point(0, 75), Point(0, 0)},
            {Point(0, 0), Point(80, 0), Point(80, 160), Point(0, 160), Point(0, 0)},
            {Point(100, 0), Point(200, 100), Point(100, 200), Point(0, 100), Point(100, 0)},
    };
    for (size_t i = 0; i < rectangles.size(); i++) {
        auto stroke = makePolyline(rectangles[i], 0.5);
        ShapeRecognizer reco;
        ShapeRecognizerDiagnostics diag;
        auto result = reco.recognizePatterns(stroke.get(), MIN_SIZE, &diag);
        ASSERT_NE(result, nullptr) << "rectangle #" << i;
        EXPECT_EQ(diag.shape, RecognizedShapeKind::Rectangle) << "rectangle #" << i;
        EXPECT_EQ(result->getPointCount(), 5U) << "rectangle #" << i;
        EXPECT_TRUE(isClosed(*result)) << "rectangle #" << i;
    }

    // Horizontal, vertical and diagonal lines
    const std::vector<std::vector<Point>> lines = {
            {Point(0, 50), Point(200, 50)},
            {Point(50, 0), Point(50, 200)},
            {Point(10, 20), Point(190, 140)},
    };
    for (size_t i = 0; i < lines.size(); i++) {
        auto stroke = makePolyline(lines[i], 0.5);
        ShapeRecognizer reco;
        ShapeRecognizerDiagnostics diag;
        auto result = reco.recognizePatterns(stroke.get(), MIN_SIZE, &diag);
        ASSERT_NE(result, nullptr) << "line #" << i;
        EXPECT_EQ(diag.shape, RecognizedShapeKind::Line) << "line #" << i;
        EXPECT_EQ(result->getPointCount(), 2U) << "line #" << i;
    }
}

TEST(ShapeRecognizerTest, sparseTriangleRecognizedAfterLeftBreakOptimization) {
    // Sparse 11-point triangle whose corner optimization moves a break left:
    // the wrong segment index in optimizePolygonal corrupted side inertia and dropped the triangle.
    auto stroke = std::make_unique<Stroke>();
    for (const Point& p: {Point(-5.0, -4.2), Point(101.9, -5.9), Point(196.2, -2.6), Point(170.7, 40.4),
                          Point(151.3, 77.8), Point(120.5, 124.3), Point(101.9, 162.9), Point(74.5, 124.5),
                          Point(55.4, 82.2), Point(25.7, 38.8), Point(0.0, 0.0)}) {
        stroke->addPoint(p);
    }

    ShapeRecognizer reco;
    ShapeRecognizerDiagnostics diag;
    auto result = reco.recognizePatterns(stroke.get(), MIN_SIZE, &diag);
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(diag.shape, RecognizedShapeKind::Triangle);
    EXPECT_EQ(result->getPointCount(), 4U);
    EXPECT_TRUE(isClosed(*result));
}
