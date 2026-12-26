/*
 * MoreXournal
 *
 * GTK integration tests for pen, mouse, touch drawing, stabilizers and hold-to-shape
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <memory>
#include <vector>

#include <gtk/gtk.h>

#include "../dialog/GtkTest.h"
#include "control/Control.h"
#include "control/ToolEnums.h"
#include "control/ToolHandler.h"
#include "control/settings/ButtonConfig.h"
#include "control/settings/Settings.h"
#include "control/settings/SettingsEnums.h"
#include "control/tools/EditSelection.h"
#include "control/tools/StrokeHandler.h"
#include "control/tools/StrokeStabilizerEnum.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/dialog/ButtonConfigGui.h"
#include "gui/inputdevices/DeviceId.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/inputdevices/MouseInputHandler.h"
#include "gui/inputdevices/PositionInputData.h"
#include "gui/inputdevices/StylusInputHandler.h"
#include "gui/inputdevices/TouchDrawingInputHandler.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/Matrix.h"
#include "util/PathUtil.h"

#include "config-test.h"

namespace {

struct TestHarness {
    GladeSearchpath gladeSearchPath;
    Control control;
    MainWindow window;
    GdkDevice* pointerDevice = nullptr;
    GdkDevice* secondDevice = nullptr;

    explicit TestHarness(GtkApplication* app):
            gladeSearchPath(makeSearchPath()),
            control(G_APPLICATION(app), &gladeSearchPath),
            window(&gladeSearchPath, &control, app) {
        control.initWindow(&window, true);
        window.populate(&gladeSearchPath);
        control.newFile();

        GtkWidget* winWidget = window.getWindow();
        gtk_window_set_default_size(GTK_WINDOW(winWidget), 900, 900);
        gtk_widget_realize(winWidget);
        gtk_widget_realize(window.getXournal()->getWidget());
        GtkAllocation alloc{0, 0, 900, 900};
        gtk_widget_size_allocate(winWidget, &alloc);
        window.getXournal()->layoutPages();
        while (gtk_events_pending()) {
            gtk_main_iteration();
        }

        GdkDisplay* display = gtk_widget_get_display(winWidget);
        GdkSeat* seat = gdk_display_get_default_seat(display);
        pointerDevice = gdk_seat_get_pointer(seat);
        secondDevice = gdk_seat_get_keyboard(seat);
    }

    ~TestHarness() {
        gtk_widget_unrealize(window.getXournal()->getWidget());
        gtk_widget_unrealize(window.getWindow());
        gdk_display_sync(gdk_display_get_default());
        while (gtk_events_pending()) {
            gtk_main_iteration();
        }
    }

    static GladeSearchpath makeSearchPath() {
        GladeSearchpath sp;
        sp.addSearchDirectory(GET_UI_FOLDER);
        sp.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        return sp;
    }

    InputContext* inputContext() const { return GTK_XOURNAL(window.getXournal()->getWidget())->input; }

    XojPageView* pageView(size_t idx) const { return window.getXournal()->getViewFor(idx); }

    xoj::util::Point<double> pageToLayout(const XojPageView* pv, double pageX, double pageY) const {
        const double z = window.getXournal()->getZoom();
        const auto origin = pv->getPixelPosition();
        return {origin.x + pageX * z, origin.y + pageY * z};
    }

    static InputEvent makeEvent(InputEventType type, InputDeviceClass devClass, GdkDevice* dev,
                                xoj::util::Point<double> layoutPos, guint button = 1, guint32 ts = 1000,
                                GdkModifierType state = static_cast<GdkModifierType>(0),
                                GdkEventSequence* seq = nullptr) {
        InputEvent ev{};
        ev.device = dev;
        ev.deviceId = DeviceId(dev);
        ev.type = type;
        ev.deviceClass = devClass;
        ev.deviceName = "test-device";
        ev.absolute = layoutPos;
        ev.relative = layoutPos;
        ev.button = button;
        ev.state = state;
        ev.pressure = Point::NO_PRESSURE;
        ev.sequence = seq;
        ev.timestamp = ts;
        return ev;
    }

    static void pumpForMs(int64_t ms) {
        const int64_t deadline = g_get_monotonic_time() + ms * 1000;
        while (g_get_monotonic_time() < deadline) {
            while (gtk_events_pending()) {
                gtk_main_iteration();
            }
            g_usleep(5000);
        }
        while (gtk_events_pending()) {
            gtk_main_iteration();
        }
    }

    static std::unique_ptr<Stroke> makeHorizontalStroke(double x1, double x2, double y) {
        auto s = std::make_unique<Stroke>();
        s->setWidth(2.0);
        s->addPoint(Point(x1, y));
        s->addPoint(Point(x2, y));
        return s;
    }
};

}  // namespace

// DRAW-1 / UPSTREAM-3: deleting a page (e.g. via Ctrl+Z) during a shape drag must not crash
class DeletePageDuringDragTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);

        h.control.insertNewPage(1, false);
        h.window.getXournal()->layoutPages();
        ASSERT_EQ(h.window.getXournal()->getViewPages().size(), 2U);

        h.control.selectTool(TOOL_DRAW_RECT);
        MouseInputHandler mouse(h.inputContext());

        XojPageView* pv2 = h.pageView(1);
        ASSERT_NE(pv2, nullptr);
        const auto p1 = h.pageToLayout(pv2, 100, 100);
        const auto p2 = h.pageToLayout(pv2, 200, 180);
        const auto p3 = h.pageToLayout(pv2, 240, 200);

        mouse.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, p1, 1, 100));
        mouse.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, p2, 1, 120));

        // Undo the page insertion while the rectangle drag is active
        h.control.getUndoRedoHandler()->undo();
        ASSERT_EQ(h.window.getXournal()->getViewPages().size(), 1U);

        // Continuing motion and releasing must not dereference the freed XojPageView
        mouse.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, p3, 1, 140));
        mouse.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, p3, 1, 160));
    }
};
TEST_F(DeletePageDuringDragTest, undoNewPageDuringShapeDragDoesNotCrash) {}

// DRAW-2: moving the pen outside the page must cancel hold-to-shape instead of converting the stroke
class HoldToShapeOutsidePageTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);

        Settings* settings = h.control.getSettings();
        settings->setHoldToShapeEnabled(true);
        settings->setHoldToShapeDelay(50);
        h.control.selectTool(TOOL_PEN);

        MouseInputHandler mouse(h.inputContext());
        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);

        guint32 ts = 1000;
        const double pageW = pv->getWidth();
        // Start well inside page 1 and move to the right edge
        mouse.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                            h.pageToLayout(pv, pageW - 150, 200), 1, ts));
        for (int i = 1; i <= 15; i++) {
            ts += 10;
            mouse.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                                h.pageToLayout(pv, pageW - 150 + i * 9.5, 200), 1, ts));
        }

        // Move outside the right edge of the page for longer than holdToShapeDelay
        for (int i = 0; i < 6; i++) {
            ts += 25;
            const auto outside = h.pageToLayout(pv, pageW + 30 + i * 5, 200 + i * 5);
            ASSERT_EQ(h.window.getXournal()->getLayout()->getPageViewAt(static_cast<int>(outside.x),
                                                                        static_cast<int>(outside.y)),
                      nullptr);
            mouse.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, outside, 1, ts));
            TestHarness::pumpForMs(20);
        }

        // Return onto the page and draw downward so the full stroke is clearly not a straight line
        for (int i = 0; i < 12; i++) {
            ts += 10;
            mouse.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                                h.pageToLayout(pv, pageW - 20 - i * 5, 230 + i * 10), 1, ts));
        }
        ts += 10;
        mouse.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                            h.pageToLayout(pv, pageW - 80, 340), 1, ts));

        const auto& elems = pv->getPage()->getSelectedLayer()->getElements();
        ASSERT_EQ(elems.size(), 1U);
        const auto* stroke = dynamic_cast<const Stroke*>(elems[0].get());
        ASSERT_NE(stroke, nullptr);
        // Must still be the full freehand stroke (not a 2-point line converted while outside the page)
        EXPECT_GT(stroke->getPointCount(), 15U);
        EXPECT_GT(stroke->getPointVector().back().y, 300.0);
    }
};
TEST_F(HoldToShapeOutsidePageTest, movingOutsidePageDoesNotTriggerHoldToShape) {}

// Hold-to-shape must also start when the pen left the page by a pixel and came back within the tolerance
class HoldToShapeAtPageEdgeTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);

        Settings* settings = h.control.getSettings();
        settings->setHoldToShapeEnabled(true);
        settings->setHoldToShapeDelay(50);
        h.control.selectTool(TOOL_PEN);

        MouseInputHandler mouse(h.inputContext());
        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);

        guint32 ts = 1000;
        const double pageW = pv->getWidth();
        mouse.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                            h.pageToLayout(pv, pageW - 152, 200), 1, ts));
        for (int i = 1; i <= 15; i++) {
            ts += 10;
            mouse.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                                h.pageToLayout(pv, pageW - 152 + i * 10, 200), 1, ts));
        }

        // The hand trembles while it holds the pen: one event falls outside of the page
        const auto outside = h.pageToLayout(pv, pageW + 2, 200);
        ASSERT_EQ(h.window.getXournal()->getLayout()->getPageViewAt(static_cast<int>(outside.x),
                                                                    static_cast<int>(outside.y)),
                  nullptr);
        mouse.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, outside, 1, ts += 10));
        const auto inside = h.pageToLayout(pv, pageW - 2, 200);
        mouse.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, inside, 1, ts += 10));
        TestHarness::pumpForMs(150);
        mouse.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, inside, 1,
                                            ts += 200));

        // A stroke that became a shape stays selected until the next stroke
        const EditSelection* selection = h.window.getXournal()->getSelection();
        ASSERT_NE(selection, nullptr);
        EXPECT_TRUE(selection->isTransient());
        h.window.getXournal()->clearSelection();
    }
};
TEST_F(HoldToShapeAtPageEdgeTest, leavingThePageByAPixelDoesNotStopHoldToShape) {}

// DRAW-3: hold-to-shape timer defers while GDK events are queued after a UI stall
class HoldToShapePendingEventsTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);

        Settings* settings = h.control.getSettings();
        settings->setHoldToShapeEnabled(true);
        settings->setHoldToShapeDelay(40);
        h.control.selectTool(TOOL_PEN);

        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);
        StrokeHandler handler(&h.control, pv->getPage());

        PositionInputData pos{};
        pos.x = 50.0;
        pos.y = 100.0;
        pos.pressure = Point::NO_PRESSURE;
        pos.timestamp = 100;
        handler.onButtonPressEvent(pos, 1.0);
        for (int i = 1; i <= 20; i++) {
            pos.x = 50.0 + i * 10.0;
            pos.timestamp = 100 + static_cast<guint32>(i * 5);
            handler.onMotionNotifyEvent(pos, 1.0);
        }

        // Simulate a stall longer than holdToShapeDelay without pumping GLib
        g_usleep(70000);

        // Queue two GDK motion events as happens during a stall
        for (int k = 0; k < 2; k++) {
            GdkEvent* pendingEv = gdk_event_new(GDK_MOTION_NOTIFY);
            pendingEv->motion.window =
                    GDK_WINDOW(g_object_ref(gtk_widget_get_window(h.window.getXournal()->getWidget())));
            pendingEv->motion.time = 250 + static_cast<guint32>(k * 10);
            pendingEv->motion.x = 260.0 + k * 20.0;
            pendingEv->motion.y = 130.0 + k * 20.0;
            pendingEv->motion.device = h.pointerDevice;
            gdk_event_set_source_device(pendingEv, h.pointerDevice);
            gdk_event_put(pendingEv);
            gdk_event_free(pendingEv);
        }

        // Dispatch the two queued GDK events: with G_PRIORITY_HIGH_IDLE, GDK_PRIORITY_EVENTS must run first
        // without firing holdTimer in the same iteration.
        g_main_context_iteration(nullptr, FALSE);
        ASSERT_NE(handler.getStroke(), nullptr);
        EXPECT_GT(handler.getStroke()->getPointCount(), 2U);

        g_main_context_iteration(nullptr, FALSE);
        ASSERT_NE(handler.getStroke(), nullptr);
        EXPECT_GT(handler.getStroke()->getPointCount(), 2U);

        // Once the queue is empty and the pen genuinely holds still, hold-to-shape still converts the line
        TestHarness::pumpForMs(80);
        ASSERT_NE(handler.getStroke(), nullptr);
        EXPECT_EQ(handler.getStroke()->getPointCount(), 2U);

        // Clean up the handler before test teardown
        handler.onSequenceCancelEvent();
    }
};
TEST_F(HoldToShapePendingEventsTest, holdTimerDefersWhileGdkEventsArePending) {}

// DRAW-4: sequence cancellation cleans up vertical space, eraser, selector and image size selection
class SequenceCancelToolsTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);
        ASSERT_NE(h.secondDevice, nullptr);

        h.control.getSettings()->setTouchDrawingEnabled(true);
        TouchDrawingInputHandler touch(h.inputContext());
        StylusInputHandler stylus(h.inputContext());

        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);
        Layer* layer = pv->getPage()->getSelectedLayer();

        auto* seq1 = reinterpret_cast<GdkEventSequence*>(1);
        auto* seq2 = reinterpret_cast<GdkEventSequence*>(2);

        // Part A: Vertical space tool adopts elements on press; two-finger cancel must return them to the layer
        layer->addElement(TestHarness::makeHorizontalStroke(50, 250, 200));
        layer->addElement(TestHarness::makeHorizontalStroke(50, 250, 300));
        ASSERT_EQ(layer->getElements().size(), 2U);

        h.control.selectTool(TOOL_VERTICAL_SPACE);
        touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv, 100, 100), 1, 100, static_cast<GdkModifierType>(0),
                                            seq1));
        EXPECT_EQ(layer->getElements().size(), 0U);  // adopted by vertical space handler

        // Second finger cancels the sequence
        touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv, 150, 120), 1, 110, static_cast<GdkModifierType>(0),
                                            seq2));
        touch.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv, 150, 120), 1, 120, static_cast<GdkModifierType>(0),
                                            seq2));
        touch.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv, 100, 100), 1, 130, static_cast<GdkModifierType>(0),
                                            seq1));

        EXPECT_EQ(layer->getElements().size(), 2U);

        // Part B: Eraser cancelled by second finger must not erase on subsequent pen hover
        h.control.selectTool(TOOL_ERASER);
        h.control.getToolHandler()->setEraserType(ERASER_TYPE_DELETE_STROKE);
        touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv, 100, 50), 1, 200, static_cast<GdkModifierType>(0),
                                            seq1));
        touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv, 150, 60), 1, 210, static_cast<GdkModifierType>(0),
                                            seq2));
        touch.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv, 150, 60), 1, 220, static_cast<GdkModifierType>(0),
                                            seq2));
        touch.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv, 100, 50), 1, 230, static_cast<GdkModifierType>(0),
                                            seq1));

        // Hover over the stroke at y=200 with stylus (no button pressed)
        stylus.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_PEN, h.pointerDevice,
                                             h.pageToLayout(pv, 150, 200), 0, 250));
        EXPECT_EQ(layer->getElements().size(), 2U);

        // Part C: Selector and imageSizeSelection cancelled cleanly without locking the page
        for (ToolType tt: {TOOL_SELECT_RECT, TOOL_IMAGE}) {
            h.control.selectTool(tt);
            touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                                h.pageToLayout(pv, 60, 60), 1, 300, static_cast<GdkModifierType>(0),
                                                seq1));
            touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                                h.pageToLayout(pv, 90, 90), 1, 310, static_cast<GdkModifierType>(0),
                                                seq2));
            touch.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                                h.pageToLayout(pv, 90, 90), 1, 320, static_cast<GdkModifierType>(0),
                                                seq2));
            touch.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                                h.pageToLayout(pv, 60, 60), 1, 330, static_cast<GdkModifierType>(0),
                                                seq1));
        }

        // Verify the page still accepts a normal pen stroke after all cancellations
        h.control.selectTool(TOOL_PEN);
        stylus.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_PEN, h.pointerDevice,
                                             h.pageToLayout(pv, 80, 400), 1, 400));
        stylus.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_PEN, h.pointerDevice,
                                             h.pageToLayout(pv, 180, 400), 1, 420));
        stylus.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_PEN, h.pointerDevice,
                                             h.pageToLayout(pv, 180, 400), 1, 440));
        EXPECT_EQ(layer->getElements().size(), 3U);
    }
};
TEST_F(SequenceCancelToolsTest, twoFingerCancelFinishesVerticalSpaceEraserSelectorAndImage) {}

// DRAW-6 & DRAW-12: zoom changes mid-stroke stay aligned, and repeated positions at deadzone cusps never produce NaN
class StrokeStabilizerFixesTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        Settings* settings = h.control.getSettings();
        settings->setHoldToShapeEnabled(false);
        h.control.selectTool(TOOL_PEN);
        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);

        // DRAW-6: test zoom change mid-stroke across stabilizer modes
        struct Mode {
            StrokeStabilizer::AveragingMethod avg;
            StrokeStabilizer::Preprocessor pre;
        };
        const std::vector<Mode> modes = {
                {StrokeStabilizer::AveragingMethod::NONE, StrokeStabilizer::Preprocessor::NONE},
                {StrokeStabilizer::AveragingMethod::ARITHMETIC, StrokeStabilizer::Preprocessor::NONE},
                {StrokeStabilizer::AveragingMethod::VELOCITY_GAUSSIAN, StrokeStabilizer::Preprocessor::NONE},
                {StrokeStabilizer::AveragingMethod::NONE, StrokeStabilizer::Preprocessor::DEADZONE},
                {StrokeStabilizer::AveragingMethod::NONE, StrokeStabilizer::Preprocessor::INERTIA},
                {StrokeStabilizer::AveragingMethod::ARITHMETIC, StrokeStabilizer::Preprocessor::DEADZONE},
        };

        for (size_t m = 0; m < modes.size(); m++) {
            settings->setStabilizerAveragingMethod(modes[m].avg);
            settings->setStabilizerPreprocessor(modes[m].pre);
            settings->setStabilizerBuffersize(5);
            settings->setStabilizerDeadzoneRadius(1.3);

            StrokeHandler handler(&h.control, pv->getPage());
            PositionInputData pos{};
            pos.pressure = Point::NO_PRESSURE;

            // First half at zoom 1.0 along page y = 100, x = 50..100
            pos.x = 50.0;
            pos.y = 100.0;
            pos.timestamp = 10;
            handler.onButtonPressEvent(pos, 1.0);
            for (int i = 1; i <= 10; i++) {
                pos.x = 50.0 + i * 5.0;
                pos.y = 100.0;
                pos.timestamp = 10 + static_cast<guint32>(i * 10);
                handler.onMotionNotifyEvent(pos, 1.0);
            }

            // Second half at zoom 2.0 along page y = 100 (widget y = 200), page x = 105..150 (widget x = 210..300)
            for (int i = 1; i <= 10; i++) {
                pos.x = (100.0 + i * 5.0) * 2.0;
                pos.y = 100.0 * 2.0;
                pos.timestamp = 110 + static_cast<guint32>(i * 10);
                handler.onMotionNotifyEvent(pos, 2.0);
            }
            handler.onButtonReleaseEvent(pos, 2.0);

            const auto& elems = pv->getPage()->getSelectedLayer()->getElements();
            ASSERT_FALSE(elems.empty());
            const auto* stroke = dynamic_cast<const Stroke*>(elems.back().get());
            ASSERT_NE(stroke, nullptr);
            for (const auto& pt: stroke->getPointVector()) {
                EXPECT_NEAR(pt.y, 100.0, 2.0) << "mode #" << m;
                EXPECT_GE(pt.x, 48.0) << "mode #" << m;
                EXPECT_LE(pt.x, 152.0) << "mode #" << m;
            }
        }

        // DRAW-12: Arithmetic + Deadzone with cusp detection and repeated positions at sharp turns must not produce NaN
        settings->setStabilizerAveragingMethod(StrokeStabilizer::AveragingMethod::ARITHMETIC);
        settings->setStabilizerPreprocessor(StrokeStabilizer::Preprocessor::DEADZONE);
        settings->setStabilizerBuffersize(20);
        settings->setStabilizerDeadzoneRadius(1.3);
        settings->setStabilizerCuspDetection(true);

        StrokeHandler handler(&h.control, pv->getPage());
        PositionInputData pos{};
        pos.x = 100.0;
        pos.y = 200.0;
        pos.pressure = 0.5;
        pos.timestamp = 10;
        handler.onButtonPressEvent(pos, 1.0);

        guint32 ts = 10;
        // Fast zigzag with repeated coordinates (varying only pressure) right at the turns
        for (int seg = 0; seg < 10; seg++) {
            const double dir = (seg % 2 == 0) ? 1.0 : -1.0;
            for (int step = 1; step <= 6; step++) {
                ts += 5;
                pos.x += dir * 35.0;
                pos.y += 2.0;
                pos.pressure = 0.5;
                pos.timestamp = ts;
                handler.onMotionNotifyEvent(pos, 1.0);
            }
            // Repeat the exact same position with changed pressure at the turn
            ts += 5;
            pos.pressure = 0.7;
            pos.timestamp = ts;
            handler.onMotionNotifyEvent(pos, 1.0);
        }
        handler.onButtonReleaseEvent(pos, 1.0);

        const auto* zigzag = dynamic_cast<const Stroke*>(pv->getPage()->getSelectedLayer()->getElements().back().get());
        ASSERT_NE(zigzag, nullptr);
        ASSERT_GT(zigzag->getPointCount(), 5U);
        for (const auto& pt: zigzag->getPointVector()) {
            EXPECT_TRUE(std::isfinite(pt.x));
            EXPECT_TRUE(std::isfinite(pt.y));
        }
    }
};
TEST_F(StrokeStabilizerFixesTest, handlesZoomChangeMidStrokeAndCuspRepeatedPosition) {}

// DRAW-9: TOOL_IMAGE, TOOL_VERTICAL_SPACE, TOOL_TEXT, TOOL_LATEX are single-page tools
class SinglePageToolsBoundaryTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);

        ToolHandler* th = h.control.getToolHandler();
        for (ToolType tt: {TOOL_IMAGE, TOOL_VERTICAL_SPACE, TOOL_TEXT, TOOL_LATEX}) {
            h.control.selectTool(tt);
            EXPECT_TRUE(th->isSinglePageTool()) << "tool " << toolTypeToString(tt);
        }

        h.control.insertNewPage(1, false);
        h.window.getXournal()->layoutPages();
        XojPageView* pv1 = h.pageView(0);
        XojPageView* pv2 = h.pageView(1);
        ASSERT_NE(pv1, nullptr);
        ASSERT_NE(pv2, nullptr);

        // Place a stroke on page 1 and page 2
        auto s1 = TestHarness::makeHorizontalStroke(50, 200, 200);
        auto s2 = TestHarness::makeHorizontalStroke(50, 200, 200);
        const Element* s2Ptr = s2.get();
        pv1->getPage()->getSelectedLayer()->addElement(std::move(s1));
        pv2->getPage()->getSelectedLayer()->addElement(std::move(s2));

        // Drag vertical space starting on page 1 down onto page 2: page 2 must be untouched
        MouseInputHandler mouse(h.inputContext());
        h.control.selectTool(TOOL_VERTICAL_SPACE);
        mouse.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                            h.pageToLayout(pv1, 100, 100), 1, 100));
        mouse.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                            h.pageToLayout(pv2, 100, 150), 1, 120));
        mouse.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                            h.pageToLayout(pv2, 100, 150), 1, 140));

        EXPECT_NEAR(s2Ptr->getBoundingBox().y, 200.0, 1.0);

        // Drag text selection from page 1 onto page 2: page 1 keeps its text editor, page 2 does not open one
        auto text = std::make_unique<Text>();
        text->setText("Hello world");
        text->setTransformation(xoj::util::Matrix::TRANSLATION(50, 50));
        pv1->getPage()->getSelectedLayer()->addElement(std::move(text));

        h.control.selectTool(TOOL_TEXT);
        mouse.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                            h.pageToLayout(pv1, 55, 55), 1, 200));
        ASSERT_NE(pv1->getTextEditor(), nullptr);
        mouse.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                            h.pageToLayout(pv2, 100, 100), 1, 220));
        mouse.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                            h.pageToLayout(pv2, 100, 100), 1, 240));
        EXPECT_NE(pv1->getTextEditor(), nullptr);
        EXPECT_EQ(pv2->getTextEditor(), nullptr);
        pv1->endText();
    }
};
TEST_F(SinglePageToolsBoundaryTest, verticalSpaceAndTextStayOnStartingPage) {}

// DRAW-11: second finger landing on another page must still cancel the stroke on the starting page
class TouchSecondFingerOtherPageTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.secondDevice, nullptr);

        h.control.getSettings()->setTouchDrawingEnabled(true);
        h.control.selectTool(TOOL_PEN);
        h.control.insertNewPage(1, false);
        h.window.getXournal()->layoutPages();
        XojPageView* pv1 = h.pageView(0);
        XojPageView* pv2 = h.pageView(1);
        ASSERT_NE(pv1, nullptr);
        ASSERT_NE(pv2, nullptr);

        TouchDrawingInputHandler touch(h.inputContext());
        auto* seq1 = reinterpret_cast<GdkEventSequence*>(1);
        auto* seq2 = reinterpret_cast<GdkEventSequence*>(2);

        touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv1, 100, 100), 1, 100, static_cast<GdkModifierType>(0),
                                            seq1));
        touch.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv1, 160, 100), 1, 120, static_cast<GdkModifierType>(0),
                                            seq1));

        // Second finger lands on page 2
        touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv2, 100, 100), 1, 130, static_cast<GdkModifierType>(0),
                                            seq2));
        touch.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv2, 100, 100), 1, 140, static_cast<GdkModifierType>(0),
                                            seq2));
        touch.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv1, 160, 100), 1, 150, static_cast<GdkModifierType>(0),
                                            seq1));

        EXPECT_EQ(pv1->getPage()->getSelectedLayer()->getElements().size(), 0U);
        EXPECT_EQ(pv2->getPage()->getSelectedLayer()->getElements().size(), 0U);
    }
};
TEST_F(TouchSecondFingerOtherPageTest, secondFingerOnPage2CancelsStrokeOnPage1) {}

// INPUT-6: holding stylus side button across LEAVE/ENTER (e.g. over floating tool pill) keeps eraser active
class StylusSideButtonLeaveEnterTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);

        *h.control.getSettings()->getButtonConfig(Button::BUTTON_STYLUS_ONE) =
                ButtonConfig(TOOL_ERASER, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_DEFAULT);
        h.control.getToolHandler()->loadButtonSettings();
        h.control.selectTool(TOOL_PEN);

        StylusInputHandler stylus(h.inputContext());
        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);

        const auto p1 = h.pageToLayout(pv, 100, 100);
        const auto p2 = h.pageToLayout(pv, 120, 100);

        // Press side button (button 2) while hovering, then leave and re-enter with GDK_BUTTON2_MASK held
        stylus.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, p1, 2, 100,
                                             GDK_BUTTON2_MASK));
        EXPECT_EQ(h.control.getToolHandler()->getToolType(), TOOL_ERASER);

        stylus.handle(
                TestHarness::makeEvent(LEAVE_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, p1, 0, 110, GDK_BUTTON2_MASK));
        stylus.handle(
                TestHarness::makeEvent(ENTER_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, p2, 0, 120, GDK_BUTTON2_MASK));
        stylus.handle(
                TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, p2, 0, 130, GDK_BUTTON2_MASK));
        EXPECT_EQ(h.control.getToolHandler()->getToolType(), TOOL_ERASER);

        // Touch the page with tip while side button is still held: must erase, not draw a pen stroke
        stylus.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, p2, 1, 140,
                                             static_cast<GdkModifierType>(GDK_BUTTON1_MASK | GDK_BUTTON2_MASK)));
        EXPECT_EQ(h.control.getToolHandler()->getToolType(), TOOL_ERASER);

        // Leave while actively erasing: side button modifier must stay set
        stylus.handle(TestHarness::makeEvent(LEAVE_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, p2, 0, 150,
                                             static_cast<GdkModifierType>(GDK_BUTTON1_MASK | GDK_BUTTON2_MASK)));
        stylus.handle(TestHarness::makeEvent(ENTER_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, p2, 0, 160,
                                             static_cast<GdkModifierType>(GDK_BUTTON1_MASK | GDK_BUTTON2_MASK)));
        EXPECT_EQ(h.control.getToolHandler()->getToolType(), TOOL_ERASER);

        stylus.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, p2, 1, 170,
                                             GDK_BUTTON2_MASK));
        stylus.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, p2, 2, 180));
        EXPECT_EQ(pv->getPage()->getSelectedLayer()->getElements().size(), 0U);
    }
};
TEST_F(StylusSideButtonLeaveEnterTest, sideButtonEraserSurvivesLeaveAndEnter) {}

// INPUT-7: palm landing before pen blocks touchscreen must not lock the page against the pen
class PalmBlockedByPenTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);
        ASSERT_NE(h.secondDevice, nullptr);

        h.control.getSettings()->setTouchDrawingEnabled(true);
        h.control.selectTool(TOOL_PEN);

        TouchDrawingInputHandler touch(h.inputContext());
        StylusInputHandler stylus(h.inputContext());
        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);

        auto* palmSeq = reinterpret_cast<GdkEventSequence*>(1);
        // Palm lands on page 1
        touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv, 100, 100), 1, 100, static_cast<GdkModifierType>(0),
                                            palmSeq));

        // Pen arrives and blocks touchscreen (as HandRecognition does)
        touch.block(true);

        // Pen draws a stroke on page 1: must succeed instead of being rejected by stale currentSequenceDeviceId
        stylus.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_PEN, h.pointerDevice,
                                             h.pageToLayout(pv, 150, 150), 1, 120));
        stylus.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_PEN, h.pointerDevice,
                                             h.pageToLayout(pv, 250, 150), 1, 140));
        stylus.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_PEN, h.pointerDevice,
                                             h.pageToLayout(pv, 250, 150), 1, 160));

        EXPECT_EQ(pv->getPage()->getSelectedLayer()->getElements().size(), 1U);
    }
};
TEST_F(PalmBlockedByPenTest, penDrawsAfterPalmSequenceIsBlocked) {}

// Releasing the image tool opens a modal dialog. Its grab resets the touch input while the release is still handled.
class TouchImageToolTest: public GtkTest {
    static GtkWidget* findFileChooser() {
        GList* windows = gtk_window_list_toplevels();
        GtkWidget* res = nullptr;
        for (GList* l = windows; l; l = l->next) {
            if (GTK_IS_FILE_CHOOSER_DIALOG(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
                res = GTK_WIDGET(l->data);
            }
        }
        g_list_free(windows);
        return res;
    }

    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);

        // The messages about missing resource files hold a grab already, which would hide the one of the file dialog
        while (GtkWidget* grab = gtk_grab_get_current()) {
            ASSERT_TRUE(GTK_IS_MESSAGE_DIALOG(grab));
            gtk_dialog_response(GTK_DIALOG(grab), GTK_RESPONSE_CLOSE);
            TestHarness::pumpForMs(20);
        }

        // The events go through the widget, because only the handlers of its InputContext listen to "grab-notify"
        Settings* settings = h.control.getSettings();
        settings->setTouchDrawingEnabled(true);
        settings->setDeviceClassForDevice(h.pointerDevice, InputDeviceTypeOption::Touchscreen);
        h.control.selectTool(TOOL_IMAGE);

        GtkWidget* widget = h.window.getXournal()->getWidget();
        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);

        auto touch = [&](GdkEventType type, guint32 time) {
            const auto pos = h.pageToLayout(pv, 100, 100);
            GdkEvent* ev = gdk_event_new(type);
            ev->touch.window = GDK_WINDOW(g_object_ref(gtk_widget_get_window(widget)));
            ev->touch.time = time;
            ev->touch.x = pos.x;
            ev->touch.y = pos.y;
            ev->touch.sequence = reinterpret_cast<GdkEventSequence*>(1);
            ev->touch.device = h.pointerDevice;
            gdk_event_set_source_device(ev, h.pointerDevice);
            gtk_widget_event(widget, ev);
            ev->touch.sequence = nullptr;  // Not a real one: GDK must not free it
            gdk_event_free(ev);
        };

        int grabs = 0;
        const gulong id = g_signal_connect(widget, "grab-notify",
                                           G_CALLBACK(+[](GtkWidget*, gboolean wasGrabbed, gpointer count) {
                                               *static_cast<int*>(count) += wasGrabbed ? 0 : 1;
                                           }),
                                           &grabs);
        touch(GDK_TOUCH_BEGIN, 1000);
        EXPECT_EQ(grabs, 0);
        touch(GDK_TOUCH_END, 1300);
        EXPECT_EQ(grabs, 1);
        g_signal_handler_disconnect(widget, id);

        GtkWidget* chooser = findFileChooser();
        ASSERT_NE(chooser, nullptr);
        gtk_dialog_response(GTK_DIALOG(chooser), GTK_RESPONSE_CANCEL);
        TestHarness::pumpForMs(50);
        EXPECT_EQ(findFileChooser(), nullptr);

        // The page takes the next stroke
        h.control.selectTool(TOOL_PEN);
        touch(GDK_TOUCH_BEGIN, 2000);
        touch(GDK_TOUCH_END, 2300);
        EXPECT_EQ(pv->getPage()->getSelectedLayer()->getElements().size(), 1U);
    }
};
TEST_F(TouchImageToolTest, releaseSurvivesTheGrabOfTheFileDialog) {}

// The tool assigned to the touchscreen must not stay active for the mouse and the pen after a touch gesture
class TouchToolRestoredTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.secondDevice, nullptr);

        Settings* settings = h.control.getSettings();
        settings->setTouchDrawingEnabled(true);
        ButtonConfig* cfg = settings->getButtonConfig(Button::BUTTON_TOUCH);
        *cfg = ButtonConfig(TOOL_ERASER, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_DEFAULT);
        cfg->device = "test-device";
        ToolHandler* tools = h.control.getToolHandler();
        tools->loadButtonSettings();
        h.control.selectTool(TOOL_PEN);

        TouchDrawingInputHandler touch(h.inputContext());
        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);

        guint32 ts = 1000;
        auto send = [&](InputEventType type, xoj::util::Point<double> pos, int finger) {
            touch.handle(TestHarness::makeEvent(type, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice, pos, 1, ts += 10,
                                                static_cast<GdkModifierType>(0),
                                                reinterpret_cast<GdkEventSequence*>(static_cast<gintptr>(finger))));
        };
        const auto onPage = h.pageToLayout(pv, 100, 100);
        const auto onPage2 = h.pageToLayout(pv, 200, 100);
        const auto onMargin = h.pageToLayout(pv, -4, 100);
        ASSERT_EQ(h.window.getXournal()->getLayout()->getPageViewAt(static_cast<int>(onMargin.x),
                                                                    static_cast<int>(onMargin.y)),
                  nullptr);

        struct Start {
            xoj::util::Point<double> pos;
            ToolType tool;
        };
        for (const Start& start: {Start{onPage, TOOL_ERASER}, Start{onMargin, TOOL_HAND}}) {
            // Gesture with two fingers
            send(BUTTON_PRESS_EVENT, start.pos, 1);
            EXPECT_EQ(tools->getToolType(), start.tool);
            send(BUTTON_PRESS_EVENT, onPage2, 2);
            send(MOTION_EVENT, onPage2, 2);
            send(BUTTON_RELEASE_EVENT, onPage2, 2);
            send(BUTTON_RELEASE_EVENT, start.pos, 1);
            EXPECT_EQ(tools->getToolType(), TOOL_PEN) << "started with " << toolTypeToString(start.tool);
            h.control.selectTool(TOOL_PEN);

            // The end of the touch never arrives, because the pen or a grab took over
            send(BUTTON_PRESS_EVENT, start.pos, 1);
            EXPECT_EQ(tools->getToolType(), start.tool);
            touch.resetTouchState();
            EXPECT_EQ(tools->getToolType(), TOOL_PEN) << "started with " << toolTypeToString(start.tool);
            h.control.selectTool(TOOL_PEN);
        }
    }
};
TEST_F(TouchToolRestoredTest, toolbarToolIsBackAfterTwoFingersOrALostGrab) {}

// Without "draw outside of the window", a drag over the edge scrolls until the button is released
class ScrollAtWindowEdgeTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);

        for (size_t i = 1; i <= 5; i++) {
            h.control.insertNewPage(i, false);
        }
        h.window.getXournal()->layoutPages();
        TestHarness::pumpForMs(50);
        h.control.getSettings()->setInputSystemDrawOutsideWindowEnabled(false);
        h.control.selectTool(TOOL_VERTICAL_SPACE);

        GtkWidget* widget = h.window.getXournal()->getWidget();
        GtkAdjustment* adj = GTK_XOURNAL(widget)->vadjustment;
        h.window.getXournal()->getLayout()->scrollAbs(0, 0);
        TestHarness::pumpForMs(50);
        ASSERT_EQ(gtk_adjustment_get_value(adj), 0.0);

        MouseInputHandler mouse(h.inputContext());
        const auto start = h.pageToLayout(h.pageView(0), 100, 100);
        const xoj::util::Point<double> below{start.x, gtk_widget_get_allocated_height(widget) + 20.0};
        mouse.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, start, 1, 1000));
        mouse.handle(TestHarness::makeEvent(LEAVE_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, below, 0, 1010));
        TestHarness::pumpForMs(700);
        EXPECT_GT(gtk_adjustment_get_value(adj), 0.0);

        mouse.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, below, 1, 1700));
        TestHarness::pumpForMs(50);
        const double released = gtk_adjustment_get_value(adj);
        TestHarness::pumpForMs(1200);
        EXPECT_EQ(gtk_adjustment_get_value(adj), released);

        // Stops the scrolling in any case, before the handler goes away
        mouse.handle(TestHarness::makeEvent(ENTER_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, start, 0, 3000));
        TestHarness::pumpForMs(700);
    }
};
TEST_F(ScrollAtWindowEdgeTest, releasingOutsideTheWindowStopsScrolling) {}

// Without palm rejection, a tap that the tap filter recognizes must not reach the stroke of the pen
class TouchTapDuringPenStrokeTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);
        ASSERT_NE(h.secondDevice, nullptr);

        Settings* settings = h.control.getSettings();
        settings->setTouchDrawingEnabled(true);
        settings->setStrokeFilterEnabled(true);
        settings->setHoldToShapeEnabled(false);
        h.control.selectTool(TOOL_PEN);

        TouchDrawingInputHandler touch(h.inputContext());
        StylusInputHandler stylus(h.inputContext());
        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);

        auto pen = [&](InputEventType type, double x, guint32 ts) {
            stylus.handle(
                    TestHarness::makeEvent(type, INPUT_DEVICE_PEN, h.pointerDevice, h.pageToLayout(pv, x, 150), 1, ts));
        };
        auto finger = [&](InputEventType type, guint32 ts) {
            touch.handle(TestHarness::makeEvent(type, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                                h.pageToLayout(pv, 300, 400), 1, ts, static_cast<GdkModifierType>(0),
                                                reinterpret_cast<GdkEventSequence*>(1)));
        };

        pen(BUTTON_PRESS_EVENT, 100, 1000);
        pen(MOTION_EVENT, 130, 1020);
        pen(MOTION_EVENT, 160, 1040);
        finger(BUTTON_PRESS_EVENT, 1050);
        finger(BUTTON_RELEASE_EVENT, 1100);
        pen(MOTION_EVENT, 200, 1120);
        pen(MOTION_EVENT, 250, 1140);
        pen(BUTTON_RELEASE_EVENT, 250, 1160);

        const auto& elements = pv->getPage()->getSelectedLayer()->getElements();
        ASSERT_EQ(elements.size(), 1U);
        const auto* stroke = dynamic_cast<const Stroke*>(elements[0].get());
        ASSERT_NE(stroke, nullptr);
        EXPECT_NEAR(stroke->getPointVector().front().x, 100.0, 1.0);
        EXPECT_NEAR(stroke->getPointVector().back().x, 250.0, 1.0);
        for (const Point& p: stroke->getPointVector()) {
            EXPECT_NEAR(p.y, 150.0, 1.0);
        }
    }
};
TEST_F(TouchTapDuringPenStrokeTest, tapDoesNotCutThePenStroke) {}

class FilteredTouchTapRestoresToolbarToolTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.secondDevice, nullptr);

        Settings* settings = h.control.getSettings();
        settings->setTouchDrawingEnabled(true);
        settings->setStrokeFilterEnabled(true);
        settings->setStrokeFilter(200, 5.0, 100);
        settings->setTrySelectOnStrokeFiltered(true);
        settings->setDoActionOnStrokeFiltered(true);

        ButtonConfig* touchCfg = settings->getButtonConfig(Button::BUTTON_TOUCH);
        *touchCfg = ButtonConfig(TOOL_HIGHLIGHTER, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE,
                                 ERASER_TYPE_DEFAULT);
        touchCfg->device = "test-device";
        h.control.getToolHandler()->loadButtonSettings();
        h.control.selectTool(TOOL_PEN);

        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);
        {
            auto s = std::make_unique<Stroke>();
            s->setToolType(StrokeTool::PEN);
            s->setWidth(6.0);
            s->setPointVector({{100.0, 100.0}, {160.0, 100.0}});
            pv->getPage()->getSelectedLayer()->addElement(std::move(s));
        }

        TouchDrawingInputHandler touch(h.inputContext());
        auto* seq1 = reinterpret_cast<GdkEventSequence*>(1);
        const auto onStroke = h.pageToLayout(pv, 130.0, 100.0);

        // Filtered tap on an existing stroke: selects it and restores toolbar tool (pen)
        touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice, onStroke, 1,
                                            1000, static_cast<GdkModifierType>(0), seq1));
        EXPECT_EQ(h.control.getToolHandler()->getToolType(), TOOL_HIGHLIGHTER);
        touch.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice, onStroke, 1,
                                            1020, static_cast<GdkModifierType>(0), seq1));

        EXPECT_EQ(h.control.getToolHandler()->getToolType(), TOOL_PEN);
        EXPECT_NE(h.window.getXournal()->getSelection(), nullptr);
        EXPECT_FALSE(touch.isInputRunning());

        // Filtered tap on empty page space: opens floating toolbox and restores toolbar tool (pen)
        h.window.getXournal()->clearSelection();
        auto* seq2 = reinterpret_cast<GdkEventSequence*>(2);
        const auto emptyPos = h.pageToLayout(pv, 300.0, 300.0);
        touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice, emptyPos, 1,
                                            2000, static_cast<GdkModifierType>(0), seq2));
        EXPECT_EQ(h.control.getToolHandler()->getToolType(), TOOL_HIGHLIGHTER);
        touch.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice, emptyPos, 1,
                                            2020, static_cast<GdkModifierType>(0), seq2));

        EXPECT_EQ(h.control.getToolHandler()->getToolType(), TOOL_PEN);
        EXPECT_TRUE(gtk_widget_get_visible(h.window.get("floatingToolbox")));
        EXPECT_FALSE(touch.isInputRunning());

        // Multitouch cancellation while a touch tool is active also restores toolbar tool
        auto* seq3 = reinterpret_cast<GdkEventSequence*>(3);
        auto* seq4 = reinterpret_cast<GdkEventSequence*>(4);
        touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice, emptyPos, 1,
                                            3000, static_cast<GdkModifierType>(0), seq3));
        EXPECT_EQ(h.control.getToolHandler()->getToolType(), TOOL_HIGHLIGHTER);
        touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                            h.pageToLayout(pv, 350.0, 300.0), 1, 3010, static_cast<GdkModifierType>(0),
                                            seq4));
        EXPECT_EQ(h.control.getToolHandler()->getToolType(), TOOL_PEN);
        EXPECT_FALSE(touch.isInputRunning());
    }
};
TEST_F(FilteredTouchTapRestoresToolbarToolTest, tapSelectionFloatingToolboxAndMultitouchRestoreTool) {}

// Dragging with a finger using the image tool must draw the image box rather than scroll the page,
// and losing grab mid-drag must cancel the selection without opening the file dialog
class TouchImageToolDragTest: public GtkTest {
    static GtkWidget* findFileChooser() {
        GList* windows = gtk_window_list_toplevels();
        GtkWidget* res = nullptr;
        for (GList* l = windows; l; l = l->next) {
            if (GTK_IS_FILE_CHOOSER_DIALOG(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
                res = GTK_WIDGET(l->data);
            }
        }
        g_list_free(windows);
        return res;
    }

    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);

        while (GtkWidget* grab = gtk_grab_get_current()) {
            ASSERT_TRUE(GTK_IS_MESSAGE_DIALOG(grab));
            gtk_dialog_response(GTK_DIALOG(grab), GTK_RESPONSE_CLOSE);
            TestHarness::pumpForMs(20);
        }

        for (size_t i = 1; i <= 3; i++) {
            h.control.insertNewPage(i, false);
        }
        h.window.getXournal()->layoutPages();
        h.window.getXournal()->getLayout()->scrollAbs(0, 200);
        TestHarness::pumpForMs(50);

        Settings* settings = h.control.getSettings();
        settings->setTouchDrawingEnabled(true);
        settings->setDeviceClassForDevice(h.pointerDevice, InputDeviceTypeOption::Touchscreen);
        h.control.selectTool(TOOL_IMAGE);

        GtkWidget* widget = h.window.getXournal()->getWidget();
        GtkAdjustment* vadj = GTK_XOURNAL(widget)->vadjustment;
        const double scrollBefore = gtk_adjustment_get_value(vadj);
        ASSERT_GT(scrollBefore, 100.0);

        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);

        auto sendTouch = [&](GdkEventType type, double pageX, double pageY, guint32 time) {
            const auto pos = h.pageToLayout(pv, pageX, pageY);
            const double v = gtk_adjustment_get_value(vadj);
            const double hx = gtk_adjustment_get_value(GTK_XOURNAL(widget)->hadjustment);
            GdkEvent* ev = gdk_event_new(type);
            ev->touch.window = GDK_WINDOW(g_object_ref(gtk_widget_get_window(widget)));
            ev->touch.time = time;
            ev->touch.x = pos.x - hx;
            ev->touch.y = pos.y - v;
            ev->touch.sequence = reinterpret_cast<GdkEventSequence*>(1);
            ev->touch.device = h.pointerDevice;
            gdk_event_set_source_device(ev, h.pointerDevice);
            gtk_widget_event(widget, ev);
            ev->touch.sequence = nullptr;
            gdk_event_free(ev);
        };

        sendTouch(GDK_TOUCH_BEGIN, 100, 300, 1000);
        sendTouch(GDK_TOUCH_UPDATE, 220, 420, 1050);
        EXPECT_NEAR(gtk_adjustment_get_value(vadj), scrollBefore, 0.5);

        sendTouch(GDK_TOUCH_END, 220, 420, 1100);
        GtkWidget* chooser = findFileChooser();
        ASSERT_NE(chooser, nullptr);
        gtk_dialog_response(GTK_DIALOG(chooser), GTK_RESPONSE_CANCEL);
        TestHarness::pumpForMs(50);
        EXPECT_EQ(findFileChooser(), nullptr);

        // Grab broken mid-drag with TOOL_IMAGE cancels cleanly and does not open the file dialog
        MouseInputHandler mouse(h.inputContext());
        const auto p1 = h.pageToLayout(pv, 100, 300);
        const auto p2 = h.pageToLayout(pv, 220, 420);
        mouse.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, p1, 1, 2000));
        mouse.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, p2, 1, 2050));
        mouse.handle(TestHarness::makeEvent(GRAB_BROKEN_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, p2, 0, 2100));
        TestHarness::pumpForMs(50);
        EXPECT_EQ(findFileChooser(), nullptr);

        // Next pen stroke works normally after the cancelled image drag
        h.control.selectTool(TOOL_PEN);
        mouse.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                            h.pageToLayout(pv, 100, 300), 1, 2200));
        mouse.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                            h.pageToLayout(pv, 200, 300), 1, 2250));
        mouse.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice,
                                            h.pageToLayout(pv, 200, 300), 1, 2300));
        EXPECT_EQ(pv->getPage()->getSelectedLayer()->getElements().size(), 1U);
    }
};
TEST_F(TouchImageToolDragTest, dragDoesNotScrollAndGrabBrokenCancelsWithoutDialog) {}

// When changeTool() disallows touch drawing, TouchDrawingInputHandler must not keep deviceClassPressed set
class TouchDrawingDisallowedTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.secondDevice, nullptr);

        Settings* settings = h.control.getSettings();
        settings->setTouchDrawingEnabled(true);
        ButtonConfig* cfg = settings->getButtonConfig(Button::BUTTON_TOUCH);
        *cfg = ButtonConfig(TOOL_NONE, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_DEFAULT);
        cfg->device = "test-device";
        {
            GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
            g_object_ref_sink(box);
            ButtonConfigGui gui(&h.gladeSearchPath, GTK_BOX(box), settings, Button::BUTTON_TOUCH, true);
            std::function<GtkWidget*(GtkWidget*)> findCheck = [&](GtkWidget* w) -> GtkWidget* {
                if (GTK_IS_CHECK_BUTTON(w)) {
                    return w;
                }
                if (GTK_IS_CONTAINER(w)) {
                    GList* children = gtk_container_get_children(GTK_CONTAINER(w));
                    GtkWidget* found = nullptr;
                    for (GList* l = children; l && !found; l = l->next) {
                        found = findCheck(GTK_WIDGET(l->data));
                    }
                    g_list_free(children);
                    return found;
                }
                return nullptr;
            };
            GtkWidget* check = findCheck(box);
            ASSERT_NE(check, nullptr);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), TRUE);
            gui.saveSettings();
            gtk_widget_destroy(box);
            g_object_unref(box);
        }
        ASSERT_TRUE(cfg->getDisableDrawing());
        ASSERT_EQ(cfg->device, "test-device");
        h.control.getToolHandler()->loadButtonSettings();
        h.control.selectTool(TOOL_PEN);

        TouchDrawingInputHandler touch(h.inputContext());
        XojPageView* pv = h.pageView(0);
        ASSERT_NE(pv, nullptr);

        auto* seq = reinterpret_cast<GdkEventSequence*>(1);
        const auto p1 = h.pageToLayout(pv, 100, 100);
        const auto p2 = h.pageToLayout(pv, 200, 160);

        EXPECT_FALSE(touch.handle(TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                                         p1, 1, 1000, static_cast<GdkModifierType>(0), seq)));
        EXPECT_FALSE(touch.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice, p2, 1,
                                                         1050, static_cast<GdkModifierType>(0), seq)));
        EXPECT_FALSE(touch.handle(TestHarness::makeEvent(BUTTON_RELEASE_EVENT, INPUT_DEVICE_TOUCHSCREEN, h.secondDevice,
                                                         p2, 1, 1100, static_cast<GdkModifierType>(0), seq)));
        EXPECT_EQ(pv->getPage()->getSelectedLayer()->getElements().size(), 0U);
    }
};
TEST_F(TouchDrawingDisallowedTest, refusedPressDoesNotClaimSubsequentMotion) {}

// Losing grab during an edge-scrolling drag must stop the edge scroll thread for both mouse and stylus
class ScrollAtWindowEdgeGrabBrokenTest: public GtkTest {
    void runTest(GtkApplication* app) override {
        TestHarness h(app);
        ASSERT_NE(h.pointerDevice, nullptr);

        for (size_t i = 1; i <= 5; i++) {
            h.control.insertNewPage(i, false);
        }
        h.window.getXournal()->layoutPages();
        TestHarness::pumpForMs(50);
        h.control.getSettings()->setInputSystemDrawOutsideWindowEnabled(false);
        h.control.selectTool(TOOL_VERTICAL_SPACE);

        GtkWidget* widget = h.window.getXournal()->getWidget();
        GtkAdjustment* adj = GTK_XOURNAL(widget)->vadjustment;
        const auto start = h.pageToLayout(h.pageView(0), 100, 100);
        const xoj::util::Point<double> below{start.x, gtk_widget_get_allocated_height(widget) + 20.0};

        // Mouse
        {
            h.window.getXournal()->getLayout()->scrollAbs(0, 0);
            TestHarness::pumpForMs(50);
            ASSERT_EQ(gtk_adjustment_get_value(adj), 0.0);

            MouseInputHandler mouse(h.inputContext());
            mouse.handle(
                    TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, start, 1, 1000));
            mouse.handle(TestHarness::makeEvent(LEAVE_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, below, 0, 1010));
            TestHarness::pumpForMs(700);
            EXPECT_GT(gtk_adjustment_get_value(adj), 0.0);

            mouse.handle(
                    TestHarness::makeEvent(GRAB_BROKEN_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, below, 0, 1700));
            TestHarness::pumpForMs(50);
            const double stopped = gtk_adjustment_get_value(adj);
            TestHarness::pumpForMs(1200);
            EXPECT_EQ(gtk_adjustment_get_value(adj), stopped);

            mouse.handle(TestHarness::makeEvent(ENTER_EVENT, INPUT_DEVICE_MOUSE, h.pointerDevice, start, 0, 3000));
            TestHarness::pumpForMs(600);
        }

        // Stylus
        {
            h.window.getXournal()->getLayout()->scrollAbs(0, 0);
            TestHarness::pumpForMs(50);
            ASSERT_EQ(gtk_adjustment_get_value(adj), 0.0);

            StylusInputHandler stylus(h.inputContext());
            const xoj::util::Point<double> nearBottom{start.x, gtk_widget_get_allocated_height(widget) - 20.0};
            stylus.handle(
                    TestHarness::makeEvent(BUTTON_PRESS_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, start, 1, 4000));
            // Stylus discards LEAVE events that jump more than 100 px from the last event
            stylus.handle(TestHarness::makeEvent(MOTION_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, nearBottom, 1, 4005));
            stylus.handle(TestHarness::makeEvent(LEAVE_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, below, 0, 4010));
            TestHarness::pumpForMs(700);
            EXPECT_GT(gtk_adjustment_get_value(adj), 0.0);

            stylus.handle(TestHarness::makeEvent(GRAB_BROKEN_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, below, 0, 4700));
            TestHarness::pumpForMs(50);
            const double stopped = gtk_adjustment_get_value(adj);
            TestHarness::pumpForMs(1200);
            EXPECT_EQ(gtk_adjustment_get_value(adj), stopped);

            stylus.handle(TestHarness::makeEvent(ENTER_EVENT, INPUT_DEVICE_PEN, h.pointerDevice, start, 0, 6000));
            TestHarness::pumpForMs(600);
        }
    }
};
TEST_F(ScrollAtWindowEdgeGrabBrokenTest, grabBrokenStopsEdgeScrollingForMouseAndStylus) {}
