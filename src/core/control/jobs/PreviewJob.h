/*
 * Xournal++
 *
 * A job which handles preview repaint
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cairo.h>  // for cairo_surface_t, cairo_t

#include "gui/sidebar/previews/base/SidebarPreviewBaseEntry.h"  // for PreviewRenderType
#include "model/Layer.h"                                        // for Layer
#include "util/raii/CairoWrappers.h"

#include "Job.h"  // for Job, JobType

/**
 * @brief A Job which renders a SidebarPreviewPage
 */
class PreviewJob: public Job {
public:
    PreviewJob(SidebarPreviewBaseEntry* sidebar);

protected:
    void onDelete() override;
    ~PreviewJob() override;

public:
    void* getSource() override;

    void run() override;

    JobType getType() override;

private:
    void initGraphics();
    void clipToPage();
    void finishPaint();
    void drawPage();

private:
    /**
     * Graphics buffer
     */
    xoj::util::CairoSurfaceSPtr buffer;

    /**
     * Graphics drawing
     */
    xoj::util::CairoSPtr cr;

    /**
     * Sidebar preview
     */
    SidebarPreviewBaseEntry* sidebarPreview = nullptr;

    /**
     * What to render. Read from the preview by the UI thread, as the preview's destructor only waits for this job once
     * the derived part of the preview is gone.
     */
    PreviewRenderType renderType;
    Layer::Index layer = 0;  ///< Not used for page previews
};
