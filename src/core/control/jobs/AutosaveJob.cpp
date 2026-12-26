#include "AutosaveJob.h"

#include <mutex>         // for lock_guard
#include <shared_mutex>  // for shared_lock
#include <utility>       // for move

#include <glib.h>  // for g_message

#include "control/Control.h"       // for Control
#include "control/jobs/Job.h"      // for JOB_TYPE_AUTOSAVE, JobType
#include "model/Document.h"        // for Document
#include "undo/UndoRedoHandler.h"  // for UndoRedoHandler
#include "util/PathUtil.h"         // for clearExtensions, getAutosav...
#include "util/i18n.h"             // for FS, _F

AutosaveJob::AutosaveJob(Control* control, std::function<void(const std::string&)> callback):
        control(control),
        callback(std::move(callback)),
        undoState(control->getUndoRedoHandler()->currentState()),
        documentSession(control->getDocumentSession()) {
    const Document* doc = control->getDocument();
    const auto floating = control->getFloatingElements();

    std::shared_lock lock(*control->getDocument());
    this->filepath = doc->getFilepath();
    if (this->filepath.empty()) {
        this->filepath = Util::getAutosaveFilepath();
    } else {
        this->filepath.replace_filename(fs::path(".") += this->filepath.filename());
    }
    Util::clearExtensions(this->filepath);
    this->filepath += ".autosave.xopp";

    this->handler.prepareSave(doc, this->filepath, floating);
}

AutosaveJob::~AutosaveJob() = default;

void AutosaveJob::run() {
    g_message("%s", FS(_F("Autosaving to {1}") % this->filepath.u8string()).c_str());

    this->handler.saveTo(this->filepath);
    if (this->handler.getErrorMessage().empty()) {
        // Not in afterRun(), which is not called any more if the application quits now
        this->control->setLastAutosaveFile(this->filepath);
    }
    callAfterRun();
}

void AutosaveJob::afterRun() {
    // Otherwise another document was opened meanwhile
    if (this->documentSession == this->control->getDocumentSession()) {
        Document* doc = this->control->getDocument();
        {
            std::lock_guard lock(*doc);
            this->handler.updateDocumentInfo(doc);
        }
        if (this->handler.getErrorMessage().empty()) {
            this->control->getUndoRedoHandler()->documentAutosaved(this->undoState);
        }
    }
    if (const auto& warning = this->handler.getWarningMessage(); !warning.empty()) {
        g_warning("%s", warning.c_str());  // The next real save says it to the user
    }
    this->callback(this->handler.getErrorMessage());
}

auto AutosaveJob::getType() -> JobType { return JOB_TYPE_AUTOSAVE; }
