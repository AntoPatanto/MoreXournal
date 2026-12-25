/*
 * Xournal++
 *
 * A scheduler for Xournal background tasks
 *
 * Some code from Evince project
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <unordered_set>  // for unordered_set
#include <vector>         // for vector

#include "control/jobs/Job.h"  // for JobType

#include "Scheduler.h"  // for JobPriority, Scheduler

class SidebarPreviewBaseEntry;
class XojPageView;

class XournalScheduler: public Scheduler {
public:
    XournalScheduler();
    ~XournalScheduler() override;

public:
    /**
     * Remove source, e.g. if a page is removed they don't need to repaint.
     * Blocks until the running job has finished, if it uses the source.
     */
    void removeSidebar(SidebarPreviewBaseEntry* preview);
    void removePage(XojPageView* view);

    /**
     * Removes all PreviewJob%s / RenderJob%s scheduled to be run
     */
    void removeAllJobs();

    void addRepaintSidebar(SidebarPreviewBaseEntry* preview);

    /**
     * Queue the rendering of a page. Pages the user is looking at are rendered before the thumbnails, which are
     * rendered before the preloaded pages. A page waiting as a preload is moved ahead when it is requested as
     * `onScreen`.
     */
    void addRerenderPage(XojPageView* view, bool onScreen);

    /**
     * Drop the queued RenderJob%s of every page not in `retained`. Does not wait for a running job.
     * @return the pages whose rendering was dropped
     */
    std::vector<XojPageView*> dropRenderJobsExcept(const std::unordered_set<const XojPageView*>& retained);

    /**
     * Blocks until the running job and all the queued jobs that removeAllJobs() leaves in place (saving, exporting...)
     * have been executed
     */
    void finishTask();

private:
    /**
     * Remove source, e.g. if a page is removed they don't need to repaint
     */
    void removeSource(void* source, JobType type, JobPriority priority, bool awaitFinishTask = true);

    bool existsSource(void* source, JobType type, JobPriority priority);

private:
};
