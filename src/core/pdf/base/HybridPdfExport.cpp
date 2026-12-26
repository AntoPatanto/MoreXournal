#include "HybridPdfExport.h"

#include <algorithm>  // for any_of
#include <ctime>      // for time_t
#include <shared_mutex>  // for shared_lock
#include <sstream>    // for stringstream
#include <vector>     // for vector

#include <cairo-pdf.h>  // for cairo_pdf_surface_create_for_stream

#include "control/jobs/ProgressListener.h"  // for ProgressListener
#include "model/Document.h"                 // for Document
#include "model/PageRef.h"                  // for PageRef
#include "model/XojPage.h"                  // for XojPage
#include "util/AtomicFile.h"                // for AtomicFile
#include "util/i18n.h"                      // for _
#include "util/serdesstream.h"              // for serdes_stream

#include "filesystem.h"  // for path


HybridPdfExport::HybridPdfExport(const Document* doc, ProgressListener* progressListener):
        XojCairoPdfExport(doc, progressListener) {}

HybridPdfExport::~HybridPdfExport() = default;

static cairo_status_t writeFun(void* stream, const unsigned char* data, unsigned int length) {
    *static_cast<std::stringstream*>(stream) << std::string_view((char*)data, length);
    return CAIRO_STATUS_SUCCESS;
}

auto HybridPdfExport::startPdf(std::stringstream& stream) -> bool {
    this->surface = cairo_pdf_surface_create_for_stream(writeFun, &stream, 0, 0);
    this->cr = cairo_create(surface);

    configureCairoFontOptions();

    return cairo_surface_status(this->surface) == CAIRO_STATUS_SUCCESS;
}

auto HybridPdfExport::createPdf(fs::path const& file, const PageRangeVector& range, bool progressiveMode) -> bool {
    if (progressiveMode || exportBackground == EXPORT_BACKGROUND_NONE) {
        // For progressive mode or without any background, cairo export seems enough.
        return XojCairoPdfExport::createPdf(file, range, progressiveMode);
    }
    const auto pages = getPages(range);
    if (pages.empty()) {
        this->lastError = _("No pages to export!");
        return false;
    }

    auto visiblePdfPage = [](const PageRef& p) { return p->isLayerVisible(0) ? p->getPdfPageNr() : npos; };
    const bool anyPdfBackgroundInRange = [&]() {
        std::shared_lock lock(*doc);
        return std::any_of(pages.begin(), pages.end(), [&](const PageRef& p) {
            return p->getBackgroundType().isPdfPage() && visiblePdfPage(p) != npos;
        });
    }();
    if (!anyPdfBackgroundInRange) {
        return XojCairoPdfExport::createPdf(file, range, progressiveMode);
    }

    // Export the annotations to a PDF stream via cairo
    auto stream = serdes_stream<std::stringstream>();

    if (!startPdf(stream)) {
        this->lastError = _("Failed to initialize PDF Cairo surface");
        this->lastError += "\nCairo error: ";
        this->lastError += cairo_status_to_string(cairo_surface_status(this->surface));
        return false;
    }

    if (this->progressListener) {
        this->progressListener->setMaximumState(pages.size());
    }

    size_t progress = 0;
    std::vector<OutputPageInfo> overlayToBackgroundIndex;
    overlayToBackgroundIndex.reserve(pages.size());
    for (const auto& p: pages) {
        size_t bgPdfPage = npos;
        bool hasOverlay = false;
        {
            std::shared_lock lock(*doc);  // The user can draw meanwhile
            bgPdfPage = visiblePdfPage(p);
            hasOverlay = p->isAnnotated() || bgPdfPage == npos;
        }
        if (hasOverlay) {
            // Pages with only a visible PDF background and no annotations will be copied directly
            if (!exportPage(p, false /* omit background if PDF */, layerRange.get())) {
                std::string err = this->lastError;
                endPdf();
                this->lastError = std::move(err);
                return false;
            }
        }
        overlayToBackgroundIndex.push_back({hasOverlay, bgPdfPage});

        if (this->progressListener) {
            this->progressListener->setCurrentState(++progress);
        }
    }

    if (!endPdf()) {
        return false;
    }

    try {
        xoj::util::AtomicFile output(file);
        if (!overlayAndSave(output.getTempPath(), stream, overlayToBackgroundIndex)) {
            return false;
        }
        output.commit();
    } catch (const fs::filesystem_error& e) {
        setWriteError(file, e);
        return false;
    }
    return true;
}

auto HybridPdfExport::countOccurrences(size_t backgroundPageCount, const std::vector<OutputPageInfo>& outputPageInfos)
        -> std::vector<Occurrences> {
    std::vector<Occurrences> occurrences(backgroundPageCount);
    for (auto [hasOverlay, n]: outputPageInfos) {
        if (n != npos) {
            if (n >= backgroundPageCount) {
                throw std::out_of_range(_("PDF page number is out of range"));
            }
            occurrences[n].number++;
            occurrences[n].hasOverlay = occurrences[n].hasOverlay | hasOverlay;
        }
    }
    return occurrences;
}

auto HybridPdfExport::createPDFDateStringForNow() -> std::string {
    std::time_t now = std::time(nullptr);
    auto* time = std::gmtime(&now);
    if (!time) {
        return std::string();
    }
    std::string buf(30, 0);
    if (size_t n = strftime(buf.data(), buf.size(), "D:%Y%m%d%H%M%SZ", time);
        n > 0) {  // See PDF 1.7 specs - section 7.9.4
        buf.resize(n);
        return buf;
    }
    return std::string();
}
