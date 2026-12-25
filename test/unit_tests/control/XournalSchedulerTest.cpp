/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <thread>
#include <unordered_set>
#include <vector>

#include <gtest/gtest.h>

#include "control/jobs/Job.h"
#include "control/jobs/XournalScheduler.h"

namespace {

class TestableXournalScheduler: public XournalScheduler {
public:
    auto urgentViews() const -> std::vector<XojPageView*> { return viewsIn(this->queueUrgent); }
    auto lowViews() const -> std::vector<XojPageView*> { return viewsIn(this->queueLow); }

private:
    static auto viewsIn(const std::deque<Job*>& queue) -> std::vector<XojPageView*> {
        std::vector<XojPageView*> views;
        views.reserve(queue.size());
        for (Job* job: queue) {
            views.push_back(static_cast<XojPageView*>(job->getSource()));
        }
        return views;
    }
};

class XournalSchedulerTest: public ::testing::Test {
protected:
    auto fakeView(size_t index) -> XojPageView* { return reinterpret_cast<XojPageView*>(&storage.at(index)); }

    std::array<int, 8> storage{};
    // Never call start(): jobs stay queued and fake XojPageView pointers are never dereferenced.
    TestableXournalScheduler scheduler;
};

}  // namespace

TEST_F(XournalSchedulerTest, onScreenAndPreloadUseSeparateQueues) {
    auto* v0 = fakeView(0);
    auto* v1 = fakeView(1);

    scheduler.addRerenderPage(v0, true);
    scheduler.addRerenderPage(v1, false);

    EXPECT_EQ(scheduler.urgentViews(), (std::vector<XojPageView*>{v0}));
    EXPECT_EQ(scheduler.lowViews(), (std::vector<XojPageView*>{v1}));
}

TEST_F(XournalSchedulerTest, duplicateRequestsDoNotDuplicateJobs) {
    auto* v0 = fakeView(0);
    auto* v1 = fakeView(1);

    scheduler.addRerenderPage(v0, true);
    scheduler.addRerenderPage(v0, true);
    scheduler.addRerenderPage(v1, false);
    scheduler.addRerenderPage(v1, false);

    EXPECT_EQ(scheduler.urgentViews(), (std::vector<XojPageView*>{v0}));
    EXPECT_EQ(scheduler.lowViews(), (std::vector<XojPageView*>{v1}));
}

TEST_F(XournalSchedulerTest, preloadPromotedToUrgentWhenRequestedOnScreen) {
    auto* v0 = fakeView(0);

    scheduler.addRerenderPage(v0, false);
    ASSERT_TRUE(scheduler.urgentViews().empty());
    ASSERT_EQ(scheduler.lowViews(), (std::vector<XojPageView*>{v0}));

    scheduler.addRerenderPage(v0, true);
    EXPECT_TRUE(scheduler.lowViews().empty());
    EXPECT_EQ(scheduler.urgentViews(), (std::vector<XojPageView*>{v0}));
}

TEST_F(XournalSchedulerTest, onScreenRequestStaysUrgentWhenPreloadRequested) {
    auto* v0 = fakeView(0);

    scheduler.addRerenderPage(v0, true);
    scheduler.addRerenderPage(v0, false);

    EXPECT_EQ(scheduler.urgentViews(), (std::vector<XojPageView*>{v0}));
    EXPECT_TRUE(scheduler.lowViews().empty());
}

TEST_F(XournalSchedulerTest, dropRenderJobsExceptRemovesNonRetainedAndPreservesOrder) {
    auto* v0 = fakeView(0);
    auto* v1 = fakeView(1);
    auto* v2 = fakeView(2);
    auto* v3 = fakeView(3);
    auto* v4 = fakeView(4);
    auto* v5 = fakeView(5);
    auto* v6 = fakeView(6);
    auto* v7 = fakeView(7);

    scheduler.addRerenderPage(v0, true);
    scheduler.addRerenderPage(v1, true);
    scheduler.addRerenderPage(v2, true);
    scheduler.addRerenderPage(v3, true);
    scheduler.addRerenderPage(v4, false);
    scheduler.addRerenderPage(v5, false);
    scheduler.addRerenderPage(v6, false);
    scheduler.addRerenderPage(v7, false);

    std::unordered_set<const XojPageView*> retained{v1, v3, v5, v7};
    auto dropped = scheduler.dropRenderJobsExcept(retained);

    EXPECT_EQ(scheduler.urgentViews(), (std::vector<XojPageView*>{v1, v3}));
    EXPECT_EQ(scheduler.lowViews(), (std::vector<XojPageView*>{v5, v7}));

    std::unordered_set<XojPageView*> droppedSet(dropped.begin(), dropped.end());
    EXPECT_EQ(dropped.size(), 4U);
    EXPECT_EQ(droppedSet, (std::unordered_set<XojPageView*>{v0, v2, v4, v6}));
}

TEST_F(XournalSchedulerTest, removePageRemovesFromBothQueues) {
    auto* v0 = fakeView(0);
    auto* v1 = fakeView(1);
    auto* v2 = fakeView(2);
    auto* v3 = fakeView(3);

    scheduler.addRerenderPage(v0, true);
    scheduler.addRerenderPage(v1, true);
    scheduler.addRerenderPage(v2, false);
    scheduler.addRerenderPage(v3, false);

    scheduler.removePage(v0);
    EXPECT_EQ(scheduler.urgentViews(), (std::vector<XojPageView*>{v1}));
    EXPECT_EQ(scheduler.lowViews(), (std::vector<XojPageView*>{v2, v3}));

    scheduler.removePage(v2);
    EXPECT_EQ(scheduler.urgentViews(), (std::vector<XojPageView*>{v1}));
    EXPECT_EQ(scheduler.lowViews(), (std::vector<XojPageView*>{v3}));
}

TEST(XournalSchedulerThreadTest, noJobOfAPageRunsAfterRemovePageReturned) {
    struct Source {
        std::atomic<bool> removed = false;
        std::atomic<bool> usedAfterRemoval = false;
    };
    class PageJob: public Job {
    public:
        explicit PageJob(Source& source): source(source) {}
        void run() override {
            if (source.removed) {
                source.usedAfterRemoval = true;
            }
        }
        auto getSource() -> void* override { return &source; }
        auto getType() -> JobType override { return JOB_TYPE_RENDER; }

    private:
        Source& source;
    };

    constexpr size_t ROUNDS = 100000;
    std::vector<Source> sources(ROUNDS);
    XournalScheduler scheduler;
    scheduler.start();
    for (auto& source: sources) {
        auto* job = new PageJob(source);
        scheduler.addJob(job, JOB_PRIORITY_URGENT);
        job->unref();
        scheduler.removePage(reinterpret_cast<XojPageView*>(&source));
        source.removed = true;
    }
    scheduler.stop();

    for (auto& source: sources) {
        ASSERT_FALSE(source.usedAfterRemoval);
    }
}

namespace {

/// A job which runs until it is released (or for 5 s, so that a failing test ends)
class HeldJob: public Job {
public:
    struct State {
        std::atomic<bool> started = false;
        std::atomic<bool> release = false;
        std::atomic<bool> done = false;

        static auto wait(const std::atomic<bool>& flag) -> bool {
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!flag && std::chrono::steady_clock::now() < end) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return flag;
        }
    };

    HeldJob(State& state, JobType type, void* source): state(state), type(type), source(source) {}
    void run() override {
        state.started = true;
        State::wait(state.release);
        state.done = true;
    }
    auto getSource() -> void* override { return source; }
    auto getType() -> JobType override { return type; }

    static void add(XournalScheduler& scheduler, State& state, JobType type, JobPriority priority,
                    void* source = nullptr) {
        auto* job = new HeldJob(state, type, source);
        scheduler.addJob(job, priority);
        job->unref();
    }

private:
    State& state;
    JobType type;
    void* source;
};

}  // namespace

TEST(XournalSchedulerThreadTest, removePageDoesNotWaitForTheJobOfAnotherPage) {
    int page = 0;
    int otherPage = 0;
    HeldJob::State running;
    XournalScheduler scheduler;
    scheduler.start();
    HeldJob::add(scheduler, running, JOB_TYPE_RENDER, JOB_PRIORITY_URGENT, &otherPage);
    ASSERT_TRUE(HeldJob::State::wait(running.started));

    scheduler.removePage(reinterpret_cast<XojPageView*>(&page));
    EXPECT_FALSE(running.done);

    running.release = true;
    scheduler.removePage(reinterpret_cast<XojPageView*>(&otherPage));
    EXPECT_TRUE(running.done);
    scheduler.stop();
}

TEST(XournalSchedulerThreadTest, lockWaitsForTheRunningJobOnly) {
    HeldJob::State running;
    HeldJob::State queued;
    queued.release = true;
    XournalScheduler scheduler;
    scheduler.start();
    HeldJob::add(scheduler, running, JOB_TYPE_RENDER, JOB_PRIORITY_URGENT);
    HeldJob::add(scheduler, queued, JOB_TYPE_RENDER, JOB_PRIORITY_URGENT);
    ASSERT_TRUE(HeldJob::State::wait(running.started));
    std::thread releaser([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        running.release = true;
    });

    scheduler.lock();
    EXPECT_TRUE(running.done);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_FALSE(queued.started);

    scheduler.unlock();
    EXPECT_TRUE(HeldJob::State::wait(queued.done));
    releaser.join();
    scheduler.stop();
}

TEST(XournalSchedulerThreadTest, finishTaskWaitsForQueuedExports) {
    HeldJob::State running;
    HeldJob::State exporting;
    XournalScheduler scheduler;
    scheduler.start();
    HeldJob::add(scheduler, running, JOB_TYPE_RENDER, JOB_PRIORITY_URGENT);
    HeldJob::add(scheduler, exporting, JOB_TYPE_BLOCKING, JOB_PRIORITY_NONE);
    ASSERT_TRUE(HeldJob::State::wait(running.started));
    std::thread releaser([&] {
        running.release = true;
        HeldJob::State::wait(exporting.started);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        exporting.release = true;
    });

    scheduler.finishTask();
    EXPECT_TRUE(exporting.done);
    releaser.join();
    scheduler.stop();

    // No thread left to run anything: must not wait forever
    HeldJob::add(scheduler, exporting, JOB_TYPE_BLOCKING, JOB_PRIORITY_NONE);
    scheduler.finishTask();
}

TEST(XournalSchedulerThreadTest, renderJobsRunAfterTheZoomDelay) {
    HeldJob::State render;
    HeldJob::State other;
    render.release = true;
    other.release = true;
    XournalScheduler scheduler;
    scheduler.start();
    scheduler.blockRerenderZoom();
    HeldJob::add(scheduler, render, JOB_TYPE_RENDER, JOB_PRIORITY_URGENT);
    HeldJob::add(scheduler, other, JOB_TYPE_BLOCKING, JOB_PRIORITY_NONE);
    EXPECT_TRUE(HeldJob::State::wait(other.done));
    EXPECT_FALSE(render.started);
    // Nothing else wakes the job thread up: no main loop, no other job
    EXPECT_TRUE(HeldJob::State::wait(render.done));
    scheduler.stop();
}
