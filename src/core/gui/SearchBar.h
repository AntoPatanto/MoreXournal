/*
 * Xournal++
 *
 * Handles the searchbar and search events
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>

#include <gtk/gtk.h>             // for GtkButton, GtkEntry
#include <gtk/gtkcssprovider.h>  // for GtkCssProvider

#include "model/PageRef.h"

class Control;
class XojPdfRectangle;

class SearchBar {
public:
    SearchBar(Control* control);
    virtual ~SearchBar();

    void showSearchBar(bool show);
    /// Updates the match count after a page's search results were refreshed
    void onPageSearchRefreshed(const PageRef& refreshedPage, size_t count, std::optional<size_t> activeIndex);

private:
    static void buttonCloseSearchClicked(GtkButton* button, SearchBar* searchBar);
    static void searchTextChangedCallback(GtkSearchEntry* entry, SearchBar* searchBar);

    static void buttonNextSearchClicked(GtkButton* button, SearchBar* searchBar);
    static void buttonPreviousSearchClicked(GtkButton* button, SearchBar* searchBar);

    /**
     * @brief Searches the entire document until a match is found, going from match to match with `next`. The current
     * page comes last.
     * All the matches on the found page are stored in XojPageView::search of the corresponding page.
     * @param next void(const char* text, size_t pageCount): goes to the next match on the current page, or to the first
     * place to look at on the page that comes after it. It must reach every page.
     */
    template <class Fun>
    void search(Fun next);

    /**
     * @brief Named specialization of search(), going to page (page + 1) % pageCount
     */
    void searchNext();
    /**
     * @brief Named specialization of search(), going to page (page + pageCount - 1) % pageCount
     */
    void searchPrevious();

    void search(const char* text);
    bool searchTextOnCurrentPage(const char* text, size_t index, size_t* occurrences, XojPdfRectangle* matchRect);
    void cancelPendingRefresh();
    void applyPendingRefresh();

private:
    struct PendingRefresh {
        size_t count = 0;
        std::optional<size_t> activeIndex;
    };

    Control* control;
    GtkCssProvider* cssTextFild;
    size_t page = 0;
    size_t indexInPage = 0;
    size_t occurrences = 0;
    bool searchActive = false;
    std::optional<PendingRefresh> pendingRefresh;
    guint refreshIdleId = 0;
};
