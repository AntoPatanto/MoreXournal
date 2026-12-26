#include "RenderJob.h"

#include <algorithm>  // for any_of
#include <mutex>      // for mutex
#include <utility>    // for move
#include <vector>     // for vector

#include <cairo.h>  // for cairo_create, cairo_destroy, cairo_...

#include "control/Control.h"            // for Control
#include "control/ToolEnums.h"          // for TOOL_PLAY_OBJECT
#include "control/ToolHandler.h"        // for ToolHandler
#include "control/jobs/Job.h"           // for JOB_TYPE_RENDER, JobType
#include "gui/PageView.h"               // for XojPageView
#include "gui/XournalView.h"            // for XournalView
#include "gui/widgets/XournalWidget.h"  // for GTK_XOURNAL
#include "model/Document.h"             // for Document
#include "model/XojPage.h"              // for Page
#include "util/Assert.h"                // for xoj_assert
#include "util/Range.h"                 // for Range
#include "util/Rectangle.h"             // for Rectangle
#include "util/Util.h"                  // for execInUiThread
#include "util/raii/CairoWrappers.h"    // for CairoSurfaceSPtr, CairoSPtr
#include "util/raii/GObjectSPtr.h"      // for WidgetSPtr
#include "view/DocumentView.h"          // for DocumentView
#include "view/Mask.h"                  // for Mask

#if defined(__has_cpp_attribute) && __has_cpp_attribute(likely)
#define XOJ_CPP20_UNLIKELY [[unlikely]]
#else
#define XOJ_CPP20_UNLIKELY
#endif

using xoj::util::Rectangle;

RenderJob::RenderJob(XojPageView* view): view(view) {}

auto RenderJob::getSource() -> void* { return this->view; }

void RenderJob::rerenderRectangle(Rectangle<double> const& rect) {
    /**
     * Padding seems to be necessary to prevent artefacts of most strokes.
     * These artefacts are most pronounced when using the stroke deletion
     * tool on ellipses, but also occur occasionally when removing regular
     * strokes.
     **/
    constexpr int RENDER_PADDING = 1;

    Range maskRange(rect);
    maskRange.addPadding(RENDER_PADDING);
    maskRange = maskRange.intersect(Range(0, 0, view->page->getWidth(), view->page->getHeight()));
    if (maskRange.empty()) {
        return;
    }
    xoj::view::Mask newMask(view->xournal->getDpiScaleFactor(), maskRange, view->getBufferZoom(),
                            CAIRO_CONTENT_COLOR_ALPHA);

    auto docLock = renderToBuffer(newMask.get());

    std::lock_guard lock(this->view->drawingMutex);
    if (!view->buffer.isInitialized()) {
        // Todo: the buffer must not be uninitializable here, either by moving it into the job or by locking it at job
        // creation a shared prt may also be suffice.
        XOJ_CPP20_UNLIKELY return;
    }
    newMask.paintTo(view->buffer.get());
}

void RenderJob::run() {
    this->view->repaintRectMutex.lock();

    bool rerenderComplete = std::exchange(this->view->rerenderComplete, false);
    bool sizeChanged = std::exchange(this->view->sizeChanged, false);
    auto rerenderRects = std::move(this->view->rerenderRects);

    this->view->repaintRectMutex.unlock();

    if (rerenderComplete) {
        xoj::view::Mask newMask(view->xournal->getDpiScaleFactor(),
                                Range(0, 0, view->page->getWidth(), view->page->getHeight()), view->getBufferZoom(),
                                CAIRO_CONTENT_COLOR_ALPHA);

        {
            auto docLock = renderToBuffer(newMask.get());
            std::lock_guard lock(this->view->drawingMutex);
            std::swap(this->view->buffer, newMask);
        }
        if (sizeChanged) {
            // We do not have any control on what portion of the widget needs to be redrawn. Redraw it all.
            Util::execInUiThread([w = xoj::util::WidgetSPtr(view->xournal->getWidget(), xoj::util::ref)]() {
                gtk_widget_queue_draw(w.get());
            });
        } else {
            repaintPageArea(Range(0, 0, view->getWidth(), view->getHeight()));
        }
    } else {
        for (Rectangle<double> const& rect: rerenderRects) {
            rerenderRectangle(rect);
            repaintPageArea(Range(rect));
        }
    }
}

void RenderJob::repaintPageArea(const Range& area) const {
    // The position of the page depends on the layout and on the list of pages, which belong to the UI thread
    Util::execInUiThread([w = xoj::util::WidgetSPtr(view->xournal->getWidget(), xoj::util::ref),
                          xournal = view->xournal, view = this->view, area]() {
        if (!GTK_XOURNAL(w.get())->layout) {
            return;  // The widget was destroyed, and so was the view
        }
        const auto& pages = xournal->getViewPages();
        // The page may have been deleted meanwhile
        if (std::any_of(pages.begin(), pages.end(), [view](const auto& p) { return p.get() == view; })) {
            view->flagDirtyRegion(area);
        }
    });
}

auto RenderJob::renderToBuffer(cairo_t* cr) const -> std::shared_lock<Document> {
    const auto pdfCache = this->view->xournal->getCache();
    DocumentView localView;
    localView.setMarkAudioStroke(this->view->getXournal()->getControl()->getToolHandler()->getToolType() ==
                                 TOOL_PLAY_OBJECT);
    localView.setPdfCache(pdfCache.get());

    auto flags = xoj::view::BACKGROUND_SHOW_ALL;
    flags.showCheckerboard = xoj::view::SHOW_CHECKERBOARD;

    Document* doc = this->view->xournal->getDocument();
    flags = localView.drawPdfBackgroundUnlocked(doc, this->view->page, cr, flags);

    std::shared_lock<Document> lock(*doc);
    localView.drawPage(this->view->page, cr, false, flags);
    return lock;
}

auto RenderJob::getType() -> JobType { return JOB_TYPE_RENDER; }
