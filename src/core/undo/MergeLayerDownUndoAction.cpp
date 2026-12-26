#include "MergeLayerDownUndoAction.h"

#include <memory>  // for __shared_ptr_access
#include <utility>
#include <vector>  // for vector

#include "control/layer/LayerController.h"  // for LayerController
#include "model/Layer.h"                    // for Layer, Layer::Index
#include "model/PageRef.h"                  // for PageRef
#include "model/XojPage.h"                  // for XojPage
#include "undo/UndoAction.h"                // for UndoAction
#include "util/i18n.h"                      // for _

class Element;

namespace xoj {

auto refElementContainer(const std::vector<ElementPtr>& elements) -> std::vector<Element*>;

}  // namespace xoj

MergeLayerDownUndoAction::MergeLayerDownUndoAction(LayerController* layerController, const PageRef& page,
                                                   Layer* upperLayer, Layer::Index upperLayerPos, Layer* lowerLayer,
                                                   size_t selectedPage):
        UndoAction("MergeLayerDownUndoAction"),
        layerController(layerController),
        upperLayer(upperLayer),
        upperLayerElements(this->upperLayer->getElementsView().clone()),
        upperLayerPos(upperLayerPos),
        upperLayerID(upperLayerPos + 1),
        lowerLayer(lowerLayer),
        lowerLayerID(upperLayerPos),
        selectedPage(selectedPage) {
    this->page = page;
}

MergeLayerDownUndoAction::~MergeLayerDownUndoAction() {
    if (!this->undone) {
        // The upper layer is empty and no longer in the page
        delete this->upperLayer;
    }
}

auto MergeLayerDownUndoAction::getText() -> std::string { return _("Merge layer down"); }

auto MergeLayerDownUndoAction::undo(Control* control) -> bool {
    layerController->moveElementsFromLayerToFreeLayer(this->page, this->lowerLayer, this->upperLayerElements,
                                                      this->upperLayer, this->upperLayerPos);
    this->page->setSelectedLayerId(this->upperLayerID);
    layerController->fireRebuildLayerMenu();  // Again, now with the right layer
    this->undone = true;

    return true;
}

auto MergeLayerDownUndoAction::redo(Control* control) -> bool {
    layerController->mergeLayers(this->page, this->lowerLayer, this->upperLayer);
    this->page->setSelectedLayerId(this->lowerLayerID);
    layerController->fireRebuildLayerMenu();  // Again, now with the right layer
    this->undone = false;

    return true;
}
