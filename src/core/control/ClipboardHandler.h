/*
 * Xournal++
 *
 * The main Control
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <limits>  // for numeric_limits
#include <memory>  // for shared_ptr, weak_ptr
#include <string>  // for string

#include <gdk-pixbuf/gdk-pixbuf.h>  // for GdkPixbuf
#include <gdk/gdk.h>                // for GdkAtom, GdkEvent
#include <glib.h>                   // for gchar, gulong
#include <gtk/gtk.h>                // for GtkClipboard, GtkSelectionData

class ObjectInputStream;
class EditSelection;

class ClipboardListener {
public:
    virtual void clipboardCutCopyEnabled(bool enabled) = 0;
    virtual void clipboardPasteEnabled(bool enabled) = 0;
    virtual void clipboardPasteText(std::string text) = 0;
    virtual void clipboardPasteImage(GdkPixbuf* img) = 0;
    virtual void clipboardPasteXournal(ObjectInputStream& in) = 0;
    virtual void deleteSelection() = 0;

    virtual ~ClipboardListener();
};

class ClipboardHandler {
public:
    ClipboardHandler(ClipboardListener* listener, GtkWidget* widget);
    virtual ~ClipboardHandler();

public:
    bool paste();
    bool cut();
    bool copy();

    void setSelection(EditSelection* selection);

    void setCopyCutEnabled(bool enabled);

private:
    static void ownerChangedCallback(GtkClipboard* clip, GdkEvent* event, ClipboardHandler* handler);
    void clipboardUpdated(GdkAtom atom);
    static void receivedClipboardContents(GtkClipboard* clipboard, GtkSelectionData* selectionData, gpointer request);

    void dispatchPaste();

    using Request = std::weak_ptr<ClipboardHandler*>;
    /// The user data for a request to the clipboard. The reply may arrive after this handler has been destroyed.
    gpointer newRequest() const;
    /// To be called once per reply. Returns nullptr if the handler is gone.
    static ClipboardHandler* finishRequest(gpointer request);

    static void pasteClipboardContents(GtkClipboard* clipboard, GtkSelectionData* selectionData, gpointer request);
    static void pasteClipboardImage(GtkClipboard* clipboard, GdkPixbuf* pixbuf, gpointer request);

    static void pasteClipboardText(GtkClipboard* clipboard, const gchar* text, gpointer request);

private:
    /// Expires with this handler
    std::shared_ptr<ClipboardHandler*> self = std::make_shared<ClipboardHandler*>(this);

    ClipboardListener* listener = nullptr;
    GtkClipboard* clipboard = nullptr;
    gulong handlerId = std::numeric_limits<gulong>::max();

    EditSelection* selection = nullptr;

    bool containsText = false;
    bool containsXournal = false;
    bool containsImage = false;
    bool pastePending = false;
};
