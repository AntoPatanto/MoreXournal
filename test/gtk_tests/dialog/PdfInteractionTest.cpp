#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>

#include <cairo-pdf.h>
#include <cairo.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/ToolEnums.h"
#include "control/jobs/XournalScheduler.h"
#include "control/tools/PdfElemSelection.h"
#include "gui/GladeSearchpath.h"
#include "gui/LinkPopover.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/PositionInputData.h"
#include "model/Document.h"
#include "model/Link.h"
#include "model/Point.h"
#include "model/XojPage.h"
#include "util/Matrix.h"
#include "util/PathUtil.h"
#include "util/StringUtils.h"
#include "util/Util.h"

#include "GtkTest.h"
#include "config-test.h"
#include "filesystem.h"

namespace {

struct GtkWarningCounter {
    int markupErrors = 0;
    guint handlerId = 0;

    GtkWarningCounter() {
        handlerId = g_log_set_handler(
                "Gtk", G_LOG_LEVEL_WARNING,
                +[](const gchar* /*domain*/, GLogLevelFlags /*level*/, const gchar* message, gpointer data) {
                    auto* self = static_cast<GtkWarningCounter*>(data);
                    if (message && std::string(message).find("Failed to set text") != std::string::npos) {
                        self->markupErrors++;
                    }
                },
                this);
    }

    ~GtkWarningCounter() {
        if (handlerId != 0) {
            g_log_remove_handler("Gtk", handlerId);
        }
    }
};

fs::path createPdfWithAmpersandLink(const std::string& uri) {
    static std::atomic<size_t> seq{0};
    fs::path dir = fs::temp_directory_path() / ("morexournal-gtk-pdf-test_" + std::to_string(Util::getPid()) + "_" +
                                                std::to_string(seq.fetch_add(1, std::memory_order_relaxed)));
    fs::create_directories(dir);
    fs::path file = dir / "link.pdf";

    cairo_surface_t* surf = cairo_pdf_surface_create(char_cast(file.u8string().c_str()), 300.0, 300.0);
    cairo_t* cr = cairo_create(surf);
    cairo_set_source_rgb(cr, 0.0, 0.0, 1.0);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 20.0);

    std::string attrs = "uri='" + uri + "'";
    cairo_tag_begin(cr, CAIRO_TAG_LINK, attrs.c_str());
    cairo_move_to(cr, 20.0, 60.0);
    cairo_show_text(cr, "Click me");
    cairo_tag_end(cr, CAIRO_TAG_LINK);
    cairo_show_page(cr);

    cairo_destroy(cr);
    cairo_surface_finish(surf);
    cairo_surface_destroy(surf);
    return file;
}

PositionInputData makePos(double x, double y) {
    PositionInputData pos{};
    pos.x = x;
    pos.y = y;
    pos.pressure = Point::NO_PRESSURE;
    return pos;
}

class PdfInteractionTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        GladeSearchpath gladeSearchPath;
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
        gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        Control control(G_APPLICATION(app), &gladeSearchPath);
        MainWindow window(&gladeSearchPath, &control, app);
        control.initWindow(&window, true);
        window.populate(&gladeSearchPath);

        // 1. PDFV-11: PDF text tool must not crash when the page references a missing PDF background.
        {
            Document* doc = control.getDocument();
            doc->lock();
            auto page = std::make_shared<XojPage>(300.0, 400.0);
            page->setBackgroundPdfPageNr(0);
            doc->addPage(page);
            doc->unlock();
            control.fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);

            control.selectTool(TOOL_SELECT_PDF_TEXT_LINEAR);
            PdfElemSelection directSel(10.0, 10.0, &control);
            EXPECT_FALSE(directSel.finalizeSelection(XojPdfPageSelectionStyle::Linear));
            EXPECT_FALSE(directSel.finalizeSelectionAndRepaint(XojPdfPageSelectionStyle::Area));

            XojPageView* pageView = window.getXournal()->getViewFor(0);
            ASSERT_NE(pageView, nullptr);
            pageView->onButtonPressEvent(makePos(20.0, 20.0));
            pageView->onButtonReleaseEvent(makePos(80.0, 40.0));
        }

        // 2. PDFV-12: XojPageView::paintPage without buffer fills "Loading..." and clears the Cairo path.
        {
            XojPageView* pageView = window.getXournal()->getViewFor(0);
            ASSERT_NE(pageView, nullptr);
            pageView->deleteViewBuffer();
            cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 400, 400);
            cairo_t* cr = cairo_create(surf);
            pageView->paintPage(cr, nullptr);
            EXPECT_FALSE(cairo_has_current_point(cr));

            cairo_surface_flush(surf);
            const int stride = cairo_image_surface_get_stride(surf);
            const unsigned char* data = cairo_image_surface_get_data(surf);
            int greyPixels = 0;
            for (int y = 0; y < 400; ++y) {
                for (int x = 0; x < 400; ++x) {
                    const uint32_t px = *reinterpret_cast<const uint32_t*>(data + y * stride + x * 4);
                    const uint8_t r = (px >> 16) & 0xff;
                    const uint8_t g = (px >> 8) & 0xff;
                    const uint8_t b = px & 0xff;
                    if (r < 200 && g < 200 && b < 200 && r > 50) {
                        ++greyPixels;
                    }
                }
            }
            EXPECT_GT(greyPixels, 20);
            cairo_destroy(cr);
            cairo_surface_destroy(surf);
        }

        // 3. CHROME-8 / PDFV-15: LinkPopover escapes '&' and '"' instead of keeping the previous URL.
        {
            GtkWarningCounter warnings;
            LinkPopover popover(window.getXournal(), true);

            Link first;
            first.setText("First");
            first.setUrl("https://first.example/");
            first.setTransformation(xoj::util::Matrix::TRANSLATION(10, 10));
            popover.linkTo(&first);
            ASSERT_NE(popover.getLabel(), nullptr);
            EXPECT_NE(std::string(gtk_label_get_text(popover.getLabel())).find("https://first.example/"),
                      std::string::npos);

            Link second;
            second.setText("Second");
            second.setUrl("https://second.example/?a=1&b=2&q=\"x\"");
            second.setTransformation(xoj::util::Matrix::TRANSLATION(10, 40));
            popover.linkTo(&second);
            const std::string labelText = gtk_label_get_text(popover.getLabel());
            EXPECT_NE(labelText.find("https://second.example/?a=1&b=2&q=\"x\""), std::string::npos);
            EXPECT_EQ(labelText.find("https://first.example/"), std::string::npos);
            EXPECT_EQ(warnings.markupErrors, 0);
        }

        // 4. MAIN-1: PDF link popover escapes '&' in href without Pango markup warnings.
        {
            const std::string ampUri = "https://example.com/page?a=1&b=2";
            const fs::path pdfFile = createPdfWithAmpersandLink(ampUri);

            Document* doc = control.getDocument();
            ASSERT_TRUE(doc->readPdf(pdfFile, /*initPages=*/true, false));
            control.fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);
            control.selectTool(TOOL_SELECT_PDF_TEXT_LINEAR);

            XojPageView* pageView = window.getXournal()->getViewFor(0);
            ASSERT_NE(pageView, nullptr);
            const double zoom = window.getXournal()->getZoom();

            auto pdfPage = doc->getPdfPage(0);
            ASSERT_NE(pdfPage, nullptr);
            auto links = pdfPage->getLinks();
            ASSERT_FALSE(links.empty());
            const auto& r = links[0].bounds;

            GtkWarningCounter warnings;
            pageView->onButtonReleaseEvent(makePos((r.x1 + r.x2) * 0.5 * zoom, (r.y1 + r.y2) * 0.5 * zoom));
            EXPECT_EQ(warnings.markupErrors, 0);

            std::error_code ec;
            fs::remove_all(pdfFile.parent_path(), ec);
        }

        // Drain queued scheduler/GTK callbacks (such as async ClipboardHandler requests) before Control is destroyed.
        control.getScheduler()->stop();
        while (gtk_events_pending()) {
            gtk_main_iteration();
        }
    }
};

TEST_F(PdfInteractionTest, missingPdfAndLinkPopoversAndLoadingText) {}

}  // namespace
