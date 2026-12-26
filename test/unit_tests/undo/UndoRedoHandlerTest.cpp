/*
 * MoreXournal
 *
 * Tests of the undo stack: which states count as saved, and what a full stack does to that
 *
 * @license GNU GPLv2 or later
 */

#include <cstddef>  // for size_t
#include <memory>   // for make_unique
#include <new>      // for operator new, operator delete
#include <string>   // for string

#include <gtest/gtest.h>

#include "undo/UndoAction.h"
#include "undo/UndoRedoHandler.h"

namespace {
constexpr size_t MAX_UNDO = 1000;

/// Always gets the memory of the action deleted last, which malloc only does sometimes
class DummyAction: public UndoAction {
public:
    DummyAction(): UndoAction("DummyAction") {}
    bool undo(Control*) override { return true; }
    bool redo(Control*) override { return true; }
    std::string getText() override { return "dummy"; }

    static void* operator new(size_t size) {
        if (freed) {
            void* p = freed;
            freed = nullptr;
            return p;
        }
        return ::operator new(size);
    }
    static void operator delete(void* p) {
        ::operator delete(freed);
        freed = p;
    }

private:
    static inline void* freed = nullptr;
};

void add(UndoRedoHandler& handler, size_t n = 1) {
    for (size_t i = 0; i < n; i++) {
        handler.addUndoAction(std::make_unique<DummyAction>());
    }
}

size_t undoAll(UndoRedoHandler& handler) {
    size_t n = 0;
    for (; handler.canUndo(); n++) {
        handler.undo();
    }
    return n;
}
}  // namespace

TEST(UndoRedoHandler, savedStateFollowsUndoAndRedo) {
    UndoRedoHandler handler(nullptr);
    EXPECT_FALSE(handler.isChanged());
    add(handler, 2);
    EXPECT_TRUE(handler.isChanged());
    handler.documentSaved(handler.currentState());
    EXPECT_FALSE(handler.isChanged());
    EXPECT_TRUE(handler.isChangedAutosave());
    handler.undo();
    EXPECT_TRUE(handler.isChanged());
    handler.redo();
    EXPECT_FALSE(handler.isChanged());
    undoAll(handler);
    EXPECT_TRUE(handler.isChanged());
    handler.documentSaved(handler.currentState());
    EXPECT_FALSE(handler.isChanged());
}

TEST(UndoRedoHandler, newActionAtTheAddressOfTheSavedOneIsAChange) {
    UndoRedoHandler handler(nullptr);
    add(handler);
    handler.documentSaved(handler.currentState());
    handler.documentAutosaved(handler.currentState());
    handler.undo();
    // The first new action deletes the undone one, the second one gets its address
    for (int i = 0; i < 3; i++) {
        add(handler);
        EXPECT_TRUE(handler.isChanged()) << "after action " << i;
        EXPECT_TRUE(handler.isChangedAutosave()) << "after action " << i;
    }
}

TEST(UndoRedoHandler, fullStackKeepsTheLatestActions) {
    UndoRedoHandler handler(nullptr);
    add(handler, MAX_UNDO + 50);
    EXPECT_EQ(undoAll(handler), MAX_UNDO);
    for (size_t i = 0; i < MAX_UNDO; i++) {
        ASSERT_TRUE(handler.canRedo());
        handler.redo();
    }
    EXPECT_FALSE(handler.canRedo());
}

TEST(UndoRedoHandler, undoingEverythingInAFullStackIsNotTheEmptyDocument) {
    UndoRedoHandler handler(nullptr);
    add(handler, MAX_UNDO + 1);  // never saved, and the first action can't be undone any more
    undoAll(handler);
    EXPECT_TRUE(handler.isChanged());
    EXPECT_TRUE(handler.isChangedAutosave());
}

TEST(UndoRedoHandler, savedStateSurvivesDroppingItsAction) {
    UndoRedoHandler handler(nullptr);
    add(handler);
    handler.documentSaved(handler.currentState());
    add(handler, MAX_UNDO);  // drops the action that led to the saved state
    EXPECT_TRUE(handler.isChanged());
    undoAll(handler);
    EXPECT_FALSE(handler.isChanged());  // back in the saved state
    add(handler, MAX_UNDO + 1);
    undoAll(handler);
    EXPECT_TRUE(handler.isChanged());  // the saved state is out of reach

    handler.clearContents();
    EXPECT_FALSE(handler.isChanged());
}

TEST(UndoRedoHandler, changesMadeWhileSavingStayUnsaved) {
    UndoRedoHandler handler(nullptr);
    EXPECT_FALSE(handler.isChanged());
    add(handler);
    const auto written = handler.currentState();
    add(handler);  // while the file is written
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
    add(handler);
    EXPECT_TRUE(handler.isChanged());
    handler.undo();
    EXPECT_FALSE(handler.isChanged());
}

TEST(UndoRedoHandler, recoveredDocumentIsUnsavedUntilItIsSaved) {
    UndoRedoHandler handler(nullptr);
    handler.documentRecovered();
    EXPECT_TRUE(handler.isChanged());
    EXPECT_TRUE(handler.isChangedAutosave());
    EXPECT_FALSE(handler.canUndo());

    add(handler);
    handler.undo();
    EXPECT_TRUE(handler.isChanged());

    // An autosave is not a save
    handler.documentAutosaved(handler.currentState());
    EXPECT_FALSE(handler.isChangedAutosave());
    EXPECT_TRUE(handler.isChanged());

    handler.documentSaved(handler.currentState());
    EXPECT_FALSE(handler.isChanged());

    handler.documentRecovered();
    handler.clearContents();
    EXPECT_FALSE(handler.isChanged());
}

TEST(UndoRedoHandler, mergedActionsAreOneStep) {
    UndoRedoHandler handler(nullptr);
    add(handler);
    handler.mergeLastTwoActions();  // nothing to merge with
    EXPECT_TRUE(handler.canUndo());
    handler.documentSaved(handler.currentState());

    add(handler);
    handler.mergeLastTwoActions();
    EXPECT_FALSE(handler.canRedo());
    EXPECT_TRUE(handler.isChanged());
    EXPECT_EQ(undoAll(handler), 1U);
    EXPECT_TRUE(handler.isChanged()) << "the state that was saved can't be reached any more";
    handler.redo();
    EXPECT_FALSE(handler.canRedo());
    EXPECT_TRUE(handler.isChanged());
}
