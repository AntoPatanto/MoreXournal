#include "StrokeHandler.h"

#include <algorithm>  // for max, min
#include <cmath>      // for ceil, pow, abs
#include <limits>     // for numeric_limits
#include <memory>     // for unique_ptr, mak...
#include <utility>    // for move
#include <vector>     // for vector

#include <gdk/gdk.h>  // for GdkEventKey

#include "control/Control.h"                          // for Control
#include "control/ToolEnums.h"                        // for DRAWING_TYPE_ST...
#include "control/ToolHandler.h"                      // for ToolHandler
#include "control/layer/LayerController.h"            // for LayerController
#include "control/settings/Settings.h"                // for Settings
#include "control/settings/SettingsEnums.h"           // for EmptyLastPageAppendType
#include "control/shaperecognizer/ShapeRecognizer.h"  // for ShapeRecognizer
#include "control/tools/InputHandler.h"               // for InputHandler::P...
#include "control/tools/SnapToGridInputHandler.h"     // for SnapToGridInput...
#include "gui/inputdevices/PositionInputData.h"       // for PositionInputData
#include "model/Document.h"                           // for Document
#include "model/Element.h"
#include "model/Layer.h"                                    // for Layer
#include "model/LineStyle.h"                                // for LineStyle
#include "model/Stroke.h"                                   // for Stroke, STROKE_...
#include "model/XojPage.h"                                  // for XojPage
#include "undo/InsertUndoAction.h"                          // for InsertUndoAction
#include "undo/RecognizerUndoAction.h"                      // for RecognizerUndoA...
#include "undo/UndoRedoHandler.h"                           // for UndoRedoHandler
#include "util/Assert.h"                                    // for xoj_assert
#include "util/DispatchPool.h"                              // for DispatchPool
#include "util/Range.h"                                     // for Range
#include "util/Rectangle.h"                                 // for Rectangle, util
#include "util/glib_casts.h"                                // for wrap_for_once_v
#include "view/overlays/StrokeToolFilledHighlighterView.h"  // for StrokeToolFilledHighlighterView
#include "view/overlays/StrokeToolFilledView.h"             // for StrokeToolFilledView
#include "view/overlays/StrokeToolView.h"                   // for StrokeToolView

#include "StrokeStabilizer.h"  // for Base, get

using xoj::util::Rectangle;

StrokeHandler::StrokeHandler(Control* control, const PageRef& page):
        InputHandler(control, page),
        snappingHandler(control->getSettings()),
        stabilizer(StrokeStabilizer::get(control->getSettings())),
        viewPool(std::make_shared<xoj::util::DispatchPool<xoj::view::StrokeToolView>>()) {
    snappingHandler.setPageRef(page);
}

StrokeHandler::~StrokeHandler() = default;

auto StrokeHandler::onKeyPressEvent(const KeyEvent&) -> bool { return false; }
auto StrokeHandler::onKeyReleaseEvent(const KeyEvent&) -> bool { return false; }

auto StrokeHandler::onMotionNotifyEvent(const PositionInputData& pos, double zoom) -> bool {
    if (!stroke) {
        return false;
    }

    if (convertedToShape) {
        // The shape is final: ignore any further motion until the button is released
        return true;
    }

    if (pos.pressure == 0) {
        /**
         * Some devices emit a move event with pressure 0 when lifting the stylus tip
         * Ignore those events
         */
        return true;
    }

    if (holdToShapeEnabled) {
        // Use the raw position: stabilizers lag behind the input device
        lastRawPos = Point(pos.x / zoom, pos.y / zoom);
        // The timer is also restarted when the pen comes back to the page, where onPointerOutsidePage() stopped it
        if (holdDetector.update({lastRawPos.x, lastRawPos.y}, zoom) || (!holdTimer && holdDetector.isArmed())) {
            restartHoldTimer();
        }
    }

    stabilizer->processEvent(pos, zoom);
    return true;
}

void StrokeHandler::paintTo(Point point) {
    if (this->hasPressure && point.z > 0.0) {
        point.z *= this->stroke->getWidth();
    }

    size_t pointCount = stroke->getPointCount();

    if (pointCount > 0) {
        Point endPoint = stroke->getPoint(pointCount - 1);
        double distance = point.lineLengthTo(endPoint);
        if (distance < PIXEL_MOTION_THRESHOLD) {  //(!validMotion(point, endPoint)) {
            if (pointCount == 1 && this->hasPressure && endPoint.z < point.z) {
                // Record the possible increase in pressure for the first point
                this->stroke->setLastPressure(point.z);
                this->viewPool->dispatch(xoj::view::StrokeToolView::THICKEN_FIRST_POINT_REQUEST, point.z);
            }
            return;
        }
        if (this->hasPressure) {
            /**
             * Both device and tool are pressure sensitive
             */
            if (const double widthDelta = point.z - endPoint.z;
                -widthDelta > MAX_WIDTH_VARIATION || widthDelta > MAX_WIDTH_VARIATION) {
                /**
                 * If the width variation is to big, decompose into shorter segments.
                 * Those segments can not be shorter than PIXEL_MOTION_THRESHOLD
                 */
                double nbSteps = std::min(std::ceil(std::abs(widthDelta) / MAX_WIDTH_VARIATION),
                                          std::floor(distance / PIXEL_MOTION_THRESHOLD));
                double stepLength = 1.0 / nbSteps;
                Point increment((point.x - endPoint.x) * stepLength, (point.y - endPoint.y) * stepLength,
                                widthDelta * stepLength);
                endPoint.z += increment.z;

                for (int i = 1; i < static_cast<int>(nbSteps); i++) {  // The last step is done below
                    endPoint.x += increment.x;
                    endPoint.y += increment.y;
                    endPoint.z += increment.z;
                    drawSegmentTo(endPoint);
                }
            }
        }
    }
    drawSegmentTo(point);
}

void StrokeHandler::drawSegmentTo(const Point& point) {

    this->stroke->addPoint(this->hasPressure ? point : Point(point.x, point.y));
    this->viewPool->dispatch(xoj::view::StrokeToolView::ADD_POINT_REQUEST, this->stroke->getPointVector().back());
    return;
}

void StrokeHandler::onPointerOutsidePage() { holdTimer.cancel(); }

void StrokeHandler::onSequenceCancelEvent() {
    holdTimer.cancel();
    convertedToShape = false;
    originalStroke.reset();
    if (this->stroke) {
        this->viewPool->dispatchAndClear(xoj::view::StrokeToolView::CANCELLATION_REQUEST,
                                         Range(this->stroke->getBoundingBox()));
        stroke.reset();
    }
}

void StrokeHandler::finalizeStroke(double pressure) {
    if (!stroke) {
        return;
    }

    /**
     * The stabilizer may have added a gap between the end of the stroke and the input device
     * Fill this gap.
     */
    stabilizer->finalizeStroke();

    // Backward compatibility and also easier to handle for me;-)
    // I cannot draw a line with one point, to draw a visible line I need two points,
    // twice the same Point is also OK
    if (auto const& pv = stroke->getPointVector(); pv.size() == 1) {
        const Point pt = pv.front();  // Make a copy, otherwise stroke->addPoint(pt); in UB
        if (this->hasPressure) {
            // Pressure inference provides a pressure value to the last event. Most devices set this value to 0.
            const double newPressure = std::max(pt.z, pressure * this->stroke->getWidth());
            this->stroke->setLastPressure(newPressure);
            this->viewPool->dispatch(xoj::view::StrokeToolView::THICKEN_FIRST_POINT_REQUEST, newPressure);
        }
        stroke->addPoint(pt);
    }

    stroke->freeUnusedPointItems();
}

void StrokeHandler::onButtonReleaseEvent(const PositionInputData& pos, double zoom) {
    if (!stroke) {
        return;
    }
    holdTimer.cancel();
    if (!convertedToShape) {
        // The shape is final: finalizing would let the stabilizer add points to it
        finalizeStroke(pos.pressure);
    }

    Layer* layer = page->getSelectedLayer();

    UndoRedoHandler* undo = control->getUndoRedoHandler();
    Stroke* insertedForUndo = convertedToShape ? originalStroke.get() : stroke.get();
    undo->addUndoAction(std::make_unique<InsertUndoAction>(page, layer, insertedForUndo));

    Settings* settings = control->getSettings();
    if (settings->getEmptyLastPageAppend() == EmptyLastPageAppendType::OnDrawOfLastPage) {
        auto* doc = control->getDocument();
        doc->lock_shared();
        auto pdfPageCount = doc->getPdfPageCount();
        auto lastPage = doc->getPageCount() - 1;
        doc->unlock_shared();
        if (pdfPageCount == 0) {
            auto currentPage = control->getCurrentPageNo();
            if (currentPage == lastPage) {
                control->insertNewPage(currentPage + 1, true);
            }
        }
    }

    ToolHandler* h = control->getToolHandler();
    if (!convertedToShape && h->getDrawingType() == DRAWING_TYPE_SHAPE_RECOGNIZER) {
        ShapeRecognizer reco(shapeRecognizerParams);

        auto recognized = reco.recognizePatterns(stroke.get(), control->getSettings()->getStrokeRecognizerMinSize());

        if (recognized) {
            // strokeRecognizerDetected handles the repainting and the deletion of the views.
            strokeRecognizerDetected(std::move(recognized), layer);
            return;
        }
    }

    auto ptr = stroke.get();
    if (convertedToShape) {
        xoj_assert(originalStroke);
        undo->addUndoAction(std::make_unique<RecognizerUndoAction>(page, layer, std::move(originalStroke), ptr));
    }
    Document* doc = control->getDocument();
    doc->lock();
    layer->addElement(std::move(stroke));
    doc->unlock();

    // Blitt the stroke to the page's buffer and delete all views.
    // Passing the empty Range() as no actual redrawing is necessary at this point
    this->viewPool->dispatchAndClear(xoj::view::StrokeToolView::FINALIZATION_REQUEST, Range());

    page->fireElementChanged(ptr);

    if (convertedToShape) {
        strokeToSelect = ptr;
    }
}

void StrokeHandler::strokeRecognizerDetected(std::unique_ptr<Stroke> recognized, Layer* layer) {
    recognized->setWidth(getRecognizedWidth());

    // snapping
    if (control->getSettings()->getSnapRecognizedShapesEnabled()) {
        snapRecognizedBoundsToGrid(*recognized);
    }

    UndoRedoHandler* undo = control->getUndoRedoHandler();
    auto recognizedPtr = recognized.get();
    auto strokePtr = stroke.get();
    undo->addUndoAction(std::make_unique<RecognizerUndoAction>(page, layer, std::move(stroke), recognizedPtr));

    Document* doc = control->getDocument();
    doc->lock();
    layer->addElement(std::move(recognized));
    doc->unlock();

    Range range = Range(recognizedPtr->getBoundingBox()).unite(Range(strokePtr->getBoundingBox()));

    this->viewPool->dispatch(xoj::view::StrokeToolView::STROKE_REPLACEMENT_REQUEST, *recognizedPtr);

    // Blitt the new stroke to the page's buffer, delete all the views and refresh the area (so the recognized stroke
    // gets displayed instead of the old one).
    this->viewPool->dispatchAndClear(xoj::view::StrokeToolView::FINALIZATION_REQUEST, range);
    page->fireElementChanged(recognizedPtr);

    strokeToSelect = recognizedPtr;
}

auto StrokeHandler::getRecognizedWidth() const -> double {
    return stroke->hasPressure() ? stroke->getAvgPressure() : stroke->getWidth();
}

void StrokeHandler::snapRecognizedBoundsToGrid(Stroke& recognized) const {
    Rectangle<double> oldSnappedBounds = recognized.getSnappedBounds();
    Point topLeft = Point(oldSnappedBounds.x, oldSnappedBounds.y);
    Point topLeftSnapped = snappingHandler.snapToGrid(topLeft, false);

    recognized.move(topLeftSnapped.x - topLeft.x, topLeftSnapped.y - topLeft.y);
    Rectangle<double> snappedBounds = recognized.getSnappedBounds();
    Point belowRight = Point(snappedBounds.x + snappedBounds.width, snappedBounds.y + snappedBounds.height);
    Point belowRightSnapped = snappingHandler.snapToGrid(belowRight, false);

    double fx = (std::abs(snappedBounds.width) > std::numeric_limits<double>::epsilon()) ?
                        (belowRightSnapped.x - topLeftSnapped.x) / snappedBounds.width :
                        1;
    double fy = (std::abs(snappedBounds.height) > std::numeric_limits<double>::epsilon()) ?
                        (belowRightSnapped.y - topLeftSnapped.y) / snappedBounds.height :
                        1;
    recognized.scale(topLeftSnapped.x, topLeftSnapped.y, fx, fy, 0, false);
}

void StrokeHandler::snapRecognizedLine(Stroke& recognized) const {
    xoj_assert(recognized.getPointCount() == 2);
    Point first = recognized.getPoint(0);
    Point second = recognized.getPoint(1);

    if (control->getSettings()->getSnapRecognizedShapesEnabled()) {
        // Move the whole line with its first point, then snap the second point to the angles and to the grid
        const Point firstSnapped = snappingHandler.snapToGrid(first, false);
        second.x += firstSnapped.x - first.x;
        second.y += firstSnapped.y - first.y;
        first = firstSnapped;
        second = snappingHandler.snap(second, first, false);
    } else {
        second = snappingHandler.snapRotation(second, first, false);
    }

    recognized.setPointVector({first, second});
}

void StrokeHandler::restartHoldTimer() {
    // Use a priority strictly below GDK_PRIORITY_EVENTS so queued motion events drain before hold-to-shape fires
    holdTimer = g_timeout_add_full(G_PRIORITY_HIGH_IDLE, holdToShapeDelay,
                                   xoj::util::wrap_for_once_v<holdTimerCallback>, this, nullptr);
}

void StrokeHandler::holdTimerCallback(StrokeHandler* self) {
    self->holdTimer.consume();
    if (gdk_display_get_default() && gdk_events_pending()) {
        self->restartHoldTimer();
        return;
    }
    self->tryConvertToShape();
}

void StrokeHandler::tryConvertToShape() {
    if (!stroke || convertedToShape || !holdDetector.isArmed()) {
        return;
    }

    // Recognize a copy: the stroke may lag behind the input device (stabilizer), so add the device's position to it
    auto probe = stroke->cloneStroke();
    probe->addPoint(lastRawPos);

    ShapeRecognizer reco(shapeRecognizerParams);
    auto recognized = reco.recognizePatterns(probe.get(), control->getSettings()->getStrokeRecognizerMinSize());
    if (!recognized) {
        // Keep drawing normally. The next movement re-arms the detector.
        holdDetector.disarm();
        return;
    }

    recognized->setWidth(getRecognizedWidth());
    if (recognized->getPointCount() == 2) {
        snapRecognizedLine(*recognized);
    } else if (control->getSettings()->getSnapRecognizedShapesEnabled()) {
        snapRecognizedBoundsToGrid(*recognized);
    }

    // Flush stabilizer lag and ensure at least two points before saving the freehand stroke for undo
    stabilizer->finalizeStroke();
    if (auto const& pv = stroke->getPointVector(); pv.size() == 1) {
        const Point pt = pv.front();
        stroke->addPoint(pt);
    }
    stroke->freeUnusedPointItems();

    Range dirtyRange = Range(stroke->getBoundingBox()).unite(Range(recognized->getBoundingBox()));
    originalStroke = std::move(stroke);
    stroke = std::move(recognized);
    convertedToShape = true;

    this->viewPool->dispatch(xoj::view::StrokeToolView::STROKE_REPLACEMENT_REQUEST, *stroke);
    this->viewPool->dispatch(xoj::view::StrokeToolView::FLAG_DIRTY_REGION, dirtyRange);
}

void StrokeHandler::onButtonPressEvent(const PositionInputData& pos, double zoom) {
    xoj_assert(!stroke);

    this->buttonDownPoint.x = pos.x / zoom;
    this->buttonDownPoint.y = pos.y / zoom;

    stroke = createStroke(this->control);
    if (recordsUsedColor) {
        control->recordUsedColor(*stroke);
    }

    this->hasPressure = this->stroke->getToolType().isPressureSensitive() && pos.pressure != Point::NO_PRESSURE;

    const double width = this->hasPressure ? pos.pressure * stroke->getWidth() : Point::NO_PRESSURE;
    stroke->addPoint(Point(this->buttonDownPoint.x, this->buttonDownPoint.y, width));

    stabilizer->initialize(this, zoom, pos);

    convertedToShape = false;
    originalStroke.reset();

    ToolHandler* h = control->getToolHandler();
    Settings* settings = control->getSettings();
    shapeRecognizerParams = settings->getShapeRecognizerParams();
    // Only for freehand pen and highlighter strokes: not for the laser pointer nor the whiteout eraser. The shape
    // recognizer drawing type already converts strokes on release.
    holdToShapeEnabled = settings->isHoldToShapeEnabled() &&
                         (h->getToolType() == TOOL_PEN || h->getToolType() == TOOL_HIGHLIGHTER) &&
                         h->getDrawingType() != DRAWING_TYPE_SHAPE_RECOGNIZER;
    if (holdToShapeEnabled) {
        holdToShapeDelay = static_cast<unsigned int>(settings->getHoldToShapeDelay());
        holdDetector.setTolerancePx(settings->getHoldToShapeTolerancePx());
        lastRawPos = Point(this->buttonDownPoint.x, this->buttonDownPoint.y);
        holdDetector.start({lastRawPos.x, lastRawPos.y});
        restartHoldTimer();
    }
}

void StrokeHandler::onButtonDoublePressEvent(const PositionInputData&, double) {
    // nothing to do
}

auto StrokeHandler::createView(xoj::view::Repaintable* parent) const -> std::unique_ptr<xoj::view::OverlayView> {
    xoj_assert(this->stroke);
    const Stroke& s = *this->stroke;
    if (s.getFill() != -1) {
        if (s.getToolType() == StrokeTool::HIGHLIGHTER) {
            // Filled highlighter requires to wipe the mask entirely at every iteration
            // It has a dedicated view class.
            return std::make_unique<xoj::view::StrokeToolFilledHighlighterView>(this, s, parent);
        } else {
            return std::make_unique<xoj::view::StrokeToolFilledView>(this, s, parent);
        }
    } else {
        return std::make_unique<xoj::view::StrokeToolView>(this, s, parent);
    }
}

auto StrokeHandler::getViewPool() const -> const std::shared_ptr<xoj::util::DispatchPool<xoj::view::StrokeToolView>>& {
    return viewPool;
}
