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

/// Name of the recovery files in the configuration folder. Files without a suffix come from older versions.
inline constexpr const char* RECOVERY_FILE_PREFIX = "emergencysave";

class Control;
/// The control whose document is to be saved if the application crashes
void setEmergencyControl(const Control* control);
void installCrashHandlers();
/**
 * Reserves a recovery file for this window, so that other windows do not offer it as well. Releases the file that was
 * reserved before.
 * @return false if another window has it or has deleted it
 */
bool claimRecoveryFile(const fs::path& file);
/// Lets other windows offer the file that was reserved
void releaseRecoveryFile();
/// Writes the document to a recovery file, unless there are no unsaved changes
void emergencySave();
