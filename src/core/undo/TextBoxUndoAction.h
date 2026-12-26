/*
 * Xournal++
 *
 * Undo action for insert (write text, draw stroke...)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "model/Element.h"  // for Element, Element::Index
#include "model/PageRef.h"  // for PageRef

#include "UndoAction.h"  // for UndoAction

class Layer;
class Control;

class TextBoxUndoAction: public UndoAction {
public:
    /// @param oldPosition The index oldelement had in the layer
    TextBoxUndoAction(const PageRef& page, Layer* layer, Element* element, ElementPtr oldelement,
                      Element::Index oldPosition);
    ~TextBoxUndoAction() override;

public:
    auto undo(Control* control) -> bool override;
    auto redo(Control* control) -> bool override;

    auto getText() -> std::string override;

private:
    Layer* layer;
    Element* element;
    ElementPtr oldelement;
    Element::Index oldPosition;
};
