#include "SearchControl.h"

#include <algorithm>  // for find_if
#include <memory>     // for __shared_ptr_access
#include <optional>   // for optional
#include <utility>    // for move

#include "model/Element.h"                   // for Element, ELEMENT_TEXT
#include "model/Layer.h"                     // for Layer
#include "model/Text.h"                      // for Text
#include "model/XojPage.h"                   // for XojPage
#include "view/overlays/SearchResultView.h"  // for SEARCH_CHANGED_NOTIFICATION

SearchControl::SearchControl(const PageRef& page, XojPdfPageSPtr pdf):
        page(page),
        pdf(std::move(pdf)),
        viewPool(std::make_shared<xoj::util::DispatchPool<xoj::view::SearchResultView>>()) {}

SearchControl::~SearchControl() = default;

auto SearchControl::search(const std::string& text, size_t index, size_t* occurrences, XojPdfRectangle* matchRect)
        -> bool {
    this->highlightRect = nullptr;
    if (text.empty()) {
        this->currentText.clear();
        if (!this->results.empty()) {
            this->results.clear();
            this->viewPool->dispatch(xoj::view::SearchResultView::SEARCH_CHANGED_NOTIFICATION);
        }
        return true;
    }

    if (text != this->currentText) {
        this->currentText = text;
        this->pdfResults.clear();
        if (this->pdf) {
            this->pdfResults = this->pdf->findText(text);
        }
        this->outdated = true;
    }
    this->refresh();

    this->viewPool->dispatch(xoj::view::SearchResultView::SEARCH_CHANGED_NOTIFICATION);
    if (occurrences) {
        *occurrences = this->results.size();
    }
    bool found;
    if (index - 1 >= this->results.size()) {
        if (matchRect) {
            *matchRect = XojPdfRectangle(0, 0, 0, 0);
        }
        found = false;
    } else {
        if (matchRect) {
            this->highlightRect = &this->results[index - 1];
            *matchRect = *this->highlightRect;
        }
        found = true;
    }
    return found;
}

auto SearchControl::refresh() -> bool {
    if (!this->outdated || this->currentText.empty()) {
        return false;
    }
    this->outdated = false;

    std::optional<XojPdfRectangle> highlighted;
    if (this->highlightRect) {
        highlighted = *this->highlightRect;
        this->highlightRect = nullptr;
    }

    this->results = this->pdfResults;
    for (Layer* l: this->page->getLayers()) {
        if (!l->isVisible()) {
            continue;
        }

        for (auto&& e: l->getElementsView()) {
            if (e->getType() == ELEMENT_TEXT) {
                const Text* t = dynamic_cast<const Text*>(e);

                std::vector<XojPdfRectangle> textResult = t->findText(this->currentText);
                this->results.insert(this->results.end(), textResult.begin(), textResult.end());
            }
        }
    }

    if (highlighted) {
        auto it = std::find_if(this->results.begin(), this->results.end(), [&h = *highlighted](const auto& r) {
            return r.x1 == h.x1 && r.y1 == h.y1 && r.x2 == h.x2 && r.y2 == h.y2;
        });
        this->highlightRect = it != this->results.end() ? &*it : nullptr;
    }
    return true;
}
