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

#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>

#include "control/ExportHelper.h"
#include "control/jobs/ExportParameters.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/PathUtil.h"

#include "config-features.h"  // for ENABLE_QPDF
#include "filesystem.h"

namespace {

auto readFile(const fs::path& path) -> std::string {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

class ExportTest: public ::testing::Test {
protected:
    void SetUp() override {
        gchar* d = g_dir_make_tmp("xournalpp-test-units_ExportTest_XXXXXX", nullptr);
        ASSERT_NE(d, nullptr);
        dir = Util::fromGFilename(d);
        g_free(d);
    }
    void TearDown() override {
        doc.resetPdf();  // Windows does not remove a file that is open
        fs::remove_all(dir);
    }

    static void annotate(const PageRef& page) {
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(2);
        stroke->addPoint(Point(20, 20));
        stroke->addPoint(Point(80, 80));
        page->getSelectedLayer()->addElement(std::move(stroke));
    }

    fs::path dir;
    DocumentHandler handler;
    Document doc{&handler};
};

/// Two pages, with a link from the first one to the second one. The second one has a content of ~100 kB which can't be
/// compressed well.
auto makePdfWithLink() -> std::string {
    std::string secret = "% ";
    unsigned int seed = 1;
    for (int i = 0; i < 100000; i++) {
        seed = seed * 1103515245U + 12345U;
        secret += static_cast<char>('!' + (seed >> 16U) % 90U);
    }
    secret += "\n";

    const std::vector<std::string> objects = {
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] /Resources << >> /Contents 5 0 R /Annots [<< /Type "
            "/Annot /Subtype /Link /Rect [10 10 50 50] /Dest [4 0 R /Fit] >>] >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] /Resources << >> /Contents 6 0 R >>",
            "<< /Length 17 >>\nstream\n10 10 50 50 re f\n\nendstream",
            "<< /Length " + std::to_string(secret.size()) + " >>\nstream\n" + secret + "\nendstream",
    };
    std::string pdf = "%PDF-1.5\n";
    std::vector<size_t> offsets;
    for (size_t i = 0; i < objects.size(); i++) {
        offsets.push_back(pdf.size());
        pdf += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const size_t xref = pdf.size();
    pdf += "xref\n0 " + std::to_string(objects.size() + 1) + "\n0000000000 65535 f \n";
    for (size_t offset: offsets) {
        const auto digits = std::to_string(offset);
        pdf += std::string(10 - digits.size(), '0') + digits + " 00000 n \n";
    }
    pdf += "trailer\n<< /Size " + std::to_string(objects.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
           std::to_string(xref) + "\n%%EOF\n";
    return pdf;
}

}  // namespace

TEST_F(ExportTest, theCaseOfTheImageExtensionDoesNotMatter) {
    doc.addPage(std::make_shared<XojPage>(100, 100));
    annotate(doc.getPage(0));

    for (const char* name: {"a.svg", "b.SVG", "c.Svg"}) {
        ExportHelper::exportImg(&doc, dir / name, nullptr, nullptr, -1, -1, -1, EXPORT_BACKGROUND_ALL);
        EXPECT_NE(readFile(dir / name).find("<svg"), std::string::npos) << name;
    }
    for (const char* name: {"a.png", "b.PNG"}) {
        ExportHelper::exportImg(&doc, dir / name, nullptr, nullptr, -1, -1, -1, EXPORT_BACKGROUND_ALL);
        EXPECT_EQ(readFile(dir / name).substr(1, 3), "PNG") << name;
    }
}

TEST_F(ExportTest, theBackgroundPdfIsNotOverwrittenThroughALink) {
    const fs::path background = dir / "background.pdf";
    const std::string content = makePdfWithLink();
    std::ofstream(background, std::ios::binary) << content;
    ASSERT_TRUE(doc.readPdf(background, /*initPages*/ true, /*attachToDocument*/ false));
    annotate(doc.getPage(0));

    const fs::path link = dir / "link.pdf";
    fs::create_hard_link(background, link);
    for (const auto& target: {background, link}) {
        EXPECT_THROW(ExportHelper::exportPdf(&doc, target, nullptr, nullptr, EXPORT_BACKGROUND_ALL, false,
                                             PdfExportBackend::CAIRO),
                     std::invalid_argument);
        EXPECT_EQ(readFile(background), content);
    }
}

#ifdef ENABLE_QPDF
TEST_F(ExportTest, aDeletedPdfPageIsNotInTheExportedFile) {
    const fs::path background = dir / "background.pdf";
    std::ofstream(background, std::ios::binary) << makePdfWithLink();
    ASSERT_TRUE(doc.readPdf(background, /*initPages*/ true, /*attachToDocument*/ false));
    ASSERT_EQ(doc.getPageCount(), 2U);
    annotate(doc.getPage(0));

    const fs::path both = dir / "both.pdf";
    ExportHelper::exportPdf(&doc, both, nullptr, nullptr, EXPORT_BACKGROUND_ALL, false, PdfExportBackend::QPDF);
    EXPECT_GT(fs::file_size(both), 50000U);

    doc.deletePage(1);
    const fs::path first = dir / "first.pdf";
    ExportHelper::exportPdf(&doc, first, nullptr, nullptr, EXPORT_BACKGROUND_ALL, false, PdfExportBackend::QPDF);
    EXPECT_LT(fs::file_size(first), 20000U);
}
#endif
