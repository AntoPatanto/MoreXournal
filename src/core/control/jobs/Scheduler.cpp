#include "Scheduler.h"

#include <chrono>     // for microseconds
#include <cinttypes>  // for PRId64
#include <cstdint>    // for uint64_t

#include "control/jobs/Job.h"  // for Job, JOB_TYPE_RENDER
#include "util/Assert.h"       // for xoj_assert

#include "config-debug.h"  // for DEBUG_SCHEDULER

#ifdef DEBUG_SCHEDULER
#define SDEBUG g_message
#else
#define SDEBUG(msg, ...)
#endif

Scheduler::Scheduler() {
    this->name = "Scheduler";

    // Queue
    this->jobQueue[JOB_PRIORITY_URGENT] = &this->queueUrgent;
    this->jobQueue[JOB_PRIORITY_HIGH] = &this->queueHigh;
    this->jobQueue[JOB_PRIORITY_LOW] = &this->queueLow;
    this->jobQueue[JOB_PRIORITY_NONE] = &this->queueNone;
}

Scheduler::~Scheduler() {
    SDEBUG("Destroy scheduler");

    stop();

    Job* job = nullptr;
    while ((job = getNextJobUnlocked()) != nullptr) {
        job->unref();
    }
}

void Scheduler::start() {
    SDEBUG("Starting scheduler");
    g_return_if_fail(this->thread == nullptr);

    this->thread = g_thread_new(name.c_str(), reinterpret_cast<GThreadFunc>(jobThreadCallback), this);
}

void Scheduler::stop() {
    SDEBUG("Stopping scheduler");

    if (!this->threadRunning) {
        return;
    }
    {
        // Under the lock, so that the thread cannot miss the notification between checking the flag and waiting
        std::lock_guard lock{this->jobQueueMutex};
        this->threadRunning = false;
    }
    this->jobQueueCond.notify_all();

    if (this->thread) {
        g_thread_join(this->thread);
    }
}

void Scheduler::addJob(Job* job, JobPriority priority) {
    SDEBUG("Adding job...");

    {
        std::lock_guard lock{this->jobQueueMutex};

        job->ref();
        this->jobQueue[priority]->push_back(job);
    }

    SDEBUG("add job: %" PRId64 "; type: %" PRId64, (uint64_t)job, (uint64_t)job->getType());
    this->jobQueueCond.notify_all();
}

auto Scheduler::getNextJobUnlocked(bool onlyNotRender, bool* hasRenderJobs) -> Job* {
    Job* job = nullptr;

    for (size_t i = JOB_PRIORITY_URGENT; i < JOB_N_PRIORITIES; i++) {
        std::deque<Job*>& queue = *this->jobQueue[i];

        if (onlyNotRender) {
            for (auto it = queue.begin(); it != queue.end(); ++it) {
                job = *it;

                if (job->getType() != JOB_TYPE_RENDER) {
                    queue.erase(it);
                    return job;
                }

                if (hasRenderJobs != nullptr) {
                    *hasRenderJobs = true;
                }
            }
        } else if (!queue.empty()) {
            job = queue.front();
            queue.pop_front();
            xoj_assert(job != nullptr);

            return job;
        }
    }

    return nullptr;
}

void Scheduler::lock() {
    std::unique_lock lock{this->jobQueueMutex};
    this->locked = true;
    this->jobDoneCond.wait(lock, [this] { return !this->jobRunning; });
}

void Scheduler::unlock() {
    {
        std::lock_guard lock{this->jobQueueMutex};
        this->locked = false;
    }
    this->jobQueueCond.notify_all();
}

#define ZOOM_WAIT_US_TIMEOUT 300000  // 0.3s

void Scheduler::blockRerenderZoom() {
    std::lock_guard lock{this->jobQueueMutex};
    this->blockRenderZoomTime = g_get_monotonic_time() + ZOOM_WAIT_US_TIMEOUT;
}

void Scheduler::unblockRerenderZoom() {
    {
        std::lock_guard lock{this->jobQueueMutex};
        this->blockRenderZoomTime = 0;
    }
    this->jobQueueCond.notify_all();
}

auto Scheduler::jobThreadCallback(Scheduler* scheduler) -> gpointer {
    // Everything the thread decides on is read under this lock and the lock is only released by waiting or to run a
    // job, so no notification can get lost.
    std::unique_lock lock{scheduler->jobQueueMutex};

    while (scheduler->threadRunning) {
        if (scheduler->locked) {
            scheduler->jobQueueCond.wait(lock);
            continue;
        }

        gint64 zoomDelay = 0;
        if (scheduler->blockRenderZoomTime) {
            zoomDelay = scheduler->blockRenderZoomTime - g_get_monotonic_time();
            if (zoomDelay <= 0) {
                scheduler->blockRenderZoomTime = 0;
                SDEBUG("Ended zoom re-render blocking.");
            }
        }
        const bool onlyNonRenderJobs = zoomDelay > 0;

        bool hasRenderJobs = false;
        Job* job = scheduler->getNextJobUnlocked(onlyNonRenderJobs, &hasRenderJobs);
        SDEBUG("get job: %" PRId64, (uint64_t)job);

        if (job == nullptr) {
            if (hasRenderJobs) {
                scheduler->jobQueueCond.wait_for(lock, std::chrono::microseconds(zoomDelay));
            } else {
                scheduler->jobQueueCond.wait(lock);
            }
            continue;
        }

        // Set before releasing the queue: otherwise removeSource() could return while this job is about to start
        scheduler->jobRunning = true;
        scheduler->runningSource = job->getSource();
        lock.unlock();

        SDEBUG("do job: %" PRId64, (uint64_t)job);
        job->execute();
        job->unref();

        lock.lock();
        scheduler->jobRunning = false;
        scheduler->runningSource = nullptr;
        scheduler->jobDoneCond.notify_all();

        SDEBUG("next");
    }

    SDEBUG("finished");

    return nullptr;
}
