/*
 * Xournal++
 *
 * Handles Undo and Redo
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>  // for uint64_t
#include <string>   // for string
#include <vector>   // for vector

#include "model/PageRef.h"  // for PageRef

#include "UndoAction.h"  // for UndoActionPtr

class Control;

class UndoRedoListener {
public:
    virtual void undoRedoChanged() = 0;
    virtual void undoRedoPageChanged(PageRef page) = 0;

    virtual ~UndoRedoListener() = default;
};

class UndoRedoHandler {
public:
    explicit UndoRedoHandler(Control* control);
    virtual ~UndoRedoHandler();

    void undo();
    void redo();

    bool canUndo();
    bool canRedo();
    /// Whether an action is being undone or redone. Adding an action now would delete the one that runs.
    bool isRunning() const;

    void addUndoAction(UndoActionPtr action);
    /// Turn the last two actions into one step. Call it right after adding the second one.
    void mergeLastTwoActions();

    std::string undoDescription();
    std::string redoDescription();

    void clearContents();

    void fireUpdateUndoRedoButtons(const std::vector<PageRef>& pages);
    void addUndoRedoListener(UndoRedoListener* listener);

    bool isChanged();
    bool isChangedAutosave();
    /**
     * A state of the document is identified by the id of the last action that led to it, or by 0 if there was none.
     * Ids and not pointers: a new action may get the address of a deleted one.
     */
    uint64_t currentState();
    /// @param state The state that was written, which may be older than the current one
    void documentAutosaved(uint64_t state);
    void documentSaved(uint64_t state);
    /// The document exists nowhere but in a recovery file: it counts as changed, whatever is undone, until it is saved
    void documentRecovered();

private:
    void clearRedo();
    void printContents();

private:
    /// A circular buffer, with an extra head indicating undone operations
    struct UndoStack {
        UndoStack();

    private:
        std::vector<UndoActionPtr> operations;

    public:
        using iterator = decltype(operations)::iterator;

        // the undo part is [start, head), the redo part is [head, end)
        iterator start;  ///< oldest operation in the stack. Will get overriden upon overflow
        iterator head;   ///< either end or first undone operation. == next(most recent not-undone operation)
        iterator end;    ///< past the last operation (done or undone alike)

        iterator next(iterator it);  ///< next, going back to operations.begin() if end() is reached
        iterator prev(iterator it);  ///< prev, going back to std::prev(operations.end()) if at begin()
    };
    UndoStack stack;

    uint64_t savedState = 0;
    uint64_t autosavedState = 0;
    /// State of the document when everything that can be undone is undone: the last action dropped by a full stack
    uint64_t oldestState = 0;
    bool neverSaved = false;
    bool neverAutosaved = false;
    bool running = false;

    std::vector<UndoRedoListener*> listener;

    Control* control = nullptr;
};
