/*
 * MoreXournal
 *
 * Tests of how the undo stack knows whether the document is saved
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>

#include <gtest/gtest.h>

#include "undo/UndoAction.h"
#include "undo/UndoRedoHandler.h"

namespace {
class DummyAction: public UndoAction {
public:
    DummyAction(): UndoAction("DummyAction") {}
    bool undo(Control*) override { return true; }
    bool redo(Control*) override { return true; }
    std::string getText() override { return "dummy"; }
};

void act(UndoRedoHandler& handler) { handler.addUndoAction(std::make_unique<DummyAction>()); }
}  // namespace

TEST(UndoRedoHandler, changesMadeWhileSavingStayUnsaved) {
    UndoRedoHandler handler(nullptr);
    EXPECT_FALSE(handler.isChanged());
    act(handler);
    const auto written = handler.currentState();
    act(handler);  // while the file is written
    handler.documentSaved(written);
    handler.documentAutosaved(written);
    EXPECT_TRUE(handler.isChanged());
    EXPECT_TRUE(handler.isChangedAutosave());

    handler.undo();
    EXPECT_FALSE(handler.isChanged());
    EXPECT_FALSE(handler.isChangedAutosave());
    handler.undo();
    EXPECT_TRUE(handler.isChanged());
}

TEST(UndoRedoHandler, undoingEverythingInANewDocumentLeavesItUnchanged) {
    UndoRedoHandler handler(nullptr);
    act(handler);
    EXPECT_TRUE(handler.isChanged());
    handler.undo();
    EXPECT_FALSE(handler.isChanged());
}
