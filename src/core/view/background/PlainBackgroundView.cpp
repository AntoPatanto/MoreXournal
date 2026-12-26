#include "PlainBackgroundView.h"

#include <algorithm>  // for max, min
#include <cmath>      // for isfinite

#include "util/safe_casts.h"                 // for ceil_cast, floor_cast
#include "view/background/BackgroundView.h"  // for BackgroundView, view

using namespace xoj::view;

PlainBackgroundView::PlainBackgroundView(double pageWidth, double pageHeight, Color backgroundColor):
        BackgroundView(pageWidth, pageHeight), backgroundColor(backgroundColor) {}

void PlainBackgroundView::draw(cairo_t* cr) const {
    Util::cairo_set_source_rgbi(cr, this->backgroundColor);
    cairo_paint(cr);
}

std::pair<int, int> PlainBackgroundView::getIndexBounds(double min, double max, double step, double margin,
                                                        double length) {
    // Reject tiny or non-finite steps so crafted background configs cannot generate millions of lines or dots.
    if (!(step >= 1.0) || !std::isfinite(step)) {
        return {1, 0};
    }
    const double lo = std::max(min, margin) / step;
    const double hi = std::min(max, length - margin) / step;
    if (!std::isfinite(lo) || !std::isfinite(hi) || lo > hi) {
        return {1, 0};
    }
    return {ceil_cast<int>(lo), floor_cast<int>(hi)};
}
