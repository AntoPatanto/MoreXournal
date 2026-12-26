/*
 * MoreXournal
 *
 * The tools of the MCP server in the real application: what an assistant sees of selections and open texts, and what
 * it may change
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <cstdlib>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <gio/gio.h>
#include <gtk/gtk.h>
#include <nlohmann/json.hpp>

#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/jobs/XournalScheduler.h"
#include "control/mcp/McpHttp.h"
#include "control/mcp/McpServer.h"
#include "control/mcp/McpToken.h"
#include "control/mcp/McpTools.h"
#include "control/settings/Settings.h"
#include "control/tools/CursorSelectionType.h"
#include "control/tools/EditSelection.h"
#include "control/tools/TextEditor.h"
#include "dialog/GtkTest.h"
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/dialog/McpSettingsPanel.h"
#include "gui/inputdevices/PositionInputData.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Link.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "util/PathUtil.h"

#include "config-test.h"
#include "filesystem.h"

using namespace xoj::mcp;
using nlohmann::json;

namespace {

void pump(int64_t ms) {
    const int64_t deadline = g_get_monotonic_time() + ms * 1000;
    do {
        while (g_main_context_iteration(nullptr, FALSE)) {}
        g_usleep(500);
    } while (g_get_monotonic_time() < deadline);
}

struct App {
    GladeSearchpath gladeSearchPath;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;

    explicit App(GtkApplication* app) {
        gladeSearchPath.addSearchDirectory(GET_UI_FOLDER);
        gladeSearchPath.addSearchDirectory(Util::getExePath().parent_path() / "resources-templates");
        control = std::make_unique<Control>(G_APPLICATION(app), &gladeSearchPath);
        window = std::make_unique<MainWindow>(&gladeSearchPath, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&gladeSearchPath);
        window->show(nullptr);
        control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        control->getScheduler()->start();
        pump(100);
    }
    ~App() {
        if (window) {
            xournal()->clearSelection();
        }
        if (control) {
            control->getScheduler()->stop();
        }
        window.reset();
        control.reset();
    }

    XournalView* xournal() { return window->getXournal(); }
    PageRef page() { return control->getDocument()->getPage(0); }

    template <class T>
    T* add(std::unique_ptr<T> e) {
        T* res = e.get();
        std::lock_guard lock(*control->getDocument());
        page()->getSelectedLayer()->addElement(std::move(e));
        return res;
    }
    Text* addText(double x, double y, const char* contents) {
        auto t = std::make_unique<Text>();
        t->setText(contents);
        t->move(x, y);
        return add(std::move(t));
    }
    Stroke* addBox(double x, double y) {
        auto s = std::make_unique<Stroke>();
        s->setWidth(6);
        s->setPointVector({{x, y}, {x + 50, y}, {x + 50, y + 40}, {x, y + 40}, {x, y}});
        return add(std::move(s));
    }

    void selectAndMove(const Element* e, double dx, double dy) {
        auto s = SelectionFactory::createFromElementOnActiveLayer(control.get(), page(), xournal()->getViewFor(0), e);
        xournal()->setSelection(s.release());
        xournal()->getSelection()->moveSelection(dx, dy);
    }

    /// Click on the page with the text tool
    TextEditor* editTextAt(double x, double y) {
        control->getToolHandler()->selectTool(TOOL_TEXT);
        PositionInputData pos{};
        pos.x = x * xournal()->getZoom();
        pos.y = y * xournal()->getZoom();
        xournal()->getViewFor(0)->onButtonPressEvent(pos);
        xournal()->getViewFor(0)->onButtonReleaseEvent(pos);
        return xournal()->getTextEditor();
    }

    ToolCallResult call(const char* tool, const json& args = json::object()) {
        auto res = executeMcpToolOnMainThread(control.get(), tool, args, true);
        return res.finish ? res.finish() : res;
    }
    json read(const char* tool) {
        const auto res = call(tool);
        EXPECT_FALSE(res.isError) << res.content;
        return json::parse(res.content[0]["text"].get<std::string>());
    }
    std::string image() {
        const auto res = call("get_page_image");
        EXPECT_FALSE(res.isError) << res.content;
        return res.content[0]["data"];
    }
};

auto messageOf(const ToolCallResult& res) -> std::string { return res.content[0]["text"]; }

}  // namespace

#define MCP_TEST(NAME)                                  \
    class McpToolsTest_##NAME: public GtkTest {         \
        void runTest(GtkApplication* gtkApp) override { \
            App app(gtkApp);                            \
            body(app);                                  \
        }                                               \
        void body(App& app);                            \
    };                                                  \
    TEST_F(McpToolsTest_##NAME, works) {}               \
    void McpToolsTest_##NAME::body(App& app)

MCP_TEST(selectedElementsAreSeenWhereTheyAre) {
    app.addText(200, 300, "fixed");
    const std::string without = app.image();
    const Stroke* box = app.addBox(100, 100);
    const std::string atOldPlace = app.image();

    app.selectAndMove(box, 0, 0);
    EXPECT_EQ(app.image(), atOldPlace);  // selecting changes nothing

    app.xournal()->getSelection()->moveSelection(120, 200);
    const std::string moved = app.image();
    EXPECT_NE(moved, atOldPlace);
    EXPECT_NE(moved, without);

    const json info = app.read("get_document_info")["selection"];
    EXPECT_EQ(info["count"], 1);
    EXPECT_NEAR(info["bounds"]["x"].get<double>(), 217, 0.1);
    EXPECT_NEAR(info["bounds"]["y"].get<double>(), 297, 0.1);
    EXPECT_NEAR(info["bounds"]["width"].get<double>(), 56, 0.1);
    const json selected = app.read("get_page_content")["selected_elements"];
    EXPECT_NEAR(selected["strokes"]["items"][0]["bounds"]["x"].get<double>(), 217, 0.1);

    // Asking has not changed anything, and dropping the selection gives the same picture
    EXPECT_EQ(box->getPoint(0).x, 100);
    app.xournal()->clearSelection();
    EXPECT_NEAR(box->getPoint(0).x, 220, 1e-6);
    EXPECT_EQ(app.image(), moved);
}

MCP_TEST(aNewTextIsSeenWhileItIsTyped) {
    const std::string empty = app.image();
    TextEditor* editor = app.editTextAt(100, 200);
    ASSERT_TRUE(editor);
    EXPECT_TRUE(app.read("get_page_content")["layers"][0]["texts"].empty());

    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), "typed", -1);
    editor->pasteFromClipboard();
    pump(200);

    const json texts = app.read("get_page_content")["layers"][0]["texts"];
    ASSERT_EQ(texts.size(), 1U);
    EXPECT_EQ(texts[0]["text"], "typed");
    EXPECT_EQ(texts[0]["being_edited"], true);
    const std::string typed = app.image();
    EXPECT_NE(typed, empty);

    // The tools that move the page would close the text
    for (const auto& [tool, args]:
         std::vector<std::pair<const char*, json>>{{"add_page", {{"after", 0}}}, {"go_to_page", {{"page", 1}}}}) {
        const auto res = app.call(tool, args);
        EXPECT_TRUE(res.isError);
        EXPECT_EQ(messageOf(res), WRITING_ERROR);
    }
    EXPECT_EQ(app.control->getDocument()->getPageCount(), 1U);
    EXPECT_EQ(app.xournal()->getTextEditor(), editor);

    app.xournal()->endTextAllPages();
    EXPECT_EQ(app.image(), typed);
    EXPECT_FALSE(app.read("get_page_content")["layers"][0]["texts"][0].contains("being_edited"));
    EXPECT_FALSE(app.call("add_page").isError);
}

MCP_TEST(anOldTextIsSeenAsItIsEdited) {
    app.addText(100, 200, "page one");
    TextEditor* editor = app.editTextAt(103, 205);
    ASSERT_TRUE(editor);
    editor->selectAtCursor(TextEditor::SelectType::ALL);
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), "page two", -1);
    editor->pasteFromClipboard();
    pump(200);

    const json texts = app.read("get_page_content")["layers"][0]["texts"];
    ASSERT_EQ(texts.size(), 1U);
    EXPECT_EQ(texts[0]["text"], "page two");
    const std::string edited = app.image();
    app.xournal()->endTextAllPages();
    EXPECT_EQ(app.image(), edited);
}

MCP_TEST(linksAreListed) {
    auto link = std::make_unique<Link>();
    link->setText("site");
    link->setUrl("https://example.org/a");
    link->move(100, 150);
    const Link* added = app.add(std::move(link));

    const json content = app.read("get_page_content")["layers"][0]["links"];
    ASSERT_EQ(content.size(), 1U);
    EXPECT_EQ(content[0]["text"], "site");
    EXPECT_EQ(content[0]["url"], "https://example.org/a");
    EXPECT_NEAR(content[0]["x"].get<double>(), added->getBoundingBox().x, 1e-6);

    app.selectAndMove(added, 0, 0);
    EXPECT_EQ(app.read("get_document_info")["selection"]["types"]["link"], 1);
    EXPECT_EQ(app.read("get_page_content")["selected_elements"]["links"].size(), 1U);
}

MCP_TEST(hiddenLayersAreNotChanged) {
    Layer* layer = app.page()->getSelectedLayer();
    const std::vector<std::pair<const char*, json>> edits = {
            {"add_text", {{"page", 1}, {"x", 10}, {"y", 10}, {"text", "a"}}},
            {"add_strokes", {{"page", 1}, {"strokes", {{{"points", {{10, 10}, {20, 20}}}}}}}},
            {"add_shape", {{"page", 1}, {"type", "line"}, {"x1", 10}, {"y1", 10}, {"x2", 50}, {"y2", 50}}},
    };
    layer->setVisible(false);
    for (const auto& [tool, args]: edits) {
        const auto res = app.call(tool, args);
        EXPECT_TRUE(res.isError);
        EXPECT_NE(messageOf(res).find("Layer 1 of page 1 is selected but hidden"), std::string::npos);
    }
    EXPECT_EQ(layer->getElementsView().size(), 0U);

    layer->setVisible(true);
    for (const auto& [tool, args]: edits) {
        EXPECT_FALSE(app.call(tool, args).isError) << tool;
    }
    EXPECT_EQ(layer->getElementsView().size(), 3U);
}

MCP_TEST(switchingEditsOffAppliesToRequestsThatHaveStarted) {
    const std::string token = generateToken();
    McpServer server(app.control.get());
    ASSERT_TRUE(server.start(0, token, true)) << server.getLastError();

    const std::string body =
            R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"add_text","arguments":{"page":1,"x":9,"y":9,"text":"a"}}})";
    std::promise<void> switchedOff;
    auto reply = std::async(std::launch::async, [&, port = server.getBoundPort()] {
        GSocketClient* client = g_socket_client_new();
        GSocketConnection* c = g_socket_client_connect_to_host(client, "127.0.0.1", port, nullptr, nullptr);
        g_object_unref(client);
        auto send = [&](const std::string& s) {
            g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(c)), s.data(), s.size(), nullptr,
                                      nullptr, nullptr);
        };
        send("POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer " + token +
             "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n");
        switchedOff.get_future().wait();
        send(body);
        std::string res;
        char buf[1024];
        gssize n = 0;
        while ((n = g_input_stream_read(g_io_stream_get_input_stream(G_IO_STREAM(c)), buf, sizeof(buf), nullptr,
                                        nullptr)) > 0) {
            res.append(buf, static_cast<size_t>(n));
        }
        g_object_unref(c);
        return res;
    });
    pump(200);
    server.updateRuntimeConfig(token, false);
    switchedOff.set_value();
    while (reply.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) {
        pump(5);
    }
    EXPECT_NE(reply.get().find(EDITS_DISABLED_ERROR), std::string::npos);
    EXPECT_EQ(app.page()->getSelectedLayer()->getElementsView().size(), 0U);
}

MCP_TEST(aSecondWindowTakesOverThePort) {
    const std::string token = generateToken();
    auto first = std::make_unique<McpServer>(app.control.get());
    ASSERT_TRUE(first->start(0, token, false)) << first->getLastError();

    Settings* settings = app.control->getSettings();
    const int oldPort = settings->getMcpPort();
    settings->setMcpToken(token);
    settings->setMcpPort(first->getBoundPort());
    settings->setMcpEnabled(true);
    app.control->applyMcpSettings();
    EXPECT_FALSE(app.control->getMcpServer()->isRunning());

    first.reset();
    pump(100);
    app.control->retryMcpPort();  // what the timer and the activation of the window do
    EXPECT_TRUE(app.control->getMcpServer()->isRunning());

    settings->setMcpEnabled(false);
    settings->setMcpPort(oldPort);
    app.control->applyMcpSettings();
    EXPECT_FALSE(app.control->getMcpServer()->isRunning());
}

namespace {
void findSwitcher(GtkWidget* w, gpointer out) {
    if (GTK_IS_STACK_SWITCHER(w)) {
        *static_cast<GtkWidget**>(out) = w;
    } else if (GTK_IS_CONTAINER(w)) {
        gtk_container_foreach(GTK_CONTAINER(w), findSwitcher, out);
    }
}
}  // namespace

MCP_TEST(theSettingsPanelShowsTheActiveSetupTab) {
    McpSettingsPanel panel(app.control.get());
    GtkWidget* switcher = nullptr;
    findSwitcher(panel.getPanel(), &switcher);
    ASSERT_TRUE(switcher);
    EXPECT_TRUE(gtk_style_context_has_class(gtk_widget_get_style_context(switcher), "mx-prefs-seg"));
    GList* buttons = gtk_container_get_children(GTK_CONTAINER(switcher));
    EXPECT_EQ(g_list_length(buttons), 3U);
    size_t checked = 0;
    for (GList* it = buttons; it; it = it->next) {
        GtkStyleContext* style = gtk_widget_get_style_context(GTK_WIDGET(it->data));
        EXPECT_TRUE(gtk_style_context_has_class(style, "mx-prefs-seg-btn"));
        checked += (gtk_style_context_get_state(style) & GTK_STATE_FLAG_CHECKED) ? 1 : 0;
    }
    g_list_free(buttons);
    EXPECT_EQ(checked, 1U);
}

TEST(McpSettingsPanelTest, recognisesItsOwnAppImage) {
    const fs::path root = fs::canonical(fs::temp_directory_path()) / ("morexournal-appdir-" + generateRandomHex());
    fs::create_directories(root / "own" / "usr" / "bin");
    fs::create_directories(root / "other");
    const std::string own = (root / "own").string();
    const std::string other = (root / "other").string();
    const fs::path exeDir = root / "own" / "usr" / "bin";

    EXPECT_TRUE(McpSettingsPanel::isOwnAppImage("/x/MoreXournal.AppImage", own.c_str(), exeDir));
    EXPECT_TRUE(McpSettingsPanel::isOwnAppImage("/x/MoreXournal.AppImage", (own + "/").c_str(), exeDir));
    // Started from the terminal of another program
    EXPECT_FALSE(McpSettingsPanel::isOwnAppImage("/opt/Cursor.AppImage", other.c_str(), exeDir));
    EXPECT_FALSE(McpSettingsPanel::isOwnAppImage("/opt/Cursor.AppImage", (other + "/gone").c_str(), exeDir));
    EXPECT_FALSE(McpSettingsPanel::isOwnAppImage("/opt/Cursor.AppImage", nullptr, exeDir));
    EXPECT_FALSE(McpSettingsPanel::isOwnAppImage(nullptr, own.c_str(), exeDir));
    EXPECT_FALSE(McpSettingsPanel::isOwnAppImage("", own.c_str(), exeDir));
    fs::remove_all(root);
}

namespace {

void emitButtonOnXournal(XournalView* xournal, GdkEventType type, double layoutX, double layoutY, guint32 ts) {
    GtkWidget* widget = xournal->getWidget();
    GdkDisplay* display = gtk_widget_get_display(widget);
    GdkDevice* device = gdk_seat_get_pointer(gdk_display_get_default_seat(display));
    const double scrollX = gtk_adjustment_get_value(GTK_XOURNAL(widget)->hadjustment);
    const double scrollY = gtk_adjustment_get_value(GTK_XOURNAL(widget)->vadjustment);

    GdkEvent* ev = gdk_event_new(type);
    ev->button.window = gtk_widget_get_window(widget);
    if (ev->button.window) {
        g_object_ref(ev->button.window);
    }
    ev->button.device = device;
    gdk_event_set_source_device(ev, device);
    ev->button.button = 1;
    ev->button.time = ts;
    ev->button.x = layoutX - scrollX;
    ev->button.y = layoutY - scrollY;
    ev->button.x_root = ev->button.x;
    ev->button.y_root = ev->button.y;

    gboolean handled = FALSE;
    g_signal_emit_by_name(widget, "event", ev, &handled);
    gdk_event_free(ev);
}

class FakePortServer {
public:
    explicit FakePortServer(std::function<void(GSocketConnection*)> handler): listener(g_socket_listener_new()) {
        port = g_socket_listener_add_any_inet_port(listener, nullptr, nullptr);
        thread = std::thread([this, handler = std::move(handler)] {
            GMainContext* context = g_main_context_new();
            g_main_context_push_thread_default(context);
            while (!g_cancellable_is_cancelled(cancellable)) {
                GSocketConnection* c = g_socket_listener_accept(listener, nullptr, cancellable, nullptr);
                if (!c) {
                    break;
                }
                handler(c);
                g_object_unref(c);
            }
            g_main_context_pop_thread_default(context);
            g_main_context_unref(context);
        });
    }
    FakePortServer(const FakePortServer&) = delete;
    FakePortServer& operator=(const FakePortServer&) = delete;
    ~FakePortServer() {
        g_cancellable_cancel(cancellable);
        g_socket_listener_close(listener);
        thread.join();
        g_object_unref(listener);
        g_object_unref(cancellable);
    }

    uint16_t port = 0;

private:
    GSocketListener* listener;
    GCancellable* cancellable = g_cancellable_new();
    std::thread thread;
};

void findMcpNoticeBar(GtkWidget* w, gpointer out) {
    if (*static_cast<GtkWidget**>(out) != nullptr) {
        return;
    }
    if (GTK_IS_INFO_BAR(w) && gtk_style_context_has_class(gtk_widget_get_style_context(w), "mx-notice")) {
        *static_cast<GtkWidget**>(out) = w;
        return;
    }
    if (GTK_IS_CONTAINER(w)) {
        gtk_container_foreach(GTK_CONTAINER(w), findMcpNoticeBar, out);
    }
}

void findFirstLabelText(GtkWidget* w, gpointer out) {
    auto* text = static_cast<std::string*>(out);
    if (!text->empty()) {
        return;
    }
    if (GTK_IS_LABEL(w)) {
        const char* s = gtk_label_get_text(GTK_LABEL(w));
        if (s && *s != '\0') {
            *text = s;
        }
        return;
    }
    if (GTK_IS_CONTAINER(w)) {
        gtk_container_foreach(GTK_CONTAINER(w), findFirstLabelText, out);
    }
}

GtkWidget* getMcpNoticeBar(MainWindow* window) {
    GtkWidget* bar = nullptr;
    findMcpNoticeBar(window->getWindow(), &bar);
    return bar;
}

std::string getNoticeText(GtkWidget* bar) {
    std::string text;
    if (bar) {
        findFirstLabelText(gtk_info_bar_get_content_area(GTK_INFO_BAR(bar)), &text);
    }
    return text;
}

}  // namespace

MCP_TEST(getDocumentInfoRejectsUnknownArguments) {
    const auto res = app.call("get_document_info", {{"unexpected_arg", true}});
    EXPECT_TRUE(res.isError);
    EXPECT_NE(messageOf(res).find("unexpected_arg"), std::string::npos) << messageOf(res);
}

MCP_TEST(isUserWritingBlocksDuringStrokeAndClearsAfterMarginClick) {
    app.control->selectTool(TOOL_PEN);
    // Avoid stroke filter cancelling a quick click
    app.control->getSettings()->setStrokeFilterEnabled(false);

    XojPageView* pv = app.xournal()->getViewFor(0);
    ASSERT_NE(pv, nullptr);
    const auto pagePos = pv->getPixelPosition();
    const double marginX = static_cast<double>(pagePos.x + pv->getDisplayWidth()) + 50.0;
    const double marginY = static_cast<double>(pagePos.y) + 50.0;
    ASSERT_EQ(app.xournal()->getLayout()->getPageViewAt(static_cast<int>(marginX), static_cast<int>(marginY)), nullptr);

    // Click outside the page before any click on a page (lastHitEvent is empty)
    emitButtonOnXournal(app.xournal(), GDK_BUTTON_PRESS, marginX, marginY, 100);
    EXPECT_TRUE(app.xournal()->isUserWriting());
    EXPECT_EQ(app.control->getToolHandler()->getToolType(), TOOL_HAND);

    emitButtonOnXournal(app.xournal(), GDK_BUTTON_RELEASE, marginX, marginY, 150);
    EXPECT_FALSE(app.xournal()->isUserWriting());
    EXPECT_EQ(app.control->getToolHandler()->getToolType(), TOOL_PEN);
    EXPECT_FALSE(app.call("add_page").isError);
    EXPECT_FALSE(app.call("go_to_page", {{"page", 1}}).isError);

    // During a stroke on the page, isUserWriting() blocks add_page and go_to_page
    const double pageX = static_cast<double>(pagePos.x) + 50.0;
    const double pageY = static_cast<double>(pagePos.y) + 50.0;
    ASSERT_EQ(app.xournal()->getLayout()->getPageViewAt(static_cast<int>(pageX), static_cast<int>(pageY)), pv);

    emitButtonOnXournal(app.xournal(), GDK_BUTTON_PRESS, pageX, pageY, 200);
    EXPECT_TRUE(app.xournal()->isUserWriting());
    for (const auto& [tool, args]:
         std::vector<std::pair<const char*, json>>{{"add_page", {{"after", 0}}}, {"go_to_page", {{"page", 1}}}}) {
        const auto res = app.call(tool, args);
        EXPECT_TRUE(res.isError);
        EXPECT_EQ(messageOf(res), WRITING_ERROR);
    }

    emitButtonOnXournal(app.xournal(), GDK_BUTTON_RELEASE, pageX + 20.0, pageY + 20.0, 250);
    EXPECT_FALSE(app.xournal()->isUserWriting());
    EXPECT_FALSE(app.call("go_to_page", {{"page", 1}}).isError);
}

MCP_TEST(portConflictNoticeIsAsyncDistinguishesNoAnswerAndResets) {
    const std::string token = generateToken();
    Settings* settings = app.control->getSettings();
    const int oldPort = settings->getMcpPort();
    settings->setMcpToken(token);

    // 1. Silent server (no answer): applyMcpSettings() must not block the main thread,
    // and the notice must not accuse another program of stealing the token.
    {
        FakePortServer silent([](GSocketConnection* c) {
            char buf[256];
            readUntilDeadline(c, buf, sizeof(buf), std::chrono::steady_clock::now() + std::chrono::seconds(2));
            readUntilDeadline(c, buf, sizeof(buf), std::chrono::steady_clock::now() + std::chrono::seconds(2));
        });
        settings->setMcpPort(silent.port);
        settings->setMcpEnabled(true);

        const auto t0 = std::chrono::steady_clock::now();
        app.control->applyMcpSettings();
        const auto elapsed = std::chrono::steady_clock::now() - t0;
        EXPECT_LT(elapsed, std::chrono::milliseconds(300));

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!getMcpNoticeBar(app.window.get()) && std::chrono::steady_clock::now() < deadline) {
            pump(20);
        }
        GtkWidget* bar = getMcpNoticeBar(app.window.get());
        ASSERT_NE(bar, nullptr);
        const std::string text = getNoticeText(bar);
        EXPECT_NE(text.find(std::to_string(silent.port)), std::string::npos) << text;
        EXPECT_EQ(text.find("create a new token"), std::string::npos) << text;

        // 2. Switching to another conflicting port while the notice is visible must update the notice
        {
            FakePortServer liar([](GSocketConnection* c) {
                char buf[512];
                readUntilDeadline(c, buf, sizeof(buf), std::chrono::steady_clock::now() + std::chrono::seconds(2));
                const std::string resp = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";
                g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(c)), resp.data(), resp.size(),
                                          nullptr, nullptr, nullptr);
            });
            settings->setMcpPort(liar.port);
            app.control->applyMcpSettings();

            const auto liarDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            std::string liarText;
            while (std::chrono::steady_clock::now() < liarDeadline) {
                if (GtkWidget* updated = getMcpNoticeBar(app.window.get())) {
                    liarText = getNoticeText(updated);
                    if (liarText.find(std::to_string(liar.port)) != std::string::npos) {
                        break;
                    }
                }
                pump(20);
            }
            EXPECT_NE(liarText.find(std::to_string(liar.port)), std::string::npos) << liarText;
            EXPECT_NE(liarText.find("create a new token"), std::string::npos) << liarText;

            // 3. Closing the notice by hand must keep it closed for the same conflict
            GtkWidget* liarBar = getMcpNoticeBar(app.window.get());
            ASSERT_NE(liarBar, nullptr);
            gtk_info_bar_response(GTK_INFO_BAR(liarBar), GTK_RESPONSE_CLOSE);
            pump(50);
            EXPECT_EQ(getMcpNoticeBar(app.window.get()), nullptr);

            app.control->retryMcpPort();
            pump(200);
            EXPECT_EQ(getMcpNoticeBar(app.window.get()), nullptr);
        }
    }

    // 4. Once the port is free, retryMcpPort() binds it and resets the notice state so a later conflict shows again
    pump(100);
    app.control->retryMcpPort();
    EXPECT_TRUE(app.control->getMcpServer()->isRunning());

    McpServer otherWindow([](const std::string&, const nlohmann::json&) { return ToolCallResult::text("ok"); }, "1");
    ASSERT_TRUE(otherWindow.start(0, token, false)) << otherWindow.getLastError();
    settings->setMcpPort(otherWindow.getBoundPort());
    app.control->applyMcpSettings();

    const auto otherDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!getMcpNoticeBar(app.window.get()) && std::chrono::steady_clock::now() < otherDeadline) {
        pump(20);
    }
    GtkWidget* otherBar = getMcpNoticeBar(app.window.get());
    ASSERT_NE(otherBar, nullptr);
    EXPECT_NE(getNoticeText(otherBar).find("another MoreXournal window"), std::string::npos) << getNoticeText(otherBar);

    settings->setMcpEnabled(false);
    app.control->applyMcpSettings();
    EXPECT_EQ(getMcpNoticeBar(app.window.get()), nullptr);

    // 5. Re-enabling MCP after switching it off must show the notice again for the same conflict
    settings->setMcpEnabled(true);
    app.control->applyMcpSettings();
    const auto reenableDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!getMcpNoticeBar(app.window.get()) && std::chrono::steady_clock::now() < reenableDeadline) {
        pump(20);
    }
    ASSERT_NE(getMcpNoticeBar(app.window.get()), nullptr);

    settings->setMcpEnabled(false);
    settings->setMcpPort(oldPort);
    app.control->applyMcpSettings();
    EXPECT_EQ(getMcpNoticeBar(app.window.get()), nullptr);
}

class McpToolsTest_destroyingWindowDuringPortProbeIsSafe: public GtkTest {
    void runTest(GtkApplication* gtkApp) override {
        FakePortServer silent([](GSocketConnection* c) {
            char buf[256];
            readUntilDeadline(c, buf, sizeof(buf), std::chrono::steady_clock::now() + std::chrono::seconds(2));
            readUntilDeadline(c, buf, sizeof(buf), std::chrono::steady_clock::now() + std::chrono::seconds(2));
        });

        {
            App app(gtkApp);
            Settings* settings = app.control->getSettings();
            const int oldPort = settings->getMcpPort();
            settings->setMcpToken(generateToken());
            settings->setMcpPort(silent.port);
            settings->setMcpEnabled(true);
            app.control->applyMcpSettings();
            // Destroy window while the off-thread port probe is still in flight
            app.xournal()->clearSelection();
            app.control->getScheduler()->stop();
            app.control->stopMcpServer();
            app.window.reset();
            settings->setMcpEnabled(false);
            settings->setMcpPort(oldPort);
            app.control.reset();
        }
        // Pump long enough for any pending async completion callback to fire
        pump(1200);
    }
};
TEST_F(McpToolsTest_destroyingWindowDuringPortProbeIsSafe, works) {}
