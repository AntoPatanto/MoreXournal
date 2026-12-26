/*
 * MoreXournal
 *
 * Tests of saving documents: attached files, damaged images, selected elements, errors
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <cairo-pdf.h>
#include <cairo.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "control/jobs/ProgressListener.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/BackgroundImage.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/PageType.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/Matrix.h"
#include "util/OutputStream.h"
#include "util/PathUtil.h"
#include "util/StringUtils.h"

#include "config-test.h"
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

    fs::path makePdf(const char* name, int pages) const {
        const auto path = dir / name;
        cairo_surface_t* surface = cairo_pdf_surface_create(char_cast(path.u8string().c_str()), 100, 100);
        cairo_t* cr = cairo_create(surface);
        for (int i = 0; i < pages; ++i) {
            cairo_rectangle(cr, 10, 10, 20, 20);
            cairo_fill(cr);
            cairo_show_page(cr);
        }
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        return path;
    }

    /// Like Control does it. Returns the error message.
    static std::string save(Document& doc, const fs::path& path, const FloatingElements& floating = {}) {
        SaveHandler handler;
        return save(handler, doc, path, floating);
    }
    static std::string save(SaveHandler& handler, Document& doc, const fs::path& path,
                            const FloatingElements& floating = {}) {
        handler.prepareSave(&doc, path, floating);
        handler.saveTo(path);
        handler.updateDocumentInfo(&doc);
        if (handler.getErrorMessage().empty()) {
            doc.setFilepath(path);
            doc.setFileStamp(handler.getSavedStamp());
        }
        return handler.getErrorMessage();
    }

    static std::string read(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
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

TEST_F(SaveHandlerTest, attachedPdfReplacesTheOneOfAnotherDocument) {
    const auto target = dir / "notes.xopp";
    Document first(&documentHandler);
    ASSERT_TRUE(first.readPdf(makePdf("one.pdf", 1), true, true));
    EXPECT_EQ(save(first, target), "");

    // "Save as" over the first document
    Document second(&documentHandler);
    ASSERT_TRUE(second.readPdf(makePdf("three.pdf", 3), true, true));
    EXPECT_EQ(save(second, target), "");
    EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPdfPageCount(), 3U);

    // A copy somewhere else gets its own attachment, also if the original is gone
    const auto copy = dir / "copy.xopp";
    EXPECT_EQ(save(second, copy), "");
    EXPECT_EQ(LoadHandler{}.loadDocument(copy)->getPdfPageCount(), 3U);
}

TEST_F(SaveHandlerTest, attachedPdfIsNotRewrittenBySavingAgain) {
    const auto target = dir / "notes.xopp";
    Document doc(&documentHandler);
    ASSERT_TRUE(doc.readPdf(makePdf("one.pdf", 1), true, true));
    EXPECT_EQ(save(doc, target), "");

    // Another name of the same file: writing the PDF again puts a new file in place of only one of them
    const auto pdf = SaveHandler::getAttachedPdfPath(target);
    const auto link = dir / "link.pdf";
    fs::create_hard_link(pdf, link);
    EXPECT_EQ(save(doc, target), "");
    EXPECT_TRUE(fs::equivalent(pdf, link));

    // Also not after loading it
    auto loaded = LoadHandler{}.loadDocument(target);
    EXPECT_EQ(save(*loaded, target), "");
    EXPECT_TRUE(fs::equivalent(pdf, link));

#ifndef _WIN32  // Windows does not remove a file that is open
    // But a lost one is written again
    fs::remove(pdf);
    EXPECT_EQ(save(doc, target), "");
    EXPECT_TRUE(fs::exists(pdf));
#endif
}

TEST_F(SaveHandlerTest, unreadablePdfFollowsTheDocument) {
    const auto original = dir / "notes.xopp";
    Document doc(&documentHandler);
    ASSERT_TRUE(doc.readPdf(makePdf("one.pdf", 1), true, true));
    EXPECT_EQ(save(doc, original), "");
    // Half synchronized
    const auto pdf = SaveHandler::getAttachedPdfPath(original);
    std::ofstream(pdf, std::ios::binary | std::ios::trunc) << "%PDF-1.4 and no more";
    fs::permissions(pdf, fs::perms::owner_read, fs::perm_options::replace);

    std::vector<std::string> errors;
    auto loaded = LoadHandler(&errors).loadDocument(original);
    ASSERT_FALSE(loaded->getPdfDocument().isLoaded());
    const auto copy = dir / "copy.xopp";
    EXPECT_EQ(save(*loaded, copy), "");
    EXPECT_EQ(read(SaveHandler::getAttachedPdfPath(copy)), "%PDF-1.4 and no more");
    EXPECT_EQ(read(pdf), "%PDF-1.4 and no more");
    EXPECT_EQ(save(*loaded, copy), "");

    // If the file is gone, the notes can still be saved
    fs::permissions(pdf, fs::perms::owner_write, fs::perm_options::add);
    fs::remove(pdf);
    EXPECT_EQ(save(*loaded, dir / "third.xopp"), "");
    EXPECT_FALSE(fs::exists(SaveHandler::getAttachedPdfPath(dir / "third.xopp")));
}

TEST_F(SaveHandlerTest, pagesShareBackgroundImages) {
    const fs::path png = GET_TESTFILE(u8"load/pages.xopp.bg_1.png");
    const auto linked = dir / "linked.png";
    fs::copy_file(png, linked);
    auto load = [](const fs::path& path, bool attach) {
        BackgroundImage img;
        img.loadFile(path, nullptr);
        img.setAttach(attach);
        return img;
    };
    const auto a = load(png, true);
    const auto b = load(png, true);
    const auto c = load(linked, false);
    Document doc(&documentHandler);
    for (const auto& img: {a, b, a, c, c, b}) {
        auto page = std::make_shared<XojPage>(100, 100);
        page->setBackgroundImage(img);
        page->setBackgroundType(PageType(PageTypeFormat::Image));
        doc.addPage(page);
    }

    auto check = [&](Document& d, const fs::path& path) {
        SCOPED_TRACE(path);
        auto image = [&](size_t page) -> const BackgroundImage& { return d.getPage(page)->getBackgroundImage(); };
        EXPECT_EQ(image(0), image(2));
        EXPECT_EQ(image(1), image(5));
        EXPECT_NE(image(0), image(1));
        EXPECT_TRUE(fs::exists(fs::path(path) += ".bg_1.png"));
        EXPECT_TRUE(fs::exists(fs::path(path) += ".bg_2.png"));
        EXPECT_FALSE(fs::exists(fs::path(path) += ".bg_3.png"));
        for (size_t page: {3U, 4U}) {
            EXPECT_TRUE(image(page).getPixbuf());
            EXPECT_FALSE(image(page).isAttached());
            EXPECT_TRUE(fs::equivalent(image(page).getFilepath(), linked));
        }
    };
    const auto first = dir / "first.xopp";
    const auto second = dir / "second.xopp";
    for (const auto& path: {first, first, second}) {
        EXPECT_EQ(save(doc, path), "");
        EXPECT_EQ(doc.getPage(0)->getBackgroundImage().getFilepath(), "bg_1.png");
        EXPECT_EQ(doc.getPage(5)->getBackgroundImage().getFilepath(), "bg_2.png");
        std::vector<std::string> errors;
        auto loaded = LoadHandler(&errors).loadDocument(path);
        EXPECT_TRUE(errors.empty());
        ASSERT_EQ(loaded->getPageCount(), 6U);
        check(*loaded, path);

        const auto again = dir / "again.xopp";
        EXPECT_EQ(save(*loaded, again), "");
        check(*LoadHandler{}.loadDocument(again), again);
    }
}

TEST_F(SaveHandlerTest, attachedPdfWrittenByAnotherWindowIsReplaced) {
    const auto target = dir / "lecture.xopp";
    Document first(&documentHandler);
    ASSERT_TRUE(first.readPdf(makePdf("one.pdf", 1), true, true));
    EXPECT_EQ(save(first, target), "");
    auto loaded = LoadHandler{}.loadDocument(target);

    Document second(&documentHandler);
    ASSERT_TRUE(second.readPdf(makePdf("three.pdf", 3), true, true));
#ifdef _WIN32
    // Windows does not replace the PDF that the first document reads, so the second one gets another file
    EXPECT_EQ(save(second, target), "");
    EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPdfPageCount(), 3U);
    EXPECT_EQ(save(*loaded, target), "");
    EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPdfPageCount(), 1U);
    loaded.reset();
    EXPECT_EQ(save(second, target), "");
    EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPdfPageCount(), 3U);
#else
    EXPECT_EQ(save(second, target), "");
    EXPECT_EQ(save(*loaded, target), "");
    EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPdfPageCount(), 1U);

    EXPECT_EQ(save(second, target), "");
    EXPECT_EQ(save(first, target), "");
    EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPdfPageCount(), 1U);
#endif
}

TEST_F(SaveHandlerTest, pdfChosenWhileSavingIsWrittenByTheNextSave) {
    const auto target = dir / "lecture.xopp";
    Document doc(&documentHandler);
    ASSERT_TRUE(doc.readPdf(makePdf("one.pdf", 1), true, true));

    SaveHandler handler;
    handler.prepareSave(&doc, target);
    handler.saveTo(target);
    EXPECT_EQ(handler.getErrorMessage(), "");
    ASSERT_TRUE(doc.readPdf(makePdf("three.pdf", 3), false, true));
    handler.updateDocumentInfo(&doc);

    EXPECT_EQ(save(doc, target), "");
    EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPdfPageCount(), 3U);
}

TEST_F(SaveHandlerTest, attachedPdfChangedInPlaceDoesNotStopSaving) {
    const auto target = dir / "lecture.xopp";
    Document doc(&documentHandler);
    ASSERT_TRUE(doc.readPdf(makePdf("one.pdf", 1), true, true));
    EXPECT_EQ(save(doc, target), "");
    auto loaded = LoadHandler{}.loadDocument(target);

    // From now on Poppler refuses to save the document it has loaded from this file
    const auto pdf = SaveHandler::getAttachedPdfPath(target);
    const auto content = read(pdf);
    fs::last_write_time(pdf, fs::last_write_time(pdf) + std::chrono::hours(1));
    loaded->addPage(std::make_shared<XojPage>(100, 100));
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(save(*loaded, target), "");
        EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPageCount(), 2U);
        EXPECT_EQ(read(pdf), content);
    }
}

TEST_F(SaveHandlerTest, attachedPdfChangedInPlaceDoesNotStopSavingSomewhereElse) {
    const auto original = dir / "lecture.xopp";
    Document doc(&documentHandler);
    ASSERT_TRUE(doc.readPdf(makePdf("one.pdf", 1), true, true));
    EXPECT_EQ(save(doc, original), "");
    auto loaded = LoadHandler{}.loadDocument(original);
    const auto pdf = SaveHandler::getAttachedPdfPath(original);
    const auto oldPdf = read(pdf);
    const auto backup = dir / "backup.xopp";
    EXPECT_EQ(save(*loaded, backup), "");

    // Written into the same file, unlike a program that replaces it
    std::ofstream(pdf, std::ios::binary | std::ios::trunc) << read(makePdf("three.pdf", 3));
    fs::last_write_time(pdf, fs::last_write_time(pdf) + std::chrono::hours(1));

    // The backup still has the PDF that belongs to the notes
    const auto first = dir / "first.xopp";
    SaveHandler restoring;
    EXPECT_EQ(save(restoring, *loaded, first), "");
    EXPECT_EQ(restoring.getWarningMessage(), "");
    EXPECT_EQ(read(SaveHandler::getAttachedPdfPath(first)), oldPdf);
    EXPECT_EQ(LoadHandler{}.loadDocument(first)->getPageCount(), 1U);

    // Without any copy, the changed PDF is better than none, but the user has to know. Also when it is copied again.
    fs::remove(SaveHandler::getAttachedPdfPath(first));
    fs::remove(SaveHandler::getAttachedPdfPath(backup));
    for (const char* name: {"second.xopp", "third.xopp"}) {
        const auto path = dir / name;
        SaveHandler handler;
        EXPECT_EQ(save(handler, *loaded, path), "");
        EXPECT_NE(handler.getWarningMessage(), "");
        EXPECT_EQ(LoadHandler{}.loadDocument(path)->getPageCount(), 1U);
        EXPECT_EQ(LoadHandler{}.loadDocument(path)->getPdfPageCount(), 3U);

        SaveHandler again;  // To the same file: nothing new to say
        EXPECT_EQ(save(again, *loaded, path), "");
        EXPECT_EQ(again.getWarningMessage(), "");
    }
}

namespace {
/// Fails to replace the attached PDF, like on Windows while another window has it open
class SaveHandlerWithOpenPdf: public SaveHandler {
protected:
    std::optional<xoj::util::FileStamp> commitPdfFile(xoj::util::AtomicFile& file, const fs::path& path) override {
        if (StringUtils::endsWith(char_cast(path.u8string()), ".xopp.bg.pdf")) {
            throw fs::filesystem_error("in use", path, std::make_error_code(std::errc::permission_denied));
        }
        return SaveHandler::commitPdfFile(file, path);
    }
};
}  // namespace

TEST_F(SaveHandlerTest, attachedPdfGetsAnotherNameIfItsFileIsInUse) {
    const auto target = dir / "lecture.xopp";
    Document first(&documentHandler);
    ASSERT_TRUE(first.readPdf(makePdf("one.pdf", 1), true, true));
    EXPECT_EQ(save(first, target), "");
    const auto pdf = SaveHandler::getAttachedPdfPath(target);
    const auto content = read(pdf);

    Document second(&documentHandler);
    ASSERT_TRUE(second.readPdf(makePdf("three.pdf", 3), true, true));
    for (int i = 0; i < 2; ++i) {
        SaveHandlerWithOpenPdf handler;
        EXPECT_EQ(save(handler, second, target), "");
        EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPageCount(), 3U);
        EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPdfPageCount(), 3U);
        EXPECT_EQ(read(pdf), content);
        EXPECT_FALSE(second.isPdfCopyChangedOnDisk(SaveHandler::getAttachedPdfPath(target, &second)));
    }
    const auto other = dir / "lecture.xopp.bg_2.pdf";
    EXPECT_TRUE(fs::exists(other));
    EXPECT_FALSE(fs::exists(dir / "lecture.xopp.bg_3.pdf"));

    // The other window still names its own PDF
    EXPECT_EQ(save(first, target), "");
    EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPdfPageCount(), 1U);

    // After loading the note, its PDF stays where it is
    EXPECT_EQ(save(second, target), "");
    auto loaded = LoadHandler{}.loadDocument(target);
    EXPECT_EQ(save(*loaded, target), "");
    EXPECT_EQ(read(pdf), content);
    EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPdfPageCount(), 3U);

    // A file that is already as it should be is not touched, so it does not matter whether it is in use
    Document third(&documentHandler);
    ASSERT_TRUE(third.readPdf(dir / "one.pdf", true, true));
    SaveHandlerWithOpenPdf handler;
    EXPECT_EQ(save(handler, third, target), "");
    EXPECT_EQ(LoadHandler{}.loadDocument(target)->getPdfPageCount(), 1U);
    EXPECT_FALSE(fs::exists(dir / "lecture.xopp.bg_3.pdf"));

    loaded.reset();  // It reads the file that is about to be deleted, which Windows would refuse
    SaveHandler::removeWithAttachments(target);
    EXPECT_FALSE(fs::exists(other));
}

TEST_F(SaveHandlerTest, remembersThePdfThatWasReplacedBeforeTheSaveFailed) {
    /// Puts a folder in place of the document, once the document has been written to its temporary file
    struct Saboteur: ProgressListener {
        fs::path target;
        void setMaximumState(size_t) override {}
        void setCurrentState(size_t) override {
            if (!fs::is_directory(target)) {
                fs::remove(target);
                fs::create_directories(target / "child");
            }
        }
    };
    const auto target = dir / "lecture.xopp";
    const auto pdf = SaveHandler::getAttachedPdfPath(target);
    Document doc(&documentHandler);
    ASSERT_TRUE(doc.readPdf(makePdf("one.pdf", 1), true, true));
    EXPECT_EQ(save(doc, target), "");
    // As if it was saved some time ago, since stamps that are only seconds apart count as the same
    fs::last_write_time(pdf, fs::file_time_type::clock::now() - std::chrono::hours(1));
    doc.addPdfCopy(pdf, xoj::util::FileStamp::of(pdf));
    fs::remove(pdf);
    std::ofstream(pdf, std::ios::binary) << "changed by a PDF editor";
    ASSERT_TRUE(doc.isPdfCopyChangedOnDisk(pdf));

    Saboteur saboteur;
    saboteur.target = target;
    SaveHandler handler;
    handler.prepareSave(&doc, target);
    handler.saveTo(target, &saboteur);
    EXPECT_NE(handler.getErrorMessage(), "");
    handler.updateDocumentInfo(&doc);
    EXPECT_NE(read(pdf), "changed by a PDF editor");
    EXPECT_FALSE(doc.isPdfCopyChangedOnDisk(pdf));
}

TEST_F(SaveHandlerTest, attachedPdfWithTheSameContentIsLeftAlone) {
    const auto target = dir / "lecture.xopp";
    Document first(&documentHandler);
    ASSERT_TRUE(first.readPdf(makePdf("one.pdf", 1), true, true));
    EXPECT_EQ(save(first, target), "");
    const auto pdf = SaveHandler::getAttachedPdfPath(target);
    const auto link = dir / "link.pdf";
    fs::create_hard_link(pdf, link);

    // Another window that got the same PDF from somewhere else
    Document second(&documentHandler);
    ASSERT_TRUE(second.readPdf(dir / "one.pdf", true, true));
    EXPECT_EQ(save(second, target), "");
    EXPECT_TRUE(fs::equivalent(pdf, link));
    EXPECT_TRUE(second.hasPdfCopyAt(pdf));
}

TEST_F(SaveHandlerTest, removesTemporaryCopiesWithTheirAttachments) {
    const auto keep = dir / "notes.xopp";
    const auto copy = dir / ".notes.autosave.xopp";
    Document doc(&documentHandler);
    ASSERT_TRUE(doc.readPdf(makePdf("one.pdf", 1), true, true));
    EXPECT_EQ(save(doc, keep), "");
    EXPECT_EQ(save(doc, copy), "");
    ASSERT_TRUE(fs::exists(SaveHandler::getAttachedPdfPath(copy)));

    SaveHandler::removeWithAttachments(copy);
    EXPECT_FALSE(fs::exists(copy));
    EXPECT_FALSE(fs::exists(SaveHandler::getAttachedPdfPath(copy)));
    EXPECT_TRUE(fs::exists(keep));
    EXPECT_TRUE(fs::exists(SaveHandler::getAttachedPdfPath(keep)));
}

TEST_F(SaveHandlerTest, failedSaveKeepsTheOldFiles) {
    const auto target = dir / "notes.xopp";
    Document doc(&documentHandler);
    ASSERT_TRUE(doc.readPdf(makePdf("one.pdf", 1), true, true));
    EXPECT_EQ(save(doc, target), "");
    const auto before = read(target);

    // The attachment cannot be written: neither may the document be
    const auto pdf = SaveHandler::getAttachedPdfPath(target);
    fs::remove(pdf);
    fs::create_directories(pdf / "child");
    doc.addPage(std::make_shared<XojPage>(100, 100));
    EXPECT_NE(save(doc, target), "");
    EXPECT_EQ(read(target), before);

    EXPECT_NE(save(doc, dir / "missing" / "notes.xopp"), "");
    for (const auto& entry: fs::directory_iterator(dir)) {
        EXPECT_NE(entry.path().extension(), ".tmp") << entry.path();
    }
}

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

TEST_F(SaveHandlerTest, selectedElementsAreSavedInTheirPlace) {
    Document doc(&documentHandler);
    auto page = std::make_shared<XojPage>(200, 200);
    Layer* layer = page->getSelectedLayer();
    layer->addElement(makeStroke(1));
    layer->addElement(makeStroke(3));
    doc.addPage(page);

    FloatingElements floating{layer, {}};
    floating.elements.emplace_back(makeStroke(2), 1);
    floating.elements.emplace_back(makeStroke(4), 3);

    const auto target = dir / "notes.xopp";
    EXPECT_EQ(save(doc, target, floating), "");
    auto loaded = LoadHandler{}.loadDocument(target);
    const auto elements = loaded->getPage(0)->getSelectedLayer()->getElementsView();
    ASSERT_EQ(elements.size(), 4U);
    for (size_t i = 0; i < 4; ++i) {
        EXPECT_EQ(static_cast<const Stroke*>(elements[i])->getPoint(0).x, static_cast<double>(i + 1));
    }
    // The document itself is untouched
    EXPECT_EQ(layer->getElementsView().size(), 2U);
}

TEST_F(SaveHandlerTest, noticesThatSomebodyElseWroteTheFile) {
    Document doc(&documentHandler);
    doc.addPage(std::make_shared<XojPage>(100, 100));
    EXPECT_FALSE(doc.isFileChangedOnDisk());

    const auto target = dir / "notes.xopp";
    EXPECT_EQ(save(doc, target), "");
    EXPECT_FALSE(doc.isFileChangedOnDisk());
    EXPECT_EQ(save(doc, target), "");
    EXPECT_FALSE(doc.isFileChangedOnDisk());

    std::ofstream(target, std::ios::app) << "x";
    EXPECT_TRUE(doc.isFileChangedOnDisk());

    // Nothing to overwrite
    fs::remove(target);
    EXPECT_FALSE(doc.isFileChangedOnDisk());

    // A path that was given to the document without loading or saving it
    std::ofstream(dir / "other.xopp") << "x";
    doc.setFilepath(dir / "other.xopp");
    EXPECT_TRUE(doc.isFileChangedOnDisk());
}
