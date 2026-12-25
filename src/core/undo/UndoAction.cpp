#include "UndoAction.h"

#include <atomic>   // for atomic
#include <utility>  // for move

static std::atomic<uint64_t> lastId = 0;

UndoAction::UndoAction(std::string className): className(std::move(className)), id(++lastId) {}

auto UndoAction::getPages() -> std::vector<PageRef> {
    std::vector<PageRef> pages;
    pages.push_back(this->page);
    return pages;
}

auto UndoAction::getId() const -> uint64_t { return this->id; }

auto UndoAction::getClassName() const -> std::string const& { return this->className; }
