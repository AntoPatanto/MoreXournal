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
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <cairo-pdf.h>
#include <cairo.h>
#include <config-features.h>
#include <config-test.h>
#include <glib.h>
#include <gtest/gtest.h>

#ifdef ENABLE_QPDF
#if QPDF_MAJOR_VERSION == 11
#define POINTERHOLDER_TRANSITION 4
#endif
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFWriter.hh>
#endif

#include "control/PdfCache.h"
#include "control/jobs/ImageExport.h"
#include "control/jobs/ProgressListener.h"
#include "control/xojfile/LoadHandler.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/Link.h"
#include "model/LinkDestination.h"
#include "model/PageType.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "model/eraser/ErasableStroke.h"
#include "pdf/base/XojPdfAction.h"
#include "pdf/base/XojPdfBookmarkIterator.h"
#include "pdf/base/XojPdfDocument.h"
#include "pdf/base/XojPdfExport.h"
#include "pdf/base/XojPdfExportFactory.h"
#include "pdf/base/XojPdfPage.h"
#include "util/Color.h"
#include "util/Matrix.h"
#include "util/PathUtil.h"
#include "util/SmallVector.h"
#include "util/StringUtils.h"
#include "util/Util.h"
#include "view/DocumentView.h"
#include "view/ErasableStrokeView.h"
#include "view/StrokeView.h"
#include "view/View.h"
#include "view/background/BackgroundFlags.h"
#include "view/background/PdfBackgroundView.h"

#include "filesystem.h"

namespace {

struct TempDir {
    fs::path dir;

    TempDir() {
        static std::atomic<size_t> seq{0};
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        std::string name = "morexournal-pdf-test_";
        if (info) {
            name += info->name();
            name += '_';
        }
        name += std::to_string(Util::getPid()) + '_' + std::to_string(seq.fetch_add(1, std::memory_order_relaxed));
        dir = fs::temp_directory_path() / name;
        fs::create_directories(dir);
    }

    ~TempDir() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    fs::path path(const std::string& filename) const { return dir / filename; }
};

void createSimpleTextPdf(const fs::path& file, const std::vector<std::string>& pageTexts, double width = 300.0,
                         double height = 400.0) {
    cairo_surface_t* surf = cairo_pdf_surface_create(file.string().c_str(), width, height);
    cairo_t* cr = cairo_create(surf);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 18.0);
    for (const auto& text: pageTexts) {
        cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
        cairo_paint(cr);
        cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
        cairo_move_to(cr, 40.0, 80.0);
        cairo_show_text(cr, text.c_str());
        cairo_show_page(cr);
    }
    cairo_destroy(cr);
    cairo_surface_finish(surf);
    ASSERT_EQ(cairo_surface_status(surf), CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy(surf);
}

void createOutlinedPdf(const fs::path& file) {
    cairo_surface_t* surf = cairo_pdf_surface_create(file.string().c_str(), 300.0, 400.0);
    cairo_t* cr = cairo_create(surf);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 16.0);

    const char* titles[] = {"One", "Two", "Three", "Four"};
    const char* subs[] = {"Sub1", "Sub2", "Sub3", "Sub4"};
    for (int i = 0; i < 4; ++i) {
        std::string attr = "page=" + std::to_string(i + 1);
        int parentId = cairo_pdf_surface_add_outline(surf, CAIRO_PDF_OUTLINE_ROOT, titles[i], attr.c_str(),
                                                     CAIRO_PDF_OUTLINE_FLAG_OPEN);
        ASSERT_NE(parentId, 0);
        int subId = cairo_pdf_surface_add_outline(surf, parentId, subs[i], attr.c_str(), CAIRO_PDF_OUTLINE_FLAG_OPEN);
        ASSERT_NE(subId, 0);

        cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
        cairo_move_to(cr, 40.0, 80.0);
        cairo_show_text(cr, titles[i]);
        cairo_show_page(cr);
    }

    cairo_destroy(cr);
    cairo_surface_finish(surf);
    ASSERT_EQ(cairo_surface_status(surf), CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy(surf);
}

std::unique_ptr<Stroke> makeHorizontalStroke(double x1, double x2, double y, double width, Color color, int fill = -1,
                                             StrokeTool tool = StrokeTool::PEN) {
    auto stroke = std::make_unique<Stroke>();
    stroke->setToolType(tool);
    stroke->setColor(color);
    stroke->setWidth(width);
    stroke->setFill(fill);
    stroke->addPoint(Point(x1, y, -1));
    stroke->addPoint(Point(x2, y, -1));
    return stroke;
}

std::unique_ptr<Link> makeLink(double x, double y, const std::string& text, const std::string& url) {
    auto link = std::make_unique<Link>();
    link->setText(text);
    link->setUrl(url);
    link->setColor(Colors::xopp_royalblue);
    link->setTransformation(xoj::util::Matrix::TRANSLATION(x, y));
    return link;
}

class TestXojPage: public XojPage {
public:
    using XojPage::addLayer;
    using XojPage::setLayerVisible;
    using XojPage::XojPage;
};

struct PixelRGBA {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
};

PixelRGBA pixelAt(cairo_surface_t* surf, int x, int y) {
    cairo_surface_flush(surf);
    const int stride = cairo_image_surface_get_stride(surf);
    const unsigned char* data = cairo_image_surface_get_data(surf);
    const uint32_t px = *reinterpret_cast<const uint32_t*>(data + y * stride + x * 4);
    return {static_cast<uint8_t>((px >> 16) & 0xff), static_cast<uint8_t>((px >> 8) & 0xff),
            static_cast<uint8_t>(px & 0xff), static_cast<uint8_t>((px >> 24) & 0xff)};
}

std::vector<std::string> getUris(const std::vector<XojPdfPage::Link>& links) {
    std::vector<std::string> uris;
    for (const auto& l: links) {
        if (auto uri = l.action->getDestination()->getURI()) {
            uris.push_back(*uri);
        }
    }
    return uris;
}

std::vector<PdfExportBackend> allBackends() {
#ifdef ENABLE_QPDF
    return {PdfExportBackend::CAIRO, PdfExportBackend::QPDF};
#else
    return {PdfExportBackend::CAIRO};
#endif
}

/// Does something as soon as the first page is exported
class AfterFirstPage: public ProgressListener {
public:
    explicit AfterFirstPage(std::function<void()> action): action(std::move(action)) {}
    void setMaximumState(size_t) override {}
    void setCurrentState(size_t state) override {
        if (state == 1) {
            action();
        }
    }

private:
    std::function<void()> action;
};

std::string readFile(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::string dumpOutline(XojPdfBookmarkIterator* iter) {
    std::string out;
    if (!iter) {
        return out;
    }
    bool first = true;
    do {
        if (!first) {
            out += ' ';
        }
        first = false;
        auto action = iter->getAction();
        out += action->getTitle();
        if (auto* child = iter->getChildIter()) {
            out += '(' + dumpOutline(child) + ')';
            delete child;
        }
    } while (iter->next());
    return out;
}

}  // namespace

#ifdef ENABLE_QPDF
TEST(PdfExportAndViewTest, qpdfUserUnitAndOversizedCropBoxAlignAnnotations) {
    TempDir tmp;
    const fs::path basePdf = tmp.path("base.pdf");
    createSimpleTextPdf(basePdf, {"Base"}, 200.0, 200.0);

    // Build two PDFs: one with /UserUnit 2, and one with /CropBox larger than /MediaBox.
    const fs::path userUnitPdf = tmp.path("userunit.pdf");
    const fs::path cropBigPdf = tmp.path("cropbig.pdf");
    {
        QPDF q;
        q.processFile(basePdf.string().c_str());
        auto pages = QPDFPageDocumentHelper(q).getAllPages();
        pages[0].getObjectHandle().replaceKey("/UserUnit", QPDFObjectHandle::newReal("2.0"));
        const std::string outName = userUnitPdf.string();  // The writer keeps the pointer
        QPDFWriter w(q, outName.c_str());
        w.write();
    }
    {
        QPDF q;
        q.processFile(basePdf.string().c_str());
        auto pages = QPDFPageDocumentHelper(q).getAllPages();
        pages[0].getObjectHandle().replaceKey("/CropBox", QPDFObjectHandle::parse("[-50 -50 250 250]"));
        const std::string outName = cropBigPdf.string();  // The writer keeps the pointer
        QPDFWriter w(q, outName.c_str());
        w.write();
    }

    for (const fs::path& srcPdf: {userUnitPdf, cropBigPdf}) {
        DocumentHandler handler;
        Document doc(&handler);
        ASSERT_TRUE(doc.readPdf(srcPdf, /*initPages=*/true, false));
        ASSERT_EQ(doc.getPageCount(), 1U);

        // Draw a bright red horizontal bar near the top (y = 20 on a 200x200 page).
        doc.getPage(0)->getSelectedLayer()->addElement(makeHorizontalStroke(10.0, 190.0, 20.0, 12.0, Colors::red));

        const fs::path outPdf = tmp.path(srcPdf.stem().string() + "_out.pdf");
        auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, PdfExportBackend::QPDF);
        ASSERT_TRUE(exporter->createPdf(outPdf, false)) << exporter->getLastError();

        XojPdfDocument exported;
        GError* err = nullptr;
        ASSERT_TRUE(exported.load(outPdf, "", &err)) << (err ? err->message : "");
        ASSERT_EQ(exported.getPageCount(), 1U);
        auto pg = exported.getPage(0);
        ASSERT_NE(pg, nullptr);

        cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 200);
        cairo_t* cr = cairo_create(surf);
        pg->render(cr);
        cairo_destroy(cr);

        const PixelRGBA topBar = pixelAt(surf, 100, 20);
        const PixelRGBA center = pixelAt(surf, 100, 100);
        cairo_surface_destroy(surf);

        EXPECT_GT(topBar.r, 200) << "Expected red stroke at y=20 for " << srcPdf.filename();
        EXPECT_LT(topBar.g, 50) << "Expected red stroke at y=20 for " << srcPdf.filename();
        EXPECT_GT(center.g, 200) << "Stroke shifted or scaled toward center for " << srcPdf.filename();
    }
}

TEST(PdfExportAndViewTest, qpdfPutsLinksWhereTheyAreOnRotatedPages) {
    TempDir tmp;
    const fs::path basePdf = tmp.path("base.pdf");
    createSimpleTextPdf(basePdf, {"Base"}, 300.0, 400.0);

    for (int angle: {90, 180, 270}) {
        const fs::path rotatedPdf = tmp.path("rotated" + std::to_string(angle) + ".pdf");
        {
            QPDF q;
            q.processFile(basePdf.string().c_str());
            auto pages = QPDFPageDocumentHelper(q).getAllPages();
            pages[0].getObjectHandle().replaceKey("/Rotate", QPDFObjectHandle::newInteger(angle));
            const std::string outName = rotatedPdf.string();  // The writer keeps the pointer
            QPDFWriter w(q, outName.c_str());
            w.write();
        }
        DocumentHandler handler;
        Document doc(&handler);
        ASSERT_TRUE(doc.readPdf(rotatedPdf, /*initPages=*/true, false));
        doc.getPage(0)->getSelectedLayer()->addElement(makeLink(30.0, 60.0, "Link", "https://example.com/"));

        // Cairo writes pages without rotation, so its links show where they have to be
        std::vector<XojPdfRectangle> bounds;
        for (auto backend: {PdfExportBackend::CAIRO, PdfExportBackend::QPDF}) {
            const fs::path outPdf = tmp.path("out.pdf");
            auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, backend);
            ASSERT_TRUE(exporter->createPdf(outPdf, false)) << exporter->getLastError();
            XojPdfDocument exported;
            GError* err = nullptr;
            ASSERT_TRUE(exported.load(outPdf, "", &err)) << (err ? err->message : "");
            const auto links = exported.getPage(0)->getLinks();
            ASSERT_EQ(links.size(), 1U);
            bounds.push_back(links[0].bounds);
        }
        EXPECT_NEAR(bounds[0].x1, 30.0, 5.0);
        EXPECT_NEAR(bounds[0].y1, 60.0, 5.0);
        EXPECT_NEAR(bounds[1].x1, bounds[0].x1, 1.0) << "rotated by " << angle;
        EXPECT_NEAR(bounds[1].y1, bounds[0].y1, 1.0) << "rotated by " << angle;
        EXPECT_NEAR(bounds[1].x2, bounds[0].x2, 1.0) << "rotated by " << angle;
        EXPECT_NEAR(bounds[1].y2, bounds[0].y2, 1.0) << "rotated by " << angle;
    }
}

TEST(PdfExportAndViewTest, qpdfAddsALinkToOneCopyOfAPageOnly) {
    TempDir tmp;
    const fs::path basePdf = tmp.path("base.pdf");
    createSimpleTextPdf(basePdf, {"Base"});
    const fs::path sharedPdf = tmp.path("shared.pdf");
    {
        QPDF q;
        q.processFile(basePdf.string().c_str());
        auto annot = q.makeIndirectObject(
                QPDFObjectHandle::parse("<< /Type /Annot /Subtype /Link /Rect [10 10 50 50] /Border [0 0 0] "
                                        "/A << /S /URI /URI (https://old.example/) >> >>"));
        auto annots = q.makeIndirectObject(QPDFObjectHandle::newArray(std::vector<QPDFObjectHandle>{annot}));
        QPDFPageDocumentHelper(q).getAllPages()[0].getObjectHandle().replaceKey("/Annots", annots);
        const std::string outName = sharedPdf.string();  // The writer keeps the pointer
        QPDFWriter w(q, outName.c_str());
        w.write();
    }

    for (size_t linked: {0U, 1U}) {
        DocumentHandler handler;
        Document doc(&handler);
        ASSERT_TRUE(doc.readPdf(sharedPdf, /*initPages=*/true, false));
        auto copy = std::make_shared<XojPage>(300.0, 400.0);
        copy->setBackgroundPdfPageNr(0);
        doc.addPage(copy);
        doc.getPage(linked)->getSelectedLayer()->addElement(makeLink(30.0, 60.0, "New", "https://new.example/"));

        const fs::path outPdf = tmp.path("out.pdf");
        auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, PdfExportBackend::QPDF);
        ASSERT_TRUE(exporter->createPdf(outPdf, false)) << exporter->getLastError();
        XojPdfDocument exported;
        GError* err = nullptr;
        ASSERT_TRUE(exported.load(outPdf, "", &err)) << (err ? err->message : "");
        ASSERT_EQ(exported.getPageCount(), 2U);
        const std::vector<std::string> old = {"https://old.example/"};
        const std::vector<std::string> both = {"https://old.example/", "https://new.example/"};
        for (size_t p: {0U, 1U}) {
            auto uris = getUris(exported.getPage(p)->getLinks());
            std::sort(uris.begin(), uris.end(), std::greater<>());
            EXPECT_EQ(uris, p == linked ? both : old) << "page " << p << ", link on page " << linked;
        }
    }
}
#endif

TEST(PdfExportAndViewTest, cairoExportHandlesMissingOrOutOfRangePdfPageWithoutCrash) {
    TempDir tmp;
    DocumentHandler handler;
    Document doc(&handler);
    auto page = std::make_shared<XojPage>(300.0, 400.0);
    page->setBackgroundPdfPageNr(5);
    doc.addPage(page);

    for (bool progressive: {false, true}) {
        const fs::path outPdf = tmp.path(progressive ? "missing_prog.pdf" : "missing.pdf");
        auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, PdfExportBackend::CAIRO);
        EXPECT_FALSE(exporter->createPdf(outPdf, progressive));
        EXPECT_FALSE(exporter->getLastError().empty());
    }
}

TEST(PdfExportAndViewTest, aFailedExportKeepsTheOldFile) {
    TempDir tmp;
    const fs::path outPdf = tmp.path("out.pdf");
    std::ofstream(outPdf) << "exported before";

    DocumentHandler handler;
    Document doc(&handler);
    doc.addPage(std::make_shared<XojPage>(300.0, 400.0));
    auto page = std::make_shared<XojPage>(300.0, 400.0);
    page->setBackgroundPdfPageNr(5);
    doc.addPage(page);

    for (bool progressive: {false, true}) {
        auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, PdfExportBackend::CAIRO);
        EXPECT_FALSE(exporter->createPdf(outPdf, progressive));
        EXPECT_EQ(readFile(outPdf), "exported before");
        // Nothing is left behind
        EXPECT_EQ(std::distance(fs::directory_iterator(tmp.dir), fs::directory_iterator{}), 1);
    }

    doc.deletePage(1);
    auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, PdfExportBackend::CAIRO);
    EXPECT_TRUE(exporter->createPdf(outPdf, false)) << exporter->getLastError();
    EXPECT_EQ(readFile(outPdf).substr(0, 5), "%PDF-");
    EXPECT_EQ(std::distance(fs::directory_iterator(tmp.dir), fs::directory_iterator{}), 1);
}

TEST(PdfExportAndViewTest, aPageDeletedDuringAnExportIsStillExported) {
    TempDir tmp;
    const fs::path srcPdf = tmp.path("three.pdf");
    createSimpleTextPdf(srcPdf, {"First", "Second", "Third"});

    DocumentHandler handler;
    auto deleteFirstPage = [](Document& doc) {
        doc.lock();
        doc.deletePage(0);
        doc.unlock();
    };

    for (auto backend: allBackends()) {
        for (bool progressive: {false, true}) {
            Document doc(&handler);
            ASSERT_TRUE(doc.readPdf(srcPdf, /*initPages=*/true, false));
            doc.getPage(2)->getSelectedLayer()->addElement(makeHorizontalStroke(20.0, 180.0, 160.0, 8.0, Colors::red));

            AfterFirstPage listener([&]() { deleteFirstPage(doc); });
            const fs::path outPdf = tmp.path("out.pdf");
            auto exporter = XojPdfExportFactory::createExport(&doc, &listener, backend);
            ASSERT_TRUE(exporter->createPdf(outPdf, progressive)) << exporter->getLastError();
            ASSERT_EQ(doc.getPageCount(), 2U);

            XojPdfDocument exported;
            GError* err = nullptr;
            ASSERT_TRUE(exported.load(outPdf, "", &err)) << (err ? err->message : "");
            ASSERT_EQ(exported.getPageCount(), 3U);
            EXPECT_FALSE(exported.getPage(0)->findText("First").empty());
            EXPECT_FALSE(exported.getPage(1)->findText("Second").empty());
            EXPECT_FALSE(exported.getPage(2)->findText("Third").empty());
        }
    }

    Document doc(&handler);
    for (int i = 0; i < 3; i++) {
        doc.addPage(std::make_shared<XojPage>(300.0, 400.0));
    }
    AfterFirstPage listener([&]() { deleteFirstPage(doc); });
    const PageRangeVector range = {{0, 2}};  // The export keeps a reference to it
    ImageExport images(&doc, tmp.path("page.png"), EXPORT_GRAPHICS_PNG, EXPORT_BACKGROUND_ALL, range);
    images.exportGraphics(&listener);
    EXPECT_EQ(images.getLastErrorMsg(), "");
    EXPECT_TRUE(fs::exists(tmp.path("page-1.png")));
    EXPECT_TRUE(fs::exists(tmp.path("page-2.png")));
    EXPECT_TRUE(fs::exists(tmp.path("page-3.png")));
}

TEST(PdfExportAndViewTest, progressiveExportDoesNotChangeWhichLayersAreVisible) {
    TempDir tmp;
    DocumentHandler handler;
    Document doc(&handler);
    auto page = std::make_shared<TestXojPage>(200.0, 200.0);
    for (int i = 0; i < 3; i++) {
        if (i > 0) {  // A new page has one layer
            page->addLayer(new Layer());
        }
        auto* layer = page->getLayers().back();
        for (int k = 0; k < 2000; k++) {  // The export has to last long enough to look at the layers meanwhile
            layer->addElement(makeHorizontalStroke(20.0, 180.0, 40.0 + 50.0 * i, 8.0, Colors::red));
        }
    }
    page->setLayerVisible(2, false);
    doc.addPage(page);

    std::atomic<bool> done{false};
    std::atomic<int> looks{0};
    std::atomic<bool> changed{false};
    std::thread screen([&]() {
        while (!done) {
            {
                std::shared_lock lock(doc);
                changed = changed || !page->isLayerVisible(1) || page->isLayerVisible(2) || !page->isLayerVisible(3);
            }
            looks++;
            std::this_thread::yield();
        }
    });
    const fs::path outPdf = tmp.path("progressive.pdf");
    auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, PdfExportBackend::CAIRO);
    const bool ok = exporter->createPdf(outPdf, true);
    done = true;
    screen.join();
    ASSERT_TRUE(ok) << exporter->getLastError();
    EXPECT_GT(looks, 0);
    EXPECT_FALSE(changed);

    // One page for each layer, with that layer and the ones below it
    XojPdfDocument exported;
    GError* err = nullptr;
    ASSERT_TRUE(exported.load(outPdf, "", &err)) << (err ? err->message : "");
    ASSERT_EQ(exported.getPageCount(), 3U);
    for (int p = 0; p < 3; p++) {
        cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 200);
        cairo_t* cr = cairo_create(surf);
        exported.getPage(static_cast<size_t>(p))->render(cr);
        cairo_destroy(cr);
        for (int i = 0; i < 3; i++) {
            EXPECT_EQ(pixelAt(surf, 100, 40 + 50 * i).g < 50, i <= p) << "layer " << i + 1 << " on page " << p + 1;
        }
        cairo_surface_destroy(surf);
    }
}

TEST(PdfExportAndViewTest, linksWithSpecialCharactersAndOnPdfPagesExportInBothBackends) {
    TempDir tmp;
    const fs::path srcPdf = tmp.path("linksrc.pdf");
    createSimpleTextPdf(srcPdf, {"Page with links"});

    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(srcPdf, /*initPages=*/true, false));
    ASSERT_EQ(doc.getPageCount(), 1U);

    const std::string quoteUrl = "https://en.wikipedia.org/wiki/Bayes'_theorem";
    const std::string slashUrl = "https://example.com/trailing\\";
    const std::string injectUrl = "https://safe.example/' uri='https://evil.example";
    const std::string accentUrl = "https://it.wikipedia.org/wiki/Citt\xC3\xA0";
    const std::string parenthesisUrl = "https://example.com/a)b(";

    auto* layer = doc.getPage(0)->getSelectedLayer();
    layer->addElement(makeLink(20.0, 40.0, "Bayes", quoteUrl));
    layer->addElement(makeLink(20.0, 100.0, "Slash", slashUrl));
    layer->addElement(makeLink(20.0, 160.0, "Inject", injectUrl));
    layer->addElement(makeLink(20.0, 220.0, "Accent", accentUrl));
    layer->addElement(makeLink(20.0, 280.0, "Parenthesis", parenthesisUrl));

    std::vector<PdfExportBackend> backends = {PdfExportBackend::CAIRO};
#ifdef ENABLE_QPDF
    backends.push_back(PdfExportBackend::QPDF);
#endif

    for (auto backend: backends) {
        const fs::path outPdf = tmp.path(backend == PdfExportBackend::CAIRO ? "links_cairo.pdf" : "links_qpdf.pdf");
        auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, backend);
        ASSERT_TRUE(exporter->createPdf(outPdf, false)) << exporter->getLastError();

        XojPdfDocument exported;
        GError* err = nullptr;
        ASSERT_TRUE(exported.load(outPdf, "", &err)) << (err ? err->message : "");
        ASSERT_EQ(exported.getPageCount(), 1U);
        const auto links = exported.getPage(0)->getLinks();

        const auto uris = getUris(links);
        EXPECT_NE(std::find(uris.begin(), uris.end(), quoteUrl), uris.end());
        EXPECT_NE(std::find(uris.begin(), uris.end(), "https://example.com/trailing%5C"), uris.end());
        EXPECT_NE(std::find(uris.begin(), uris.end(), "https://example.com/a%29b%28"), uris.end());
        EXPECT_NE(std::find(uris.begin(), uris.end(), injectUrl), uris.end());
        EXPECT_NE(std::find(uris.begin(), uris.end(), "https://it.wikipedia.org/wiki/Citt%C3%A0"), uris.end());
        EXPECT_EQ(std::find(uris.begin(), uris.end(), "https://evil.example"), uris.end());
    }
}

TEST(PdfExportAndViewTest, rotatedLandscapeMatrixDrawsFilledHighlighterAndErasableAndPdfBg) {
    // Match PrintHandler::drawPage rotation for a landscape 200x100 page painted onto a 100x200 portrait surface.
    constexpr int pageW = 200;
    constexpr int pageH = 100;

    auto countYellow = [](cairo_surface_t* surf) {
        cairo_surface_flush(surf);
        const int w = cairo_image_surface_get_width(surf);
        const int h = cairo_image_surface_get_height(surf);
        int count = 0;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const auto px = pixelAt(surf, x, y);
                if (px.r > 200 && px.g > 200 && px.b < 180) {
                    ++count;
                }
            }
        }
        return count;
    };

    // StrokeView filled highlighter
    {
        auto stroke = makeHorizontalStroke(20.0, 180.0, 50.0, 20.0, Colors::yellow, 128, StrokeTool::HIGHLIGHTER);
        cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pageH, pageW);
        cairo_t* cr = cairo_create(surf);
        cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
        cairo_paint(cr);
        cairo_rotate(cr, M_PI_2);
        cairo_translate(cr, 0, -pageH);

        xoj::view::StrokeView view(stroke.get());
        view.draw(xoj::view::Context::createDefault(cr));
        cairo_destroy(cr);

        EXPECT_GT(countYellow(surf), 1500);
        cairo_surface_destroy(surf);
    }

    // ErasableStrokeView::paintFilledHighlighter with rotated matrix
    {
        auto stroke = makeHorizontalStroke(20.0, 180.0, 50.0, 20.0, Colors::yellow, 128, StrokeTool::HIGHLIGHTER);
        ErasableStroke erasable(*stroke);
        Range dirty;
        erasable.beginErasure(IntersectionParametersContainer{}, dirty);
        cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pageH, pageW);
        cairo_t* cr = cairo_create(surf);
        cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
        cairo_paint(cr);
        cairo_rotate(cr, M_PI_2);
        cairo_translate(cr, 0, -pageH);

        xoj::view::ErasableStrokeView view(erasable);
        view.paintFilledHighlighter(cr, CAIRO_OPERATOR_MULTIPLY);
        cairo_destroy(cr);

        EXPECT_GT(countYellow(surf), 1500);
        cairo_surface_destroy(surf);
    }

    // PdfBackgroundView with rotated matrix
    {
        TempDir tmp;
        const fs::path pdfPath = tmp.path("land.pdf");
        createSimpleTextPdf(pdfPath, {"Rotated PDF"}, pageW, pageH);

        XojPdfDocument pdfDoc;
        GError* err = nullptr;
        ASSERT_TRUE(pdfDoc.load(pdfPath, "", &err)) << (err ? err->message : "");
        PdfCache cache(pdfDoc, nullptr);

        cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pageH, pageW);
        cairo_t* cr = cairo_create(surf);
        cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
        cairo_paint(cr);
        cairo_rotate(cr, M_PI_2);
        cairo_translate(cr, 0, -pageH);

        xoj::view::PdfBackgroundView bgView(pageW, pageH, 0, &cache);
        bgView.draw(cr);
        cairo_destroy(cr);

        int darkPixels = 0;
        for (int y = 0; y < pageW; ++y) {
            for (int x = 0; x < pageH; ++x) {
                const auto px = pixelAt(surf, x, y);
                if (px.r < 128 && px.g < 128 && px.b < 128) {
                    ++darkPixels;
                }
            }
        }
        cairo_surface_destroy(surf);
        EXPECT_GT(darkPixels, 20);
    }
}

TEST(PdfExportAndViewTest, hiddenBackgroundOmittedFromImageAndPdfExportsWithoutCheckerboard) {
    TempDir tmp;
    const fs::path srcPdf = tmp.path("secret.pdf");
    createSimpleTextPdf(srcPdf, {"SECRET_BACKGROUND_TEXT"}, 200.0, 200.0);

    DocumentHandler handler;
    Document doc(&handler);
    auto page = std::make_shared<TestXojPage>(200.0, 200.0);
    page->setBackgroundPdfPageNr(0);
    page->setLayerVisible(0, false);
    page->getSelectedLayer()->addElement(makeHorizontalStroke(20.0, 180.0, 160.0, 8.0, Colors::red));
    doc.addPage(page);
    ASSERT_TRUE(doc.readPdf(srcPdf, /*initPages=*/false, false));

    // Canvas flag draws checkerboard; export flag does not.
    {
        auto drawWithFlag = [&](xoj::view::CheckerboardTreatment cb) {
            cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 200);
            cairo_t* cr = cairo_create(surf);
            auto flags = xoj::view::BACKGROUND_SHOW_ALL;
            flags.showCheckerboard = cb;
            DocumentView view;
            view.drawPage(page, cr, true, flags);
            const PixelRGBA corner = pixelAt(surf, 5, 5);
            cairo_destroy(cr);
            cairo_surface_destroy(surf);
            return corner;
        };
        EXPECT_GT(drawWithFlag(xoj::view::SHOW_CHECKERBOARD).a, 0);
        EXPECT_EQ(drawWithFlag(xoj::view::HIDE_CHECKERBOARD).a, 0);
    }

    // PNG export with EXPORT_BACKGROUND_ALL must stay transparent where there are no strokes.
    {
        const fs::path pngPath = tmp.path("hidden.png");
        PageRangeVector range = {{0, 0}};
        ImageExport imgExp(&doc, pngPath, EXPORT_GRAPHICS_PNG, EXPORT_BACKGROUND_ALL, range);
        DummyProgressListener progress;
        imgExp.exportGraphics(&progress);
        ASSERT_TRUE(imgExp.getLastErrorMsg().empty()) << imgExp.getLastErrorMsg();

        cairo_surface_t* loaded = cairo_image_surface_create_from_png(pngPath.string().c_str());
        ASSERT_EQ(cairo_surface_status(loaded), CAIRO_STATUS_SUCCESS);
        EXPECT_EQ(pixelAt(loaded, 5, 5).a, 0);
        cairo_surface_destroy(loaded);
    }

    // PDF exports (Cairo and QPDF) must omit both the checkerboard and the hidden PDF text.
    std::vector<PdfExportBackend> backends = {PdfExportBackend::CAIRO};
#ifdef ENABLE_QPDF
    backends.push_back(PdfExportBackend::QPDF);
#endif
    for (auto backend: backends) {
        const fs::path outPdf = tmp.path(backend == PdfExportBackend::CAIRO ? "hidden_cairo.pdf" : "hidden_qpdf.pdf");
        auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, backend);
        ASSERT_TRUE(exporter->createPdf(outPdf, false)) << exporter->getLastError();

        XojPdfDocument exported;
        GError* err = nullptr;
        ASSERT_TRUE(exported.load(outPdf, "", &err)) << (err ? err->message : "");
        ASSERT_EQ(exported.getPageCount(), 1U);
        auto pg = exported.getPage(0);
        EXPECT_TRUE(pg->findText("SECRET_BACKGROUND_TEXT").empty());

        cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 200);
        cairo_t* cr = cairo_create(surf);
        pg->render(cr);
        cairo_destroy(cr);

        const PixelRGBA corner = pixelAt(surf, 5, 5);
        const PixelRGBA strokePx = pixelAt(surf, 100, 160);
        cairo_surface_destroy(surf);

        EXPECT_EQ(corner.r, 255);
        EXPECT_EQ(corner.g, 255);
        EXPECT_EQ(corner.b, 255);
        EXPECT_GT(strokePx.r, 200);
        EXPECT_LT(strokePx.g, 50);
    }
}

TEST(PdfExportAndViewTest, popplerAreaSelectionCopiesInAllDragDirections) {
    TempDir tmp;
    const fs::path pdfPath = tmp.path("textsel.pdf");
    createSimpleTextPdf(pdfPath, {"Hello World"});

    XojPdfDocument pdfDoc;
    GError* err = nullptr;
    ASSERT_TRUE(pdfDoc.load(pdfPath, "", &err)) << (err ? err->message : "");
    auto page = pdfDoc.getPage(0);
    ASSERT_NE(page, nullptr);

    const XojPdfRectangle rects[] = {
            {20.0, 50.0, 250.0, 110.0},  // top-left to bottom-right
            {250.0, 110.0, 20.0, 50.0},  // bottom-right to top-left
            {250.0, 50.0, 20.0, 110.0},  // top-right to bottom-left
            {20.0, 110.0, 250.0, 50.0},  // bottom-left to top-right
    };

    const std::string expected = page->selectText(rects[0], XojPdfPageSelectionStyle::Area);
    EXPECT_NE(expected.find("Hello World"), std::string::npos);

    for (const auto& r: rects) {
        EXPECT_EQ(page->selectText(r, XojPdfPageSelectionStyle::Area), expected);
        auto sel = page->selectTextLines(r, XojPdfPageSelectionStyle::Area);
        EXPECT_FALSE(sel.rects.empty());
    }
}

TEST(PdfExportAndViewTest, cairoExportPreservesOutlineHierarchyAfterDeletingPage) {
    TempDir tmp;
    const fs::path srcPdf = tmp.path("outlined.pdf");
    createOutlinedPdf(srcPdf);

    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(srcPdf, /*initPages=*/true, false));
    ASSERT_EQ(doc.getPageCount(), 4U);

    // Delete page 2 ("Two" / "Sub2").
    doc.deletePage(1);
    ASSERT_EQ(doc.getPageCount(), 3U);

    const fs::path outPdf = tmp.path("outlined_cairo.pdf");
    auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, PdfExportBackend::CAIRO);
    ASSERT_TRUE(exporter->createPdf(outPdf, false)) << exporter->getLastError();

    XojPdfDocument exported;
    GError* err = nullptr;
    ASSERT_TRUE(exported.load(outPdf, "", &err)) << (err ? err->message : "");
    std::unique_ptr<XojPdfBookmarkIterator> iter(exported.getContentsIter());
    ASSERT_NE(iter, nullptr);
    EXPECT_EQ(dumpOutline(iter.get()), "One(Sub1) Three(Sub3) Four(Sub4)");
}

#ifdef ENABLE_QPDF
TEST(PdfExportAndViewTest, qpdfRebuildsPageLabelsAndWritesCleanModDate) {
    TempDir tmp;
    const fs::path rawPdf = tmp.path("labels_raw.pdf");
    createSimpleTextPdf(rawPdf, {"P1", "P2", "P3", "P4"});

    const fs::path labeledPdf = tmp.path("labels.pdf");
    {
        QPDF q;
        q.processFile(rawPdf.string().c_str());
        std::vector<QPDFObjectHandle> nums;
        nums.push_back(QPDFObjectHandle::newInteger(0));
        nums.push_back(QPDFObjectHandle::parse("<< /S /r >>"));
        nums.push_back(QPDFObjectHandle::newInteger(2));
        nums.push_back(QPDFObjectHandle::parse("<< /S /D >>"));
        QPDFObjectHandle pl = QPDFObjectHandle::newDictionary();
        pl.replaceKey("/Nums", QPDFObjectHandle::newArray(nums));
        q.getRoot().replaceKey("/PageLabels", q.makeIndirectObject(pl));
        const std::string outName = labeledPdf.string();  // The writer keeps the pointer
        QPDFWriter w(q, outName.c_str());
        w.write();
    }

    // Delete page 1 ("ii"): remaining labels should be i, 1, 2.
    {
        DocumentHandler handler;
        Document doc(&handler);
        ASSERT_TRUE(doc.readPdf(labeledPdf, /*initPages=*/true, false));
        doc.deletePage(1);

        const fs::path outPdf = tmp.path("labels_del.pdf");
        auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, PdfExportBackend::QPDF);
        ASSERT_TRUE(exporter->createPdf(outPdf, false)) << exporter->getLastError();

        XojPdfDocument exported;
        GError* err = nullptr;
        ASSERT_TRUE(exported.load(outPdf, "", &err)) << (err ? err->message : "");
        ASSERT_EQ(exported.getPageCount(), 3U);
        EXPECT_EQ(exported.getPage(0)->getPageLabel(), "i");
        EXPECT_EQ(exported.getPage(1)->getPageLabel(), "1");
        EXPECT_EQ(exported.getPage(2)->getPageLabel(), "2");

        // Also check /ModDate has no trailing NUL bytes (PDFV-10).
        QPDF q;
        q.processFile(outPdf.string().c_str());
        auto info = q.getTrailer().getKey("/Info");
        ASSERT_TRUE(info.isDictionary());
        ASSERT_TRUE(info.hasKey("/ModDate"));
        const std::string modDate = info.getKey("/ModDate").getStringValue();
        EXPECT_EQ(modDate.find('\0'), std::string::npos);
        EXPECT_EQ(modDate.size(), 17U);
        EXPECT_EQ(modDate.substr(0, 2), "D:");
        EXPECT_EQ(modDate.back(), 'Z');
    }

    // Insert a plain page after "ii" and one at the start: labels should be "", "i", "ii", "", "1", "2".
    {
        DocumentHandler handler;
        Document doc(&handler);
        ASSERT_TRUE(doc.readPdf(labeledPdf, /*initPages=*/true, false));
        doc.insertPage(std::make_shared<XojPage>(300.0, 400.0), 2);
        doc.insertPage(std::make_shared<XojPage>(300.0, 400.0), 0);

        const fs::path outPdf = tmp.path("labels_ins.pdf");
        auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, PdfExportBackend::QPDF);
        ASSERT_TRUE(exporter->createPdf(outPdf, false)) << exporter->getLastError();

        XojPdfDocument exported;
        GError* err = nullptr;
        ASSERT_TRUE(exported.load(outPdf, "", &err)) << (err ? err->message : "");
        ASSERT_EQ(exported.getPageCount(), 6U);
        EXPECT_EQ(exported.getPage(0)->getPageLabel(), "");
        EXPECT_EQ(exported.getPage(1)->getPageLabel(), "i");
        EXPECT_EQ(exported.getPage(2)->getPageLabel(), "ii");
        EXPECT_EQ(exported.getPage(3)->getPageLabel(), "");
        EXPECT_EQ(exported.getPage(4)->getPageLabel(), "1");
        EXPECT_EQ(exported.getPage(5)->getPageLabel(), "2");
    }
}
#endif

TEST(PdfExportAndViewTest, renderMissingPdfPageFillsTextAndClearsPath) {
    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 400, 300);
    cairo_t* cr = cairo_create(surf);

    PdfCache::renderMissingPdfPage(cr, 400.0, 300.0);
    EXPECT_FALSE(cairo_has_current_point(cr));

    int paintedPixels = 0;
    for (int y = 0; y < 300; ++y) {
        for (int x = 0; x < 400; ++x) {
            if (pixelAt(surf, x, y).a > 0) {
                ++paintedPixels;
            }
        }
    }
    EXPECT_GT(paintedPixels, 50);

    cairo_destroy(cr);
    cairo_surface_destroy(surf);
}

TEST(PdfExportAndViewTest, exportSucceedsAfterRemovePdfBackgroundWithZipPdfAndDeletedExternalPdf) {
    TempDir tmp;

    // Case A: Remove PDF Background leaves stale pdfFilepath on Document.
    {
        DocumentHandler handler;
        Document doc(&handler);
        auto page = std::make_shared<XojPage>(300.0, 400.0);
        page->setBackgroundType(PageType(PageTypeFormat::Plain));
        doc.addPage(page);
        doc.setPdfAttributes(tmp.path("does_not_exist.pdf"), false);

        const fs::path outPdf = tmp.path("removed_bg.pdf");
        auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, PdfExportBackend::DEFAULT);
        ASSERT_TRUE(exporter->createPdf(outPdf, false)) << exporter->getLastError();
        EXPECT_TRUE(fs::exists(outPdf));
    }

    // Case B: Packaged zip .xopp with embedded PDF attachment.
    {
        const fs::path zipXopp = GET_TESTFILE(u8"packaged_xopp/pdfBackground/new.xopp");
        auto doc = LoadHandler{}.loadDocument(zipXopp);
        ASSERT_NE(doc, nullptr);
        ASSERT_TRUE(doc->getPdfDocument().getMemoryData().has_value());

        const fs::path outPdf = tmp.path("zip_embedded.pdf");
        auto exporter = XojPdfExportFactory::createExport(doc.get(), nullptr, PdfExportBackend::DEFAULT);
        ASSERT_TRUE(exporter->createPdf(outPdf, false)) << exporter->getLastError();

        XojPdfDocument exported;
        GError* err = nullptr;
        ASSERT_TRUE(exported.load(outPdf, "", &err)) << (err ? err->message : "");
        EXPECT_EQ(exported.getPageCount(), doc->getPageCount());
    }

#ifndef _WIN32  // Windows does not remove a file that is open
    // Case C: External PDF deleted after being opened.
    {
        const fs::path extPdf = tmp.path("ephemeral.pdf");
        createSimpleTextPdf(extPdf, {"Still in poppler"});

        DocumentHandler handler;
        Document doc(&handler);
        ASSERT_TRUE(doc.readPdf(extPdf, /*initPages=*/true, false));
        fs::remove(extPdf);

        const fs::path outPdf = tmp.path("deleted_ext.pdf");
        auto exporter = XojPdfExportFactory::createExport(&doc, nullptr, PdfExportBackend::DEFAULT);
        ASSERT_TRUE(exporter->createPdf(outPdf, false)) << exporter->getLastError();

        XojPdfDocument exported;
        GError* err = nullptr;
        ASSERT_TRUE(exported.load(outPdf, "", &err)) << (err ? err->message : "");
        EXPECT_EQ(exported.getPageCount(), 1U);
    }
#endif
}
