/*
 * Xournal++
 *
 * Base class for Exports
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "BlockingJob.h"  // for BlockingJob
#include "filesystem.h"   // for path

class Control;

class BaseExportJob: public BlockingJob {
public:
    BaseExportJob(Control* control, const std::string& name);

protected:
    ~BaseExportJob() override;

public:
    void afterRun() override;

    /**
     * Test if the given path is valid, and in particular if it is not the background PDF. Shows a message if it isn't.
     * To be called from the UI thread, before creating the job.
     *
     * Returns true if the path is validated.
     */
    static bool testFilepath(Control* control, const fs::path& file);

protected:
    fs::path filepath;

    /**
     * Error message to show to the user
     */
    std::string errorMsg;
};
