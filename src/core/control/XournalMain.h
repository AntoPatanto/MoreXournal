/*
 * Xournal++
 *
 * Xournal main entry, commandline parser
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "filesystem.h"  // for path

class Control;

namespace XournalMain {
auto run(int argc, char** argv) -> int;
void initLocalisation();
/// Offers to restore the newest recovery file, if there is one that no other window has open. This includes the
/// autosaves of the current document, and of documents without a file.
void checkForEmergencySave(Control* control);
/// The same, but only for the autosaves of the current document. To be called when it has been opened.
void checkForAutosaves(Control* control);
/// Copies an upstream configuration directory into MoreXournal's config folder, skipping crash artifacts.
void copyMigratedConfigDirectory(const fs::path& sourceDir, const fs::path& targetDir);
/// Returns true when a stored LaTeX template path is empty, points into a Xournal++ data directory, or is a missing
/// bundled default_template.tex.
auto shouldResetLatexTemplatePath(const fs::path& templatePath) -> bool;
}  // namespace XournalMain
