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

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <config-test.h>
#include <gtest/gtest.h>

#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/Element.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/PageRef.h"
#include "model/PageType.h"
#include "model/ShapeInfo.h"
#include "model/Stroke.h"
#include "model/StrokeStyle.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "model/XojPage.h"
#include "util/Color.h"
#include "util/GzInputStream.h"
#include "util/OutputStream.h"
#include "util/PathUtil.h"
#include "util/StringUtils.h"
#include "util/Util.h"

#include "filesystem.h"

static constexpr double DOUBLE_COMPARE_ERROR = 1e-8;

// Common test Functions

static auto makeUniqueTempPath(const fs::path& dir, std::string_view suffix) -> fs::path {
    static std::atomic<size_t> seq{0};
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    std::string name = "xournalpp-test-units_";
    if (info) {
        name += info->test_suite_name();
        name += '_';
        name += info->name();
        name += '_';
    }
    name += std::to_string(Util::getPid());
    name += '_';
    name += std::to_string(seq.fetch_add(1, std::memory_order_relaxed));
    name += suffix;
    return dir / name;
}

struct DeleteFileUponReturn {
    ~DeleteFileUponReturn() {
        std::error_code ec;
        if (fs::exists(file, ec)) {
            EXPECT_NO_THROW(fs::remove(file)) << "Failed to remove the temporary file";
        }
    }
    fs::path file;
};

/**
 * Load a test file, and verify that loading does not throw.
 */
static auto loadTestDocument(const fs::path& filepath) -> std::unique_ptr<Document> {
    EXPECT_NO_THROW(return LoadHandler{}.loadDocument(filepath)) << "Error while loading \"" << filepath << '\"';
    return {};
}

/**
 * Unit test implementation for the "suite.xopp" file and its derivatives.
 * \param filepath The path to the actual file to load.
 * \param tol The absolute tolerance used when checking stroke coordinate data.
 */
static void testLoadStoreLoadHelper(const fs::path& filepath, double tol = DOUBLE_COMPARE_ERROR) {
    auto getElements = [](Document* doc) {
        EXPECT_EQ((size_t)1, doc->getPageCount());
        ConstPageRef page = doc->getPage(0);

        EXPECT_EQ((size_t)1, page->getLayerCount());
        const Layer* layer = page->getLayersView()[0];

        auto elements = layer->getElementsView();
        EXPECT_EQ(8, static_cast<int>(elements.size()));

        Stroke* e0 = (Stroke*)elements[0];
        EXPECT_EQ(ELEMENT_STROKE, e0->getType());

        Stroke* e1 = (Stroke*)elements[1];
        EXPECT_EQ(ELEMENT_STROKE, e1->getType());

        Stroke* e2 = (Stroke*)elements[2];
        EXPECT_EQ(ELEMENT_STROKE, e2->getType());

        Stroke* e3 = (Stroke*)elements[3];
        EXPECT_EQ(ELEMENT_STROKE, e3->getType());

        Stroke* e4 = (Stroke*)elements[4];
        EXPECT_EQ(ELEMENT_STROKE, e4->getType());

        Text* e5 = (Text*)elements[5];
        EXPECT_EQ(ELEMENT_TEXT, e5->getType());

        Stroke* e6 = (Stroke*)elements[6];
        EXPECT_EQ(ELEMENT_STROKE, e6->getType());

        Stroke* e7 = (Stroke*)elements[7];
        EXPECT_EQ(ELEMENT_STROKE, e7->getType());

        return elements;
    };
    auto doc1 = loadTestDocument(filepath);
    auto elements1 = getElements(doc1.get());

    SaveHandler h;
    auto tmp = makeUniqueTempPath(Util::getTmpDirSubfolder(), "_save.xopp");
    DeleteFileUponReturn safeguard{tmp};
    h.prepareSave(doc1.get(), tmp);
    h.saveTo(tmp);

    auto doc2 = loadTestDocument(tmp);
    auto elements2 = getElements(doc2.get());

    // Check that the coordinates from both files don't differ more than the precision they were saved with
    auto coordEq = [tol](double a, double b) { return std::abs(a - b) <= tol; };

    for (unsigned long i = 0; i < elements1.size(); i++) {
        const Element* a = elements1[i];
        const Element* b = elements2[i];
        EXPECT_EQ(a->getType(), b->getType());
        EXPECT_TRUE(coordEq(a->getOrigin().x, b->getOrigin().x));
        EXPECT_TRUE(coordEq(a->getOrigin().y, b->getOrigin().y));
        EXPECT_TRUE(coordEq(a->getBoundingBox().width, b->getBoundingBox().width));
        EXPECT_TRUE(coordEq(a->getBoundingBox().height, b->getBoundingBox().height));
        EXPECT_EQ(a->getColor(), b->getColor());
        switch (a->getType()) {
            case ELEMENT_STROKE: {
                auto sA = dynamic_cast<const Stroke*>(a);
                auto sB = dynamic_cast<const Stroke*>(b);
                EXPECT_EQ(sA->getPointCount(), sB->getPointCount());
                EXPECT_EQ(sA->getToolType(), sB->getToolType());
                EXPECT_EQ(sA->getLineStyle().hasDashes(), sB->getLineStyle().hasDashes());
                EXPECT_TRUE(coordEq(sA->getAvgPressure(), sB->getAvgPressure()));
                for (size_t j = 0; j < sA->getPointCount(); j++) {
                    Point pA = sA->getPoint(j);
                    Point pB = sB->getPoint(j);
                    EXPECT_TRUE(coordEq(pA.x, pB.x));
                    EXPECT_TRUE(coordEq(pA.y, pB.y));
                    EXPECT_TRUE(coordEq(pA.z, pB.z));
                }
                break;
            }
            case ELEMENT_TEXT: {
                auto tA = dynamic_cast<const Text*>(a);
                auto tB = dynamic_cast<const Text*>(b);
                EXPECT_EQ(tA->getText(), tB->getText());
                EXPECT_EQ(tA->getFontSize(), tB->getFontSize());
                break;
            }
            default:
                // If other elements are to be used in the test, implement extra comparisons
                EXPECT_TRUE(false);
                break;
        }
    }
}

static void checkPageType(const Document* doc, size_t pageIndex, const std::string& expectedText,
                          const PageType& expectedBgType) {
    ASSERT_LT(pageIndex, doc->getPageCount());
    ConstPageRef page = doc->getPage(pageIndex);

    PageType bgType = page->getBackgroundType();
    EXPECT_EQ(expectedBgType, bgType);

    if (!bgType.isSpecial()) {
        EXPECT_EQ(page->getBackgroundColor(), Colors::white);
    }

    EXPECT_EQ((size_t)1, page->getLayerCount());
    const Layer* layer = page->getLayersView()[0];

    auto* element = layer->getElementsView().front();
    EXPECT_EQ(ELEMENT_TEXT, element->getType());

    auto* text = dynamic_cast<const Text*>(element);
    EXPECT_NE(text, nullptr);
    EXPECT_EQ(expectedText, text->getText());
}

static void checkLayer(ConstPageRef page, size_t layerIndex, const std::optional<std::string>& optName,
                       const std::string& expectedText) {
    ASSERT_LT(layerIndex, page->getLayerCount());
    const Layer* layer = page->getLayersView()[layerIndex];

    EXPECT_EQ(layer->hasName(), optName.has_value());
    if (optName) {
        EXPECT_EQ(layer->getName(), *optName);
    }

    auto* element = layer->getElementsView().front();

    EXPECT_EQ(ELEMENT_TEXT, element->getType());

    auto* text = dynamic_cast<const Text*>(element);
    EXPECT_NE(text, nullptr);
    EXPECT_EQ(expectedText, text->getText());
}

static void checkStroke(const Layer* layer, size_t elementIndex, StrokeTool tool, Color color, double width, int fill,
                        StrokeCapStyle capStyle, const LineStyle& lineStyle,
                        const std::vector<std::pair<size_t, Point>>& pointSamples = {}) {
    ASSERT_LT(elementIndex, layer->getElementsView().size());
    const auto* stroke = dynamic_cast<const Stroke*>(layer->getElementsView()[elementIndex]);

    ASSERT_NE(stroke, nullptr) << "Element " << elementIndex << " should be a stroke";
    ASSERT_EQ(stroke->getType(), ELEMENT_STROKE) << "Element " << elementIndex << " should be a stroke";

    auto pointEq = [](const Point& a, const Point& b) -> bool {
        return (std::abs(a.x - b.x) <= std::max(std::abs(a.x), 1.0) * 1e-10) &&
               (std::abs(a.y - b.y) <= std::max(std::abs(a.y), 1.0) * 1e-10) &&
               (std::abs(a.z - b.z) <= std::max(std::abs(a.z), 1.0) * 1e-10);
    };

    EXPECT_EQ(stroke->getToolType(), tool) << "Stroke at index " << elementIndex << " has the wrong tool";
    EXPECT_EQ(stroke->getColor(), color) << "Stroke at index " << elementIndex << " has the wrong color";
    EXPECT_DOUBLE_EQ(stroke->getWidth(), width) << "Stroke at index " << elementIndex << " has the wrong width";
    EXPECT_EQ(stroke->getFill(), fill) << "Stroke at index " << elementIndex << " has the wrong fill";
    EXPECT_EQ(stroke->getStrokeCapStyle(), capStyle)
            << "Stroke at index " << elementIndex << " has the wrong stroke cap style";
    EXPECT_EQ(stroke->getLineStyle(), lineStyle)
            << "Stroke at index " << elementIndex << " has an incorrect line style";

    for (const auto& sample: pointSamples) {
        ASSERT_LT(sample.first, stroke->getPointCount());
        EXPECT_TRUE(pointEq(stroke->getPoint(sample.first), sample.second))
                << "Stroke at index " << elementIndex << " has incorrect points";
    }
}

static void checkImageFormat(const Image* img, const char* formatName) {
    const auto gdkFormatName = gdk_pixbuf_format_get_name(img->getImageFormat());
    EXPECT_STREQ(gdkFormatName, formatName);
    g_free(gdkFormatName);
}

static void checkText(const Layer* layer, size_t elementIndex, const std::string& text, Color color, double wrap,
                      TextAlignment al = TextAlignment::LEFT, bool justify = false) {
    ASSERT_LT(elementIndex, layer->getElementsView().size());
    const auto* textElem = dynamic_cast<const Text*>(layer->getElementsView()[elementIndex]);

    ASSERT_NE(textElem, nullptr) << "Element " << elementIndex << " should be text";
    ASSERT_EQ(textElem->getType(), ELEMENT_TEXT) << "Element " << elementIndex << " should be text";

    EXPECT_EQ(textElem->getText(), text) << "Text at index " << elementIndex << " has incorrect contents";
    EXPECT_EQ(textElem->getColor(), color) << "Text at index " << elementIndex << " has the wrong color";
    EXPECT_EQ(textElem->getWrap(), wrap) << "Text at index " << elementIndex << " has the wrong wrap width";
    EXPECT_EQ(textElem->getAlign(), al) << "Text at index " << elementIndex << " has the wrong alignment";
    EXPECT_EQ(textElem->getJustify(), justify) << "Text at index " << elementIndex << " has the wrong justify flag";
}

static void compareSizes(const xoj::util::Size<double>& s1, const xoj::util::Size<double>& s2) {
    EXPECT_NEAR(s1.width, s2.width, DOUBLE_COMPARE_ERROR);
    EXPECT_NEAR(s1.height, s2.height, DOUBLE_COMPARE_ERROR);
}

static void compareRectangles(const xoj::util::Rectangle<double>& r1, const xoj::util::Rectangle<double>& r2,
                              double tol = DOUBLE_COMPARE_ERROR) {
    EXPECT_NEAR(r1.x, r2.x, tol);
    EXPECT_NEAR(r1.y, r2.y, tol);
    EXPECT_NEAR(r1.width, r2.width, tol);
    EXPECT_NEAR(r1.height, r2.height, tol);
}

static void compareMatrices(const xoj::util::Matrix& m1, const xoj::util::Matrix& m2) {
    EXPECT_NEAR(m1.xx, m2.xx, DOUBLE_COMPARE_ERROR);
    EXPECT_NEAR(m1.yx, m2.yx, DOUBLE_COMPARE_ERROR);
    EXPECT_NEAR(m1.xy, m2.xy, DOUBLE_COMPARE_ERROR);
    EXPECT_NEAR(m1.yy, m2.yy, DOUBLE_COMPARE_ERROR);
    EXPECT_NEAR(m1.shift.x, m2.shift.x, DOUBLE_COMPARE_ERROR);
    EXPECT_NEAR(m1.shift.y, m2.shift.y, DOUBLE_COMPARE_ERROR);
}

/// Saves the document to a temporary location, reloads it and compares with the original
static void checkSaveAndReload(const std::unique_ptr<Document>& doc) {
    const fs::path outPath = makeUniqueTempPath(fs::temp_directory_path(), ".xopp");
    ASSERT_TRUE(!fs::exists(outPath));
    // Ensure the file we just created gets deleted even if an assertion fails
    DeleteFileUponReturn safeguard{outPath};

    {
        SaveHandler saver;
        saver.prepareSave(doc.get(), outPath);
        saver.saveTo(outPath);
    }

    auto reloadedDoc = loadTestDocument(outPath);
    ASSERT_TRUE(reloadedDoc) << "Failed to reload Document \"" << char_cast(doc->getFilepath().u8string()) << "\"";

    /// Test if two elements are the same
    auto compareElements = [&](const Element& e1, const Element& e2) {
        ASSERT_EQ(e1.getType(), e2.getType());
        compareRectangles(e1.getBoundingBox(), e2.getBoundingBox(), 1e-5);  // also ensures calcSize() has been called

        if (auto* audio1 = dynamic_cast<const AudioContent*>(&e1); audio1) {
            auto* audio2 = dynamic_cast<const AudioContent*>(&e2);
            ASSERT_TRUE(audio2) << "Different inheritance despite same type";
            EXPECT_EQ(audio1->getTimestamp(), audio2->getTimestamp());
            EXPECT_EQ(audio1->getAudioFilename(), audio2->getAudioFilename());
        } else {
            EXPECT_FALSE(dynamic_cast<const AudioContent*>(&e2)) << "Different inheritance despite same type";
        }
        if (auto* r1 = dynamic_cast<const RectangularElement*>(&e1); r1) {
            auto* r2 = dynamic_cast<const RectangularElement*>(&e2);
            ASSERT_TRUE(r2) << "Different inheritance despite same type";
            compareMatrices(r1->getTransformation(), r2->getTransformation());
            compareSizes(r1->getNaturalSize(), r2->getNaturalSize());
        } else {
            EXPECT_FALSE(dynamic_cast<const RectangularElement*>(&e2)) << "Different inheritance despite same type";
        }

        switch (e1.getType()) {
            case ELEMENT_STROKE:
                EXPECT_NO_THROW({
                    auto& s1 = dynamic_cast<const Stroke&>(e1);
                    auto& s2 = dynamic_cast<const Stroke&>(e2);
                    EXPECT_EQ(s1.getColor(), s2.getColor());
                    EXPECT_EQ(s1.getStrokeCapStyle(), s2.getStrokeCapStyle());
                    EXPECT_EQ(s1.getLineStyle(), s2.getLineStyle());
                    EXPECT_EQ(s1.getWidth(), s2.getWidth());
                    EXPECT_EQ(s1.getFill(), s2.getFill());
                    EXPECT_EQ(s1.getToolType(), s2.getToolType());
                    const auto& v1 = s1.getPointVector();
                    const auto& v2 = s2.getPointVector();
                    ASSERT_EQ(v1.size(), v2.size());
                    for (size_t n = 0; n < v1.size(); n++) {
                        const auto& p1 = v1[n];
                        const auto& p2 = v2[n];
                        EXPECT_NEAR(p1.x, p2.x, DOUBLE_COMPARE_ERROR);
                        EXPECT_NEAR(p1.y, p2.y, DOUBLE_COMPARE_ERROR);
                        EXPECT_NEAR(p1.z, p2.z, DOUBLE_COMPARE_ERROR);
                    }
                    EXPECT_EQ(s1.getFillColor(), s2.getFillColor());
                    ASSERT_EQ(s1.getShape().has_value(), s2.getShape().has_value());
                    if (s1.getShape()) {
                        EXPECT_EQ(s1.getShape()->type, s2.getShape()->type);
                        const auto params1 = s1.getShape()->toDoubles();
                        const auto params2 = s2.getShape()->toDoubles();
                        ASSERT_EQ(params1.size(), params2.size());
                        for (size_t n = 0; n < params1.size(); n++) {
                            EXPECT_NEAR(params1[n], params2[n], 1e-5);
                        }
                    }
                });
                break;
            case ELEMENT_TEXT:
                EXPECT_NO_THROW({
                    auto& t1 = dynamic_cast<const Text&>(e1);
                    auto& t2 = dynamic_cast<const Text&>(e2);
                    EXPECT_EQ(t1.getColor(), t2.getColor());
                    EXPECT_EQ(t1.getFont(), t2.getFont());
                    EXPECT_EQ(t1.getText(), t2.getText());
                    EXPECT_DOUBLE_EQ(t1.getWrap(), t2.getWrap());
                    EXPECT_EQ(t1.getAlign(), t2.getAlign());
                    EXPECT_EQ(t1.getJustify(), t2.getJustify());
                });
                break;
            case ELEMENT_LINK:
                EXPECT_NO_THROW({
                    auto& l1 = dynamic_cast<const Link&>(e1);
                    auto& l2 = dynamic_cast<const Link&>(e2);
                    EXPECT_EQ(l1.getText(), l2.getText());
                    EXPECT_EQ(l1.getUrl(), l2.getUrl());
                    EXPECT_EQ(l1.getAlignment(), l2.getAlignment());
                    EXPECT_EQ(l1.getFont(), l2.getFont());
                });
                break;
            case ELEMENT_TEXIMAGE:
                EXPECT_NO_THROW({
                    auto& i1 = dynamic_cast<const TexImage&>(e1);
                    auto& i2 = dynamic_cast<const TexImage&>(e2);
                    EXPECT_EQ(i1.getText(), i2.getText());
                    EXPECT_EQ(i1.getBinaryData(), i2.getBinaryData());
                });
                break;
            case ELEMENT_IMAGE:
                EXPECT_NO_THROW({
                    auto& i1 = dynamic_cast<const Image&>(e1);
                    auto& i2 = dynamic_cast<const Image&>(e2);
                    EXPECT_EQ(i1.getBinaryData(), i2.getBinaryData());
                });
                break;
            default:
                EXIT_FAILURE;
        }
    };

    /// Test if the two layers are the same
    auto compareLayers = [&](Layer& l1, Layer& l2) {
        const auto& el1 = l1.getElements();
        const auto& el2 = l2.getElements();
        ASSERT_EQ(el1.size(), el2.size());
        for (size_t n = 0; n < el1.size(); n++) {
            compareElements(*el1[n], *el2[n]);
        }
    };

    /// Test if the two pages are the same
    auto comparePages = [&](PageRef p1, PageRef p2) {
        EXPECT_EQ(p1->getWidth(), p2->getWidth());
        EXPECT_EQ(p1->getHeight(), p2->getHeight());

        EXPECT_EQ(p1->getBackgroundType(), p2->getBackgroundType());
        if (!p1->getBackgroundType().isSpecial()) {
            EXPECT_EQ(p1->getBackgroundColor(), p2->getBackgroundColor());
        }

        ASSERT_EQ(p1->getLayerCount(), p2->getLayerCount());
        for (Layer::Index i = 0; i < p1->getLayerCount(); i++) {
            compareLayers(*p1->getLayers()[i], *p2->getLayers()[i]);
        }
    };

    ASSERT_EQ(doc->getPageCount(), reloadedDoc->getPageCount());
    for (size_t n = 0; n < doc->getPageCount(); n++) {
        comparePages(doc->getPage(n), reloadedDoc->getPage(n));
    }
}

TEST(ControlLoadHandler, testLoad) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"test1.xoj"));
    ASSERT_TRUE(doc);

    EXPECT_EQ((size_t)1, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    EXPECT_EQ((size_t)1, page->getLayerCount());
    const Layer* layer = page->getLayersView()[0];

    auto* element = layer->getElementsView().front();
    EXPECT_EQ(ELEMENT_TEXT, element->getType());

    auto* text = dynamic_cast<const Text*>(element);
    EXPECT_NE(text, nullptr);

    EXPECT_EQ(std::string("12345"), text->getText());
}

TEST(ControlLoadHandler, testLoadZipped) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"packaged_xopp/test.xopp"));
    ASSERT_TRUE(doc);

    EXPECT_EQ((size_t)1, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    EXPECT_EQ((size_t)1, page->getLayerCount());
    const Layer* layer = page->getLayersView()[0];

    auto* element = layer->getElementsView().front();
    EXPECT_EQ(ELEMENT_TEXT, element->getType());

    auto* text = dynamic_cast<const Text*>(element);
    EXPECT_NE(text, nullptr);

    EXPECT_EQ(std::string("12345"), text->getText());
}

TEST(ControlLoadHandler, testLoadUnzipped) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"test1.unzipped.xoj"));
    ASSERT_TRUE(doc);

    EXPECT_EQ((size_t)1, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    EXPECT_EQ((size_t)1, page->getLayerCount());
    const Layer* layer = page->getLayersView()[0];

    auto* element = layer->getElementsView().front();
    EXPECT_EQ(ELEMENT_TEXT, element->getType());

    auto* text = dynamic_cast<const Text*>(element);
    EXPECT_NE(text, nullptr);

    EXPECT_EQ(std::string("12345"), text->getText());
}

TEST(ControlLoadHandler, testPages) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/pages.xopp"));
    ASSERT_TRUE(doc);

    ASSERT_EQ(size_t{11}, doc->getPageCount());

    // Check page dimensions
    constexpr double A4_WIDTH = 595.27559, A4_HEIGHT = 841.88976;
    for (size_t i = 0; i < 10; ++i) {
        EXPECT_DOUBLE_EQ(doc->getPage(i)->getWidth(), A4_WIDTH);
        EXPECT_DOUBLE_EQ(doc->getPage(i)->getHeight(), A4_HEIGHT);
    }
    EXPECT_DOUBLE_EQ(doc->getPage(10)->getWidth(), 50.0);
    EXPECT_DOUBLE_EQ(doc->getPage(10)->getHeight(), 50.0);
}

TEST(ControlLoadHandler, testPagesZipped) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"packaged_xopp/pages.xopp"));
    ASSERT_TRUE(doc);

    EXPECT_EQ((size_t)6, doc->getPageCount());
}


TEST(ControlLoadHandler, testPageType) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/pages.xopp"));
    ASSERT_TRUE(doc);

    ASSERT_EQ(size_t{11}, doc->getPageCount());

    // Non-standard page types
    auto rightLined = PageType(PageTypeFormat::Lined);
    rightLined.config = "m1=-72";
    auto graphWithBorder = PageType(PageTypeFormat::Graph);
    graphWithBorder.config = "m1=40,rm=1";

    checkPageType(doc.get(), 0, "p1", PageType(PageTypeFormat::Plain));
    checkPageType(doc.get(), 1, "p2", PageType(PageTypeFormat::Ruled));
    checkPageType(doc.get(), 2, "p3", PageType(PageTypeFormat::Lined));
    checkPageType(doc.get(), 3, "p4", rightLined);
    checkPageType(doc.get(), 4, "p5", PageType(PageTypeFormat::Staves));
    checkPageType(doc.get(), 5, "p6", PageType(PageTypeFormat::Graph));
    checkPageType(doc.get(), 6, "p7", PageType(PageTypeFormat::Dotted));
    checkPageType(doc.get(), 7, "p8", PageType(PageTypeFormat::IsoDotted));
    checkPageType(doc.get(), 8, "p9", PageType(PageTypeFormat::IsoGraph));
    checkPageType(doc.get(), 9, "p10", graphWithBorder);
    checkPageType(doc.get(), 10, "p11", PageType(PageTypeFormat::Image));

    EXPECT_TRUE(doc->getPage(10)->getBackgroundImage().isAttached());
    EXPECT_EQ(doc->getPage(10)->getBackgroundImage().getFilepath().filename(), "pages.xopp.bg_1.png");
}

TEST(ControlLoadHandler, testPageTypeZipped) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"packaged_xopp/pages.xopp"));
    ASSERT_TRUE(doc);

    EXPECT_EQ((size_t)6, doc->getPageCount());
    checkPageType(doc.get(), 0, "p1", PageType(PageTypeFormat::Plain));
    checkPageType(doc.get(), 1, "p2", PageType(PageTypeFormat::Ruled));
    checkPageType(doc.get(), 2, "p3", PageType(PageTypeFormat::Lined));
    checkPageType(doc.get(), 3, "p4", PageType(PageTypeFormat::Staves));
    checkPageType(doc.get(), 4, "p5", PageType(PageTypeFormat::Graph));
    checkPageType(doc.get(), 5, "p6", PageType(PageTypeFormat::Image));

    EXPECT_EQ(doc->getPage(5)->getBackgroundImage().getFilepath(), "attachments/bg_1.png");
}

TEST(ControlLoadHandler, testPageTypeFormatCopyFix) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"pageTypeFormatCopy.xopp"));
    ASSERT_TRUE(doc);

    EXPECT_EQ((size_t)3, doc->getPageCount());
    checkPageType(doc.get(), 0, "p1", PageType(PageTypeFormat::Lined));
    checkPageType(doc.get(), 1, "p2", PageType(PageTypeFormat::Plain));  // PageTypeFormat::Copy in the file
    checkPageType(doc.get(), 2, "p3", PageType(PageTypeFormat::Plain));  // PageTypeFormat::Plain in the file
}

TEST(ControlLoadHandler, testLayers) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/layers.xopp"));
    ASSERT_TRUE(doc);

    ASSERT_EQ(size_t{1}, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    ASSERT_EQ((size_t)3, page->getLayerCount());
    checkLayer(page, 0, std::nullopt, "l1");
    checkLayer(page, 1, "Named layer", "l2");
    checkLayer(page, 2, std::nullopt, "l3");
}

TEST(ControlLoadHandler, testLayerZipped) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"packaged_xopp/layer.xopp"));
    ASSERT_TRUE(doc);

    ASSERT_EQ(size_t{1}, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    ASSERT_EQ(size_t{3}, page->getLayerCount());
    checkLayer(page, 0, std::nullopt, "l1");
    checkLayer(page, 1, std::nullopt, "l2");
    checkLayer(page, 2, std::nullopt, "l3");
}

TEST(ControlLoadHandler, testStrokes) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/strokes.xopp"));
    ASSERT_TRUE(doc);

    EXPECT_EQ(size_t{1}, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    ASSERT_EQ(size_t{1}, page->getLayerCount());
    const Layer* layer = page->getLayersView().front();

    ASSERT_EQ(size_t{12}, layer->getElementsView().size());
    checkStroke(layer, 0, StrokeTool::PEN, Color(0xff002e99), 2.26, -1, StrokeCapStyle::ROUND, LineStyle{},
                {{0, {210.17715, 200.96557, 0.41932136}},
                 {30, {264.91445, 170.38327, 0.66099109}},
                 {67, {377.23607, 173.27295, 0.56020856}},
                 {68, {380.69162, 170.66197, Point::NO_PRESSURE}}});
    checkStroke(layer, 1, StrokeTool::PEN, Color(0xff808080), 2.26, -1, StrokeCapStyle::ROUND,
                StrokeStyle::parseStyle("dash"),
                {{0, {396.76, 226.72, Point::NO_PRESSURE}},
                 {1, {396.76, 141.7, Point::NO_PRESSURE}},
                 {2, {198.38, 141.7, Point::NO_PRESSURE}},
                 {3, {198.38, 226.72, Point::NO_PRESSURE}},
                 {4, {396.76, 226.72, Point::NO_PRESSURE}}});
    checkStroke(layer, 2, StrokeTool::PEN, Color(0xffed5353), 2.26, -1, StrokeCapStyle::ROUND,
                StrokeStyle::parseStyle("dashdot"));
    checkStroke(layer, 3, StrokeTool::PEN, Color(0xffffa154), 1.41, -1, StrokeCapStyle::ROUND,
                StrokeStyle::parseStyle("dot"),
                {{0, {86.46991, 248.29627, Point::NO_PRESSURE}}, {1, {518.99074, 248.29627, Point::NO_PRESSURE}}});
    checkStroke(layer, 4, StrokeTool::PEN, Colors::black, 1.41, -1, StrokeCapStyle::ROUND, LineStyle{});
    checkStroke(layer, 5, StrokeTool::ERASER, Colors::white, 8.5, -1, StrokeCapStyle::ROUND, LineStyle{});
    checkStroke(layer, 6, StrokeTool::PEN, Color(0xff64baff), 0.85, 128, StrokeCapStyle::ROUND, LineStyle{});
    checkStroke(layer, 7, StrokeTool::HIGHLIGHTER, Color(0x7fffa154), 19.84, -1, StrokeCapStyle::ROUND, LineStyle{});
    checkStroke(layer, 8, StrokeTool::HIGHLIGHTER, Color(0x7f9bdb4d), 2.83, -1, StrokeCapStyle::ROUND, LineStyle{});
    checkStroke(layer, 9, StrokeTool::PEN, Colors::black, 2.26, -1, StrokeCapStyle::ROUND, LineStyle{},
                {{0, {200.23669, 358.03824, Point::NO_PRESSURE}}, {1, {200.23669, 358.03824, Point::NO_PRESSURE}}});
    checkStroke(layer, 10, StrokeTool::HIGHLIGHTER, Color(0x7fffe16b), 10.616218, 255, StrokeCapStyle::BUTT,
                LineStyle{},
                {{0, {128.78249, 488.6327, Point::NO_PRESSURE}}, {1, {466.4931, 488.6327, Point::NO_PRESSURE}}});
    checkStroke(layer, 11, StrokeTool::HIGHLIGHTER, Color(0x7f000000), 1, 230, StrokeCapStyle::BUTT, LineStyle{},
                {{0, {143.58172, 506.94589, Point::NO_PRESSURE}}, {1, {451.69387, 506.94589, Point::NO_PRESSURE}}});

    checkSaveAndReload(doc);
}

namespace {
std::string readGzXml(const fs::path& path) {
    xoj::util::GzInputStream in(path);
    std::string str;
    std::array<char, 4096> buffer{};
    for (int len = 0; (len = in.read(buffer.data(), buffer.size())) > 0;) {
        str.append(buffer.data(), static_cast<size_t>(len));
    }
    return str;
}

template <class Handler>
std::string saveToString(const Document& doc) {
    Handler handler;
    const fs::path target = makeUniqueTempPath(Util::getTmpDirSubfolder(), ".xopp");
    DeleteFileUponReturn safeguard{target};
    handler.prepareSave(&doc, target);
    handler.saveTo(target);
    EXPECT_EQ(handler.getErrorMessage(), "");
    return readGzXml(target);
}

const Stroke* strokeAt(const Layer* layer, size_t index) {
    return dynamic_cast<const Stroke*>(layer->getElementsView()[index]);
}
}  // namespace

TEST(ControlLoadHandler, testShapes) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/shapes.xopp"));
    ASSERT_TRUE(doc);
    ConstPageRef page = doc->getPage(0);
    const Layer* layer = page->getLayersView().front();

    // Invalid shapes still load, as plain strokes
    ASSERT_EQ(size_t{14}, layer->getElementsView().size());

    auto expectShape = [&](size_t index, ShapeType type, const std::vector<double>& params) {
        SCOPED_TRACE(index);
        const Stroke* s = strokeAt(layer, index);
        ASSERT_TRUE(s);
        ASSERT_TRUE(s->getShape());
        EXPECT_EQ(s->getShape()->type, type);
        EXPECT_EQ(s->getShape()->toDoubles(), params);
    };
    expectShape(0, ShapeType::LINE, {10, 20, 110, 70});
    expectShape(1, ShapeType::RECTANGLE, {100, 100, 200, 100, 100, 150});
    expectShape(2, ShapeType::ELLIPSE, {300, 300, 350, 300, 300, 330});
    expectShape(3, ShapeType::POLYGON, {400, 100, 500, 100, 450, 180});

    // Unknown type, wrong parameter count, NaN, parameters not matching the points, pressure stroke, unparsable
    // parameters, flat rectangle, missing parameters, overflowing value
    for (size_t index: std::vector<size_t>{4, 5, 6, 7, 8, 9, 10, 11, 13}) {
        const Stroke* s = strokeAt(layer, index);
        ASSERT_TRUE(s);
        EXPECT_FALSE(s->getShape()) << "stroke " << index;
        EXPECT_GE(s->getPointCount(), 2U) << "stroke " << index;
    }
    EXPECT_TRUE(strokeAt(layer, 8)->hasPressure());

    // Fill color
    EXPECT_EQ(strokeAt(layer, 1)->getFillColor(), std::optional<Color>(Color(0x80ff0000)));
    EXPECT_EQ(strokeAt(layer, 1)->getFill(), 128);
    EXPECT_FALSE(strokeAt(layer, 12)->getFillColor());  // "blue" is not a color code
    EXPECT_EQ(strokeAt(layer, 12)->getFill(), 255);
    EXPECT_FALSE(strokeAt(layer, 0)->getFillColor());

    checkSaveAndReload(doc);
}

TEST(ControlLoadHandler, testShapesSaveFormat) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/shapes.xopp"));
    ASSERT_TRUE(doc);

    const std::string xopp = saveToString<SaveHandler>(*doc);
    EXPECT_NE(xopp.find(R"(mxShape="rectangle" mxShapeParams="100 100 200 100 100 150")"), std::string::npos);
    EXPECT_NE(xopp.find(R"(mxFillColor="#ff000080")"), std::string::npos);
    // Plain strokes get no extra attribute
    EXPECT_NE(xopp.find(R"(<stroke tool="pen" color="#000000ff" width="2.26" capStyle="round">10 20 110 70</stroke>)"),
              std::string::npos);

    // The legacy .xoj export drops the extensions
    const std::string xoj = saveToString<XojExportHandler>(*doc);
    EXPECT_NE(xoj.find("<stroke"), std::string::npos);
    EXPECT_EQ(xoj.find(" mx"), std::string::npos);
}

TEST(ControlLoadHandler, testPlainStrokesHaveNoExtensions) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/strokes.xopp"));
    ASSERT_TRUE(doc);
    // Attribute names follow a space, which cannot appear in the base64 preview
    EXPECT_EQ(saveToString<SaveHandler>(*doc).find(" mx"), std::string::npos);
}

TEST(ControlLoadHandler, testText_v4) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/text-fileversion-4.xopp"));
    ASSERT_TRUE(doc);

    ASSERT_EQ(size_t{1}, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    ASSERT_EQ(size_t{1}, page->getLayerCount());
    const Layer* layer = page->getLayersView().front();

    ASSERT_EQ(layer->getElementsView().size(), 6);

    checkText(layer, 0, "red", Colors::red, Text::NO_WRAP);
    checkText(layer, 1, "blue", Colors::xopp_royalblue, Text::NO_WRAP);
    checkText(layer, 2, "green", Color(0xff00f000U), Text::NO_WRAP);
    checkText(layer, 3, "multiline\ntext", Colors::black, Text::NO_WRAP);
    checkText(layer, 4, " \n odd  whitespace\ttext\n\n", Colors::black, Text::NO_WRAP);
    checkText(layer, 5, "Other font", Colors::black, Text::NO_WRAP);

    auto* t = dynamic_cast<const Text*>(layer->getElementsView()[5]);
    ASSERT_TRUE(t);
    EXPECT_EQ(t->getFont().getName(), "Times New Roman, Bold");
    EXPECT_DOUBLE_EQ(t->getFont().getSize(), 12.34);

    checkSaveAndReload(doc);
}

TEST(ControlLoadHandler, testText_v5) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/text-fileversion-5.xopp"));
    ASSERT_TRUE(doc);

    ASSERT_EQ(size_t{1}, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    ASSERT_EQ(size_t{1}, page->getLayerCount());
    const Layer* layer = page->getLayersView().front();

    ASSERT_EQ(layer->getElementsView().size(), 11);

    checkText(layer, 0, "red", Colors::red, Text::NO_WRAP);
    checkText(layer, 1, "blue", Colors::xopp_royalblue, Text::NO_WRAP);
    checkText(layer, 2, "green", Color(0xff00f000U), Text::NO_WRAP);
    checkText(layer, 3, "multiline\ntext", Colors::black, Text::NO_WRAP);
    checkText(layer, 4, " \n odd  whitespace\ttext\n\n", Colors::black, Text::NO_WRAP);
    checkText(layer, 5, "Other font", Colors::black, Text::NO_WRAP);

    auto* t = dynamic_cast<const Text*>(layer->getElementsView()[5]);
    ASSERT_TRUE(t);
    EXPECT_EQ(t->getFont().getName(), "Times New Roman, Bold");
    EXPECT_DOUBLE_EQ(t->getFont().getSize(), 12.34);

    // Check wrapping and alignment
    checkText(layer, 6,
              char_cast(u8"Xournal++ (/ˌzɚnl̟ˌplʌsˈplʌs/) is an open-source and cross-platform note-taking software "
                        u8"that is fast, flexible, and functional. A modern rewrite and a more feature-rich version of "
                        u8"the wonderful Xournal program."),
              Colors::black, 130.13533);
    checkText(layer, 7,
              char_cast(u8"Xournal++ (/ˌzɚnl̟ˌplʌsˈplʌs/) is an open-source and cross-platform note-taking software "
                        u8"that is fast, flexible, and functional. A modern rewrite and a more feature-rich version of "
                        u8"the wonderful Xournal program."),
              Colors::black, 140.34657, TextAlignment::LEFT, true);
    checkText(layer, 8,
              char_cast(u8"Xournal++ (/ˌzɚnl̟ˌplʌsˈplʌs/) is an open-source and cross-platform note-taking software "
                        u8"that is fast, flexible, and functional. A modern rewrite and a more feature-rich version of "
                        u8"the wonderful Xournal program."),
              Colors::black, 140.34657, TextAlignment::CENTER, false);
    checkText(layer, 9,
              char_cast(u8"Xournal++ (/ˌzɚnl̟ˌplʌsˈplʌs/) is an open-source and cross-platform note-taking software "
                        u8"that is fast, flexible, and functional. A modern rewrite and a more feature-rich version of "
                        u8"the wonderful Xournal program."),
              Colors::black, 140.34657, TextAlignment::RIGHT, true);

    // Check matrix
    checkText(layer, 10, "matrix stuff", Colors::black, 17.931203, TextAlignment::CENTER, false);
    t = dynamic_cast<const Text*>(layer->getElementsView()[10]);
    ASSERT_TRUE(t);
    compareMatrices(t->getTransformation(), {1.7863004, 0.30889206, -0.98584827, 0.91838835, {411.44259, 141.8153}});

    checkSaveAndReload(doc);
}

TEST(ControlLoadHandler, testTextZipped) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"packaged_xopp/text.xopp"));
    ASSERT_TRUE(doc);

    ASSERT_EQ(size_t{1}, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    ASSERT_EQ(size_t{1}, page->getLayerCount());
    const Layer* layer = page->getLayersView().front();

    checkText(layer, 0, "red", Colors::red, Text::NO_WRAP);
    checkText(layer, 1, "blue", Colors::xopp_royalblue, Text::NO_WRAP);
    checkText(layer, 2, "green", Color(0xff00f000U), Text::NO_WRAP);
}

TEST(ControlLoadHandler, testImage_v4) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/image-fileversion-4.xopp"));
    ASSERT_TRUE(doc);

    EXPECT_EQ(size_t{1}, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    ASSERT_EQ(size_t{1}, page->getLayerCount());
    const Layer* layer = page->getLayersView().front();

    ASSERT_EQ(layer->getElementsView().size(), 1);
    const auto* img = dynamic_cast<const Image*>(layer->getElementsView()[0]);

    ASSERT_NE(img, nullptr) << "Element should be an image";
    ASSERT_EQ(img->getType(), ELEMENT_IMAGE) << "Element should be an image";

    EXPECT_DOUBLE_EQ(img->getOrigin().x, 41.637795);
    EXPECT_DOUBLE_EQ(img->getOrigin().y, 164.94488);
    EXPECT_NEAR(img->getBoundingBox().width, 512.0, 1e-5);
    EXPECT_NEAR(img->getBoundingBox().height, 512.0, 1e-5);

    EXPECT_GT(img->getRawDataLength(), 0);
    EXPECT_NE(img->getRawData(), nullptr);
    checkImageFormat(img, "png");

    checkSaveAndReload(doc);
}

TEST(ControlLoadHandler, testImage_v5) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/image-fileversion-5.xopp"));
    ASSERT_TRUE(doc);

    EXPECT_EQ(size_t{1}, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    ASSERT_EQ(size_t{1}, page->getLayerCount());
    const Layer* layer = page->getLayersView().front();

    ASSERT_EQ(layer->getElementsView().size(), 1);
    const auto* img = dynamic_cast<const Image*>(layer->getElementsView()[0]);

    ASSERT_NE(img, nullptr) << "Element should be an image";
    ASSERT_EQ(img->getType(), ELEMENT_IMAGE) << "Element should be an image";

    compareMatrices(img->getTransformation(), {0.51833354, -0.30330446, 0.16498469, 0.9528937, {84.812933, 227.95502}});

    EXPECT_GT(img->getRawDataLength(), 0);
    EXPECT_NE(img->getRawData(), nullptr);
    checkImageFormat(img, "png");

    checkSaveAndReload(doc);
}

TEST(ControlLoadHandler, testImageZipped) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"packaged_xopp/imgAttachment/new.xopp"));
    ASSERT_TRUE(doc);

    EXPECT_EQ(1U, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);
    EXPECT_EQ(1U, page->getLayerCount());
    const Layer* layer = page->getLayersView()[0];
    EXPECT_EQ(layer->getElementsView().size(), 1);

    const Image* img = dynamic_cast<const Image*>(layer->getElementsView()[0]);
    ASSERT_NE(img, nullptr) << "Element should be an image";
    ASSERT_EQ(img->getType(), ELEMENT_IMAGE) << "Element should be an image";

    EXPECT_GT(img->getRawDataLength(), 0);
    EXPECT_NE(img->getRawData(), nullptr);
    checkImageFormat(img, "png");
}

TEST(ControlLoadHandler, imageLoadJpeg) {
    // check loading of arbitrary image format (up to whatever is supported by GdkPixbuf)
    auto doc = loadTestDocument(GET_TESTFILE(u8"packaged_xopp/imgAttachment/doc_with_jpg.xopp"));
    ASSERT_TRUE(doc) << "doc should not be null";

    ASSERT_EQ(1U, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);
    ASSERT_EQ(1U, page->getLayerCount());
    const Layer* layer = page->getLayersView()[0];
    ASSERT_EQ(layer->getElementsView().size(), 1);

    const Image* img = dynamic_cast<const Image*>(layer->getElementsView()[0]);
    ASSERT_TRUE(img) << "element should be an image";

    checkImageFormat(img, "jpeg");
}

// FIXME: create a SaveHandlerTest.cpp and move these tests here
TEST(ControlLoadHandler, imageSavePreservesFormat) {
    const fs::path outPath = makeUniqueTempPath(fs::temp_directory_path(), ".xopp");
    ASSERT_TRUE(!fs::exists(outPath));
    DeleteFileUponReturn safeguard{outPath};

    auto doc = loadTestDocument(GET_TESTFILE(u8"packaged_xopp/imgAttachment/doc_with_jpg.xopp"));
    ASSERT_TRUE(doc) << "doc with jpeg should not be null";
    ASSERT_EQ(1U, doc->getPageCount());
    ConstPageRef originalPage = doc->getPage(0);
    ASSERT_EQ(1U, originalPage->getLayerCount());
    const Layer* originalLayer = originalPage->getLayersView()[0];
    ASSERT_EQ(originalLayer->getElementsView().size(), 1);
    const Image* originalImg = dynamic_cast<const Image*>(originalLayer->getElementsView()[0]);
    ASSERT_TRUE(originalImg) << "element should be an image";
    const std::string originalData = originalImg->getBinaryData();
    ASSERT_FALSE(originalData.empty());

    {
        SaveHandler saver;
        saver.prepareSave(doc.get(), outPath);
        saver.saveTo(outPath);
    }

    auto reloadedDoc = loadTestDocument(outPath);
    ASSERT_TRUE(reloadedDoc) << "saved doc should not be null";
    ASSERT_EQ(1U, reloadedDoc->getPageCount());
    ConstPageRef reloadedPage = reloadedDoc->getPage(0);
    ASSERT_EQ(1U, reloadedPage->getLayerCount());
    const Layer* reloadedLayer = reloadedPage->getLayersView()[0];
    ASSERT_EQ(reloadedLayer->getElementsView().size(), 1);

    const Image* reloadedImg = dynamic_cast<const Image*>(reloadedLayer->getElementsView()[0]);
    ASSERT_TRUE(reloadedImg) << "element should be an image";
    checkImageFormat(reloadedImg, "jpeg");
    EXPECT_EQ(reloadedImg->getBinaryData(), originalData) << "image data should not be re-encoded";
}

TEST(ControlLoadHandler, xojExportEncodesImagesAsPng) {
    const fs::path outPath = makeUniqueTempPath(fs::temp_directory_path(), ".xoj");
    ASSERT_TRUE(!fs::exists(outPath));
    DeleteFileUponReturn safeguard{outPath};

    {
        auto doc = loadTestDocument(GET_TESTFILE(u8"packaged_xopp/imgAttachment/doc_with_jpg.xopp"));
        ASSERT_TRUE(doc) << "doc with jpeg should not be null";

        XojExportHandler saver;
        saver.prepareSave(doc.get(), outPath);
        saver.saveTo(outPath);
    }

    auto doc = loadTestDocument(outPath);
    ASSERT_TRUE(doc) << "saved doc should not be null";
    ASSERT_EQ(1U, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);
    ASSERT_EQ(1U, page->getLayerCount());
    const Layer* layer = page->getLayersView()[0];
    ASSERT_EQ(layer->getElementsView().size(), 1);

    const Image* img = dynamic_cast<const Image*>(layer->getElementsView()[0]);
    ASSERT_TRUE(img) << "element should be an image";
    checkImageFormat(img, "png");
}

TEST(ControlLoadHandler, testLatex_v4) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/latex-fileversion-4.xopp"));
    ASSERT_TRUE(doc);

    EXPECT_EQ(size_t{1}, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    ASSERT_EQ(size_t{1}, page->getLayerCount());
    const Layer* layer = page->getLayersView().front();

    ASSERT_EQ(layer->getElementsView().size(), 1);
    const auto* teximage = dynamic_cast<const TexImage*>(layer->getElementsView()[0]);

    ASSERT_NE(teximage, nullptr) << "Element should be a TeX image";
    ASSERT_EQ(teximage->getType(), ELEMENT_TEXIMAGE) << "Element should be a TeX image";

    EXPECT_STREQ(teximage->getText().c_str(), "x^2") << "TeX image has wrong text contents";

    EXPECT_DOUBLE_EQ(teximage->getOrigin().x, 14.937);
    EXPECT_DOUBLE_EQ(teximage->getOrigin().y, 15.715);
    EXPECT_DOUBLE_EQ(teximage->getBoundingBox().width, 20.126);
    EXPECT_DOUBLE_EQ(teximage->getBoundingBox().height, 18.57);

    EXPECT_FALSE(teximage->getBinaryData().empty());

    checkSaveAndReload(doc);
}

TEST(ControlLoadHandler, testLatex_v5) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/latex-fileversion-5.xopp"));
    ASSERT_TRUE(doc);

    EXPECT_EQ(size_t{1}, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    ASSERT_EQ(size_t{1}, page->getLayerCount());
    const Layer* layer = page->getLayersView().front();

    ASSERT_EQ(layer->getElementsView().size(), 2);
    const auto* teximage = dynamic_cast<const TexImage*>(layer->getElementsView()[0]);

    ASSERT_NE(teximage, nullptr) << "Element should be a TeX image";
    ASSERT_EQ(teximage->getType(), ELEMENT_TEXIMAGE) << "Element should be a TeX image";

    EXPECT_STREQ(teximage->getText().c_str(), "x^2") << "TeX image has wrong text contents";

    EXPECT_DOUBLE_EQ(teximage->getOrigin().x, 14.937);
    EXPECT_DOUBLE_EQ(teximage->getOrigin().y, 15.715);
    EXPECT_DOUBLE_EQ(teximage->getBoundingBox().width, 20.126);
    EXPECT_DOUBLE_EQ(teximage->getBoundingBox().height, 18.57);

    EXPECT_FALSE(teximage->getBinaryData().empty());

    teximage = dynamic_cast<const TexImage*>(layer->getElementsView()[1]);
    ASSERT_TRUE(teximage) << "Element should be a TeX image";
    EXPECT_EQ(teximage->getText(), "y^3");
    compareMatrices(teximage->getTransformation(),
                    {0.44300944, -0.29072843, 0.18959284, 0.93972233, {28.173364, 17.287205}});

    checkSaveAndReload(doc);
}

TEST(ControlLoadHandler, linebreaksLatex) {
    const fs::path outPath = makeUniqueTempPath(fs::temp_directory_path(), ".xopp");
    ASSERT_TRUE(!fs::exists(outPath));
    DeleteFileUponReturn safeguard{outPath};

    // save journal containing latex object with linebreaks.
    {
        auto doc = loadTestDocument(GET_TESTFILE(u8"load/linebreaksLatex.xopp"));
        ASSERT_TRUE(doc) << "latex objects with linebreaks";

        SaveHandler saver;
        saver.prepareSave(doc.get(), outPath);
        saver.saveTo(outPath);
    }

    // check that the saved latex objects have correct linebreaks.
    auto doc = loadTestDocument(outPath);
    ASSERT_TRUE(doc) << "saved latex objects should have correct linebreaks";
    ASSERT_EQ(1U, doc->getPageCount());
    PageRef page = doc->getPage(0);
    ASSERT_EQ(1U, page->getLayerCount());
    Layer* layer = page->getLayers()[0];

    auto* teximage = static_cast<const TexImage*>(layer->getElements()[0].get());
    EXPECT_EQ("{.\n}", teximage->getText());

    teximage = static_cast<const TexImage*>(layer->getElements()[1].get());
    EXPECT_EQ("{.\r}", teximage->getText());

    teximage = static_cast<const TexImage*>(layer->getElements()[2].get());
    EXPECT_EQ("{.\r\n}", teximage->getText());
}

TEST(ControlLoadHandler, testLoadStoreLoadDefault) {
    testLoadStoreLoadHelper(GET_TESTFILE(u8"packaged_xopp/suite.xopp"), /*tol=*/1e-8);
}

// Backwards compatibility test that checks that full-precision float strings can be loaded.
// See https://github.com/xournalpp/xournalpp/pull/4065
TEST(ControlLoadHandler, testLoadStoreLoadFloatBwCompat) {
    testLoadStoreLoadHelper(GET_TESTFILE(u8"packaged_xopp/suite_float_bw_compat.xopp"), /*tol=*/1e-5);
}

// Old Xournal files may include line returns in stroke data. See https://github.com/xournalpp/xournalpp/issues/7407
TEST(ControlLoadHandler, testLoadStoreLoadStrokeLineReturn) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/compatibility/stroke_line_return.xoj"));
    ASSERT_TRUE(doc);

    EXPECT_EQ(size_t{1}, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    ASSERT_EQ(size_t{1}, page->getLayerCount());
    const Layer* layer = page->getLayersView().front();

    ASSERT_EQ(size_t{1}, layer->getElementsView().size());
    checkStroke(layer, 0, StrokeTool::PEN, Colors::black, 1.41, -1, StrokeCapStyle::ROUND, LineStyle{},
                {{0, {80.53, 240.42}},
                 {10, {81.86, 240.55}},
                 {20, {84.21, 237.96}},
                 {30, {81.97, 236.95}},
                 {40, {78.40, 244.35}},
                 {50, {84.79, 245.97}}});
}

TEST(ControlLoadHandler, testStrokeWidthRecovery) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"packaged_xopp/stroke/width_recovery.xopp"));
    ASSERT_TRUE(doc);

    EXPECT_EQ((size_t)1, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    EXPECT_EQ((size_t)1, page->getLayerCount());

    const Layer* layer = page->getLayersView()[0];

    EXPECT_EQ(9U, layer->getElementsView().size());

    auto* s1 = dynamic_cast<const Stroke*>(layer->getElementsView()[0]);
    EXPECT_NE(s1, nullptr);
    EXPECT_EQ(ELEMENT_STROKE, s1->getType());
    for (auto& p: s1->getPointVector()) {
        EXPECT_EQ(p.z, Point::NO_PRESSURE);
    }

    auto testPressureValues = [elts = layer->getElementsView()](size_t n, const std::vector<double>& pressures) {
        auto* s = static_cast<const Stroke*>(elts[n]);
        printf("Testing stroke %zu\n", n);
        EXPECT_EQ(ELEMENT_STROKE, s->getType());
        EXPECT_EQ(Colors::lime, s->getColor());
        EXPECT_EQ(1.41, s->getWidth());
        auto pts = s->getPointVector();
        EXPECT_EQ(pts.size(), pressures.size());
        EXPECT_EQ(std::mismatch(pressures.begin(), pressures.end(), pts.begin(),
                                [](double v, const Point& p) { return v == p.z; })
                          .first,
                  pressures.end());
    };

    // This stroke got its last point removed and a negative pressure value got straightened up
    testPressureValues(1, {0.16, 0.16, 0.20, 0.22, 0.26, 0.14, Point::NO_PRESSURE});

    // The stroke is split in 4 bits due to null pressure values at various places
    testPressureValues(2, {0.16, Point::NO_PRESSURE});

    testPressureValues(3, {0.28, 0.30, 0.34, 0.22, 0.18, Point::NO_PRESSURE});

    testPressureValues(4, {0.16, 0.16, 0.22, 0.28, 0.30, Point::NO_PRESSURE});

    testPressureValues(5, {0.30, 0.34, 0.34, 0.38, 0.40, 0.40, 0.42, 0.46, 0.46, 0.46, 0.50, 0.52, Point::NO_PRESSURE});

    testPressureValues(
            6, {0.56, 0.56, 0.58, 0.60, 0.56, 0.40, 0.32, 0.18, 0.12, 0.16, 0.16, 0.20, 0.22, Point::NO_PRESSURE});

    // The stroke is split in 2 bits due to "nan" pressure values at various places
    testPressureValues(7, {0.20, 0.30, 0.10, Point::NO_PRESSURE});

    testPressureValues(8, {0.25, 0.30, 0.40, Point::NO_PRESSURE});
}

TEST(ControlLoadHandler, testLoadStoreCJK) {
    LoadHandler handler;
    auto filepath = std::u8string(GET_TESTFILE(u8"cjk/测试.xopp"));
    auto doc = handler.loadDocument(fs::path(filepath));
    ASSERT_NE(doc.get(), nullptr);

    EXPECT_EQ(doc->getPdfFilepath().filename().u8string(), std::u8string_view{u8"测试.pdf"});

    EXPECT_EQ((size_t)2, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    EXPECT_EQ((size_t)1, page->getLayerCount());
    const auto* layer = page->getLayersView()[0];

    auto elements = layer->getElementsView();
    ASSERT_EQ((size_t)3, layer->getElementsView().size());

    auto check_element = [&](size_t i, const auto* answer) {
        EXPECT_EQ(ELEMENT_TEXT, elements[i]->getType());
        auto* text = dynamic_cast<const Text*>(elements[i]);
        ASSERT_NE(text, nullptr);
        EXPECT_STREQ(text->getText().c_str(), char_cast(answer));
    };

    check_element(0, u8"Test");
    check_element(1, u8"测试");
    check_element(2, u8"テスト");
}

TEST(ControlLoadHandler, testRelativePath) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/relativePaths.xopp"));
    ASSERT_TRUE(doc) << "Unable to load test file \"load/relativePaths.xopp\"";
    const auto& pdffile = doc->getPdfFilepath();

    auto check = [&pdffile](const fs::path& file, Util::PathStorageMode mode) {
        const auto doc = LoadHandler().loadDocument(file);
        ASSERT_TRUE(doc) << "Unable to load " << file.string();
        EXPECT_TRUE(fs::equivalent(doc->getPdfFilepath().lexically_normal(), pdffile.lexically_normal()))
                << "Paths \"" << doc->getPdfFilepath().string() << "\" and \"" << pdffile.string()
                << "\" are not equivalent";
        EXPECT_EQ(doc->getPathStorageMode(), mode);
    };

    auto saveReloadTest = [&](const fs::path& dir) {
        std::cout << "Test saving in " << dir.string() << std::endl;
        const fs::path outPath = makeUniqueTempPath(dir, ".xopp");
        ASSERT_TRUE(!fs::exists(outPath));
        DeleteFileUponReturn safeguard{outPath};

        SaveHandler saver;
        saver.prepareSave(doc.get(), outPath);
        saver.saveTo(outPath);
        EXPECT_TRUE(saver.getErrorMessage().empty());

        check(outPath, doc->getPathStorageMode());
    };

    doc->setPathStorageMode(Util::PathStorageMode::AS_ABSOLUTE_PATH);
    std::cout << "Mode PathStorageMode::AS_ABSOLUTE_PATH" << std::endl;

    saveReloadTest(fs::temp_directory_path());
    saveReloadTest(fs::current_path());

    doc->setPathStorageMode(Util::PathStorageMode::AS_RELATIVE_PATH);
    std::cout << "Mode PathStorageMode::AS_RELATIVE_PATH" << std::endl;

    saveReloadTest(fs::temp_directory_path());
    saveReloadTest(fs::current_path());
}

TEST(ControlLoadHandler, testUrlLink_v5) {
    auto doc = loadTestDocument(GET_TESTFILE(u8"load/links-fileversion-5.xopp"));
    ASSERT_TRUE(doc) << "Unable to load test file \"load/links-fileversion-5.xopp\"";

    EXPECT_EQ((size_t)1, doc->getPageCount());
    ConstPageRef page = doc->getPage(0);

    EXPECT_EQ((size_t)1, page->getLayerCount());
    const auto* layer = page->getLayersView()[0];

    auto elements = layer->getElementsView();
    ASSERT_EQ((size_t)6, layer->getElementsView().size());

    auto check_link = [&](size_t i, const auto* text, const auto* url, TextAlignment align, const char* font,
                          double fontSize) {
        EXPECT_EQ(ELEMENT_LINK, elements[i]->getType());
        auto* link = dynamic_cast<const Link*>(elements[i]);
        ASSERT_NE(link, nullptr);
        EXPECT_STREQ(link->getText().c_str(), char_cast(text));
        EXPECT_STREQ(link->getUrl().c_str(), char_cast(url));
        EXPECT_EQ(link->getAlignment(), align);
        EXPECT_EQ(link->getFont().getName(), std::string_view(font));
        EXPECT_DOUBLE_EQ(link->getFont().getSize(), fontSize);
    };

    check_link(0, u8"Simple Link", u8"https://xournalpp.github.io", TextAlignment::LEFT, "Sans", 12.);
    check_link(1, u8"Multiline\nLink\nwith three lines",
               u8"https://johndoe:secret@www.example.com:8080/documentation/index.html?p1=A&p2=B#ressource",
               TextAlignment::CENTER, "Sans", 12.);
    check_link(2, u8"Chinese characters: 测试", u8"http://見.香港/", TextAlignment::LEFT, "Sans", 12.);
    check_link(3, u8"Other non-ASCII characters:\nHæuñßéř, dǒńg-bǎǐ, łúčný, qǐng-wèn, vò-địâ",
               u8"mailto:françois.rené@café-crème.fr", TextAlignment::RIGHT, "Sans", 12.);
    check_link(4, u8"Transformation Matrix", u8"https://xournalpp.github.io", TextAlignment::LEFT, "Sans", 12.);
    check_link(5, u8"Other font", u8"https://xournalpp.github.io", TextAlignment::LEFT, "System-ui Italic", 15.649);

    auto& link = dynamic_cast<const Link&>(*elements[4]);
    compareMatrices(link.getTransformation(),
                    {0.73051218, 0.32708413, -0.25284672, 0.94499522, {347.95598, 144.02478}});

    checkSaveAndReload(doc);
}

static void writeGzXml(const fs::path& path, std::string_view xml) {
    GzOutputStream gz(path);
    gz.write(xml.data(), xml.size());
    gz.close();
}

TEST(ControlLoadHandler, testClonedBackgroundImagesLoadAndDeduplicateOnSave) {
    // Load a note where pages 1 and 2 clone page 0's attached pixmap background (FILES-9).
    const fs::path srcDir = Util::getTmpDirSubfolder() / "files9_23_clone_bg";
    std::error_code ec;
    fs::remove_all(srcDir, ec);
    fs::create_directories(srcDir);

    const fs::path srcXopp = srcDir / "cloned.xopp";
    const fs::path srcBgPng = srcDir / "cloned.xopp.bg_1.png";
    fs::copy_file(GET_TESTFILE(u8"load/pages.xopp.bg_1.png"), srcBgPng, fs::copy_options::overwrite_existing);

    const std::string xml = R"(<?xml version="1.0" standalone="no"?>
<xournal creator="Xournal++ 1.2.0" fileversion="4">
<title>Xournal++ document</title>
<page width="595" height="842">
<background type="pixmap" domain="attach" filename="bg_1.png"/>
<layer/>
</page>
<page width="595" height="842">
<background type="pixmap" domain="clone" filename="0"/>
<layer/>
</page>
<page width="595" height="842">
<background type="pixmap" domain="clone" filename="0"/>
<layer/>
</page>
</xournal>
)";
    writeGzXml(srcXopp, xml);

    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    auto doc = loader.loadDocument(srcXopp);
    ASSERT_TRUE(doc);
    EXPECT_TRUE(errors.empty());
    ASSERT_EQ(doc->getPageCount(), 3U);
    for (size_t i = 0; i < 3; ++i) {
        EXPECT_EQ(doc->getPage(i)->getBackgroundType(), PageType(PageTypeFormat::Image));
        ASSERT_NE(doc->getPage(i)->getBackgroundImage().getPixbuf(), nullptr);
    }
    EXPECT_EQ(doc->getPage(0)->getBackgroundImage().getPixbuf(), doc->getPage(1)->getBackgroundImage().getPixbuf());
    EXPECT_EQ(doc->getPage(0)->getBackgroundImage().getPixbuf(), doc->getPage(2)->getBackgroundImage().getPixbuf());

    // Saving must emit only one bg_1.png (FILES-23). All pages name it, because many versions cannot read clones.
    const fs::path outXopp = srcDir / "resaved.xopp";
    SaveHandler saver;
    saver.prepareSave(doc.get(), outXopp);
    saver.saveTo(outXopp);
    EXPECT_TRUE(saver.getErrorMessage().empty());

    EXPECT_TRUE(fs::exists(srcDir / "resaved.xopp.bg_1.png"));
    EXPECT_FALSE(fs::exists(srcDir / "resaved.xopp.bg_2.png"));
    EXPECT_FALSE(fs::exists(srcDir / "resaved.xopp.bg_3.png"));
    const std::string savedXml = readGzXml(outXopp);
    EXPECT_EQ(savedXml.find("domain=\"clone\""), std::string::npos);
    size_t references = 0;
    for (size_t pos = 0; (pos = savedXml.find("domain=\"attach\" filename=\"bg_1.png\"", pos)) != std::string::npos;
         ++pos) {
        ++references;
    }
    EXPECT_EQ(references, 3U);

    std::vector<std::string> reloadErrors;
    auto reloaded = LoadHandler(&reloadErrors).loadDocument(outXopp);
    ASSERT_TRUE(reloaded);
    EXPECT_TRUE(reloadErrors.empty());
    ASSERT_EQ(reloaded->getPageCount(), 3U);
    EXPECT_NE(reloaded->getPage(0)->getBackgroundImage().getPixbuf(), nullptr);
    EXPECT_EQ(reloaded->getPage(0)->getBackgroundImage().getPixbuf(),
              reloaded->getPage(1)->getBackgroundImage().getPixbuf());
    EXPECT_EQ(reloaded->getPage(0)->getBackgroundImage().getPixbuf(),
              reloaded->getPage(2)->getBackgroundImage().getPixbuf());

    // Invalid clone index (self-reference on page 0) must log an error without crashing.
    const fs::path badCloneXopp = srcDir / "bad_clone.xopp";
    writeGzXml(badCloneXopp, R"(<?xml version="1.0" standalone="no"?>
<xournal creator="Xournal++ 1.2.0" fileversion="4">
<page width="595" height="842">
<background type="pixmap" domain="clone" filename="0"/>
<layer/>
</page>
</xournal>
)");
    std::vector<std::string> badErrors;
    auto badDoc = LoadHandler(&badErrors).loadDocument(badCloneXopp);
    ASSERT_TRUE(badDoc);
    EXPECT_FALSE(badErrors.empty());

    fs::remove_all(srcDir, ec);
}

#ifndef _WIN32
TEST(ControlLoadHandler, testLegacyRelativePdfThroughSymlinkLoads) {
    // Reproduces FILES-10: a note saved through a symlinked Documents folder with ../../Downloads/x.pdf.
    const fs::path root = Util::getTmpDirSubfolder() / "files10_load_symlink";
    std::error_code ec;
    fs::remove_all(root, ec);

    const fs::path realDocs = root / "disk2" / "Documents";
    const fs::path uniDir = realDocs / "uni";
    const fs::path downloadsDir = root / "home" / "Downloads";
    const fs::path docsLink = root / "home" / "Documents";

    fs::create_directories(uniDir);
    fs::create_directories(downloadsDir);
    fs::create_directory_symlink(realDocs, docsLink);

    const fs::path pdfPath = downloadsDir / "x.pdf";
    fs::copy_file(GET_TESTFILE(u8"cjk/测试.pdf"), pdfPath, fs::copy_options::overwrite_existing);

    const fs::path notePath = docsLink / "uni" / "note.xopp";
    writeGzXml(notePath, R"(<?xml version="1.0" standalone="no"?>
<xournal creator="Xournal++ 1.2.0" fileversion="4">
<page width="595" height="842">
<background type="pdf" domain="absolute" filename="../../Downloads/x.pdf" pageno="1"/>
<layer/>
</page>
</xournal>
)");

    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    auto doc = loader.loadDocument(notePath);
    ASSERT_TRUE(doc);
    EXPECT_TRUE(errors.empty());
    EXPECT_TRUE(loader.getMissingPdfFilename().empty());
    EXPECT_GT(doc->getPdfPageCount(), 0U);

    // Resaving through the symlink must also load when opened via the real canonical path.
    SaveHandler saver;
    saver.prepareSave(doc.get(), notePath);
    saver.saveTo(notePath);
    EXPECT_TRUE(saver.getErrorMessage().empty());

    LoadHandler canonicalLoader;
    auto canonicalDoc = canonicalLoader.loadDocument(uniDir / "note.xopp");
    ASSERT_TRUE(canonicalDoc);
    EXPECT_TRUE(canonicalLoader.getMissingPdfFilename().empty());
    EXPECT_GT(canonicalDoc->getPdfPageCount(), 0U);

    fs::remove_all(root, ec);
}
#endif

TEST(ControlLoadHandler, testTextThatXmlForbidsDoesNotStopSaving) {
    const fs::path tmp = makeUniqueTempPath(Util::getTmpDirSubfolder(), "_utf8.xopp");
    DeleteFileUponReturn safeguard{tmp};

    DocumentHandler handler;
    Document doc(&handler);
    auto page = std::make_shared<XojPage>(595, 842);
    const std::vector<std::string> contents = {"perch\xe9 no",
                                               std::string("nu\0ll", 5),
                                               "a\x01\x0b\x1f"
                                               "b\tc\nd",
                                               "non\xEF\xBF\xBE\xEF\xBF\xBF"
                                               "character",
                                               "\x02",
                                               "perché 测试 & <b>"};
    for (const auto& content: contents) {
        auto text = std::make_unique<Text>();
        text->setText(content);
        page->getSelectedLayer()->addElement(std::move(text));
    }
    page->getSelectedLayer()->setName("layer \xe9\x01");
    page->setBackgroundName("background \xe9\x01");
    doc.addPage(page);

    SaveHandler saver;
    saver.prepareSave(&doc, tmp);
    saver.saveTo(tmp);
    EXPECT_EQ(saver.getErrorMessage(), "");

    std::vector<std::string> errors;
    auto loaded = LoadHandler(&errors).loadDocument(tmp);
    ASSERT_TRUE(loaded);
    EXPECT_EQ(errors, std::vector<std::string>{});
    ConstPageRef loadedPage = loaded->getPage(0);
    EXPECT_EQ(loadedPage->getBackgroundName(), "background \uFFFD");
    const Layer* layer = loadedPage->getLayersView().front();
    EXPECT_EQ(layer->getName(), "layer \uFFFD");
    std::vector<std::string> texts;
    for (const Element* e: layer->getElementsView()) {
        texts.push_back(dynamic_cast<const Text&>(*e).getText());
    }
    EXPECT_EQ(texts, (std::vector<std::string>{"perch\uFFFD no", "nu\uFFFDll", "ab\tc\nd", "noncharacter", "",
                                               "perché 测试 & <b>"}));

    // The empty text that is left must not harm either
    saver.prepareSave(loaded.get(), tmp);
    saver.saveTo(tmp);
    EXPECT_EQ(saver.getErrorMessage(), "");
    EXPECT_TRUE(LoadHandler{}.loadDocument(tmp));
}

#if defined(__linux__)
TEST(ControlLoadHandler, testNonUtf8PdfFilenameRoundTrip) {
    if (const char** charsets = nullptr; !g_get_filename_charsets(&charsets)) {
        GTEST_SKIP() << "The CI sets G_FILENAME_ENCODING to a charset that does not have this name";
    }
    const fs::path dir = Util::getTmpDirSubfolder() / "files11_non_utf8";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);

    const fs::path pdfPath = dir / fs::path("perch\xe9.pdf");
    fs::copy_file(GET_TESTFILE(u8"cjk/测试.pdf"), pdfPath, fs::copy_options::overwrite_existing);

    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(pdfPath, true, false));
    doc.setPathStorageMode(Util::PathStorageMode::AS_RELATIVE_PATH);

    const fs::path notePath = dir / "note.xopp";
    SaveHandler saver;
    saver.prepareSave(&doc, notePath);
    saver.saveTo(notePath);
    ASSERT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();

    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    auto reloaded = loader.loadDocument(notePath);
    ASSERT_TRUE(reloaded);
    EXPECT_TRUE(errors.empty());
    EXPECT_TRUE(loader.getMissingPdfFilename().empty());
    EXPECT_GT(reloaded->getPdfPageCount(), 0U);
    EXPECT_TRUE(fs::equivalent(reloaded->getPdfFilepath(), pdfPath));

    fs::remove_all(dir, ec);
}
#endif

TEST(ControlLoadHandler, testGzipNoteWithZipTagsDoesNotCrash) {
    // Reproduces FILES-18: gzip note containing zip-only <audio> and <attachment> tags.
    const fs::path tmp = makeUniqueTempPath(Util::getTmpDirSubfolder(), "_gz_zip_tags.xopp");
    DeleteFileUponReturn safeguard{tmp};

    writeGzXml(tmp, R"(<?xml version="1.0" standalone="no"?>
<xournal creator="Xournal++ 1.2.0" fileversion="4">
<audio fn="x.mp3"/>
<page width="595" height="842">
<background type="solid" color="#ffffffff" style="plain"/>
<layer>
<image left="0" top="0" right="10" bottom="10"><attachment path="x.png"/></image>
</layer>
</page>
</xournal>
)");

    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    auto doc = loader.loadDocument(tmp);
    ASSERT_TRUE(doc);
    EXPECT_EQ(doc->getPageCount(), 1U);
    EXPECT_GE(errors.size(), 2U);
}

TEST(ControlLoadHandler, testZipAttachmentShorterThanItSays) {
    // The index of the archive claims 3 GB, but the attachment ends after a few kB
    for (const auto& [source, attachment]:
         {std::pair{GET_TESTFILE(u8"packaged_xopp/pdfBackground/new.xopp"), "attachments/bg.pdf"},
          std::pair{GET_TESTFILE(u8"packaged_xopp/audioAttachment/new.xopp"), "attachments/test.ogg"}}) {
        std::ifstream in(fs::path(source), std::ios::binary);
        std::string data(std::istreambuf_iterator<char>(in), {});
        constexpr size_t NAME = 46;  // offsets in an entry of the index
        constexpr size_t UNCOMPRESSED_SIZE = 24;
        const auto entry = data.rfind(attachment) - NAME;
        ASSERT_EQ(data.substr(entry, 4), "PK\x01\x02");
        data.replace(entry + UNCOMPRESSED_SIZE, 4, std::string("\x00\x00\x00\xC0", 4));

        const fs::path tmp = makeUniqueTempPath(Util::getTmpDirSubfolder(), "_short_attachment.xopp");
        DeleteFileUponReturn safeguard{tmp};
        std::ofstream(tmp, std::ios::binary) << data;

        std::vector<std::string> errors;
        auto doc = LoadHandler(&errors).loadDocument(tmp);
        ASSERT_TRUE(doc);
        EXPECT_GE(doc->getPageCount(), 1U);
        ASSERT_FALSE(errors.empty());
        EXPECT_NE(errors[0].find(attachment), std::string::npos) << errors[0];
    }
}

TEST(ControlLoadHandler, testUnreadablePdfPreservesPath) {
    // Reproduces FILES-22: an existing but unreadable PDF must keep its path in the document.
    const fs::path dir = Util::getTmpDirSubfolder() / "files22_unreadable_pdf";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);

    const fs::path badPdf = dir / "broken.pdf";
    {
        std::ofstream out(badPdf, std::ios::binary);
        out << "not a valid pdf file";
    }

    const fs::path notePath = dir / "note.xopp";
    writeGzXml(notePath, R"(<?xml version="1.0" standalone="no"?>
<xournal creator="Xournal++ 1.2.0" fileversion="4">
<page width="595" height="842">
<background type="pdf" domain="absolute" filename="broken.pdf" pageno="1"/>
<layer/>
</page>
</xournal>
)");

    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    auto doc = loader.loadDocument(notePath);
    ASSERT_TRUE(doc);
    EXPECT_FALSE(errors.empty());
    EXPECT_EQ(doc->getPdfFilepath(), badPdf);
    EXPECT_FALSE(doc->isAttachPdf());

    const fs::path savedPath = dir / "resaved.xopp";
    SaveHandler saver;
    saver.prepareSave(doc.get(), savedPath);
    saver.saveTo(savedPath);
    EXPECT_TRUE(saver.getErrorMessage().empty());

    std::vector<std::string> reloadErrors;
    LoadHandler reloader(&reloadErrors);
    auto reloaded = reloader.loadDocument(savedPath);
    ASSERT_TRUE(reloaded);
    EXPECT_EQ(reloaded->getPdfFilepath(), badPdf);

    fs::remove_all(dir, ec);
}

TEST(ControlLoadHandler, testDeeplyNestedUnknownTagsRejected) {
    // Reproduces FILES-25: thousands of nested unknown tags must be rejected quickly.
    const fs::path tmp = makeUniqueTempPath(Util::getTmpDirSubfolder(), "_deep_nest.xopp");
    DeleteFileUponReturn safeguard{tmp};

    constexpr size_t depth = 10000;
    std::string xml = "<?xml version=\"1.0\" standalone=\"no\"?>\n<xournal creator=\"test\" fileversion=\"4\">";
    xml.reserve(xml.size() + depth * 7 + 16);
    for (size_t i = 0; i < depth; ++i) {
        xml += "<a>";
    }
    for (size_t i = 0; i < depth; ++i) {
        xml += "</a>";
    }
    xml += "</xournal>\n";

    writeGzXml(tmp, xml);

    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    EXPECT_THROW(loader.loadDocument(tmp), std::runtime_error);
    EXPECT_FALSE(errors.empty());
}
