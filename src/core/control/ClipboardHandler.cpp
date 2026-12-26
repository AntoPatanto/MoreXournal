#include "ClipboardHandler.h"

#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <set>         // for multiset, operator!=
#include <utility>     // for move
#include <vector>      // for vector

#include <cairo-svg.h>      // for cairo_svg_surface_c...
#include <cairo.h>          // for cairo_create, cairo...
#include <gdk/gdkpixbuf.h>  // for gdk_pixbuf_get_from_surface
#include <glib-object.h>    // for g_object_unref, g_s...

#include "control/tools/EditSelection.h"          // for EditSelection
#include "model/Element.h"                        // for Element, ELEMENT_TEXT
#include "model/ElementContainer.h"               // for ElementContainer
#include "model/Text.h"                           // for Text
#include "util/Range.h"                           // for Range
#include "util/Util.h"                            // for DPI_NORMALIZATION_F...
#include "util/gtk4_helper.h"                     // for gtk_widget_get_clipboard
#include "util/safe_casts.h"                      // for as_unsigned
#include "util/serializing/BinObjectEncoding.h"   // for BinObjectEncoding
#include "util/serializing/ObjectInputStream.h"   // for ObjectInputStream
#include "util/serializing/ObjectOutputStream.h"  // for ObjectOutputStream
#include "view/ElementContainerView.h"            // for ElementContainerView
#include "view/View.h"                            // for Context

#include "config.h"  // for PROJECT_STRING

using std::string;

ClipboardListener::~ClipboardListener() = default;

ClipboardHandler::ClipboardHandler(ClipboardListener* listener, GtkWidget* widget) {
    this->listener = listener;
    this->clipboard = gtk_widget_get_clipboard(widget);

    this->handlerId = g_signal_connect(this->clipboard, "owner-change", G_CALLBACK(&ownerChangedCallback), this);

    this->listener->clipboardCutCopyEnabled(false);

    gtk_clipboard_request_contents(clipboard, gdk_atom_intern_static_string("TARGETS"),
                                   reinterpret_cast<GtkClipboardReceivedFunc>(receivedClipboardContents), newRequest());
}

ClipboardHandler::~ClipboardHandler() { g_signal_handler_disconnect(this->clipboard, this->handlerId); }

static GdkAtom atomXournal = gdk_atom_intern_static_string("application/xournal");

auto ClipboardHandler::paste() -> bool {
    /* The content flags below may be outdated: the owner-change signal is not emitted at all on MacOS and under X11
     * with no XFIXES extension, and is unreliable on Windows as well. So request the target list again and dispatch
     * the paste from receivedClipboardContents, once the fresh flags are available.
     * See https://docs.gtk.org/gdk3/struct.EventOwnerChange.html and
     * https://gitlab.gnome.org/GNOME/gtk/-/issues/1757 */
    this->pastePending = true;
    gtk_clipboard_request_contents(clipboard, gdk_atom_intern_static_string("TARGETS"),
                                   reinterpret_cast<GtkClipboardReceivedFunc>(receivedClipboardContents), newRequest());
    return true;
}

auto ClipboardHandler::cut() -> bool {
    bool result = this->copy();
    this->listener->deleteSelection();

    return result;
}

auto ElementCompareFunc(const Element* a, const Element* b) -> bool {
    const auto& pa = a->getOrigin();
    const auto& pb = b->getOrigin();
    return pa.y < pb.y || (pa.y == pb.y && pa.x < pb.x);
}

static GdkAtom atomSvg1 = gdk_atom_intern_static_string("image/svg");
static GdkAtom atomSvg2 = gdk_atom_intern_static_string("image/svg+xml");

/// What a target of the clipboard is served with
enum TargetInfo : guint { TARGET_TEXT, TARGET_IMAGE, TARGET_SVG, TARGET_XOURNAL };

// The contents of the clipboard
class ClipboardContents {
public:
    ClipboardContents(string text, GdkPixbuf* image, string svg, GString* str) {
        this->text = std::move(text);
        this->image = image;
        this->svg = std::move(svg);
        this->str = str;
    }

    ~ClipboardContents() {
        g_object_unref(this->image);
        g_string_free(this->str, true);
    }


    static void getFunction(GtkClipboard* clipboard, GtkSelectionData* selection, guint info,
                            ClipboardContents* contents) {
        GdkAtom target = gtk_selection_data_get_target(selection);

        switch (info) {
            case TARGET_TEXT:  // GTK converts to the encoding of the target
                gtk_selection_data_set_text(selection, contents->text.c_str(), -1);
                break;
            case TARGET_IMAGE:  // GTK converts to the format of the target
                gtk_selection_data_set_pixbuf(selection, contents->image);
                break;
            case TARGET_SVG:
                gtk_selection_data_set(selection, target, 8, reinterpret_cast<guchar const*>(contents->svg.c_str()),
                                       static_cast<gint>(contents->svg.length()));
                break;
            case TARGET_XOURNAL:
                gtk_selection_data_set(selection, target, 8, reinterpret_cast<guchar*>(contents->str->str),
                                       static_cast<gint>(contents->str->len));
                break;
            default:
                g_warning("ClipboardHandler: unknown target %u", info);
        }
    }

    static void clearFunction(GtkClipboard* clipboard, ClipboardContents* contents) { delete contents; }

private:
    string text;
    GdkPixbuf* image;
    string svg;
    GString* str;
};

static auto svgWriteFunction(GString* string, const unsigned char* data, unsigned int length) -> cairo_status_t {
    g_string_append_len(string, reinterpret_cast<const gchar*>(data), length);
    return CAIRO_STATUS_SUCCESS;
}

namespace {
class TransformedElements final: public ElementContainer {
public:
    explicit TransformedElements(const EditSelection& selection): elements(selection.cloneTransformedElements()) {}

    void forEachElement(std::function<void(const Element*)> f) const override {
        for (const auto& e: this->elements) {
            f(e.get());
        }
    }

private:
    std::vector<ElementPtr> elements;
};
}  // namespace

auto ClipboardHandler::copy() -> bool {
    if (!this->selection) {
        return false;
    }

    /////////////////////////////////////////////////////////////////
    // prepare xournal contents
    /////////////////////////////////////////////////////////////////

    ObjectOutputStream out(new BinObjectEncoding());

    out.writeString(PROJECT_STRING);

    this->selection->serialize(out);

    /////////////////////////////////////////////////////////////////
    // prepare text contents
    /////////////////////////////////////////////////////////////////

    std::multiset<const Text*, decltype(&ElementCompareFunc)> textElements(ElementCompareFunc);

    for (const Element* e: this->selection->getElementsView()) {
        if (e->getType() == ELEMENT_TEXT) {
            textElements.insert(dynamic_cast<const Text*>(e));
        }
    }

    string text{};
    for (const Text* t: textElements) {
        if (!text.empty()) {
            text += "\n";
        }
        text += t->getText();
    }

    /////////////////////////////////////////////////////////////////
    // prepare image contents: PNG
    /////////////////////////////////////////////////////////////////

    // Other programs must get the elements as they are displayed, with the pending scaling and rotation
    const TransformedElements elements(*this->selection);
    Range bounds;
    elements.forEachElement([&bounds](const Element* e) { bounds = bounds.unite(Range(e->getBoundingBox())); });
    bounds.addPadding(EditSelection::PADDING);

    double dpiFactor = 1.0 / Util::DPI_NORMALIZATION_FACTOR * 300.0;

    int width = static_cast<int>(bounds.getWidth() * dpiFactor);
    int height = static_cast<int>(bounds.getHeight() * dpiFactor);
    cairo_surface_t* surfacePng = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cairo_t* crPng = cairo_create(surfacePng);
    cairo_scale(crPng, dpiFactor, dpiFactor);

    cairo_translate(crPng, -bounds.minX, -bounds.minY);

    xoj::view::ElementContainerView view(&elements);
    view.draw(xoj::view::Context::createDefault(crPng));

    cairo_destroy(crPng);

    GdkPixbuf* image = gdk_pixbuf_get_from_surface(surfacePng, 0, 0, width, height);

    cairo_surface_destroy(surfacePng);

    /////////////////////////////////////////////////////////////////
    // prepare image contents: SVG
    /////////////////////////////////////////////////////////////////

    GString* svgString = g_string_sized_new(1048576);  // 1MB

    cairo_surface_t* surfaceSVG = cairo_svg_surface_create_for_stream(
            reinterpret_cast<cairo_write_func_t>(svgWriteFunction), svgString, bounds.getWidth(), bounds.getHeight());
    cairo_t* crSVG = cairo_create(surfaceSVG);

    cairo_translate(crSVG, -bounds.minX, -bounds.minY);
    view.draw(xoj::view::Context::createDefault(crSVG));

    cairo_surface_destroy(surfaceSVG);
    cairo_destroy(crSVG);

    /////////////////////////////////////////////////////////////////
    // copy to clipboard
    /////////////////////////////////////////////////////////////////

    GtkTargetList* list = gtk_target_list_new(nullptr, 0);
    GtkTargetEntry* targets = nullptr;
    int n_targets = 0;

    // if we have text elements...
    if (!text.empty()) {
        gtk_target_list_add_text_targets(list, TARGET_TEXT);
    }
    // we always copy an image to clipboard
    gtk_target_list_add_image_targets(list, TARGET_IMAGE, true);
    gtk_target_list_add(list, atomSvg1, 0, TARGET_SVG);
    gtk_target_list_add(list, atomSvg2, 0, TARGET_SVG);
    gtk_target_list_add(list, atomXournal, 0, TARGET_XOURNAL);

    targets = gtk_target_table_new_from_list(list, &n_targets);

    auto* contents = new ClipboardContents(text, image, svgString->str, out.stealData());

    gtk_clipboard_set_with_data(this->clipboard, targets, static_cast<guint>(n_targets),
                                reinterpret_cast<GtkClipboardGetFunc>(ClipboardContents::getFunction),
                                reinterpret_cast<GtkClipboardClearFunc>(ClipboardContents::clearFunction), contents);
    gtk_clipboard_set_can_store(this->clipboard, nullptr, 0);

    gtk_target_table_free(targets, n_targets);
    gtk_target_list_unref(list);

    g_string_free(svgString, true);

    return true;
}

void ClipboardHandler::setSelection(EditSelection* selection) {
    this->selection = selection;

    this->listener->clipboardCutCopyEnabled(selection != nullptr);
}

void ClipboardHandler::setCopyCutEnabled(bool enabled) {
    if (enabled) {
        listener->clipboardCutCopyEnabled(true);
    } else if (!selection) {
        listener->clipboardCutCopyEnabled(false);
    }
}

void ClipboardHandler::ownerChangedCallback(GtkClipboard* clip, GdkEvent* event, ClipboardHandler* handler) {
    if (gdk_event_get_event_type(event) == GDK_OWNER_CHANGE) {
        handler->clipboardUpdated(event->owner_change.selection);
    }
}

void ClipboardHandler::clipboardUpdated(GdkAtom atom) {
    gtk_clipboard_request_contents(clipboard, gdk_atom_intern_static_string("TARGETS"),
                                   reinterpret_cast<GtkClipboardReceivedFunc>(receivedClipboardContents), newRequest());
}

auto ClipboardHandler::newRequest() const -> gpointer { return new Request(this->self); }

auto ClipboardHandler::finishRequest(gpointer request) -> ClipboardHandler* {
    const std::unique_ptr<Request> owned(static_cast<Request*>(request));
    const auto handler = owned->lock();
    return handler ? *handler : nullptr;
}

void ClipboardHandler::pasteClipboardImage(GtkClipboard* clipboard, GdkPixbuf* pixbuf, gpointer request) {
    ClipboardHandler* handler = finishRequest(request);
    if (!handler) {
        return;
    }
    if (pixbuf) {
        handler->listener->clipboardPasteImage(pixbuf);
    } else {
        g_warning("Trying to paste image, but pixbuf is null");
    }
}

void ClipboardHandler::pasteClipboardContents(GtkClipboard* clipboard, GtkSelectionData* selectionData,
                                              gpointer request) {
    ClipboardHandler* handler = finishRequest(request);
    if (!handler) {
        return;
    }
    ObjectInputStream in;

    if (in.read(reinterpret_cast<const char*>(gtk_selection_data_get_data(selectionData)),
                as_unsigned(gtk_selection_data_get_length(selectionData)))) {
        handler->listener->clipboardPasteXournal(in);
    }
}

void ClipboardHandler::pasteClipboardText(GtkClipboard* clipboard, const gchar* text, gpointer request) {
    ClipboardHandler* handler = finishRequest(request);
    if (!handler) {
        return;
    }
    if (text) {
        handler->listener->clipboardPasteText(text);
    }
}

auto gtk_selection_data_targets_include_xournal(GtkSelectionData* selection_data) -> gboolean {
    GdkAtom* targets = nullptr;
    gint n_targets = 0;
    gboolean result = false;

    if (gtk_selection_data_get_targets(selection_data, &targets, &n_targets)) {
        for (int i = 0; i < n_targets; i++) {
            if (targets[i] == atomXournal) {
                result = true;
                break;
            }
        }
        g_free(targets);
    }

    return result;
}

void ClipboardHandler::receivedClipboardContents(GtkClipboard* clipboard, GtkSelectionData* selectionData,
                                                 gpointer request) {
    ClipboardHandler* handler = finishRequest(request);
    if (!handler) {
        return;
    }
    handler->containsText = gtk_selection_data_targets_include_text(selectionData);
    handler->containsXournal = gtk_selection_data_targets_include_xournal(selectionData);
    handler->containsImage = gtk_selection_data_targets_include_image(selectionData, false);

    handler->listener->clipboardPasteEnabled(handler->containsText || handler->containsXournal ||
                                             handler->containsImage);

    if (handler->pastePending) {
        handler->pastePending = false;
        handler->dispatchPaste();
    }
}

void ClipboardHandler::dispatchPaste() {
    // Priority: xournal native format > text > image
    if (this->containsXournal) {
        gtk_clipboard_request_contents(this->clipboard, atomXournal,
                                       reinterpret_cast<GtkClipboardReceivedFunc>(pasteClipboardContents),
                                       newRequest());
    } else if (this->containsText) {
        gtk_clipboard_request_text(this->clipboard, reinterpret_cast<GtkClipboardTextReceivedFunc>(pasteClipboardText),
                                   newRequest());
    } else if (this->containsImage) {
        gtk_clipboard_request_image(this->clipboard,
                                    reinterpret_cast<GtkClipboardImageReceivedFunc>(pasteClipboardImage), newRequest());
    }
}
