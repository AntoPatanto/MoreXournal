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
class OutputStream;
class Stroke;

/// Elements of a layer that are not in the layer at the moment, because they are selected
struct FloatingElements {
    const Layer* layer = nullptr;
    InsertionOrder elements;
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
    /**
     * Writes the XML to the given stream. Does not access the Document instance with the following exception:
     * attached background files are written to disk. This is safe as long as we do not modify the background images
     * anywhere
     */
    void saveTo(OutputStream* out, const fs::path& filepath, ProgressListener* listener = nullptr);
    /// Update document information. Requires write access to the Document.
    void updateDocumentInfo(Document* doc);

    const std::string& getErrorMessage();

    /// The version of the file that saveTo() has written
    const std::optional<xoj::util::FileStamp>& getSavedStamp() const { return savedStamp; }

    /// Where the attached background PDF of a document is stored. Must match LoadHandler::getAbsoluteFilepath()
    static fs::path getAttachedPdfPath(const fs::path& document);
    /// Deletes a document that was only a temporary copy, together with its attached background files
    static void removeWithAttachments(const fs::path& document);

protected:
    static std::string getColorStr(Color c, unsigned char alpha = 0xff);

    virtual void visitPage(XmlNode* root, ConstPageRef p, const Document* doc, int id, const fs::path& target);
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

private:
    void addErrorMessage(const std::string& msg);
    /// Writes the attached background files, but leaves it to the caller to commit them
    void writeAttachments(const fs::path& document, std::list<xoj::util::AtomicFile>& files);
    /// @return whether the PDF was written
    bool writeAttachedPdf(const fs::path& path, GError** error) const;

    const FloatingElements* floating = nullptr;  ///< only valid within prepareSave()
    XmlImageNode* previewNode = nullptr;         ///< owned by the root

    /// The attached background PDF, unless its file is already in place
    std::optional<XojPdfDocument> attachedPdf;
    fs::path loadedPdfPath;  ///< The file that Poppler reads the attached PDF from
    fs::path writtenPdfPath;
    std::optional<xoj::util::FileStamp> writtenPdfStamp;
    std::optional<xoj::util::FileStamp> savedStamp;

protected:
    std::unique_ptr<XmlNode> root{};
    bool firstPdfPageVisited;
    int attachBgId;

    std::string errorMessage;

    struct ImageInfo {
        BackgroundImage image;  ///< This is a wrapped shared pointer
        std::optional<fs::path> newPath;
    };
    std::vector<ImageInfo> backgroundImages{};
    std::unordered_map<const GdkPixbuf*, int> savedBackgroundImageIds{};
};
