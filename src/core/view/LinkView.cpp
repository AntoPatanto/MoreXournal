#include "LinkView.h"

#include <string>
#include <string_view>

#include "model/Link.h"               // for Link
#include "util/Color.h"               // for cairo_set_source_rgbi
#include "util/Matrix.h"              // for Matrix
#include "util/raii/CairoWrappers.h"  // for CairoSaveGuard

using namespace xoj::view;

namespace {
std::string escapeCairoTagAttr(std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size());
    for (char c: value) {
        if (c == '\\' || c == '\'') {
            escaped.push_back('\\');
        }
        escaped.push_back(c);
    }
    return escaped;
}
}  // namespace

LinkView::LinkView(const Link* link): link(link) {}

auto LinkView::initPango(cairo_t* cr, const Link* l) -> xoj::util::GObjectSPtr<PangoLayout> {
    auto layout = l->createPangoLayout();
    pango_cairo_update_layout(cr, layout.get());
    pango_context_set_matrix(pango_layout_get_context(layout.get()), nullptr);

    return layout;
}

void LinkView::draw(const Context& ctx) const {
    xoj::util::CairoSaveGuard saveGuard(ctx.cr);

    cairo_set_operator(ctx.cr, CAIRO_OPERATOR_SOURCE);
    Util::cairo_set_source_rgbi(ctx.cr, link->getColor());

    const std::string attrs = "uri='" + escapeCairoTagAttr(link->getUrl()) + "'";
    cairo_tag_begin(ctx.cr, CAIRO_TAG_LINK, attrs.c_str());

    link->getTransformation().transformCairo(ctx.cr);

    auto layout = initPango(ctx.cr, link);
    const std::string& content = link->getText();
    pango_layout_set_text(layout.get(), content.c_str(), static_cast<int>(content.length()));

    pango_cairo_show_layout(ctx.cr, layout.get());

    cairo_tag_end(ctx.cr, CAIRO_TAG_LINK);
}
