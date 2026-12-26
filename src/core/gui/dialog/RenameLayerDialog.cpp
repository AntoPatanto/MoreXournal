#include "RenameLayerDialog.h"

#include <memory>    // for allocator, make_unique
#include <optional>  // for optional
#include <string>    // for string
#include <utility>   // for move

#include <glib-object.h>  // for G_CALLBACK, g_signal_connect

#include "control/layer/LayerController.h"  // for LayerController
#include "gui/Builder.h"
#include "model/Layer.h"                 // for Layer
#include "model/PageRef.h"               // for PageRef
#include "model/XojPage.h"               // for XojPage
#include "undo/LayerRenameUndoAction.h"  // for LayerRenameUndoAction
#include "undo/UndoRedoHandler.h"        // for UndoRedoHandler
#include "util/gtk4_helper.h"

class GladeSearchpath;

constexpr auto UI_FILE = "renameLayerDialog.glade";
constexpr auto UI_DIALOG_NAME = "renameLayerDialog";

RenameLayerDialog::RenameLayerDialog(GladeSearchpath* gladeSearchPath, UndoRedoHandler* undo, LayerController* lc):
        lc(lc), undo(undo) {
    Builder builder(gladeSearchPath, UI_FILE);
    window.reset(GTK_WINDOW(builder.get(UI_DIALOG_NAME)));
    layerNameEntry = GTK_ENTRY(builder.get("layerNameEntry"));

    gtk_editable_set_text(GTK_EDITABLE(layerNameEntry), lc->getCurrentLayerName().c_str());

    g_signal_connect_swapped(builder.get("btCancel"), "clicked", G_CALLBACK(gtk_window_close), this->window.get());
    g_signal_connect_swapped(builder.get("btOk"), "clicked", G_CALLBACK(+[](RenameLayerDialog* self) {
                                 std::string newName = gtk_editable_get_text(GTK_EDITABLE(self->layerNameEntry));

                                 // getSelectedLayer() is the lowest layer when the background (id 0) is selected
                                 PageRef page = self->lc->getCurrentPage();
                                 Layer* layer = self->lc->getCurrentLayerId() > 0 ? page->getSelectedLayer() : nullptr;
                                 std::optional<std::string> oldName;
                                 if (layer ? layer->hasName() : page->backgroundHasName()) {
                                     oldName = layer ? layer->getName() : page->getBackgroundName();
                                 }
                                 self->undo->addUndoAction(std::make_unique<LayerRenameUndoAction>(
                                         self->lc, page, layer, newName, std::move(oldName)));

                                 self->lc->setCurrentLayerName(newName);
                                 gtk_window_close(self->window.get());
                             }),
                             this);
}
