/*
 * MoreXournal
 *
 * Tests of saving documents: damaged images
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>

#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/Matrix.h"
#include "util/OutputStream.h"
#include "util/PathUtil.h"

#include "filesystem.h"

namespace {
class SaveHandlerTest: public ::testing::Test {
protected:
    void SetUp() override {
        dir = Util::getTmpDirSubfolder() / ("save-handler-" + std::to_string(g_random_int()));
        fs::create_directories(dir);
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    /// Like Control does it. Returns the error message.
    static std::string save(Document& doc, const fs::path& path) {
        SaveHandler handler;
        handler.prepareSave(&doc, path);
        handler.saveTo(path);
        if (handler.getErrorMessage().empty()) {
            handler.updateDocumentInfo(&doc);
            doc.setFilepath(path);
        }
        return handler.getErrorMessage();
    }

    fs::path dir;
    DocumentHandler documentHandler;
};

ElementPtr makeStroke(double x) {
    auto s = std::make_unique<Stroke>();
    s->addPoint(Point(x, 10));
    s->addPoint(Point(x, 20));
    return s;
}
}  // namespace

TEST_F(SaveHandlerTest, damagedImageDoesNotStopSavingAndIsKept) {
    const std::string data = "\x89PNG\r\n\x1a\n this is not an image";
    Document doc(&documentHandler);
    auto page = std::make_shared<XojPage>(200, 200);
    auto image = std::make_unique<Image>();
    image->setImage(std::string(data));
    image->setTransformation(xoj::util::Matrix::TRANSLATION(30, 40));
    page->getSelectedLayer()->addElement(std::move(image));
    page->getSelectedLayer()->addElement(std::make_unique<Image>());  // without any data
    page->getSelectedLayer()->addElement(makeStroke(50));
    doc.addPage(page);

    const auto target = dir / "notes.xopp";
    EXPECT_EQ(save(doc, target), "");
    auto loaded = LoadHandler{}.loadDocument(target);
    const auto elements = loaded->getPage(0)->getSelectedLayer()->getElementsView();
    ASSERT_EQ(elements.size(), 2U);
    ASSERT_EQ(elements[0]->getType(), ELEMENT_IMAGE);
    EXPECT_EQ(static_cast<const Image*>(elements[0])->getBinaryData(), data);
    EXPECT_EQ(elements[1]->getType(), ELEMENT_STROKE);

    XojExportHandler exporter;
    exporter.prepareSave(&doc, dir / "notes.xoj");
    exporter.saveTo(dir / "notes.xoj");
    EXPECT_EQ(exporter.getErrorMessage(), "");
}
