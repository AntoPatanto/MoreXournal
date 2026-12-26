/*
 * Xournal++
 *
 * Prints a document
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t

#include <gtk/gtk.h>  // for GtkWindow

class Document;

namespace PrintHandler {
/// @return false if an error stopped the printing. The user is told in a dialog that is still open then.
bool print(Document* doc, size_t currentPage, GtkWindow* parent);
}  // namespace PrintHandler
