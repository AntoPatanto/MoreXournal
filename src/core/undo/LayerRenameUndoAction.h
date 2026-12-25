/*
 * Xournal++
 *
 * Rename undo action for layer
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "model/PageRef.h"  // for PageRef

#include "UndoAction.h"  // for UndoAction

class Layer;
class Control;
class LayerController;

class LayerRenameUndoAction: public UndoAction {
public:
    /// @param layer the renamed layer, or nullptr for the background of the page
    LayerRenameUndoAction(LayerController* layerController, const PageRef& page, Layer* layer,
                          const std::string& newName, const std::string& oldName);
    ~LayerRenameUndoAction() override;

public:
    std::string getText() override;
    bool undo(Control* control) override;
    bool redo(Control* control) override;

private:
    void setName(Control* control, const std::string& name);

private:
    Layer* layer;
    LayerController* layerController;
    std::string newName;
    std::string oldName;
};
