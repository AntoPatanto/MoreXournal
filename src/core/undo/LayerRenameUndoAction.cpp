#include "LayerRenameUndoAction.h"

#include <utility>  // for move

#include "control/Control.h"
#include "control/layer/LayerController.h"  // for LayerController
#include "model/Document.h"
#include "model/Layer.h"                    // for Layer
#include "model/XojPage.h"                  // for XojPage
#include "undo/UndoAction.h"                // for UndoAction
#include "util/i18n.h"                      // for _

LayerRenameUndoAction::LayerRenameUndoAction(LayerController* layerController, const PageRef& page, Layer* layer,
                                             std::string newName, std::optional<std::string> oldName):
        UndoAction("LayerUndoAction"),
        layer(layer),
        layerController(layerController),
        newName(std::move(newName)),
        oldName(std::move(oldName)) {
    this->page = page;
}

LayerRenameUndoAction::~LayerRenameUndoAction() = default;

auto LayerRenameUndoAction::getText() -> std::string { return _("Rename layer"); };

void LayerRenameUndoAction::setName(Control* control, const std::optional<std::string>& name) {
    Document* doc = control->getDocument();
    doc->lock();
    if (layer) {
        layer->setName(name);
    } else {
        page->setBackgroundName(name);
    }
    doc->unlock();
    layerController->fireRebuildLayerMenu();
}

auto LayerRenameUndoAction::undo(Control* control) -> bool {
    setName(control, oldName);
    return true;
}

auto LayerRenameUndoAction::redo(Control* control) -> bool {
    setName(control, newName);
    return true;
}
