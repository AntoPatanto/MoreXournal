/*
 * Xournal++
 *
 * A scheduler for background jobs
 *
 * Some code from Evince project
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>               // for array
#include <atomic>              // for atomic
#include <condition_variable>  // for condition_variable
#include <deque>               // for deque
#include <mutex>               // for mutex
#include <string>              // for string

#include <glib.h>  // for GThread, gint64, gpointer

class Job;

/**
 * @file Scheduler.h
 * @brief A file containing the definition of the Scheduler
 */

/**
 * @enum JobPriority
 *
 * The priority of the job affects the order of execution:
 * Jobs with higher priority are processed before the
 * lower ones.
 */
enum JobPriority {
    /**
     * Urgent: used for rendering the current page
     */
    JOB_PRIORITY_URGENT,

    /**
     * High: used for rendering thumbnail ranges
     */
    JOB_PRIORITY_HIGH,

    /**
     * Low: used for rendering of pages not in the current range
     */
    JOB_PRIORITY_LOW,

    /**
     * None: used for any other job (loading / saving / printing...)
     */
    JOB_PRIORITY_NONE,

    /**
     * The number of priorities
     */
    JOB_N_PRIORITIES
};


class Scheduler {
public:
    Scheduler();
    virtual ~Scheduler();

public:
    /**
     * Adds a Job to the Scheduler
     *
     * @param Job      the job
     * @param priority the desired priority
     *
     * The Job is now owned by the scheduler, and automatically freed if it is done
     */
    void addJob(Job* job, JobPriority priority);

    void start();
    void stop();

    /**
     * Waits for the running job, if any, and keeps the next ones from starting until unlock() is called.
     */
    void lock();

    /**
     * Lets the jobs run again after lock()
     */
    void unlock();

    /**
     * Don't render the next X ms so the scrolling performance is better
     */
    void blockRerenderZoom();

    /**
     * Remove the blocked rendering manually
     */
    void unblockRerenderZoom();

private:
    static auto jobThreadCallback(Scheduler* scheduler) -> gpointer;
    auto getNextJobUnlocked(bool onlyNotRender = false, bool* hasRenderJobs = nullptr) -> Job*;

protected:
    std::atomic<bool> threadRunning = true;

    GThread* thread = nullptr;

    /// Protects all the members below. Never held while a job runs.
    std::mutex jobQueueMutex{};

    /// Tells the job thread that there may be something to do
    std::condition_variable jobQueueCond{};

    /// Tells the other threads that a job has ended
    std::condition_variable jobDoneCond{};

    bool jobRunning = false;

    /**
     * The source of the running job, if it has one. Whoever destroys a source must wait until it is not this one, or
     * the job would access deleted memory.
     */
    void* runningSource = nullptr;

    /// Between lock() and unlock()
    bool locked = false;

    /**
     * Jobs of each priority. New jobs
     * are added to the back of each queue.
     */
    std::deque<Job*> queueUrgent{};
    std::deque<Job*> queueHigh{};
    std::deque<Job*> queueLow{};
    std::deque<Job*> queueNone{};

    /**
     * Map (JobPriority) -> queue of that priority.
     * For example,
     *   jobQueue[JOB_PRIORITY_URGENT] is &queueUrgent.
     */
    std::array<std::deque<Job*>*, JOB_N_PRIORITIES> jobQueue{};

    /// Render jobs wait until this time (0: they don't wait)
    gint64 blockRenderZoomTime = 0;

    std::string name;
};
