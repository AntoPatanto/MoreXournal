/*
 * Xournal++
 *
 * A job which saves a Document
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

#include "control/xojfile/SaveHandler.h"  // for SaveHandler
#include "model/PageRef.h"                // for PageRef
#include "pdf/base/XojPdfPage.h"          // for XojPdfPageSPtr
#include "util/raii/CairoWrappers.h"      // for CairoSurfaceSPtr

#include "Job.h"         // for Job, JobType
#include "filesystem.h"  // for path

class Control;

/**
 * Writes the document as it is when the job is created. The user can go on editing in the meantime: what changes after
 * that point is not in the file, and still counts as unsaved.
 */
class SaveJob: public Job {
public:
    /**
     * To be created on the UI thread.
     * @param callback Called after saving, with boolean parameter true on success, false on failure (error)
     */
    SaveJob(Control* control, fs::path target, std::function<void(bool)> callback);

protected:
    ~SaveJob() override;

public:
    void run() override;

    JobType getType() override;

    static void updatePreview(Control* control);

protected:
    void afterRun() override;

private:
    Control* control;
    fs::path target;
    std::function<void(bool)> callback;

    SaveHandler handler;
    PageRef firstPage;
    XojPdfPageSPtr firstPdfPage;
    xoj::util::CairoSurfaceSPtr preview;

    uint64_t undoState;      ///< what is being saved
    size_t documentSession;  ///< see Control::getDocumentSession()
};
