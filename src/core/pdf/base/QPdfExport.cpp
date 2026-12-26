#include "QPdfExport.h"

#ifdef ENABLE_QPDF

#include <algorithm>
#include <memory>  // for make_unique, unique_ptr
#include <sstream>  // for ostringstream
#include <vector>   // for vector

#include <qpdf/DLL.h>
#if QPDF_MAJOR_VERSION == 11
#define POINTERHOLDER_TRANSITION 4  // Only used for QPDF 11
#endif
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFAcroFormDocumentHelper.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageLabelDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFWriter.hh>

#include "model/Document.h"   // for Document
#include "util/Assert.h"      // for xoj_assert
#include "util/Util.h"        // for npos
#include "util/i18n.h"        // for _
#include "util/safe_casts.h"  // for strict_cast

#include "config.h"      // for PROJECT_STRING
#include "filesystem.h"  // for path

QPdfExport::QPdfExport(const Document* doc, ProgressListener* progressListener):
        HybridPdfExport(doc, progressListener) {}

QPdfExport::~QPdfExport() = default;

static void updatePageLabels(QPDF& background, size_t originalPageCount,
                             const std::vector<HybridPdfExport::OutputPageInfo>& outputPageInfos) {
    QPDFPageLabelDocumentHelper labelHelper(background);
    if (!labelHelper.hasPageLabels()) {
        return;
    }

    // Keep the original /PageLabels tree untouched when output pages match the original order.
    bool isIdentity = outputPageInfos.size() == originalPageCount;
    if (isIdentity) {
        for (size_t i = 0; i < originalPageCount; ++i) {
            if (outputPageInfos[i].pdfBackgroundPageNumber != i) {
                isIdentity = false;
                break;
            }
        }
    }
    if (isIdentity) {
        return;
    }

    bool hasAnyPdfPage = std::any_of(outputPageInfos.begin(), outputPageInfos.end(),
                                     [](const auto& info) { return info.pdfBackgroundPageNumber != npos; });
    if (!hasAnyPdfPage) {
        background.getRoot().removeKey("/PageLabels");
        return;
    }

    std::vector<QPDFObjectHandle> newLabels;
    size_t i = 0;
    while (i < outputPageInfos.size()) {
        const size_t bgStart = outputPageInfos[i].pdfBackgroundPageNumber;
        if (bgStart == npos) {
            // Give inserted non-PDF pages an empty label entry so following PDF pages keep their labels.
            newLabels.push_back(QPDFObjectHandle::newInteger(as_signed(i)));
            newLabels.push_back(QPDFObjectHandle::newDictionary());
            while (i < outputPageInfos.size() && outputPageInfos[i].pdfBackgroundPageNumber == npos) {
                ++i;
            }
        } else {
            const size_t runStart = i;
            size_t bgEnd = bgStart;
            ++i;
            while (i < outputPageInfos.size() && outputPageInfos[i].pdfBackgroundPageNumber == bgEnd + 1) {
                bgEnd = outputPageInfos[i].pdfBackgroundPageNumber;
                ++i;
            }
            labelHelper.getLabelsForPageRange(as_signed(bgStart), as_signed(bgEnd), as_signed(runStart), newLabels);
        }
    }

    QPDFObjectHandle pageLabels = QPDFObjectHandle::newDictionary();
    pageLabels.replaceKey("/Nums", QPDFObjectHandle::newArray(newLabels));
    background.getRoot().replaceKey("/PageLabels", background.makeIndirectObject(pageLabels));
}

static void reorderBackgrounds(QPDF& background, const std::vector<HybridPdfExport::OutputPageInfo>& outputPageInfos) {
    auto pageHelper = QPDFPageDocumentHelper(background);
    // We may need to shuffle the pages around: Remember the original pages addresses.
    auto backgroundPages = pageHelper.getAllPages();
    auto count = backgroundPages.size();
    // Count occurrences of background pages: the user might have duplicated or removed pages
    auto occurrences = HybridPdfExport::countOccurrences(count, outputPageInfos);
    updatePageLabels(background, count, outputPageInfos);

    size_t nbValidPages = 0;
    std::optional<QPDFPageObjectHelper> lastPageSet;
    for (size_t i = 0; i < outputPageInfos.size(); i++) {
        auto n = outputPageInfos[i].pdfBackgroundPageNumber;
        if (n != npos) {
#if QPDF_MAJOR_VERSION >= 11
            if (const auto& ps = background.getAllPages();
                !ps[nbValidPages].isSameObjectAs(backgroundPages[n].getObjectHandle())) {
#else
            {
                const auto& ps = background.getAllPages();
#endif
                if (nbValidPages > 0) {
                    auto prevPage = ps[nbValidPages - 1];
                    pageHelper.removePage(backgroundPages[n]);
                    pageHelper.addPageAt(backgroundPages[n], false, prevPage);
                } else {
                    pageHelper.removePage(backgroundPages[n]);
                    pageHelper.addPage(backgroundPages[n], true);
                }
            }
            if (occurrences[n].number >= 2) {
                // Keep a copy for next time
                backgroundPages[n].getObjectHandle().makeResourcesIndirect(background);
                backgroundPages[n] = backgroundPages[n].shallowCopyPage();
                pageHelper.addPage(backgroundPages[n], false);  // Append the copy
#if QPDF_MAJOR_VERSION >= 11
                xoj_assert(background.getAllPages().back().isSameObjectAs(backgroundPages[n].getObjectHandle()));
#endif
            }
            nbValidPages++;
            occurrences[n].number--;
        }
    }

    // The backgrounds are in place. Remove the unused backgrounds.
    auto pages = pageHelper.getAllPages();  // Makes a copy of the vector, so the iterators don't get invalidated
    for (auto it = std::next(pages.begin(), as_signed(nbValidPages)); it != pages.end(); it++) {
        pageHelper.removePage(*it);
        // Links, bookmarks or tags can still refer to this page. Empty it, or its content would be saved too.
        background.replaceObject(it->getObjectHandle().getObjGen(), QPDFObjectHandle::newDictionary());
    }
    xoj_assert(as_signed(background.getAllPages().size()) ==
               std::count_if(outputPageInfos.begin(), outputPageInfos.end(),
                             [](auto&& a) { return a.pdfBackgroundPageNumber != npos; }));
}

bool QPdfExport::overlayAndSave(const fs::path& saveDestination, std::stringstream& overlaystream,
                                const std::vector<OutputPageInfo>& outputPageInfos) {
    try {
        auto overlaydata = overlaystream.str();  // Should probably be kept alive until we are done (not sure)
        QPDF overlay;
        overlay.processMemoryFile("overlay", overlaydata.data(), overlaydata.length());

        QPDF background;
        if (auto memData = doc->getPdfDocument().getMemoryData(); memData.has_value()) {
            background.processMemoryFile("attached.pdf", memData->data(), memData->size());
        } else {
            background.processFile(char_cast(doc->getPdfFilepath().u8string().c_str()));  // TODO: UTF8 is ok?
        }

        reorderBackgrounds(background, outputPageInfos);

        // Prepare xobjects representing the pages in the overlay document
        std::vector<QPDFObjectHandle> overlaysAsXObjects;
        auto overlayPages = QPDFPageDocumentHelper(overlay).getAllPages();
        overlaysAsXObjects.reserve(overlayPages.size());
        for (auto&& p: overlayPages) {
            auto&& xobj = overlaysAsXObjects.emplace_back(p.getFormXObjectForPage());
            xobj.getDict().getKey("/Group").removeKey("/I");
        }

        std::unique_ptr<QPDFAcroFormDocumentHelper> bgAcroForm;
        std::unique_ptr<QPDFAcroFormDocumentHelper> overlayAcroForm;

        auto outputPages = QPDFPageDocumentHelper(background).getAllPages();
        for (size_t n = 0, overlayPagesConsumed = 0; n < outputPageInfos.size(); n++) {
            auto [hasOverlay, bgIndex] = outputPageInfos[n];
            if (hasOverlay) {
                if (bgIndex != npos) {
                    auto page = QPDFPageObjectHelper(background.getAllPages()[n]);
                    // See qpdf/examples/pdf-overlay-page.cc

                    // Find a unique resource name for the new form XObject
                    QPDFObjectHandle resources = page.getAttribute("/Resources", true);
                    int min_suffix = 1;
                    std::string name = resources.getUniqueResourceName("/Fx", min_suffix);

                    auto localXObj = background.copyForeignObject(overlaysAsXObjects[overlayPagesConsumed]);

                    // Poppler clips the crop box to the media box and ignores /UserUnit, so place the overlay
                    // across the visible rectangle and allow scaling up when /UserUnit > 1.
                    auto crop = page.getCropBox().getArrayAsRectangle();
                    auto media = page.getMediaBox().getArrayAsRectangle();
                    QPDFObjectHandle::Rectangle visibleRect(
                            std::max(crop.llx, media.llx), std::max(crop.lly, media.lly), std::min(crop.urx, media.urx),
                            std::min(crop.ury, media.ury));
                    if (visibleRect.llx >= visibleRect.urx || visibleRect.lly >= visibleRect.ury) {
                        visibleRect = media;
                    }
                    QPDFMatrix m;
                    std::string content = page.placeFormXObject(localXObj, name, visibleRect, m,
                                                                /*invert_transformations=*/true,
                                                                /*allow_shrink=*/true, /*allow_expand=*/true);
                    if (!content.empty()) {
                        // Append the content to the page's content. Surround the original content with q...Q to
                        // the new content from the page's original content.
                        resources.mergeResources("<< /XObject << >> >>"_qpdf);
                        resources.getKey("/XObject").replaceKey(name, localXObj);
#if QPDF_MAJOR_VERSION > 11 || (QPDF_MAJOR_VERSION == 11 && QPDF_MINOR_VERSION >= 2)
                        page.addPageContents(background.newStream("q\n"), true);
                        page.addPageContents(background.newStream("\nQ\n" + content), false);
#else
                        page.addPageContents(QPDFObjectHandle::newStream(&background, "q\n"), true);
                        page.addPageContents(QPDFObjectHandle::newStream(&background, "\nQ\n" + content), false);
#endif
                        if (overlayPages[overlayPagesConsumed].getObjectHandle().hasKey("/Annots")) {
                            if (!bgAcroForm) {
                                bgAcroForm = std::make_unique<QPDFAcroFormDocumentHelper>(background);
                                overlayAcroForm = std::make_unique<QPDFAcroFormDocumentHelper>(overlay);
                            }
                            // Copies of a page share an indirect array, and copyAnnotations() adds to it in place
                            if (auto annots = page.getObjectHandle().getKey("/Annots");
                                annots.isArray() && annots.isIndirect()) {
                                page.getObjectHandle().replaceKey("/Annots", annots.shallowCopy());
                            }
                            // Form XObjects carry drawing commands only, not /Annots such as Cairo link tags.
                            page.copyAnnotations(overlayPages[overlayPagesConsumed], m, bgAcroForm.get(),
                                                 overlayAcroForm.get());
                        }
                    }
                } else {
                    // Simply insert the overlay as a page
                    if (n == 0) {
                        QPDFPageDocumentHelper(background).addPage(overlayPages[overlayPagesConsumed], true);
                    } else {
                        QPDFPageDocumentHelper(background)
                                .addPageAt(overlayPages[overlayPagesConsumed], false, background.getAllPages()[n - 1]);
                    }
                }
                overlayPagesConsumed++;
            }
        }

        auto info = [&]() {
            auto trailer = background.getTrailer();
            if (trailer.hasKey("/Info")) {
                return trailer.getKey("/Info");
            }
            auto info = QPDFObjectHandle::newDictionary();
            trailer.replaceKey("/Info", info);
            return info;
        }();

        auto replaceKey = [&](const char* key, const std::string& val) {
            QPDFObjectHandle str = info.newString(val);
            str.makeDirect();
            info.replaceKey(key, str);
        };

        replaceKey("/Producer", (std::string(PROJECT_STRING) + " + QPDF " + QPDF_VERSION));
        replaceKey("/ModDate", createPDFDateStringForNow());

        const auto destination = saveDestination.u8string();            // The writer keeps a pointer to it
        QPDFWriter writer(background, char_cast(destination.c_str()));  // is UTF8 ok?
        writer.setObjectStreamMode(qpdf_o_generate);  // Compress the remaining document structure
        writer.write();
    } catch (const std::exception& e) {
        this->lastError = _("Error with overlay or final export:");
        this->lastError += std::string("\n") + e.what();
        return false;
    }
    return true;
}
#endif
