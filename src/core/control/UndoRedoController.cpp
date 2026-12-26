#include "UndoRedoController.h"

#include <algorithm>  // for copy, max, sort
#include <cstddef>    // for size_t
#include <iterator>   // for back_insert_iterator, back_...
#include <mutex>      // for unique_lock

#include "control/tools/EditSelection.h"  // for EditSelection
#include "gui/MainWindow.h"               // for MainWindow
#include "gui/PageView.h"                 // for XojPageView
#include "gui/XournalView.h"              // for XournalView
#include "model/Document.h"               // for Document
#include "model/ElementInsertionPosition.h"
#include "model/Layer.h"           // for Layer
#include "model/PageRef.h"         // for PageRef
#include "model/XojPage.h"         // for XojPage
#include "undo/UndoRedoHandler.h"  // for UndoRedoHandler

#include "Control.h"  // for Control

UndoRedoController::UndoRedoController(Control* control): control(control) {}

UndoRedoController::~UndoRedoController() = default;

void UndoRedoController::before() {
    EditSelection* selection = control->getWindow()->getXournal()->getSelection();
    if (selection != nullptr) {
        page = selection->getView()->getPage();
        elements = selection->getElementsView().clone();
        transient = selection->isTransient();
    }

    control->clearSelectionEndText();
}

void UndoRedoController::after() {
    // Restore selection, if any

    if (!page) {
        // No page - no selection
        return;
    }

    Document* doc = control->getDocument();

    // Not the current page: the user may have scrolled away, and undoing may have changed it
    std::unique_lock lock(*doc);
    size_t pageNo = doc->indexOf(page);
    XojPageView* view = control->getWindow()->getXournal()->getViewFor(pageNo);

    if (!view) {
        // The page may have been undone
        return;
    }

    // The action may have changed the selected layer. A selection must be on the selected layer, so elements of another
    // layer are left alone.
    Layer* layer = page->getSelectedLayer();
    InsertionOrderRef remainingElements;
    for (const Element* e: elements) {
        // Test, if the element has been removed since
        if (auto pos = layer->indexOf(e); pos != -1) {
            remainingElements.emplace_back(e, pos);
        }
    }
    // They have the order of the selection, which undoing "Send to back" and the like changes
    std::sort(remainingElements.begin(), remainingElements.end());
    if (!remainingElements.empty()) {
        auto removedElements = layer->removeElementsAt(remainingElements);
        lock.unlock();  // For all other paths, the lock is released via ~unique_lock()
        auto [sel, bounds] =
                SelectionFactory::createFromFloatingElements(control, page, layer, view, std::move(removedElements));
        sel->setTransient(transient);
        control->getWindow()->getXournal()->setSelection(sel.release());
        page->fireRangeChanged(bounds);
    }
}

void UndoRedoController::undo(Control* control) {
    UndoRedoController handler(control);
    handler.before();

    control->getUndoRedoHandler()->undo();

    handler.after();
}

void UndoRedoController::redo(Control* control) {
    UndoRedoController handler(control);
    handler.before();

    control->getUndoRedoHandler()->redo();

    handler.after();
}
