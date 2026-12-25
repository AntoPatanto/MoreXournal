#include "RemoveLayerUndoAction.h"

#include "control/layer/LayerController.h"  // for LayerController
#include "model/Layer.h"                    // for Layer, Layer::Index
#include "model/PageRef.h"                  // for PageRef
#include "undo/UndoAction.h"                // for UndoAction
#include "util/i18n.h"                      // for _

RemoveLayerUndoAction::RemoveLayerUndoAction(LayerController* layerController, const PageRef& page, Layer* layer,
                                             Layer::Index layerPos, Layer* replacement):
        UndoAction("RemoveLayerUndoAction"),
        layerController(layerController),
        layer(layer),
        layerPos(layerPos),
        replacement(replacement) {
    this->page = page;
}

RemoveLayerUndoAction::~RemoveLayerUndoAction() {
    if (!this->undone) {
        // The layer was NOT undone, also NOT restored
        delete this->layer;
    } else {
        delete this->replacement;
    }
    this->layer = nullptr;
}

auto RemoveLayerUndoAction::getText() -> std::string { return _("Delete layer"); }

auto RemoveLayerUndoAction::undo(Control* control) -> bool {
    layerController->insertLayer(this->page, this->layer, this->layerPos);
    if (this->replacement) {
        layerController->removeLayer(this->page, this->replacement);
    }
    this->undone = true;

    return true;
}

auto RemoveLayerUndoAction::redo(Control* control) -> bool {
    if (this->replacement) {
        // Before removing the layer, so that the page doesn't create yet another replacement
        layerController->insertLayer(this->page, this->replacement, 0);
    }
    layerController->removeLayer(page, layer);
    this->undone = false;

    return true;
}
