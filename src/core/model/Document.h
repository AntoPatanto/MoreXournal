/*
 * Xournal++
 *
 * The document
 *
 * All methods are unlocked, you need to lock the document before you change something and unlock after.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>        // for size_t
#include <map>            // for map
#include <memory>         // for unique_ptr
#include <optional>       // for optional
#include <shared_mutex>   // for shared_mutex
#include <string>         // for string
#include <unordered_map>  // for unordered_map
#include <vector>         // for vector

#include <cairo.h>    // for cairo_surface_t
#include <glib.h>     // for gpointer, gsize
#include <gtk/gtk.h>  // for GtkTreeModel, GtkTreeIter, GtkT...

#include "pdf/base/XojPdfDocument.h"  // for XojPdfDocument
#include "pdf/base/XojPdfPage.h"      // for XojPdfPageSPtr
#include "util/AtomicFile.h"          // for FileStamp
#include "util/PathUtil.h"            // for PathStorageMode
#include "util/raii/GObjectSPtr.h"    // for GObjectSptr

#include "PageRef.h"     // for PageRef
#include "filesystem.h"  // for path

class DocumentHandler;
class XojPdfBookmarkIterator;

class Document {
public:
    Document(DocumentHandler* handler);
    virtual ~Document();

public:
    enum DocumentType { XOPP, XOJ, PDF };

    void setPdfAttributes(const fs::path& filename, bool attachToDocument);
    bool readPdf(const fs::path& filename, bool initPages, bool attachToDocument,
                 std::unique_ptr<std::string> data = {});
    void resetPdf();

    size_t getPageCount() const;
    size_t getPdfPageCount() const;
    XojPdfPageSPtr getPdfPage(size_t page) const;
    const XojPdfDocument& getPdfDocument() const;

    void insertPage(const PageRef& p, size_t position);
    void addPage(const PageRef& p);
    template <class InputIter>
    void addPages(InputIter first, InputIter last);
    PageRef getPage(size_t page) const;
    void deletePage(size_t pNr);

    static void setPageSize(PageRef p, double width, double height);
    static double getPageWidth(PageRef p);
    static double getPageHeight(PageRef p);

    size_t indexOf(const PageRef& page);

    /**
     * @return The last error message to show to the user
     */
    std::string getLastErrorMsg() const;

    size_t findPdfPage(size_t pdfPage) const;

    Document& operator=(const Document& doc);

    void setFilepath(fs::path filepath);
    fs::path getFilepath() const;
    fs::path getPdfFilepath() const;
    fs::path createSaveFoldername(const fs::path& lastSavePath) const;
    fs::path createSaveFilename(DocumentType type, std::u8string_view defaultSaveName,
                                std::u8string_view defaultPfdName = u8"", bool rethrowExceptions = false) const;

    fs::path getEvMetadataFilename() const;

    GtkTreeModel* getContentsModel() const;

    /// To be called after setFilepath(), with the version of the file that was loaded or saved
    void setFileStamp(std::optional<xoj::util::FileStamp> stamp);
    /// Whether another program or window has written the file since this document was loaded or saved
    bool isFileChangedOnDisk() const;

    struct PdfCopy {
        xoj::util::FileStamp stamp;
        bool isOriginal;  ///< Otherwise another program had changed the PDF before it was copied
    };
    /// Remember that a copy of the background PDF was written to this path
    void addPdfCopy(fs::path path, std::optional<xoj::util::FileStamp> stamp, bool isOriginal = true);
    /// Everything that addPdfCopy() was told, also if the files have changed since
    const std::map<fs::path, PdfCopy>& getPdfCopies() const { return pdfCopies; }
    /// Whether this file is known to hold the background PDF
    bool hasPdfCopyAt(const fs::path& path) const;
    /// Whether another program or window has written the copy of the background PDF at this path
    bool isPdfCopyChangedOnDisk(const fs::path& path) const;

    /**
     * To be called if the document comes from a temporary file, which it must not be saved to. The path of an attached
     * PDF stays known, but is not used any more to suggest a name or a folder.
     */
    void forgetFilepath();
    /// To be called if the attached PDF is at another path from now on
    void setAttachedPdfFilepath(fs::path path);

    void clearDocument(bool destroy = false);

    /// Refresh the index from pdf pages to document pages. Call it (with the document locked) after changing the
    /// background type or the pdf page number of a page of the document.
    void updateIndexPageNumbers();

    /**
     * While it exists, updateIndexPageNumbers() waits, and the index is refreshed once at the end if needed. For
     * background changes of many pages, as each refresh goes through all the pages and bookmarks. Don't add or delete
     * pages meanwhile. Create and destroy it with the document unlocked.
     */
    class IndexUpdateDelay {
    public:
        explicit IndexUpdateDelay(Document& doc);
        ~IndexUpdateDelay();
        IndexUpdateDelay(const IndexUpdateDelay&) = delete;
        IndexUpdateDelay& operator=(const IndexUpdateDelay&) = delete;

    private:
        Document& doc;
    };

    bool isAttachPdf() const;

    xoj::util::CairoSurfaceSPtr getPreview() const;
    void setPreview(xoj::util::CairoSurfaceSPtr preview);

    void lock();
    void unlock();
    bool try_lock();
    void lock_shared() const;
    void unlock_shared() const;
    bool try_lock_shared() const;

    inline Util::PathStorageMode getPathStorageMode() const { return pathStorageMode; }
    inline void setPathStorageMode(Util::PathStorageMode m) { pathStorageMode = m; }

private:
    /// The path of the PDF, unless it says nothing about the document
    fs::path getPdfFilepathForNaming() const;

    void buildContentsModel();
    void freeTreeContentModel();
    static bool freeTreeContentEntry(GtkTreeModel* treeModel, GtkTreePath* path, GtkTreeIter* iter, Document* doc);

    void buildTreeContentsModel(GtkTreeIter* parent, XojPdfBookmarkIterator* iter);
    static bool fillPageLabels(GtkTreeModel* treeModel, GtkTreePath* path, GtkTreeIter* iter, Document* doc);

private:
    DocumentHandler* handler = nullptr;

    XojPdfDocument pdfDocument;

    fs::path filepath;
    fs::path pdfFilepath;
    bool attachPdf = false;
    bool pdfFilepathIsTemporary = false;  ///< see forgetFilepath()

    Util::PathStorageMode pathStorageMode = Util::PathStorageMode::AS_RELATIVE_PATH;

    /**
     *  Password: not handled yet
     */
    std::string password;

    std::string lastError;

    /**
     * The pages in the document
     */
    std::vector<PageRef> pages;

    /**
     * Index from pdf page number to document page number
     */
    using PageIndex = std::unordered_map<size_t, size_t>;

    /**
     * The cached page index
     */
    std::unique_ptr<PageIndex> pageIndex;

    unsigned int indexUpdateDelays = 0;  ///< Number of IndexUpdateDelay%s, protected by the document lock
    bool indexUpdatePending = false;

    /**
     * Creates an index from pdf page number to document page number
     *
     * Clears the index first in case it is already exists.
     */
    void indexPdfPages();

    /**
     * The bookmark contents model
     */
    xoj::util::GObjectSPtr<GtkTreeModel> contentsModel;

    /// Version of the file that this document corresponds to. No value if it was neither loaded nor saved.
    std::optional<xoj::util::FileStamp> fileStamp;

    /// Files that hold the background PDF, unless somebody else has written them since
    std::map<fs::path, PdfCopy> pdfCopies;

    /**
     * The preview for the file
     */
    xoj::util::CairoSurfaceSPtr preview;

    /**
     * The lock of the document
     */
    mutable std::shared_mutex documentLock;
};

template <class InputIter>
void Document::addPages(InputIter first, InputIter last) {
    this->pages.insert(this->pages.end(), first, last);
    this->pageIndex.reset();
    updateIndexPageNumbers();
}
