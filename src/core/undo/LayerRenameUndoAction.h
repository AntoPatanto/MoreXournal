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

#include <optional>  // for optional
#include <string>    // for string

#include "model/PageRef.h"  // for PageRef

#include "UndoAction.h"  // for UndoAction

class Layer;
class Control;
class LayerController;

class LayerRenameUndoAction: public UndoAction {
public:
    /// @param layer the renamed layer, or nullptr for the background of the page
    /// @param oldName no value if it had the default name, which depends on the language and the order of the layers
    LayerRenameUndoAction(LayerController* layerController, const PageRef& page, Layer* layer, std::string newName,
                          std::optional<std::string> oldName);
    ~LayerRenameUndoAction() override;

public:
    std::string getText() override;
    bool undo(Control* control) override;
    bool redo(Control* control) override;

private:
    void setName(Control* control, const std::optional<std::string>& name);

private:
    Layer* layer;
    LayerController* layerController;
    std::string newName;
    std::optional<std::string> oldName;
};
