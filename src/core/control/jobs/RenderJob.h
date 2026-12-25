/*
 * Xournal++
 *
 * A job which redraws a page or a page region
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <shared_mutex>  // for shared_lock

#include <cairo.h>  // for cairo_t

#include "Job.h"  // for Job, JobType

class Document;
class Range;
class XojPageView;
namespace xoj::util {
template <class T>
class Rectangle;
}  // namespace xoj::util

class RenderJob: public Job {
public:
    RenderJob(XojPageView* view);

protected:
    ~RenderJob() override = default;

public:
    JobType getType() override;

    void* getSource() override;

    void run() override;

private:
    /// Have the UI thread repaint the area, in page coordinates
    void repaintPageArea(const Range& area) const;

    void rerenderRectangle(xoj::util::Rectangle<double> const& rect);

    /**
     * @return The lock on the document. It must be held until the rendering is in the buffer of the page. Otherwise,
     * the user could add an element meanwhile: it would be painted to the old buffer only, and disappear from the
     * screen.
     */
    [[nodiscard]] std::shared_lock<Document> renderToBuffer(cairo_t* cr) const;

private:
    XojPageView* view;
};
