#include "SaveHandler.h"

#include <algorithm>  // for transform
#include <cinttypes>   // for PRIx32
#include <cstdint>     // for uint32_t
#include <cstdio>      // for sprintf, size_t
#include <fstream>     // for ifstream
#include <iterator>    // for back_inserter
#include <system_error>  // for error_code

#include <cairo.h>                  // for cairo_surface_t
#include <gdk-pixbuf/gdk-pixbuf.h>  // for gdk_pixbuf_save
#include <glib.h>                   // for g_free, g_strdup_printf

#include "control/pagetype/PageTypeHandler.h"  // for PageTypeHandler
#include "control/xml/XmlImageNode.h"          // for XmlImageNode
#include "control/xml/XmlNode.h"               // for XmlNode
#include "control/xml/XmlPointNode.h"          // for XmlPointNode
#include "control/xml/XmlTexNode.h"            // for XmlTexNode
#include "control/xml/XmlTextNode.h"           // for XmlTextNode
#include "control/xojfile/XmlAttrs.h"          // for xml_attrs
#include "control/xojfile/XmlTags.h"           // for xml_tags
#include "control/xojfile/XmlValues.h"         // for xml_values
#include "model/AudioContent.h"                // for AudioContent
#include "model/BackgroundImage.h"             // for BackgroundImage
#include "model/Document.h"                    // for Document
#include "model/Element.h"                     // for Element, ELEMENT_IMAGE
#include "model/Font.h"                        // for XojFont
#include "model/Image.h"                       // for Image
#include "model/Layer.h"                       // for Layer
#include "model/LineStyle.h"                   // for LineStyle
#include "model/Link.h"                        // for Link
#include "model/PageType.h"                    // for PageType
#include "model/Point.h"                       // for Point
#include "model/ShapeInfo.h"                   // for ShapeInfo, ShapeType
#include "model/Stroke.h"                      // for Stroke, StrokeCapStyle
#include "model/StrokeStyle.h"                 // for StrokeStyle
#include "model/TexImage.h"                    // for TexImage
#include "model/Text.h"                        // for Text
#include "model/XojPage.h"                     // for XojPage
#include "plugin/LayerElementsWithSelection.h"  // for layerElementsWithSelection
#include "util/Assert.h"                        // for xoj_assert
#include "util/OutputStream.h"                 // for GzOutputStream, Output...
#include "util/PathUtil.h"                     // for normalizeAssetPath, toGFilename
#include "util/PlaceholderString.h"            // for PlaceholderString
#include "util/StringUtils.h"                  // for char_cast
#include "util/i18n.h"                         // for FS, _F
#include "util/raii/CStringWrapper.h"          // for OwnedCString
#include "util/raii/GLibGuards.h"              // for GErrorGuard, out_ptr

#include "config.h"  // for FILE_FORMAT_VERSION
#include "filesystem.h"


static constexpr const char* ATTACHED_PDF_NAME = "bg.pdf";
static constexpr const char* OTHER_ATTACHED_PDF_NAME = "bg_%d.pdf";
static constexpr const char* ATTACHED_IMAGE_NAME = "bg_%d.png";

static constexpr auto& TAG_NAMES = xoj::xml_tags::NAMES;
using TagType = xoj::xml_tags::Type;

SaveHandler::SaveHandler() {
    this->firstPdfPageVisited = false;
    this->attachBgId = 1;
}

void SaveHandler::prepareSave(const Document* doc, const fs::path& target, const FloatingElements& floating) {
    if (this->root) {
        // cleanup old data
        backgroundImages.clear();
    }
    attachedImageNames.clear();

    this->firstPdfPageVisited = false;
    this->attachBgId = 1;
    this->attachedPdf.reset();
    this->unloadedPdfPath.clear();
    this->originalPdfCopies.clear();
    this->previewNode = nullptr;
    this->attachedPdfNode = nullptr;

    root.reset(new XmlNode(TAG_NAMES[TagType::XOURNAL]));

    writeHeader();

    if (auto preview = doc->getPreview(); preview) {
        setPreview(preview.get());
    }

    this->floating = &floating;

    for (size_t i = 0; i < doc->getPageCount(); i++) {
        PageRef p = doc->getPage(i);
        visitPage(root.get(), p, doc, target);
    }
    this->floating = nullptr;
}

void SaveHandler::setPreview(cairo_surface_t* preview) {
    if (!this->previewNode) {
        this->previewNode = new XmlImageNode(TAG_NAMES[TagType::PREVIEW]);
        this->root->insertChild(1, this->previewNode);  // after the title
    }
    this->previewNode->setImage(preview);
}

void SaveHandler::writeHeader() {
    this->root->setAttrib(xoj::xml_attrs::CREATOR_STR, PROJECT_STRING);
    this->root->setAttrib(xoj::xml_attrs::FILEVERSION_STR, FILE_FORMAT_VERSION);
    this->root->addChild(new XmlTextNode(TAG_NAMES[TagType::TITLE],
                                         std::string{"Xournal++ document - see "} + PROJECT_HOMEPAGE_URL));
}

auto SaveHandler::getColorStr(Color c, unsigned char alpha) -> std::string {
    char str[10];
    sprintf(str, "#%08" PRIx32, uint32_t(c) << 8U | alpha);
    std::string color(str);
    return color;
}

void SaveHandler::writeAudio(XmlNode* node, const AudioContent& audio) {
    if (!audio.getAudioFilename().empty()) {
        /** set stroke timestamp value to the XmlPointNode */
        node->setAttrib(xoj::xml_attrs::TIMESTAMP_STR, audio.getTimestamp());
        auto audioFilename = Util::encodeNonUtf8Path(audio.getAudioFilename().generic_u8string());
        node->setAttrib(xoj::xml_attrs::AUDIO_FILENAME_STR, audioFilename);
    }
}

void SaveHandler::visitStroke(XmlPointNode* stroke, const Stroke* s) {
    StrokeTool t = s->getToolType();

    unsigned char alpha = 0xff;

    if (t >= StrokeTool::NAMES.size()) {
        g_warning("Unknown StrokeTool::Value: %d", static_cast<unsigned int>(t));
        t = StrokeTool::PEN;
    }

    stroke->setAttrib(xoj::xml_attrs::TOOL_STR, StrokeTool::NAMES[t]);

    if (t == StrokeTool::PEN) {
        writeAudio(stroke, *s);
    } else if (t == StrokeTool::HIGHLIGHTER) {
        alpha = 0x7f;
    }

    stroke->setAttrib(xoj::xml_attrs::COLOR_STR, getColorStr(s->getColor(), alpha).c_str());

    const auto& pts = s->getPointVector();

    stroke->setPoints(pts);

    if (s->hasPressure()) {
        std::vector<double> values;
        values.reserve(pts.size() + 1);
        values.emplace_back(s->getWidth());
        std::transform(pts.begin(), pts.end() - 1, std::back_inserter(values), [](const Point& p) { return p.z; });
        stroke->setAttrib(xoj::xml_attrs::WIDTH_STR, std::move(values));
    } else {
        stroke->setAttrib(xoj::xml_attrs::WIDTH_STR, s->getWidth());
    }

    visitStrokeExtended(stroke, s);
}

/**
 * Export the fill attributes
 */
void SaveHandler::visitStrokeExtended(XmlPointNode* stroke, const Stroke* s) {
    if (s->getFill() != -1) {
        stroke->setAttrib(xoj::xml_attrs::FILL_STR, s->getFill());
    }

    StrokeCapStyle capStyle = s->getStrokeCapStyle();

    if (capStyle >= StrokeCapStyle::NAMES.size()) {
        g_warning("Unknown stroke cap type: %d", static_cast<int>(capStyle));
        capStyle = StrokeCapStyle::ROUND;
    }

    stroke->setAttrib(xoj::xml_attrs::CAPSTYLE_STR, StrokeCapStyle::NAMES[capStyle]);

    if (s->getLineStyle().hasDashes()) {
        stroke->setAttrib(xoj::xml_attrs::STYLE_STR, StrokeStyle::formatStyle(s->getLineStyle()));
    }

    // MoreXournal extensions: extra attributes that Xournal++ ignores
    if (const auto& fillColor = s->getFillColor(); fillColor) {
        stroke->setAttrib(xoj::xml_attrs::MX_FILL_COLOR_STR, getColorStr(*fillColor, fillColor->alpha));
    }
    if (const auto& shape = s->getShape(); shape) {
        stroke->setAttrib(xoj::xml_attrs::MX_SHAPE_STR, ShapeType::NAMES[shape->type]);
        stroke->setAttrib(xoj::xml_attrs::MX_SHAPE_PARAMS_STR, shape->toDoubles());
    }
}

static inline std::vector<double> makeMatrixVector(const RectangularElement& e) {
    const auto& m = e.getTransformation();
    return std::vector<double>{m.xx, m.yx, m.xy, m.yy, m.shift.x, m.shift.y};
}

static inline bool nearEnough(double a, double b) { return std::abs(a - b) < 1e-8; };

static inline bool isMatrixHomogeneousScaling(const RectangularElement& e) {
    const auto& m = e.getTransformation();
    return nearEnough(m.yx, 0.) && nearEnough(m.xy, 0.) && nearEnough(m.xx, m.yy) && m.xx > 0.;
}

static inline bool isMatrixPositiveScaling(const RectangularElement& e) {
    const auto& m = e.getTransformation();
    return nearEnough(m.yx, 0.) && nearEnough(m.xy, 0.) && m.xx > 0.;
}

static bool isBmp(const Image& i) {
    const auto* data = i.getRawData();
    return i.getRawDataLength() >= 2 && data[0] == 'B' && data[1] == 'M';
}

void SaveHandler::visitImage(XmlImageNode* image, const Image* i) {
    if (isBmp(*i)) {
        if (auto* surface = i->getImage(); surface) {
            image->setImage(surface);
            return;
        }
    }
    // Also if the image is damaged and cannot be decoded: nothing gets lost
    image->setImageData(i->getBinaryData());
}

void SaveHandler::visitLayer(XmlNode* page, const Layer* l) {
    auto* layer = new XmlNode(TAG_NAMES[TagType::LAYER]);
    page->addChild(layer);
    if (l->hasName()) {
        layer->setAttrib(xoj::xml_attrs::NAME_STR, l->getName().c_str());
    }

    static const InsertionOrder NONE;
    const auto& selected = this->floating && this->floating->layer == l ? this->floating->elements : NONE;
    for (const Element* e: xoj::plugin::layerElementsWithSelection(l, selected)) {
        if (this->floating && e == this->floating->replaced) {
            continue;
        }
        if (e->getType() == ELEMENT_STROKE) {
            auto* s = dynamic_cast<const Stroke*>(e);
            auto* stroke = new XmlPointNode(TAG_NAMES[TagType::STROKE]);
            layer->addChild(stroke);
            visitStroke(stroke, s);
        } else if (e->getType() == ELEMENT_TEXT) {
            const Text* t = dynamic_cast<const Text*>(e);
            if (t->getText().empty()) {
                g_warning("Trying to save an empty Text element. Discarding it!");
                continue;
            }
            auto* text = new XmlTextNode(TAG_NAMES[TagType::TEXT], t->getText());
            layer->addChild(text);

            const XojFont& f = t->getFont();

            text->setAttrib(xoj::xml_attrs::FONT_STR, f.getName().c_str());
            if (isMatrixHomogeneousScaling(*t)) {
                // Save as file version 4 for backward compatibility
                text->setAttrib(xoj::xml_attrs::SIZE_STR, t->getTransformation().xx * f.getSize());
                const auto& origin = t->getTransformation().shift;
                text->setAttrib(xoj::xml_attrs::X_COORD_STR, origin.x);
                text->setAttrib(xoj::xml_attrs::Y_COORD_STR, origin.y);
            } else {
                text->setAttrib(xoj::xml_attrs::SIZE_STR, f.getSize());
                text->setAttrib(xoj::xml_attrs::MATRIX_STR, makeMatrixVector(*t));
            }
            text->setAttrib(xoj::xml_attrs::COLOR_STR, getColorStr(t->getColor()).c_str());
            if (auto w = t->getWrap(); w != Text::NO_WRAP) {
                text->setAttrib(xoj::xml_attrs::WRAP_STR, w);
            }
            if (auto al = t->getAlign(); al != TextAlignment::LEFT) {
                text->setAttrib(xoj::xml_attrs::ALIGN_STR, TextAlignment::NAMES[al]);
            }
            if (t->getJustify()) {
                text->setAttrib(xoj::xml_attrs::JUSTIFY_STR, xoj::xml_values::TRUE_STR);
            }

            writeAudio(text, *t);
        } else if (e->getType() == ELEMENT_IMAGE) {
            auto* i = dynamic_cast<const Image*>(e);
            if (!i->hasData()) {
                g_warning("Trying to save an Image without data. Discarding it!");
                continue;
            }
            auto* image = new XmlImageNode(TAG_NAMES[TagType::IMAGE]);
            layer->addChild(image);

            visitImage(image, i);
            if (isMatrixPositiveScaling(*i)) {
                // Save as file version 4 for backward compatibility
                Range r(i->getBoundingBox());
                image->setAttrib(xoj::xml_attrs::LEFT_POS_STR, r.minX);
                image->setAttrib(xoj::xml_attrs::TOP_POS_STR, r.minY);
                image->setAttrib(xoj::xml_attrs::RIGHT_POS_STR, r.maxX);
                image->setAttrib(xoj::xml_attrs::BOTTOM_POS_STR, r.maxY);
                // Add metadata to allow for lazy loading
                const auto& s = i->getNaturalSize();
                image->setAttrib(xoj::xml_attrs::NATURAL_SIZE_STR, std::vector<double>{s.width, s.height});
            } else {
                image->setAttrib(xoj::xml_attrs::MATRIX_STR, makeMatrixVector(*i));
            }
        } else if (e->getType() == ELEMENT_TEXIMAGE) {
            auto* i = dynamic_cast<const TexImage*>(e);
            auto* image = new XmlTexNode(TAG_NAMES[TagType::TEXIMAGE], std::string(i->getBinaryData()));
            layer->addChild(image);

            image->setAttrib(xoj::xml_attrs::TEXT_STR, i->getText().c_str());
            if (isMatrixPositiveScaling(*i)) {
                // Save as file version 4 for backward compatibility
                Range r(i->getBoundingBox());
                image->setAttrib(xoj::xml_attrs::LEFT_POS_STR, r.minX);
                image->setAttrib(xoj::xml_attrs::TOP_POS_STR, r.minY);
                image->setAttrib(xoj::xml_attrs::RIGHT_POS_STR, r.maxX);
                image->setAttrib(xoj::xml_attrs::BOTTOM_POS_STR, r.maxY);
                // Add metadata to allow for lazy loading
                const auto& s = i->getNaturalSize();
                image->setAttrib(xoj::xml_attrs::NATURAL_SIZE_STR, std::vector<double>{s.width, s.height});
            } else {
                image->setAttrib(xoj::xml_attrs::MATRIX_STR, makeMatrixVector(*i));
            }
        } else if (e->getType() == ELEMENT_LINK) {
            auto* l = dynamic_cast<const Link*>(e);
            auto* link = new XmlTextNode(TAG_NAMES[TagType::LINK], l->getText());
            layer->addChild(link);

            const XojFont& f = l->getFont();

            link->setAttrib(xoj::xml_attrs::ALIGN_STR, TextAlignment::NAMES[l->getAlignment()]);
            link->setAttrib(xoj::xml_attrs::FONT_STR, f.getName().c_str());
            link->setAttrib(xoj::xml_attrs::SIZE_STR, f.getSize());
            link->setAttrib(xoj::xml_attrs::MATRIX_STR, makeMatrixVector(*l));
            link->setAttrib(xoj::xml_attrs::COLOR_STR, getColorStr(l->getColor()).c_str());
            link->setAttrib(xoj::xml_attrs::URL_STR, l->getUrl().c_str());
        }
    }
}

static fs::path getAttachmentPath(const fs::path& document, const fs::path& name) {
    return (fs::path(document) += ".") += name;
}

/// The reverse of getAttachmentPath()
static std::string getAttachmentName(const fs::path& document, const fs::path& attachment) {
    const auto name = attachment.filename().u8string().substr(document.filename().u8string().size() + 1);
    return std::string(char_cast(name));
}

/// The names for an attached PDF that cannot have the usual one, in the order in which they are used
static fs::path getOtherAttachedPdfPath(const fs::path& document, int number) {
    const auto name = xoj::util::OwnedCString::assumeOwnership(g_strdup_printf(OTHER_ATTACHED_PDF_NAME, number));
    return getAttachmentPath(document, name.get());
}
static constexpr int FIRST_OTHER_ATTACHED_PDF = 2;

fs::path SaveHandler::getAttachedPdfPath(const fs::path& document) {
    return getAttachmentPath(document, ATTACHED_PDF_NAME);
}

fs::path SaveHandler::getAttachedPdfPath(const fs::path& document, const Document* doc) {
    auto path = getAttachedPdfPath(document);
    if (doc->hasPdfCopyAt(path)) {
        return path;
    }
    std::error_code ec;
    for (int i = FIRST_OTHER_ATTACHED_PDF;; ++i) {
        auto other = getOtherAttachedPdfPath(document, i);
        if (!fs::exists(other, ec)) {
            return path;
        }
        if (doc->hasPdfCopyAt(other)) {
            return other;
        }
    }
}

void SaveHandler::visitPage(XmlNode* root, ConstPageRef p, const Document* doc, const fs::path& target) {
    auto* page = new XmlNode(TAG_NAMES[TagType::PAGE]);
    root->addChild(page);
    page->setAttrib(xoj::xml_attrs::WIDTH_STR, p->getWidth());
    page->setAttrib(xoj::xml_attrs::HEIGHT_STR, p->getHeight());

    auto* background = new XmlNode(TAG_NAMES[TagType::BACKGROUND]);
    page->addChild(background);

    writeBackgroundName(background, p);

    using xoj::xml_attrs::BackgroundType;
    using xoj::xml_attrs::Domain;

    if (p->getBackgroundType().isPdfPage()) {
        /**
         * ATTENTION! The original xournal can only read the XML if the attributes are in the right order!
         * DO NOT CHANGE THE ORDER OF THE ATTRIBUTES!
         */

        background->setAttrib(xoj::xml_attrs::TYPE_STR, BackgroundType::NAMES[BackgroundType::PDF]);
        if (!firstPdfPageVisited) {
            firstPdfPageVisited = true;

            if (doc->isAttachPdf()) {
                background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::ATTACH]);
                const auto pdfPath = getAttachedPdfPath(target, doc);
                background->setAttrib(xoj::xml_attrs::FILENAME_STR, getAttachmentName(target, pdfPath));
                this->attachedPdfNode = background;
                if (!doc->hasPdfCopyAt(pdfPath)) {
                    if (doc->getPdfDocument().isLoaded()) {
                        this->attachedPdf = doc->getPdfDocument();
                        this->loadedPdfPath = doc->getPdfFilepath();
                        for (const auto& [path, copy]: doc->getPdfCopies()) {
                            if (copy.isOriginal && path != this->loadedPdfPath) {
                                this->originalPdfCopies.emplace(path, copy.stamp);
                            }
                        }
                    } else if (auto path = doc->getPdfFilepath(); path.is_absolute()) {
                        // A relative path is the name of an attachment within a zip file
                        this->unloadedPdfPath = std::move(path);
                    }
                }
            } else {
                // "absolute" just means path. For backward compatibility, it is hard to change the word
                background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::ABSOLUTE]);
                auto normalizedPath = Util::encodeNonUtf8Path(Util::normalizeAssetPath(
                        doc->getPdfFilepath(), target.parent_path(), doc->getPathStorageMode()));
                background->setAttrib(xoj::xml_attrs::FILENAME_STR, normalizedPath.c_str());
            }
        }
        background->setAttrib(xoj::xml_attrs::PAGE_NUMBER_STR, p->getPdfPageNr() + 1);
    } else if (p->getBackgroundType().isImagePage()) {
        background->setAttrib(xoj::xml_attrs::TYPE_STR, BackgroundType::NAMES[BackgroundType::PIXMAP]);

        const auto& bgImg = p->getBackgroundImage();
        const GdkPixbuf* pixbuf = bgImg.getPixbuf();
        if (bgImg.isAttached() && pixbuf) {
            // Pages with the same image repeat the file name. Don't use Domain::CLONE: MoreXournal up to 0.2.1 and many
            // versions of Xournal++ show such pages without background.
            auto [it, isNew] = attachedImageNames.try_emplace(pixbuf);
            if (isNew) {
                it->second = xoj::util::OwnedCString::assumeOwnership(
                                     g_strdup_printf(ATTACHED_IMAGE_NAME, this->attachBgId++))
                                     .get();
                // Store the changed info to update the document in updateDocumentInfo()
                backgroundImages.emplace_back(ImageInfo{bgImg, fs::path(it->second)});
            }
            background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::ATTACH]);
            background->setAttrib(xoj::xml_attrs::FILENAME_STR, it->second);
        } else {
            // "absolute" just means path. For backward compatibility, it is hard to change the word
            background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::ABSOLUTE]);
            auto normalizedPath = Util::encodeNonUtf8Path(
                    Util::normalizeAssetPath(bgImg.getFilepath(), target.parent_path(), doc->getPathStorageMode()));
            background->setAttrib(xoj::xml_attrs::FILENAME_STR, normalizedPath.c_str());
        }
    } else {
        writeSolidBackground(background, p);
    }

    // no layer, but we need to write one layer, else the old Xournal cannot read the file
    if (p->getLayerCount() == 0) {
        auto* layer = new XmlNode(TAG_NAMES[TagType::LAYER]);
        page->addChild(layer);
    }

    for (const Layer* l: p->getLayersView()) {
        visitLayer(page, l);
    }
}

void SaveHandler::writeSolidBackground(XmlNode* background, ConstPageRef p) {
    using xoj::xml_attrs::BackgroundType;
    background->setAttrib(xoj::xml_attrs::TYPE_STR, BackgroundType::NAMES[BackgroundType::SOLID]);
    background->setAttrib(xoj::xml_attrs::COLOR_STR, getColorStr(p->getBackgroundColor()));
    background->setAttrib(xoj::xml_attrs::STYLE_STR,
                          PageTypeHandler::getStringForPageTypeFormat(p->getBackgroundType().format));

    // Not compatible with Xournal, so the background needs
    // to be changed to a basic one!
    if (!p->getBackgroundType().config.empty()) {
        background->setAttrib(xoj::xml_attrs::CONFIG_STR, p->getBackgroundType().config);
    }
}

void SaveHandler::writeBackgroundName(XmlNode* background, ConstPageRef p) {
    if (p->backgroundHasName()) {
        background->setAttrib(xoj::xml_attrs::NAME_STR, p->getBackgroundName());
    }
}

void SaveHandler::removeWithAttachments(const fs::path& document) {
    std::error_code ec;
    fs::remove(getAttachedPdfPath(document), ec);
    for (int i = FIRST_OTHER_ATTACHED_PDF; fs::remove(getOtherAttachedPdfPath(document, i), ec); ++i) {}
    for (int i = 1;; ++i) {
        const auto name = xoj::util::OwnedCString::assumeOwnership(g_strdup_printf(ATTACHED_IMAGE_NAME, i));
        if (!fs::remove(getAttachmentPath(document, name.get()), ec)) {
            break;
        }
    }
    fs::remove(document);
}

void SaveHandler::addErrorMessage(const std::string& msg) {
    if (!this->errorMessage.empty()) {
        this->errorMessage += "\n";
    }
    this->errorMessage += msg;
}

/// Unlike with fs::copy_file(), the new file keeps its own permissions, and an existing one is overwritten
static void copyContent(const fs::path& from, const fs::path& to) {
    const auto permissions = fs::status(to).permissions();
    fs::copy_file(from, to, fs::copy_options::overwrite_existing);
    fs::permissions(to, permissions | fs::perms::owner_write);  // It still has to be flushed
}

static std::string getWriteErrorMessage(const fs::path& path, const fs::filesystem_error& e) {
    auto msg = FS(_F("Error writing data to file: \"{1}\"") % path.u8string()) + "\n" + e.code().message();
    if (dynamic_cast<const xoj::util::TargetLostError*>(&e)) {
        msg += "\n" + FS(_F("The previous version of \"{1}\" is now called \"{2}\".") % e.path1().u8string() %
                         e.path2().u8string());
    }
    return msg;
}

void SaveHandler::saveTo(const fs::path& filepath, ProgressListener* listener) {
    xoj_assert(root);

    try {
        xoj::util::AtomicFile file(filepath);
        if (!writeDocument(file.getTempPath(), filepath, listener)) {
            return;
        }

        std::optional<xoj::util::AtomicFile> pdf;
        writePdf(filepath, pdf);
        std::list<xoj::util::AtomicFile> images;
        writeImages(filepath, images);
        if (!this->errorMessage.empty()) {
            return;
        }

        // Everything is written, now replace the old files
        if (pdf && commitAttachedPdf(filepath, *pdf) && !writeDocument(file.getTempPath(), filepath, listener)) {
            return;
        }
        for (auto& image: images) {
            image.commit();
        }
        this->savedStamp = file.commit();
    } catch (const fs::filesystem_error& e) {
        addErrorMessage(getWriteErrorMessage(filepath, e));
    }
}

bool SaveHandler::writeDocument(const fs::path& tempPath, const fs::path& filepath, ProgressListener* listener) {
    GzOutputStream out(tempPath);
    if (out.getLastError().empty()) {
        out.write("<?xml version=\"1.0\" standalone=\"no\"?>\n");
        root->writeOut(&out, listener);
        out.close();
    }
    if (!out.getLastError().empty()) {
        // The user does not know the temporary file
        std::string error = out.getLastError();
        const std::string tempName(char_cast(tempPath.u8string()));
        if (auto pos = error.find(tempName); pos != std::string::npos) {
            error.replace(pos, tempName.size(), char_cast(filepath.u8string()));
        }
        addErrorMessage(error);
        return false;
    }
    return true;
}

void SaveHandler::writePdf(const fs::path& document, std::optional<xoj::util::AtomicFile>& file) {
    this->writtenPdfPath = getAttachedPdfPath(document);
    if (this->attachedPdf) {
        file.emplace(this->writtenPdfPath);
        if (!writeAttachedPdf(file->getTempPath(), this->writtenPdfPath)) {
            file.reset();
            return;
        }
    } else if (std::error_code ec; fs::is_regular_file(this->unloadedPdfPath, ec) &&
                                   std::ifstream(this->unloadedPdfPath, std::ios::binary)) {
        // If it cannot be read there is nothing to copy, and that must not keep the user from saving the notes
        file.emplace(this->writtenPdfPath);
        copyContent(this->unloadedPdfPath, file->getTempPath());
    } else {
        return;
    }
    // It may be open in another window, and then Windows does not replace it
    if (const auto stamp = xoj::util::FileStamp::of(this->writtenPdfPath);
        stamp && Util::haveSameContent(file->getTempPath(), this->writtenPdfPath)) {
        this->writtenPdfStamp = stamp;
        file.reset();
    }
}

bool SaveHandler::writeAttachedPdf(const fs::path& tempPath, const fs::path& path) {
    this->isWrittenPdfOriginal = true;
    xoj::util::GErrorGuard error{};
    const bool saved = this->attachedPdf->save(tempPath, xoj::util::out_ptr(error));
    if (saved) {
        // Poppler does not notice write errors such as a full disk
        XojPdfDocument written;
        if (written.load(tempPath, "", xoj::util::out_ptr(error)) &&
            written.getPageCount() == this->attachedPdf->getPageCount()) {
            return true;
        }
    }

    // Poppler refuses to read a file that was changed in place since it was opened. That is no reason not to save the
    // notes.
    std::error_code ec;
    if (path == this->loadedPdfPath && fs::is_regular_file(path, ec)) {
        g_warning("Keeping the attached PDF \"%s\", which another program has changed: %s",
                  char_cast(path.u8string().c_str()), error ? error->message : "");
        this->isWrittenPdfOriginal = false;
        this->writtenPdfStamp = xoj::util::FileStamp::of(path);
        return false;
    }
    if (!saved && this->loadedPdfPath.is_absolute()) {
        for (const auto& [copy, stamp]: this->originalPdfCopies) {
            if (xoj::util::FileStamp::of(copy) == stamp) {
                copyContent(copy, tempPath);
                return true;
            }
        }
        // What is there now is the only version left
        if (fs::is_regular_file(this->loadedPdfPath, ec) && std::ifstream(this->loadedPdfPath, std::ios::binary)) {
            this->isWrittenPdfOriginal = false;
            this->warningMessage = FS(
                    _F("Another program has changed the PDF \"{1}\" since it was opened, and its old version does not "
                       "exist any more. Your notes were saved with the new version. Please check that they still "
                       "match its pages.") %
                    this->loadedPdfPath.u8string());
            copyContent(this->loadedPdfPath, tempPath);
            return true;
        }
        this->warningMessage =
                FS(_F("Your notes were saved without the PDF \"{1}\", because it cannot be read any more.") %
                   this->loadedPdfPath.u8string());
        return false;
    }
    addErrorMessage(
            FS(_F("Could not write background \"{1}\", {2}") % path.u8string() % (error ? error->message : "")));
    return false;
}

std::optional<xoj::util::FileStamp> SaveHandler::commitPdfFile(xoj::util::AtomicFile& file, const fs::path&) {
    return file.commit();
}

bool SaveHandler::commitAttachedPdf(const fs::path& document, xoj::util::AtomicFile& file) {
    try {
        this->writtenPdfStamp = commitPdfFile(file, this->writtenPdfPath);
        return false;
    } catch (const xoj::util::TargetLostError&) {
        throw;  // The user has to know where the old file is
    } catch (const fs::filesystem_error& e) {
        if (!this->attachedPdfNode || !fs::is_regular_file(this->writtenPdfPath)) {
            throw;
        }
        g_warning("Could not replace the attached PDF, so it gets another name: %s", e.what());
    }
    int number = FIRST_OTHER_ATTACHED_PDF;
    while (fs::exists(fs::symlink_status(getOtherAttachedPdfPath(document, number)))) {
        ++number;
    }
    this->writtenPdfPath = getOtherAttachedPdfPath(document, number);
    file.setTarget(this->writtenPdfPath);
    this->writtenPdfStamp = commitPdfFile(file, this->writtenPdfPath);
    this->attachedPdfNode->setAttrib(xoj::xml_attrs::FILENAME_STR, getAttachmentName(document, this->writtenPdfPath));
    return true;
}

void SaveHandler::writeImages(const fs::path& document, std::list<xoj::util::AtomicFile>& files) {
    for (const auto& info: backgroundImages) {
        const auto path = getAttachmentPath(document, info.newPath);
        const auto& tempPath = files.emplace_back(path).getTempPath();
        // Are we certain that does not modify the GdkPixbuf?
        xoj::util::GErrorGuard error{};
        if (!gdk_pixbuf_save(const_cast<GdkPixbuf*>(info.image.getPixbuf()), Util::toGFilename(tempPath).c_str(), "png",
                             xoj::util::out_ptr(error), nullptr)) {
            addErrorMessage(FS(_F("Could not write background \"{1}\", {2}") % path.u8string() %
                               (error ? error->message : "")));
        }
    }
}

void SaveHandler::updateDocumentInfo(Document* doc) {
    if (this->errorMessage.empty()) {
        for (auto& info: backgroundImages) {
            info.image.setFilepath(std::move(info.newPath));
        }
        backgroundImages.clear();
    }
    // The user may have chosen another PDF while this one was written
    if (this->attachedPdf && doc->getPdfDocument() == *this->attachedPdf) {
        doc->addPdfCopy(this->writtenPdfPath, this->writtenPdfStamp, this->isWrittenPdfOriginal);
    }
}


auto SaveHandler::getErrorMessage() -> const std::string& { return this->errorMessage; }
