#include "XojPdfExportFactory.h"

#include <system_error>

#include "model/Document.h"
#include "model/PageRef.h"
#include "model/PageType.h"
#include "model/XojPage.h"
#include "util/Util.h"

#include "QPdfExport.h"
#include "XojCairoPdfExport.h"  // for XojCairoPdfExport
#include "filesystem.h"

class XojPdfExport;

namespace {
bool hasPdfBackgroundPage(const Document* doc) {
    const size_t count = doc->getPageCount();
    for (size_t i = 0; i < count; ++i) {
        auto page = doc->getPage(i);
        if (page && page->getBackgroundType().isPdfPage() && page->getPdfPageNr() != npos) {
            return true;
        }
    }
    return false;
}

bool canUseQpdf(const Document* doc) {
    if (!hasPdfBackgroundPage(doc)) {
        return false;
    }
    if (doc->getPdfDocument().getMemoryData().has_value()) {
        return true;
    }
    const fs::path pdfPath = doc->getPdfFilepath();
    if (pdfPath.empty()) {
        return false;
    }
    std::error_code ec;
    return fs::is_regular_file(pdfPath, ec) && !ec;
}
}  // namespace

XojPdfExportFactory::XojPdfExportFactory() = default;

XojPdfExportFactory::~XojPdfExportFactory() = default;

auto XojPdfExportFactory::createExport(const Document* doc, ProgressListener* listener, PdfExportBackend backend)
        -> std::unique_ptr<XojPdfExport> {
    if (canUseQpdf(doc)) {
        switch (backend) {
            case PdfExportBackend::DEFAULT:  // fallback to qpdf/podofo/mupdf/cairo in that order
#ifdef ENABLE_QPDF
            case PdfExportBackend::QPDF:
                return std::make_unique<QPdfExport>(doc, listener);
#endif
            case PdfExportBackend::CAIRO:
            default:  // The requested backend has not been included in this build
                return std::make_unique<XojCairoPdfExport>(doc, listener);
        }
    }
    return std::make_unique<XojCairoPdfExport>(doc, listener);
}
