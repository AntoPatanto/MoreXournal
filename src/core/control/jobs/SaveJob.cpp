#include "SaveJob.h"

#include <memory>        // for __shared_ptr_access
#include <mutex>         // for lock_guard
#include <shared_mutex>  // for shared_lock
#include <utility>       // for move

#include <cairo.h>  // for cairo_create, cairo_destroy

#include "control/Control.h"       // for Control
#include "model/Document.h"        // for Document
#include "model/PageType.h"        // for PageType
#include "model/XojPage.h"         // for XojPage
#include "undo/UndoRedoHandler.h"  // for UndoRedoHandler
#include "util/XojMsgBox.h"        // for XojMsgBox
#include "util/i18n.h"             // for FS, _F
#include "util/safe_casts.h"       // for ceil_cast
#include "view/DocumentView.h"     // for DocumentView

/// @param pdfPage The background of the page, if it is a PDF page
static xoj::util::CairoSurfaceSPtr renderPreview(const PageRef& page, const XojPdfPageSPtr& pdfPage) {
    const int previewSize = 128;

    double width = page->getWidth();
    double height = page->getHeight();

    double zoom = 1;

    if (width < height) {
        zoom = previewSize / height;
    } else {
        zoom = previewSize / width;
    }
    width *= zoom;
    height *= zoom;

    xoj::util::CairoSurfaceSPtr crBuffer(
            cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ceil_cast<int>(width), ceil_cast<int>(height)),
            xoj::util::adopt);

    cairo_t* cr = cairo_create(crBuffer.get());
    cairo_scale(cr, zoom, zoom);

    xoj::view::BackgroundFlags flags = xoj::view::BACKGROUND_SHOW_ALL;

    // We don't have access to a PdfCache on which DocumentView relies for PDF backgrounds.
    // We thus print the PDF background by hand.
    if (page->getBackgroundType().isPdfPage()) {
        if (pdfPage && page->isLayerVisible(0)) {
            pdfPage->render(cr);
        }
        flags.showPDF = xoj::view::HIDE_PDF_BACKGROUND;  // Already printed (if any)
    } else {
        flags.forceBackgroundColor = xoj::view::FORCE_AT_LEAST_BACKGROUND_COLOR;
    }

    DocumentView view;
    view.drawPage(page, cr, true /* don't render erasable */, flags);
    cairo_destroy(cr);
    return crBuffer;
}

static XojPdfPageSPtr getPdfBackground(const Document* doc, const PageRef& page) {
    return page->getBackgroundType().isPdfPage() ? doc->getPdfPage(page->getPdfPageNr()) : nullptr;
}

void SaveJob::updatePreview(Control* control) {
    Document* doc = control->getDocument();
    xoj::util::CairoSurfaceSPtr crBuffer;

    doc->lock_shared();
    if (doc->getPageCount() > 0) {
        PageRef page = doc->getPage(0);
        crBuffer = renderPreview(page, getPdfBackground(doc, page));
    }
    doc->unlock_shared();

    doc->lock();
    doc->setPreview(std::move(crBuffer));
    doc->unlock();
}

SaveJob::SaveJob(Control* control, fs::path target, std::function<void(bool)> callback):
        control(control),
        target(std::move(target)),
        callback(std::move(callback)),
        undoState(control->getUndoRedoHandler()->currentState()),
        documentSession(control->getDocumentSession()) {
    Document* doc = control->getDocument();
    std::shared_lock lock(*doc);
    this->handler.prepareSave(doc, this->target);
    if (doc->getPageCount() > 0) {
        this->firstPage = doc->getPage(0);
        this->firstPdfPage = getPdfBackground(doc, this->firstPage);
    }
}

SaveJob::~SaveJob() = default;

auto SaveJob::getType() -> JobType { return JOB_TYPE_SAVE; }

void SaveJob::run() {
    if (this->firstPage) {
        std::shared_lock lock(*this->control->getDocument());
        this->preview = renderPreview(this->firstPage, this->firstPdfPage);
    }
    if (this->preview) {
        this->handler.setPreview(this->preview.get());
    }
    this->handler.saveTo(this->target);
    callAfterRun();
}

void SaveJob::afterRun() {
    const auto& error = this->handler.getErrorMessage();
    Document* doc = this->control->getDocument();
    // Otherwise another document was opened meanwhile
    const bool isSameDocument = this->documentSession == this->control->getDocumentSession();
    if (isSameDocument) {
        std::lock_guard lock(*doc);
        this->handler.updateDocumentInfo(doc);
    }
    if (error.empty()) {
        if (isSameDocument) {
            {
                std::lock_guard lock(*doc);
                doc->setPreview(std::move(this->preview));
                doc->setFilepath(this->target);
                doc->setFileStamp(this->handler.getSavedStamp());
            }
            this->control->documentSaved(this->undoState);
        }
        if (const auto& warning = this->handler.getWarningMessage(); !warning.empty()) {
            XojMsgBox::showMessageToUser(this->control->getGtkWindow(), warning, GTK_MESSAGE_WARNING);
        }
    } else {
        XojMsgBox::showErrorToUser(this->control->getGtkWindow(), FS(_F("Save file error: {1}") % error));
    }
    this->callback(error.empty());
}
