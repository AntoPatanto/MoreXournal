/*
 * Xournal++
 *
 * Autosave job
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <cstdint>     // for uint64_t
#include <functional>  // for function
#include <string>      // for string

#include "control/xojfile/SaveHandler.h"  // for SaveHandler

#include "Job.h"         // for Job, JobType
#include "filesystem.h"  // for path

class Control;

/// Writes a backup of the document as it is when the job is created
class AutosaveJob: public Job {
public:
    /**
     * To be created on the UI thread.
     * @param callback Called afterwards, with an error message if something went wrong
     */
    AutosaveJob(Control* control, std::function<void(const std::string&)> callback);

protected:
    ~AutosaveJob() override;

public:
    void run() override;
    void afterRun() override;

    JobType getType() override;

private:
    Control* control = nullptr;
    std::function<void(const std::string&)> callback;

    SaveHandler handler;
    fs::path filepath;

    uint64_t undoState;      ///< what is being saved
    size_t documentSession;  ///< see Control::getDocumentSession()
};
