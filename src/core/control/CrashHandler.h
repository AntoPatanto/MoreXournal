/*
 * Xournal++
 *
 * Error handler, prints a stacktrace if Xournal++ crashes
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "filesystem.h"  // for path

class Control;
/// The control whose document is to be saved if the application crashes
void setEmergencyControl(const Control* control);
/// To be called when the application starts, by the thread that is going to run the main loop
void installCrashHandlers();
/// Whether this is the name of a file that emergencySave() wrote, or of an attachment of such a file
bool isEmergencySave(const fs::path& file);
/**
 * Reserves a recovery file for this window, so that other windows do not offer it as well. Releases the file that was
 * reserved before.
 * @return false if another window has it or has deleted it
 */
bool claimRecoveryFile(const fs::path& file);
/// Lets other windows offer the file that was reserved
void releaseRecoveryFile();
/**
 * Writes the document to a recovery file, unless there are no unsaved changes
 * @return Whether nothing is lost if the application ends now
 */
bool emergencySave();
