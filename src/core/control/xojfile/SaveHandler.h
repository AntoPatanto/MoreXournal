/*
 * Xournal++
 *
 * Saves a document
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <list>    // for list
#include <map>     // for map
#include <memory>  // for unique_ptr
#include <optional>
#include <string>         // for string
#include <unordered_map>  // for unordered_map
#include <vector>         // for vector

#include "control/xml/XmlNode.h"             // for XmlNode
#include "model/BackgroundImage.h"           // for BackgroundImage
#include "model/ElementInsertionPosition.h"  // for InsertionOrder
#include "model/PageRef.h"                   // for PageRef
#include "pdf/base/XojPdfDocument.h"         // for XojPdfDocument
#include "util/AtomicFile.h"                 // for AtomicFile, FileStamp
#include "util/Color.h"                      // for Color

#include "filesystem.h"  // for path

class XmlPointNode;
class XmlImageNode;
class ProgressListener;
class AudioContent;
class Document;
class Image;
class Layer;
class Stroke;

/// Elements of a layer that are not in the layer at the moment, because they are selected or not finished yet
struct FloatingElements {
    const Layer* layer = nullptr;
    InsertionOrder elements;
    const Element* replaced = nullptr;  ///< An element of the layer that one of the others is a newer version of
};

class SaveHandler {
public:
    SaveHandler();
    virtual ~SaveHandler() = default;

public:
    /**
     * Prepare an XML tree corresponding to the document - Needs read-only access to the Document
     * @param floating Elements to write as if they were in their layer
     */
    void prepareSave(const Document* doc, const fs::path& target, const FloatingElements& floating = {});
    /// Replaces the preview that prepareSave() took from the document
    void setPreview(cairo_surface_t* preview);
    /**
     * Writes the XML to the given path, and the attached background files next to it. Does not access the Document
     * instance. If anything goes wrong, the old files stay as they are and getErrorMessage() is not empty.
     */
    void saveTo(const fs::path& filepath, ProgressListener* listener = nullptr);
    /// Update document information. Requires write access to the Document. Also to be called if saveTo() failed: the
    /// attached PDF may have been replaced before.
    void updateDocumentInfo(Document* doc);

    const std::string& getErrorMessage();
    /// Something the user should know although the document was saved. Empty if there is nothing.
    const std::string& getWarningMessage() const { return warningMessage; }

    /// The version of the file that saveTo() has written
    const std::optional<xoj::util::FileStamp>& getSavedStamp() const { return savedStamp; }

    /// Where the attached background PDF of a document is stored. Must match LoadHandler::getAbsoluteFilepath()
    static fs::path getAttachedPdfPath(const fs::path& document);
    /// The same, but if the PDF of this document got another name (see commitAttachedPdf()), this is the file with it
    static fs::path getAttachedPdfPath(const fs::path& document, const Document* doc);
    /// Deletes a document that was only a temporary copy, together with its attached background files
    static void removeWithAttachments(const fs::path& document);

protected:
    static std::string getColorStr(Color c, unsigned char alpha = 0xff);

    virtual void visitPage(XmlNode* root, ConstPageRef p, const Document* doc, const fs::path& target);
    virtual void visitLayer(XmlNode* page, const Layer* l);
    virtual void visitImage(XmlImageNode* image, const Image* i);
    virtual void visitStroke(XmlPointNode* stroke, const Stroke* s);

    /**
     * Export the fill attributes
     */
    virtual void visitStrokeExtended(XmlPointNode* stroke, const Stroke* s);

    virtual void writeHeader();
    virtual void writeSolidBackground(XmlNode* background, ConstPageRef p);
    virtual void writeAudio(XmlNode* node, const AudioContent& audio);
    virtual void writeBackgroundName(XmlNode* background, ConstPageRef p);

    /// Puts the PDF in place. Throws fs::filesystem_error if that does not work.
    virtual std::optional<xoj::util::FileStamp> commitPdfFile(xoj::util::AtomicFile& file, const fs::path& path);

private:
    void addErrorMessage(const std::string& msg);
    /// Writes the document itself. @return whether it worked
    bool writeDocument(const fs::path& tempPath, const fs::path& filepath, ProgressListener* listener);
    /// Writes the attached images, but leaves it to the caller to commit them
    void writeImages(const fs::path& document, std::list<xoj::util::AtomicFile>& files);
    /// Writes the attached PDF, but leaves it to the caller to commit it. No file is set if there is nothing to write.
    void writePdf(const fs::path& document, std::optional<xoj::util::AtomicFile>& file);
    /// Writes the PDF as it was when it was loaded. If this is not possible any more, the best that is left.
    /// @return whether there is something to commit
    bool writeAttachedPdf(const fs::path& tempPath, const fs::path& path);
    /**
     * Replaces the attached PDF.
     *
     * Windows does not replace a file that is open in another window. The notes must not get lost because of it, and
     * that window needs its PDF, too. In this case the PDF gets another name, and the document has to be written again
     * because it contains the name.
     * @return whether the document has to be written again
     */
    bool commitAttachedPdf(const fs::path& document, xoj::util::AtomicFile& file);

    const FloatingElements* floating = nullptr;  ///< only valid within prepareSave()
    XmlImageNode* previewNode = nullptr;         ///< owned by the root
    XmlNode* attachedPdfNode = nullptr;          ///< owned by the root, names the attached PDF

    /// The attached background PDF, unless its file is already in place
    std::optional<XojPdfDocument> attachedPdf;
    /// The attached background PDF if it could not be loaded: its file is copied as it is
    fs::path unloadedPdfPath;
    fs::path loadedPdfPath;  ///< The file that Poppler reads the attached PDF from
    std::map<fs::path, xoj::util::FileStamp> originalPdfCopies;  ///< Other files that should have the same content
    fs::path writtenPdfPath;
    std::optional<xoj::util::FileStamp> writtenPdfStamp;  ///< Set once the file is in place
    bool isWrittenPdfOriginal = true;                     ///< See Document::PdfCopy
    std::optional<xoj::util::FileStamp> savedStamp;

protected:
    std::unique_ptr<XmlNode> root{};
    bool firstPdfPageVisited;
    int attachBgId;

    std::string errorMessage;
    std::string warningMessage;

    struct ImageInfo {
        BackgroundImage image;  ///< This is a wrapped shared pointer
        fs::path newPath;
    };
    std::vector<ImageInfo> backgroundImages{};
    /// The names of the attached images, for the pages that share one
    std::unordered_map<const GdkPixbuf*, std::string> attachedImageNames{};
};
