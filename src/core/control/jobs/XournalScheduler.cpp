#include "XournalScheduler.h"

#include <algorithm>  // for any_of, none_of
#include <array>      // for array
#include <deque>      // for _Deque_iterator, deque, operator!=
#include <mutex>      // for lock_guard, unique_lock
#include <string>     // for string

#include "control/jobs/Scheduler.h"  // for JOB_PRIORITY_URGENT, JOB_PRIORIT...

#include "PreviewJob.h"  // for PreviewJob
#include "RenderJob.h"   // for RenderJob

class SidebarPreviewBaseEntry;
class XojPageView;

XournalScheduler::XournalScheduler() { this->name = "XournalScheduler"; }

XournalScheduler::~XournalScheduler() = default;

void XournalScheduler::removeSidebar(SidebarPreviewBaseEntry* preview) {
    // Wait for running jobs to finish: Currently running jobs may still be
    //  using `preview`, and, as such, it is not completely removed.
    bool waitForTaskCompletion = true;
    removeSource(preview, JOB_TYPE_PREVIEW, JOB_PRIORITY_HIGH, waitForTaskCompletion);
}

void XournalScheduler::removePage(XojPageView* view) {
    removeSource(view, JOB_TYPE_RENDER, JOB_PRIORITY_LOW, /*awaitFinishTask*/ false);
    removeSource(view, JOB_TYPE_RENDER, JOB_PRIORITY_URGENT);
}

void XournalScheduler::removeAllJobs() {
    std::lock_guard lock{this->jobQueueMutex};

    for (size_t priority = JOB_PRIORITY_URGENT; priority < JOB_N_PRIORITIES; priority++) {
        std::deque<Job*>& queue = *this->jobQueue[priority];
        auto it = queue.begin();

        while (it != queue.end()) {
            Job* job = *it;

            // Only remove PREVIEW and RENDER jobs; we aren't
            // responsible for other types of jobs.
            JobType type = job->getType();
            if (type == JOB_TYPE_PREVIEW || type == JOB_TYPE_RENDER) {
                job->deleteJob();

                it = queue.erase(it);

                job->unref();
                job = nullptr;
            } else {
                ++it;
            }
        }
    }
}

void XournalScheduler::finishTask() {
    std::unique_lock lock{this->jobQueueMutex};
    this->jobDoneCond.wait(lock, [this] {
        if (this->jobRunning) {
            return false;
        }
        if (!this->thread || !this->threadRunning) {
            return true;  // The queued jobs will never run
        }
        return std::none_of(this->jobQueue.begin(), this->jobQueue.end(), [](const std::deque<Job*>* queue) {
            return std::any_of(queue->begin(), queue->end(), [](Job* job) {
                return job->getType() != JOB_TYPE_PREVIEW && job->getType() != JOB_TYPE_RENDER;
            });
        });
    });
}

void XournalScheduler::removeSource(void* source, JobType type, JobPriority priority, bool awaitFinishTask) {
    std::unique_lock lock{this->jobQueueMutex};
    std::deque<Job*>& queue = *this->jobQueue[priority];

    auto it = queue.begin();

    while (it != queue.end()) {
        Job* job = *it;

        if (job->getType() == type && job->getSource() == source) {
            it = queue.erase(it);

            job->deleteJob();
            job->unref();
            job = nullptr;
        } else {
            ++it;
        }
    }

    // Wait until the running job no longer accesses "source". Don't wait for the jobs of the other sources.
    if (awaitFinishTask) {
        this->jobDoneCond.wait(lock, [&] { return this->runningSource != source; });
    }
}

auto XournalScheduler::existsSource(void* source, JobType type, JobPriority priority) -> bool {
    bool exists = false;
    std::lock_guard lock{this->jobQueueMutex};

    for (Job* job: *this->jobQueue[priority]) {
        if (job->getType() == type && job->getSource() == source) {
            exists = true;
            break;
        }
    }

    return exists;
}

void XournalScheduler::addRepaintSidebar(SidebarPreviewBaseEntry* preview) {
    if (existsSource(preview, JOB_TYPE_PREVIEW, JOB_PRIORITY_HIGH)) {
        return;
    }

    auto* job = new PreviewJob(preview);
    addJob(job, JOB_PRIORITY_HIGH);
    job->unref();
}

void XournalScheduler::addRerenderPage(XojPageView* view, bool onScreen) {
    if (existsSource(view, JOB_TYPE_RENDER, JOB_PRIORITY_URGENT)) {
        return;
    }
    if (onScreen) {
        removeSource(view, JOB_TYPE_RENDER, JOB_PRIORITY_LOW, /*awaitFinishTask*/ false);
    } else if (existsSource(view, JOB_TYPE_RENDER, JOB_PRIORITY_LOW)) {
        return;
    }

    auto* job = new RenderJob(view);
    addJob(job, onScreen ? JOB_PRIORITY_URGENT : JOB_PRIORITY_LOW);
    job->unref();
}

auto XournalScheduler::dropRenderJobsExcept(const std::unordered_set<const XojPageView*>& retained)
        -> std::vector<XojPageView*> {
    std::vector<XojPageView*> dropped;
    std::lock_guard lock{this->jobQueueMutex};

    for (auto priority: {JOB_PRIORITY_URGENT, JOB_PRIORITY_LOW}) {
        std::deque<Job*>& queue = *this->jobQueue[priority];
        for (auto it = queue.begin(); it != queue.end();) {
            Job* job = *it;
            if (job->getType() == JOB_TYPE_RENDER) {
                auto* view = static_cast<XojPageView*>(job->getSource());
                if (retained.find(view) == retained.end()) {
                    dropped.push_back(view);
                    it = queue.erase(it);
                    job->deleteJob();
                    job->unref();
                    continue;
                }
            }
            ++it;
        }
    }
    return dropped;
}
