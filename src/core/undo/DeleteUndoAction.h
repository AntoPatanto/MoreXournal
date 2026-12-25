/*
 * Xournal++
 *
 * Undo action for delete (eraser, delete)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "model/Element.h"  // for Element, Element::Index
#include "model/PageRef.h"  // for PageRef

#include "PageLayerPosEntry.h"  // for PageLayerPosEntry
#include "UndoAction.h"         // for UndoAction

class Control;
class Layer;

class DeleteUndoAction: public UndoAction {
public:
    DeleteUndoAction(const PageRef& page, bool eraser);

public:
    bool undo(Control* control) override;
    bool redo(Control* control) override;

    /**
     * @param pos The index e had when it was removed, i.e. after the removal of the elements added before it. Undo
     * therefore puts the elements back in reverse order.
     */
    void addElement(Layer* layer, ElementPtr e, Element::Index pos);

    std::string getText() override;

private:
    std::vector<PageLayerPosEntry<Element>> elements{};
    bool eraser = true;
};
