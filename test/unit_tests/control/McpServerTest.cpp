/*
 * MoreXournal
 *
 * Unit tests for the built-in MCP server (token, HTTP, security, JSON-RPC, tool validation, loopback socket)
 *
 * @license GNU GPLv2 or later
 */

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include <gio/gio.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "control/Control.h"
#include "control/mcp/McpHttp.h"
#include "control/mcp/McpProof.h"
#include "control/mcp/McpProtocol.h"
#include "control/mcp/McpServer.h"
#include "control/mcp/McpToken.h"
#include "control/mcp/McpTools.h"
#include "control/settings/Settings.h"

#include "filesystem.h"

namespace {

using namespace xoj::mcp;

auto makeRawPost(const std::string& path, const std::string& body, const std::string& extraHeaders = "",
                 const std::string& host = "127.0.0.1:47615") -> std::string {
    std::ostringstream os;
    os << "POST " << path << " HTTP/1.1\r\n"
       << "Host: " << host << "\r\n"
       << "Content-Length: " << body.size() << "\r\n"
       << extraHeaders << "\r\n"
       << body;
    return os.str();
}

auto sendRawHttp(uint16_t port, const std::string& rawRequest) -> std::string {
    auto fut = std::async(std::launch::async, [port, rawRequest]() -> std::string {
        GSocketClient* client = g_socket_client_new();
        g_socket_client_set_timeout(client, 5);
        GError* err = nullptr;
        GSocketConnection* conn = g_socket_client_connect_to_host(client, "127.0.0.1", port, nullptr, &err);
        g_object_unref(client);
        if (!conn) {
            if (err) {
                g_error_free(err);
            }
            g_main_context_wakeup(nullptr);
            return {};
        }

        GOutputStream* out = g_io_stream_get_output_stream(G_IO_STREAM(conn));
        gsize written = 0;
        g_output_stream_write_all(out, rawRequest.data(), rawRequest.size(), &written, nullptr, nullptr);
        g_output_stream_flush(out, nullptr, nullptr);

        GInputStream* in = g_io_stream_get_input_stream(G_IO_STREAM(conn));
        std::string response;
        char buf[4096];
        for (;;) {
            gssize n = g_input_stream_read(in, buf, sizeof(buf), nullptr, nullptr);
            if (n <= 0) {
                break;
            }
            response.append(buf, static_cast<size_t>(n));
        }
        g_object_unref(conn);
        g_main_context_wakeup(nullptr);
        return response;
    });

    while (fut.wait_for(std::chrono::milliseconds(5)) != std::future_status::ready) {
        while (g_main_context_iteration(nullptr, FALSE)) {}
    }
    while (g_main_context_iteration(nullptr, FALSE)) {}
    return fut.get();
}

/// Run the main loop, which accepts the connections of the server, while a worker does its job
template <class T>
auto pumpUntilReady(std::future<T> fut) -> T {
    while (fut.wait_for(std::chrono::milliseconds(2)) != std::future_status::ready) {
        while (g_main_context_iteration(nullptr, FALSE)) {}
    }
    return fut.get();
}

void pumpFor(std::chrono::milliseconds duration) {
    const auto end = std::chrono::steady_clock::now() + duration;
    do {
        while (g_main_context_iteration(nullptr, FALSE)) {}
        std::this_thread::sleep_for(std::chrono::milliseconds(1));  // Takes much longer with the timer of Windows
    } while (std::chrono::steady_clock::now() < end);
    while (g_main_context_iteration(nullptr, FALSE)) {}
}

/// A connection whose requests can be sent in parts
class RawClient {
public:
    explicit RawClient(uint16_t port) {
        GSocketClient* client = g_socket_client_new();
        g_socket_client_set_timeout(client, 20);
        connection = g_socket_client_connect_to_host(client, "127.0.0.1", port, nullptr, nullptr);
        g_object_unref(client);
    }
    RawClient(const RawClient&) = delete;
    RawClient& operator=(const RawClient&) = delete;
    ~RawClient() { g_clear_object(&connection); }

    auto send(const std::string& data) -> bool {
        return g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(connection)), data.data(),
                                         data.size(), nullptr, nullptr, nullptr);
    }
    /// Everything until the server closes the connection
    auto readAll() -> std::string {
        return pumpUntilReady(std::async(std::launch::async, [this] {
            std::string res;
            char buf[4096];
            gssize n = 0;
            while ((n = g_input_stream_read(g_io_stream_get_input_stream(G_IO_STREAM(connection)), buf, sizeof(buf),
                                            nullptr, nullptr)) > 0) {
                res.append(buf, static_cast<size_t>(n));
            }
            return res;
        }));
    }

    GSocketConnection* connection = nullptr;
};

/// A program that listens on a port and is not MoreXournal. Runs the handler for one connection.
class FakeServer {
public:
    explicit FakeServer(std::function<void(GSocketConnection*)> handler): listener(g_socket_listener_new()) {
        port = g_socket_listener_add_any_inet_port(listener, nullptr, nullptr);
        thread = std::thread([this, handler = std::move(handler)] {
            GMainContext* context = g_main_context_new();
            g_main_context_push_thread_default(context);
            if (GSocketConnection* c = g_socket_listener_accept(listener, nullptr, cancellable, nullptr)) {
                handler(c);
                g_object_unref(c);
            }
            g_main_context_pop_thread_default(context);
            g_main_context_unref(context);
        });
    }
    FakeServer(const FakeServer&) = delete;
    FakeServer& operator=(const FakeServer&) = delete;
    ~FakeServer() {
        g_cancellable_cancel(cancellable);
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

auto readSome(GSocketConnection* c) -> std::string {
    char buf[4096];
    const gssize n = readUntilDeadline(c, buf, sizeof(buf), std::chrono::steady_clock::now() + std::chrono::seconds(5));
    return n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string();
}

auto askForProof(uint16_t port, const std::string& token, std::chrono::milliseconds timeout) -> ServerProof {
    return pumpUntilReady(std::async(std::launch::async, [=] {
        RawClient client(port);
        return requestServerProof(client.connection, port, token, timeout);
    }));
}

auto deeplyNested(const std::string& before, const std::string& after) -> std::string {
    return before + std::string(100000, '[') + std::string(100000, ']') + after;
}

auto extractHttpStatus(const std::string& rawResponse) -> int {
    size_t sp1 = rawResponse.find(' ');
    if (sp1 == std::string::npos || sp1 + 4 > rawResponse.size()) {
        return 0;
    }
    return std::stoi(rawResponse.substr(sp1 + 1, 3));
}

auto extractHttpBody(const std::string& rawResponse) -> std::string {
    size_t pos = rawResponse.find("\r\n\r\n");
    if (pos == std::string::npos) {
        return {};
    }
    return rawResponse.substr(pos + 4);
}

auto fixedPageSize(double w = 595.0, double h = 842.0) -> std::function<std::pair<double, double>(size_t)> {
    return [w, h](size_t) { return std::make_pair(w, h); };
}

}  // namespace

TEST(McpTokenTest, formatAndUniqueness) {
    std::string t1 = generateToken();
    std::string t2 = generateToken();

    EXPECT_TRUE(isValidTokenFormat(t1));
    EXPECT_TRUE(isValidTokenFormat(t2));
    EXPECT_EQ(t1.size(), TOKEN_LENGTH);
    EXPECT_EQ(t1.substr(0, 3), "mx_");
    EXPECT_NE(t1, t2);
}

TEST(McpTokenTest, constantTimeEquals) {
    EXPECT_TRUE(constantTimeEquals("mx_abcdef", "mx_abcdef"));
    EXPECT_FALSE(constantTimeEquals("mx_abcdef", "mx_abcdeg"));
    EXPECT_FALSE(constantTimeEquals("mx_abcdef", "mx_abcde"));
    EXPECT_FALSE(constantTimeEquals("", "a"));
    EXPECT_TRUE(constantTimeEquals("", ""));
}

TEST(McpHttpTest, parseValidPostHeaders) {
    std::string raw = makeRawPost("/mcp", "{\"jsonrpc\":\"2.0\"}", "Authorization: Bearer mx_test\r\n");
    auto res = parseHttpHeaders(raw);
    ASSERT_TRUE(res.ok);
    EXPECT_EQ(res.request.method, "POST");
    EXPECT_EQ(res.request.path, "/mcp");
    EXPECT_EQ(res.contentLength, 17U);
    EXPECT_EQ(res.request.header("authorization"), "Bearer mx_test");
}

TEST(McpHttpTest, rejectMalformedRequestLine) {
    auto res1 = parseHttpHeaders("INVALID\r\nHost: 127.0.0.1\r\n\r\n");
    EXPECT_FALSE(res1.ok);
    EXPECT_EQ(res1.errorStatus, 400);

    auto res2 = parseHttpHeaders("POST /mcp HTTP/2.0\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
    EXPECT_FALSE(res2.ok);
    EXPECT_EQ(res2.errorStatus, 400);

    auto res3 = parseHttpHeaders("POST relative HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
    EXPECT_FALSE(res3.ok);
    EXPECT_EQ(res3.errorStatus, 400);
}

TEST(McpHttpTest, rejectOversizeHeadersAndBody) {
    std::string hugeHeader =
            "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Pad: " + std::string(MAX_HTTP_HEADER_BYTES + 100, 'a') +
            "\r\nContent-Length: 0\r\n\r\n";
    auto resHdr = parseHttpHeaders(hugeHeader);
    EXPECT_FALSE(resHdr.ok);
    EXPECT_EQ(resHdr.errorStatus, 431);

    std::string hugeBody =
            "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: " + std::to_string(MAX_HTTP_BODY_BYTES + 1) +
            "\r\n\r\n";
    auto resBody = parseHttpHeaders(hugeBody);
    EXPECT_FALSE(resBody.ok);
    EXPECT_EQ(resBody.errorStatus, 413);
}

TEST(McpHttpTest, rejectMissingContentLengthAndChunked) {
    auto missingCl = parseHttpHeaders("POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    EXPECT_FALSE(missingCl.ok);
    EXPECT_EQ(missingCl.errorStatus, 411);

    auto chunked =
            parseHttpHeaders("POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n");
    EXPECT_FALSE(chunked.ok);
    EXPECT_TRUE(chunked.errorStatus == 400 || chunked.errorStatus == 411);
}

TEST(McpHttpTest, authOriginHostAndMethodChecks) {
    const std::string token = "mx_0123456789abcdef";

    auto makeReq = [](const std::string& method, const std::string& path, const std::string& host,
                      const std::string& origin, const std::string& auth) {
        HttpRequest req;
        req.method = method;
        req.path = path;
        req.target = path;
        req.httpVersion = "HTTP/1.1";
        if (!host.empty()) {
            req.headers["host"] = host;
        }
        if (!origin.empty()) {
            req.headers["origin"] = origin;
        }
        if (!auth.empty()) {
            req.headers["authorization"] = auth;
        }
        return req;
    };

    // Valid request passes
    EXPECT_FALSE(
            validateHttpRequest(makeReq("POST", "/mcp", "127.0.0.1:47615", "", "Bearer " + token), token).has_value());
    EXPECT_FALSE(validateHttpRequest(
                         makeReq("POST", "/mcp", "localhost:47615", "http://localhost:3000", "Bearer " + token), token)
                         .has_value());
    EXPECT_FALSE(
            validateHttpRequest(makeReq("POST", "/mcp", "[::1]:47615", "http://127.0.0.1", "Bearer " + token), token)
                    .has_value());

    // Missing or wrong auth -> 401
    auto noAuth = validateHttpRequest(makeReq("POST", "/mcp", "127.0.0.1:47615", "", ""), token);
    ASSERT_TRUE(noAuth.has_value());
    EXPECT_EQ(noAuth->status, 401);

    auto wrongAuth = validateHttpRequest(makeReq("POST", "/mcp", "127.0.0.1:47615", "", "Bearer mx_wrong"), token);
    ASSERT_TRUE(wrongAuth.has_value());
    EXPECT_EQ(wrongAuth->status, 401);

    auto basicAuth = validateHttpRequest(makeReq("POST", "/mcp", "127.0.0.1:47615", "", "Basic dXNlcjpwYXNz"), token);
    ASSERT_TRUE(basicAuth.has_value());
    EXPECT_EQ(basicAuth->status, 401);

    // Bad Origin -> 403
    for (const char* badOrigin: {"https://evil.example", "http://evil.example", "http://localhost.evil.example",
                                 "http://127.0.0.1@evil.example", "null", "http://127.0.0.1/mcp"}) {
        auto r = validateHttpRequest(makeReq("POST", "/mcp", "127.0.0.1:47615", badOrigin, "Bearer " + token), token);
        ASSERT_TRUE(r.has_value()) << "Expected 403 for Origin: " << badOrigin;
        EXPECT_EQ(r->status, 403) << "Origin: " << badOrigin;
    }

    // Bad Host -> 403
    for (const char* badHost: {"evil.example", "127.0.0.1.evil.example", "127.0.0.1:99999", "0.0.0.0:47615"}) {
        auto r = validateHttpRequest(makeReq("POST", "/mcp", badHost, "", "Bearer " + token), token);
        ASSERT_TRUE(r.has_value()) << "Expected 403 for Host: " << badHost;
        EXPECT_EQ(r->status, 403) << "Host: " << badHost;
    }

    // GET on /mcp -> 405
    auto getResp = validateHttpRequest(makeReq("GET", "/mcp", "127.0.0.1:47615", "", "Bearer " + token), token);
    ASSERT_TRUE(getResp.has_value());
    EXPECT_EQ(getResp->status, 405);

    // Wrong path -> 404
    auto wrongPath = validateHttpRequest(makeReq("POST", "/other", "127.0.0.1:47615", "", "Bearer " + token), token);
    ASSERT_TRUE(wrongPath.has_value());
    EXPECT_EQ(wrongPath->status, 404);
}

TEST(McpProtocolTest, initializeNegotiationAndStatelessRequests) {
    ToolCallHandler dummy = [](const std::string& name, const nlohmann::json&) {
        return ToolCallResult::text("called:" + name, false);
    };

    for (const char* ver: {"2025-06-18", "2025-11-25", "2026-07-28"}) {
        HttpRequest req;
        req.body = nlohmann::json{{"jsonrpc", "2.0"},
                                  {"id", 1},
                                  {"method", "initialize"},
                                  {"params", {{"protocolVersion", ver}, {"clientInfo", {{"name", "TestClient"}}}}}}
                           .dump();
        auto out = dispatchMcpRequest(req, dummy, "0.1.2");
        EXPECT_EQ(out.response.status, 200);
        EXPECT_EQ(out.clientName, "TestClient");
        auto body = nlohmann::json::parse(out.response.body);
        EXPECT_EQ(body["result"]["protocolVersion"], ver);
        EXPECT_EQ(body["result"]["serverInfo"]["name"], "morexournal");
    }

    // No-initialize stateless call works directly (2026-07-28 style)
    HttpRequest stateless;
    stateless.headers["mcp-protocol-version"] = "2026-07-28";
    stateless.headers["mcp-method"] = "tools/list";
    stateless.body = nlohmann::json{{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/list"}}.dump();
    auto listOut = dispatchMcpRequest(stateless, dummy, "0.1.2");
    EXPECT_EQ(listOut.response.status, 200);
    auto listBody = nlohmann::json::parse(listOut.response.body);
    ASSERT_TRUE(listBody["result"]["tools"].is_array());
    EXPECT_EQ(listBody["result"]["tools"].size(), 8U);

    // server/discover works
    HttpRequest discover;
    discover.body = nlohmann::json{{"jsonrpc", "2.0"}, {"id", 3}, {"method", "server/discover"}}.dump();
    auto discOut = dispatchMcpRequest(discover, dummy, "0.1.2");
    EXPECT_EQ(discOut.response.status, 200);
    auto discBody = nlohmann::json::parse(discOut.response.body);
    EXPECT_TRUE(discBody["result"]["protocolVersions"].is_array());
}

TEST(McpProtocolTest, jsonRpcErrorCodesBatchAndNotifications) {
    ToolCallHandler dummy = [](const std::string&, const nlohmann::json&) {
        return ToolCallResult::text("tool failed", true);
    };

    // Unknown method -> -32601
    {
        HttpRequest req;
        req.body = nlohmann::json{{"jsonrpc", "2.0"}, {"id", 10}, {"method", "no/such/method"}}.dump();
        auto out = dispatchMcpRequest(req, dummy, "0.1.2");
        EXPECT_EQ(out.response.status, 200);
        auto j = nlohmann::json::parse(out.response.body);
        EXPECT_EQ(j["error"]["code"], -32601);
        EXPECT_EQ(j["id"], 10);
    }

    // Bad JSON -> -32700
    {
        HttpRequest req;
        req.body = "{not valid json";
        auto out = dispatchMcpRequest(req, dummy, "0.1.2");
        EXPECT_EQ(out.response.status, 400);
        auto j = nlohmann::json::parse(out.response.body);
        EXPECT_EQ(j["error"]["code"], -32700);
    }

    // Batch array rejected -> -32600
    {
        HttpRequest req;
        req.body = "[{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}]";
        auto out = dispatchMcpRequest(req, dummy, "0.1.2");
        EXPECT_EQ(out.response.status, 400);
        auto j = nlohmann::json::parse(out.response.body);
        EXPECT_EQ(j["error"]["code"], -32600);
    }

    // Notification -> 202 empty body
    {
        HttpRequest req;
        req.body = nlohmann::json{{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}.dump();
        auto out = dispatchMcpRequest(req, dummy, "0.1.2");
        EXPECT_EQ(out.response.status, 202);
        EXPECT_TRUE(out.response.body.empty());
    }

    // Mismatched Mcp-Method header -> 400
    {
        HttpRequest req;
        req.headers["mcp-method"] = "tools/call";
        req.body = nlohmann::json{{"jsonrpc", "2.0"}, {"id", 11}, {"method", "ping"}}.dump();
        auto out = dispatchMcpRequest(req, dummy, "0.1.2");
        EXPECT_EQ(out.response.status, 400);
    }

    // Tool failure returns isError: true inside result (not protocol error)
    {
        HttpRequest req;
        req.body = nlohmann::json{{"jsonrpc", "2.0"},
                                  {"id", 12},
                                  {"method", "tools/call"},
                                  {"params", {{"name", "add_text"}, {"arguments", nlohmann::json::object()}}}}
                           .dump();
        auto out = dispatchMcpRequest(req, dummy, "0.1.2");
        EXPECT_EQ(out.response.status, 200);
        auto j = nlohmann::json::parse(out.response.body);
        EXPECT_FALSE(j.contains("error"));
        EXPECT_TRUE(j["result"]["isError"].get<bool>());
    }
}

TEST(McpToolsValidationTest, validatesInputsAndRejectsBadValues) {
    // Hex colors
    EXPECT_TRUE(parseHexColor("#3563e9").has_value());
    EXPECT_TRUE(parseHexColor("#ABCDEF").has_value());
    EXPECT_FALSE(parseHexColor("3563e9").has_value());
    EXPECT_FALSE(parseHexColor("#123").has_value());
    EXPECT_FALSE(parseHexColor("#12345g").has_value());
    EXPECT_FALSE(parseHexColor("#1234567").has_value());

    // get_page_image clamping and bad page
    {
        auto ok = validatePageImageArgs({{"page", 1}, {"max_size_px", 99999}}, 3, 0);
        ASSERT_TRUE(std::holds_alternative<PageImageArgs>(ok));
        EXPECT_EQ(std::get<PageImageArgs>(ok).maxSizePx, MAX_PAGE_IMAGE_MAX_PX);

        auto low = validatePageImageArgs({{"max_size_px", 10}}, 3, 1);
        ASSERT_TRUE(std::holds_alternative<PageImageArgs>(low));
        EXPECT_EQ(std::get<PageImageArgs>(low).maxSizePx, MIN_PAGE_IMAGE_MAX_PX);
        EXPECT_EQ(std::get<PageImageArgs>(low).pageIndex, 1U);

        auto badPage = validatePageImageArgs({{"page", 4}}, 3, 0);
        EXPECT_TRUE(std::holds_alternative<std::string>(badPage));

        auto zeroPage = validatePageImageArgs({{"page", 0}}, 3, 0);
        EXPECT_TRUE(std::holds_alternative<std::string>(zeroPage));
    }

    // add_text validation: NaN, bad color, out of bounds, empty text
    {
        auto nanJson =
                nlohmann::json{{"page", 1}, {"x", std::numeric_limits<double>::quiet_NaN()}, {"y", 10}, {"text", "hi"}};
        EXPECT_TRUE(std::holds_alternative<std::string>(validateAddTextArgs(nanJson, 2, fixedPageSize())));

        auto badColor = nlohmann::json{{"page", 1}, {"x", 10}, {"y", 10}, {"text", "hi"}, {"color", "red"}};
        EXPECT_TRUE(std::holds_alternative<std::string>(validateAddTextArgs(badColor, 2, fixedPageSize())));

        auto outOfBounds = nlohmann::json{{"page", 1}, {"x", 9999}, {"y", 10}, {"text", "hi"}};
        EXPECT_TRUE(std::holds_alternative<std::string>(validateAddTextArgs(outOfBounds, 2, fixedPageSize())));

        auto emptyText = nlohmann::json{{"page", 1}, {"x", 10}, {"y", 10}, {"text", ""}};
        EXPECT_TRUE(std::holds_alternative<std::string>(validateAddTextArgs(emptyText, 2, fixedPageSize())));

        auto valid = nlohmann::json{{"page", 2},          {"x", 50},        {"y", 60}, {"text", "Hello"},
                                    {"color", "#112233"}, {"font_size", 14}};
        auto res = validateAddTextArgs(valid, 2, fixedPageSize());
        ASSERT_TRUE(std::holds_alternative<AddTextArgs>(res));
        EXPECT_EQ(std::get<AddTextArgs>(res).pageIndex, 1U);
    }

    // add_strokes validation: too many points and <2 points
    {
        nlohmann::json tooShort = {{"page", 1}, {"strokes", {{{"points", {{10, 10}}}}}}};
        EXPECT_TRUE(std::holds_alternative<std::string>(validateAddStrokesArgs(tooShort, 1, fixedPageSize())));

        nlohmann::json hugePts = nlohmann::json::array();
        for (size_t i = 0; i <= MAX_STROKE_POINTS_PER_CALL; ++i) {
            hugePts.push_back(nlohmann::json::array({10.0, 20.0}));
        }
        nlohmann::json tooMany = {{"page", 1}, {"strokes", {{{"points", std::move(hugePts)}}}}};
        EXPECT_TRUE(std::holds_alternative<std::string>(validateAddStrokesArgs(tooMany, 1, fixedPageSize())));
    }

    // add_shape validation: degenerate geometry, bad type, bad line_style
    {
        nlohmann::json flatRect = {{"page", 1}, {"type", "rectangle"}, {"x1", 50}, {"y1", 50}, {"x2", 50}, {"y2", 100}};
        EXPECT_TRUE(std::holds_alternative<std::string>(validateAddShapeArgs(flatRect, 1, fixedPageSize())));

        nlohmann::json badType = {{"page", 1}, {"type", "triangle"}, {"x1", 10}, {"y1", 10}, {"x2", 50}, {"y2", 50}};
        EXPECT_TRUE(std::holds_alternative<std::string>(validateAddShapeArgs(badType, 1, fixedPageSize())));

        nlohmann::json badStyle = {{"page", 1}, {"type", "line"},      {"x1", 10}, {"y1", 10}, {"x2", 50},
                                   {"y2", 50},  {"line_style", "wavy"}};
        EXPECT_TRUE(std::holds_alternative<std::string>(validateAddShapeArgs(badStyle, 1, fixedPageSize())));

        nlohmann::json goodEllipse = {{"page", 1},
                                      {"type", "ellipse"},
                                      {"x1", 20},
                                      {"y1", 30},
                                      {"x2", 120},
                                      {"y2", 90},
                                      {"stroke_color", "#3563e9"},
                                      {"fill_color", "#e3eaff"},
                                      {"fill_opacity", 100},
                                      {"line_style", "dash"}};
        auto res = validateAddShapeArgs(goodEllipse, 1, fixedPageSize());
        ASSERT_TRUE(std::holds_alternative<AddShapeArgs>(res));
        EXPECT_EQ(std::get<AddShapeArgs>(res).shapeInfo.type, ShapeType::ELLIPSE);
    }

    // Write tool gating check
    EXPECT_TRUE(isWriteTool("add_text"));
    EXPECT_TRUE(isWriteTool("go_to_page"));
    EXPECT_FALSE(isWriteTool("get_document_info"));
}

TEST(McpServerLiveTest, loopbackSocketRequestAuthAndTokenRotation) {
    const std::string token1 = generateToken();
    const std::string token2 = generateToken();

    McpServer server(
            [](const std::string& name, const nlohmann::json& args) -> ToolCallResult {
                return ToolCallResult::jsonText({{"echo_tool", name}, {"args", args}});
            },
            "0.1.2-test");

    ASSERT_TRUE(server.start(0, token1, false)) << server.getLastError();
    const uint16_t port = server.getBoundPort();
    ASSERT_GT(port, 0U);
    const std::string host = "127.0.0.1:" + std::to_string(port);

    // 1. Unauthenticated request -> 401
    {
        std::string pingBody = R"({"jsonrpc":"2.0","id":1,"method":"ping"})";
        std::string resp = sendRawHttp(port, makeRawPost("/mcp", pingBody, "", host));
        EXPECT_EQ(extractHttpStatus(resp), 401);
    }

    // 2. Bad Origin -> 403
    {
        std::string pingBody = R"({"jsonrpc":"2.0","id":1,"method":"ping"})";
        std::string resp = sendRawHttp(
                port,
                makeRawPost("/mcp", pingBody,
                            "Authorization: Bearer " + token1 + "\r\nOrigin: https://attacker.example\r\n", host));
        EXPECT_EQ(extractHttpStatus(resp), 403);
    }

    // 3. Authenticated initialize + tools/call
    {
        std::string initBody =
                R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","clientInfo":{"name":"UnitTestClient"}}})";
        std::string resp = sendRawHttp(
                port, makeRawPost("/mcp", initBody,
                                  "Authorization: Bearer " + token1 + "\r\nUser-Agent: unit-test/1.0\r\n", host));
        EXPECT_EQ(extractHttpStatus(resp), 200);
        auto j = nlohmann::json::parse(extractHttpBody(resp));
        EXPECT_EQ(j["result"]["protocolVersion"], "2025-11-25");

        auto clients = server.getRecentClients();
        ASSERT_EQ(clients.size(), 1U);
        EXPECT_EQ(clients[0].name, "UnitTestClient");
    }

    {
        std::string callBody =
                R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"get_document_info","arguments":{}}})";
        std::string resp =
                sendRawHttp(port, makeRawPost("/mcp", callBody, "Authorization: Bearer " + token1 + "\r\n", host));
        EXPECT_EQ(extractHttpStatus(resp), 200);
        auto j = nlohmann::json::parse(extractHttpBody(resp));
        EXPECT_EQ(j["id"], 2);
        ASSERT_TRUE(j["result"]["content"].is_array());
        auto textJson = nlohmann::json::parse(j["result"]["content"][0]["text"].get<std::string>());
        EXPECT_EQ(textJson["echo_tool"], "get_document_info");
    }

    // 4. Rotate token -> old token rejected immediately, new token accepted
    server.updateRuntimeConfig(token2, true);
    {
        std::string pingBody = R"({"jsonrpc":"2.0","id":3,"method":"ping"})";
        std::string oldResp =
                sendRawHttp(port, makeRawPost("/mcp", pingBody, "Authorization: Bearer " + token1 + "\r\n", host));
        EXPECT_EQ(extractHttpStatus(oldResp), 401);

        std::string newResp =
                sendRawHttp(port, makeRawPost("/mcp", pingBody, "Authorization: Bearer " + token2 + "\r\n", host));
        EXPECT_EQ(extractHttpStatus(newResp), 200);
    }

    server.stop();
    EXPECT_FALSE(server.isRunning());
}

TEST(McpServerLiveTest, rejectsUnauthenticatedRequestBeforeReadingBody) {
    McpServer server([](const std::string&, const nlohmann::json&) { return ToolCallResult::text("unused"); },
                     "0.1.2-test");
    ASSERT_TRUE(server.start(0, generateToken(), false)) << server.getLastError();
    const uint16_t port = server.getBoundPort();
    const std::string host = "127.0.0.1:" + std::to_string(port);

    // Announce an 8 MB body but send none and no token. The server must answer 401 from the headers alone
    // instead of allocating the body and waiting for it.
    std::string headersOnly = "POST /mcp HTTP/1.1\r\nHost: " + host + "\r\nContent-Length: 8000000\r\n\r\n";
    auto start = std::chrono::steady_clock::now();
    std::string resp = sendRawHttp(port, headersOnly);
    auto elapsed = std::chrono::steady_clock::now() - start;

    EXPECT_EQ(extractHttpStatus(resp), 401);
    EXPECT_LT(elapsed, std::chrono::seconds(3));
    server.stop();
}

TEST(McpSettingsTest, saveAndLoadRoundTrip) {
    fs::path tmpDir = fs::temp_directory_path() / ("morexournal-mcp-settings-test-" + generateToken().substr(3, 12));
    fs::create_directories(tmpDir);
    fs::path settingsFile = tmpDir / "settings.xml";

    std::string generatedToken;
    {
        Settings s(settingsFile);
        EXPECT_FALSE(s.isMcpEnabled());
        EXPECT_FALSE(s.isMcpAllowEdits());
        EXPECT_EQ(s.getMcpPort(), Settings::DEFAULT_MCP_PORT);
        EXPECT_TRUE(s.getMcpToken().empty());

        s.setMcpEnabled(true);
        generatedToken = s.getMcpToken();
        EXPECT_TRUE(isValidTokenFormat(generatedToken));
        s.setMcpAllowEdits(true);
        s.setMcpPort(47777);
    }

    {
        Settings loaded(settingsFile);
        ASSERT_TRUE(loaded.load());
        EXPECT_TRUE(loaded.isMcpEnabled());
        EXPECT_TRUE(loaded.isMcpAllowEdits());
        EXPECT_EQ(loaded.getMcpPort(), 47777);
        EXPECT_EQ(loaded.getMcpToken(), generatedToken);
    }

    std::error_code ec;
    fs::remove_all(tmpDir, ec);
}

TEST(McpProtocolTest, jsonTextReplacesInvalidUtf8) {
    nlohmann::json data = {{"file_path", std::string("/tmp/caf\xe8.xopp")}};
    ToolCallResult res;
    ASSERT_NO_THROW(res = ToolCallResult::jsonText(data));
    EXPECT_FALSE(res.isError);
    ASSERT_TRUE(res.content.is_array());
    ASSERT_EQ(res.content.size(), 1U);
    const std::string dumped = res.content[0]["text"].get<std::string>();
    EXPECT_NE(dumped.find("\xef\xbf\xbd"), std::string::npos);

    HttpResponse errResp;
    ASSERT_NO_THROW(errResp = makeJsonErrorResponse(500, "Internal Server Error", std::string("bad \xe8 utf8")));
    EXPECT_NE(errResp.body.find("\xef\xbf\xbd"), std::string::npos);
}

TEST(McpToolsValidationTest, busyGuardBlocksAllTools) {
    auto readBlocked = checkToolPreconditions(true, "get_document_info", true);
    ASSERT_TRUE(readBlocked.has_value());
    EXPECT_TRUE(readBlocked->isError);
    EXPECT_EQ(readBlocked->content[0]["text"], BUSY_ERROR);

    auto writeBlocked = checkToolPreconditions(true, "add_text", true);
    ASSERT_TRUE(writeBlocked.has_value());
    EXPECT_TRUE(writeBlocked->isError);
    EXPECT_EQ(writeBlocked->content[0]["text"], BUSY_ERROR);

    EXPECT_FALSE(checkToolPreconditions(false, "get_document_info", false).has_value());
    EXPECT_FALSE(checkToolPreconditions(false, "add_text", true).has_value());

    // Tools that move the view wait for the user to stop writing, the others don't disturb
    for (const char* tool: {"add_page", "go_to_page"}) {
        auto blocked = checkToolPreconditions(false, tool, true, true);
        ASSERT_TRUE(blocked.has_value());
        EXPECT_TRUE(blocked->isError);
        EXPECT_EQ(blocked->content[0]["text"], WRITING_ERROR);
        EXPECT_FALSE(checkToolPreconditions(false, tool, true, false).has_value());
    }
    EXPECT_FALSE(checkToolPreconditions(false, "add_text", true, true).has_value());
    EXPECT_FALSE(checkToolPreconditions(false, "get_page_content", true, true).has_value());

    auto editsOff = checkToolPreconditions(false, "add_text", false);
    ASSERT_TRUE(editsOff.has_value());
    EXPECT_TRUE(editsOff->isError);
    EXPECT_EQ(editsOff->content[0]["text"], EDITS_DISABLED_ERROR);
}

TEST(McpToolsValidationTest, documentDisplayName) {
    EXPECT_EQ(documentDisplayName(fs::path()), "Untitled");
    EXPECT_EQ(documentDisplayName(fs::path("/tmp/notes/lecture-07.xopp")), "lecture-07.xopp");
}

TEST(McpTokenTest, redactMcpTokenInSettingsXml) {
    const std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                            "<settings>\n"
                            "  <property name=\"mcpPort\" value=\"47615\"/>\n"
                            "  <property name=\"mcpToken\" value=\"mx_0123456789abcdef\"/>\n"
                            "  <property value='mx_secondsecret' name='mcpToken' />\n"
                            "  <property name=\"other\" value=\"mcpToken\"/>\n"
                            "</settings>\n";

    const std::string redacted = redactMcpTokenInSettingsXml(xml);
    EXPECT_EQ(redacted.find("mx_0123456789abcdef"), std::string::npos);
    EXPECT_EQ(redacted.find("mx_secondsecret"), std::string::npos);
    EXPECT_NE(redacted.find("<property name=\"mcpToken\" value=\"REDACTED\"/>"), std::string::npos);
    EXPECT_NE(redacted.find("<property value='REDACTED' name='mcpToken' />"), std::string::npos);
    EXPECT_NE(redacted.find("<property name=\"mcpPort\" value=\"47615\"/>"), std::string::npos);
    EXPECT_NE(redacted.find("<property name=\"other\" value=\"mcpToken\"/>"), std::string::npos);
}

TEST(McpSettingsTest, invalidStoredTokenIsDroppedAndRegeneratedAndFileIsPrivate) {
    fs::path tmpDir = fs::temp_directory_path() / ("morexournal-mcp-invalid-tok-" + generateToken().substr(3, 12));
    fs::create_directories(tmpDir);
    fs::path settingsFile = tmpDir / "settings.xml";

    {
        std::ofstream out(settingsFile, std::ios::binary);
        out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<settings>\n"
               "  <property name=\"mcpEnabled\" value=\"true\"/>\n"
               "  <property name=\"mcpToken\" value=\"not-a-valid-token\"/>\n"
               "</settings>\n";
    }

    {
        Settings loaded(settingsFile);
        ASSERT_TRUE(loaded.load());
        EXPECT_TRUE(loaded.getMcpToken().empty());

        const std::string& regenerated = loaded.ensureMcpToken();
        EXPECT_TRUE(isValidTokenFormat(regenerated));

#ifndef _WIN32
        struct stat st{};
        ASSERT_EQ(stat(settingsFile.c_str(), &st), 0);
        EXPECT_EQ(st.st_mode & 0777, 0600);
#endif

        loaded.setMcpToken("mx_short");
        const std::string& replaced = loaded.ensureMcpToken();
        EXPECT_TRUE(isValidTokenFormat(replaced));
        EXPECT_NE(replaced, "mx_short");
    }

    std::error_code ec;
    fs::remove_all(tmpDir, ec);
}

TEST(McpProtocolTest, claudeDesktopSnippetShapesAndEscaping) {
    const std::string winCmd = R"(C:\Program Files\MoreXournal "v2"\morexournal-mcp.exe)";
    const std::string tok = "mx_0123456789abcdef";
    const std::string standard = buildClaudeDesktopSnippet(winCmd, {}, 47615, tok);
    auto parsedStd = nlohmann::json::parse("{" + standard + "}");
    ASSERT_TRUE(parsedStd.contains("morexournal"));
    EXPECT_EQ(parsedStd["morexournal"]["command"], winCmd);
    EXPECT_EQ(parsedStd["morexournal"]["args"], nlohmann::json::array({"--port", "47615"}));
    EXPECT_EQ(parsedStd["morexournal"]["env"]["MOREXOURNAL_MCP_TOKEN"], tok);

    const std::string appImg = "/home/user/MoreXournal-0.2.0.AppImage";
    const std::string appSnippet = buildClaudeDesktopSnippet(appImg, {"--mcp-bridge"}, 48000, "<token>");
    auto parsedApp = nlohmann::json::parse("{" + appSnippet + "}");
    EXPECT_EQ(parsedApp["morexournal"]["command"], appImg);
    EXPECT_EQ(parsedApp["morexournal"]["args"], nlohmann::json::array({"--mcp-bridge", "--port", "48000"}));
    EXPECT_EQ(parsedApp["morexournal"]["env"]["MOREXOURNAL_MCP_TOKEN"], "<token>");
}

TEST(McpServerLiveTest, handlerExceptionReturns500JsonRpcError) {
    const std::string token = generateToken();
    McpServer server(
            [](const std::string&, const nlohmann::json&) -> ToolCallResult {
                throw std::runtime_error("simulated tool failure");
            },
            "0.2.0-test");
    ASSERT_TRUE(server.start(0, token, false)) << server.getLastError();
    const uint16_t port = server.getBoundPort();
    const std::string host = "127.0.0.1:" + std::to_string(port);

    std::string callBody =
            R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"get_document_info","arguments":{}}})";
    std::string resp =
            sendRawHttp(port, makeRawPost("/mcp", callBody, "Authorization: Bearer " + token + "\r\n", host));
    EXPECT_EQ(extractHttpStatus(resp), 500);
    auto j = nlohmann::json::parse(extractHttpBody(resp));
    EXPECT_EQ(j["error"]["code"], -32603);
    EXPECT_EQ(j["id"], 7);
    EXPECT_NE(j["error"]["message"].get<std::string>().find("simulated tool failure"), std::string::npos);

    server.stop();
}

TEST(McpServerLiveTest, bindAddressInUseReported) {
    const std::string token = generateToken();
    McpServer first([](const std::string&, const nlohmann::json&) { return ToolCallResult::text("ok"); }, "0.2.0-test");
    ASSERT_TRUE(first.start(0, token, false)) << first.getLastError();
    EXPECT_FALSE(first.isBindAddressInUse());
    const uint16_t port = first.getBoundPort();

    McpServer second([](const std::string&, const nlohmann::json&) { return ToolCallResult::text("ok"); },
                     "0.2.0-test");
    EXPECT_FALSE(second.start(port, token, false));
    EXPECT_TRUE(second.isBindAddressInUse());

    second.stop();
    first.stop();
}

TEST(McpProtocolTest, findsTheIdOfMessagesThatAreNotParsed) {
    EXPECT_EQ(findRequestId(R"({"id":7,"method":"x"})"), 7);
    EXPECT_EQ(findRequestId(R"( { "params" : {"id": 1, "a": ["]", "\"id\":2"]}, "id" : "a\"b" })"), "a\"b");
    EXPECT_EQ(findRequestId(R"({"id":18446744073709551615})"), 18446744073709551615ULL);
    EXPECT_EQ(findRequestId(R"({"method":"id","params":{"id":1}})"), std::nullopt);
    EXPECT_EQ(findRequestId(R"([{"id":1}])"), std::nullopt);
    for (const char* broken:
         {"", "{", R"({"id)", R"({"id":)", R"({"id":[1]})", R"({"id":1)", R"({"id":"a\)", "\"id\":1"}) {
        EXPECT_EQ(findRequestId(broken), std::nullopt) << broken;
    }
}

TEST(McpProtocolTest, hostileMessagesGetAnErrorWithTheirId) {
    size_t calls = 0;
    ToolCallHandler handler = [&](const std::string&, const nlohmann::json&) {
        ++calls;
        return ToolCallResult::text("ok");
    };
    auto post = [&](std::string body, const char* version = nullptr) {
        HttpRequest req;
        req.body = std::move(body);
        if (version) {
            req.headers["mcp-protocol-version"] = version;
        }
        return dispatchMcpRequest(req, handler, "1").response;
    };
    auto expectError = [](const HttpResponse& resp, int code, const nlohmann::json& id) {
        EXPECT_EQ(resp.status, 400);
        const auto j = nlohmann::json::parse(resp.body);
        EXPECT_EQ(j["error"]["code"], code);
        EXPECT_EQ(j["id"], id);
    };

    // Used to overflow the stack
    expectError(post(deeplyNested(R"({"jsonrpc":"2.0","id":1,"method":"ping","params":)", "}")), -32600, 1);
    expectError(post(deeplyNested(R"({"jsonrpc":"2.0","method":"ping","params":)", R"(,"id":"z"})")), -32600, "z");
    expectError(post(std::string(100000, '[')), -32600, nullptr);
    // Brackets in a string are not nested, and reasonable depth is fine
    EXPECT_EQ(
            post(R"({"jsonrpc":"2.0","id":1,"method":"ping","params":{"a":")" + std::string(1000, '[') + "\"}}").status,
            200);
    EXPECT_EQ(post(R"({"jsonrpc":"2.0","id":1,"method":"ping","params":)" + std::string(60, '[') +
                   std::string(60, ']') + "}")
                      .status,
              200);

    // Too large for a double
    expectError(
            post(R"({"jsonrpc":"2.0","method":"tools/call","params":{"name":"add_text","arguments":{"x":1e999}},"id":5})"),
            -32700, 5);
    // A version from the future
    expectError(post(R"({"jsonrpc":"2.0","id":8,"method":"ping"})", "2099-01-01"), -32600, 8);
    EXPECT_EQ(calls, 0U);

    // Without an id nobody waits for the result, so nothing is done
    EXPECT_EQ(post(R"({"jsonrpc":"2.0","method":"tools/call","params":{"name":"add_text","arguments":{}}})").status,
              202);
    EXPECT_EQ(calls, 0U);
}

TEST(McpToolsValidationTest, hugeNumbersAreRefused) {
    for (const auto& page: {nlohmann::json(18446744073709551615ULL), nlohmann::json(4294967297LL),
                            nlohmann::json(std::numeric_limits<int64_t>::min()), nlohmann::json(1e300)}) {
        EXPECT_TRUE(std::holds_alternative<std::string>(validateGoToPageArgs({{"page", page}}, 3))) << page;
        EXPECT_TRUE(std::holds_alternative<std::string>(validateAddPageArgs({{"after", page}}, 3, 0))) << page;
    }
    EXPECT_TRUE(std::holds_alternative<std::string>(
            validateAddTextArgs({{"page", 1}, {"x", 1e308}, {"y", 1}, {"text", "a"}}, 1, fixedPageSize())));
}

TEST(McpToolsValidationTest, largeUnsignedIntegersDoNotWrapAndWholeFloatsAreAccepted) {
    // Unsigned integer above INT64_MAX must clamp to max, not wrap to -1 and clamp to min
    {
        auto res = validatePageImageArgs({{"max_size_px", 18446744073709551615ULL}}, 3, 0);
        ASSERT_TRUE(std::holds_alternative<PageImageArgs>(res));
        EXPECT_EQ(std::get<PageImageArgs>(res).maxSizePx, MAX_PAGE_IMAGE_MAX_PX);
    }
    {
        auto res = validatePageImageArgs({{"max_size_px", 1e300}}, 3, 0);
        ASSERT_TRUE(std::holds_alternative<PageImageArgs>(res));
        EXPECT_EQ(std::get<PageImageArgs>(res).maxSizePx, MAX_PAGE_IMAGE_MAX_PX);

        auto neg = validatePageImageArgs({{"max_size_px", -1e300}}, 3, 0);
        ASSERT_TRUE(std::holds_alternative<PageImageArgs>(neg));
        EXPECT_EQ(std::get<PageImageArgs>(neg).maxSizePx, MIN_PAGE_IMAGE_MAX_PX);
    }

    // Error message for huge page/after numbers must not report "-1"
    {
        auto res = validateGoToPageArgs({{"page", 18446744073709551615ULL}}, 3);
        ASSERT_TRUE(std::holds_alternative<std::string>(res));
        const auto& msg = std::get<std::string>(res);
        EXPECT_NE(msg.find("18446744073709551615"), std::string::npos) << msg;
        EXPECT_EQ(msg.find("-1"), std::string::npos) << msg;
    }
    {
        auto res = validateAddPageArgs({{"after", 18446744073709551615ULL}}, 3, 0);
        ASSERT_TRUE(std::holds_alternative<std::string>(res));
        const auto& msg = std::get<std::string>(res);
        EXPECT_NE(msg.find("18446744073709551615"), std::string::npos) << msg;
        EXPECT_EQ(msg.find("-1"), std::string::npos) << msg;
    }

    // JSON numbers without a fractional part (e.g. 1.0) are accepted as integers
    {
        auto p = validateGoToPageArgs({{"page", 2.0}}, 3);
        ASSERT_TRUE(std::holds_alternative<GoToPageArgs>(p));
        EXPECT_EQ(std::get<GoToPageArgs>(p).pageIndex, 1U);

        auto img = validatePageImageArgs({{"page", 1.0}, {"max_size_px", 800.0}}, 3, 0);
        ASSERT_TRUE(std::holds_alternative<PageImageArgs>(img));
        EXPECT_EQ(std::get<PageImageArgs>(img).pageIndex, 0U);
        EXPECT_EQ(std::get<PageImageArgs>(img).maxSizePx, 800);

        auto add = validateAddPageArgs({{"after", 2.0}}, 3, 0);
        ASSERT_TRUE(std::holds_alternative<AddPageArgs>(add));
        EXPECT_EQ(std::get<AddPageArgs>(add).insertPosition, 2U);

        auto shape = validateAddShapeArgs({{"page", 1.0},
                                           {"type", "rectangle"},
                                           {"x1", 10},
                                           {"y1", 10},
                                           {"x2", 50},
                                           {"y2", 50},
                                           {"fill_opacity", 128.0}},
                                          1, fixedPageSize());
        ASSERT_TRUE(std::holds_alternative<AddShapeArgs>(shape));
        EXPECT_EQ(std::get<AddShapeArgs>(shape).fillOpacity, 128);
    }

    // Fractional floats are still refused
    EXPECT_TRUE(std::holds_alternative<std::string>(validateGoToPageArgs({{"page", 1.5}}, 3)));
    EXPECT_TRUE(std::holds_alternative<std::string>(validatePageImageArgs({{"max_size_px", 800.5}}, 3, 0)));
    EXPECT_TRUE(std::holds_alternative<std::string>(validateAddPageArgs({{"after", 1.5}}, 3, 0)));
    EXPECT_TRUE(std::holds_alternative<std::string>(validateAddShapeArgs({{"page", 1},
                                                                          {"type", "rectangle"},
                                                                          {"x1", 10},
                                                                          {"y1", 10},
                                                                          {"x2", 50},
                                                                          {"y2", 50},
                                                                          {"fill_opacity", 12.5}},
                                                                         1, fixedPageSize())));
}

TEST(McpProtocolTest, addStrokesPointSchemaUsesItemsWithoutPrefixItems) {
    const auto tools = buildToolListJson();
    const nlohmann::json* addStrokes = nullptr;
    for (const auto& t: tools) {
        if (t["name"] == "add_strokes") {
            addStrokes = &t;
            break;
        }
    }
    ASSERT_NE(addStrokes, nullptr);
    const auto& pointSchema =
            (*addStrokes)["inputSchema"]["properties"]["strokes"]["items"]["properties"]["points"]["items"];
    EXPECT_EQ(pointSchema["type"], "array");
    EXPECT_FALSE(pointSchema.contains("prefixItems"));
    ASSERT_TRUE(pointSchema.contains("items"));
    EXPECT_EQ(pointSchema["items"]["type"], "number");
    EXPECT_EQ(pointSchema["minItems"], 2);
    EXPECT_EQ(pointSchema["maxItems"], 2);
}

TEST(McpToolsValidationTest, unknownArgumentsAreRejectedByName) {
    auto expectUnknown = [](const auto& res, const char* name) {
        ASSERT_TRUE(std::holds_alternative<std::string>(res)) << "Expected rejection for " << name;
        const auto& msg = std::get<std::string>(res);
        EXPECT_NE(msg.find(name), std::string::npos) << msg;
    };

    expectUnknown(validatePageImageArgs({{"page", 1}, {"bogus_img", 1}}, 3, 0), "bogus_img");
    expectUnknown(validatePageContentArgs({{"page", 1}, {"bogus_content", true}}, 3, 0), "bogus_content");
    expectUnknown(validateAddTextArgs({{"page", 1}, {"x", 10}, {"y", 10}, {"text", "hi"}, {"bogus_text", 1}}, 1,
                                      fixedPageSize()),
                  "bogus_text");
    expectUnknown(validateAddStrokesArgs(
                          {{"page", 1}, {"strokes", {{{"points", {{10, 10}, {20, 20}}}}}}, {"bogus_strokes", 1}}, 1,
                          fixedPageSize()),
                  "bogus_strokes");
    expectUnknown(
            validateAddStrokesArgs({{"page", 1}, {"strokes", {{{"points", {{10, 10}, {20, 20}}}, {"bogus_item", 1}}}}},
                                   1, fixedPageSize()),
            "bogus_item");
    expectUnknown(
            validateAddShapeArgs(
                    {{"page", 1}, {"type", "line"}, {"x1", 10}, {"y1", 10}, {"x2", 50}, {"y2", 50}, {"bogus_shape", 1}},
                    1, fixedPageSize()),
            "bogus_shape");
    expectUnknown(validateAddPageArgs({{"after", 1}, {"bogus_page", 1}}, 3, 0), "bogus_page");
    expectUnknown(validateGoToPageArgs({{"page", 1}, {"bogus_goto", 1}}, 3), "bogus_goto");
}

TEST(McpServerLiveTest, evictedConnectionCannotBeAuthorized) {
    ConnectionPool pool;
    std::vector<std::shared_ptr<ConnectionSlot>> slots;
    for (size_t i = 0; i <= MAX_UNAUTHORIZED_CONNECTIONS; ++i) {
        slots.push_back(pool.admit());
        ASSERT_TRUE(slots.back());
    }
    EXPECT_TRUE(g_cancellable_is_cancelled(slots.front()->cancellable));
    EXPECT_FALSE(pool.authorize(*slots.front()));
    EXPECT_FALSE(slots.front()->authorized);

    EXPECT_TRUE(pool.authorize(*slots.back()));
    EXPECT_TRUE(slots.back()->authorized);

    pool.close();
    EXPECT_FALSE(pool.authorize(*slots[1]));
}

TEST(McpServerLiveTest, stoppingWithSilentConnectionsLeavesTheMainLoopIdle) {
    McpServer server([](const std::string&, const nlohmann::json&) { return ToolCallResult::text("ok"); }, "1");
    ASSERT_TRUE(server.start(0, generateToken(), false)) << server.getLastError();
    std::vector<std::unique_ptr<RawClient>> silent;
    for (int i = 0; i < 8; ++i) {
        ASSERT_TRUE(silent.emplace_back(std::make_unique<RawClient>(server.getBoundPort()))->connection);
    }
    pumpFor(std::chrono::milliseconds(200));
    server.stop();

    // The service used to be started again on its closed socket, and then failed to accept in an endless loop
    size_t dispatched = 0;
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    while (std::chrono::steady_clock::now() < end) {
        dispatched += g_main_context_iteration(nullptr, FALSE) ? 1 : 0;
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    EXPECT_LT(dispatched, 50U);
}

TEST(McpServerLiveTest, silentConnectionsDoNotKeepOthersOut) {
    const std::string token = generateToken();
    McpServer server([](const std::string&, const nlohmann::json&) { return ToolCallResult::text("ok"); }, "1");
    ASSERT_TRUE(server.start(0, token, false)) << server.getLastError();
    std::vector<std::unique_ptr<RawClient>> silent;
    for (int i = 0; i < 20; ++i) {
        ASSERT_TRUE(silent.emplace_back(std::make_unique<RawClient>(server.getBoundPort()))->connection);
        pumpFor(std::chrono::milliseconds(5));  // The queue for connections that are not accepted yet is short
    }
    pumpFor(std::chrono::milliseconds(200));

    const auto start = std::chrono::steady_clock::now();
    const std::string resp =
            sendRawHttp(server.getBoundPort(), makeRawPost("/mcp", R"({"jsonrpc":"2.0","id":1,"method":"ping"})",
                                                           "Authorization: Bearer " + token + "\r\n"));
    EXPECT_EQ(extractHttpStatus(resp), 200);
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(2));
    // The oldest ones had to go
    EXPECT_EQ(silent.front()->readAll(), "");
}

TEST(McpServerLiveTest, slowHeadersAreCutOff) {
    McpServer server([](const std::string&, const nlohmann::json&) { return ToolCallResult::text("ok"); }, "1");
    ASSERT_TRUE(server.start(0, generateToken(), false)) << server.getLastError();
    RawClient client(server.getBoundPort());
    ASSERT_TRUE(client.connection);

    std::atomic<bool> done = false;
    std::thread drip([&] {
        // A byte now and then keeps a limit per read from running out
        while (!done && client.send("X")) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    });
    const auto start = std::chrono::steady_clock::now();
    client.readAll();
    const auto elapsed = std::chrono::steady_clock::now() - start;
    done = true;
    drip.join();
    EXPECT_LT(elapsed, std::chrono::seconds(HTTP_HEADER_TIMEOUT_SECONDS + 3));
}

TEST(McpServerLiveTest, requestsWithTheTokenAreLimited) {
    const std::string token = generateToken();
    McpServer server([](const std::string&, const nlohmann::json&) { return ToolCallResult::text("ok"); }, "1");
    ASSERT_TRUE(server.start(0, token, false)) << server.getLastError();
    const std::string request = makeRawPost("/mcp", R"({"jsonrpc":"2.0","id":1,"method":"ping"})",
                                            "Authorization: Bearer " + token + "\r\n");
    const std::string headers = request.substr(0, request.find("\r\n\r\n") + 4);

    std::vector<std::unique_ptr<RawClient>> busy;
    for (size_t i = 0; i < MAX_AUTHORIZED_CONNECTIONS; ++i) {
        ASSERT_TRUE(busy.emplace_back(std::make_unique<RawClient>(server.getBoundPort()))->connection);
        ASSERT_TRUE(busy.back()->send(headers));
        pumpFor(std::chrono::milliseconds(10));
    }
    pumpFor(std::chrono::milliseconds(200));
    EXPECT_EQ(extractHttpStatus(sendRawHttp(server.getBoundPort(), headers)), 503);

    // They have shown the token, so newcomers don't push them out
    ASSERT_TRUE(busy.front()->send(request.substr(headers.size())));
    EXPECT_EQ(extractHttpStatus(busy.front()->readAll()), 200);
    EXPECT_EQ(extractHttpStatus(sendRawHttp(server.getBoundPort(), request)), 200);
}

TEST(McpServerLiveTest, aNewTokenAlsoAppliesToRequestsThatHaveStarted) {
    const std::string token = generateToken();
    std::atomic<int> calls = 0;
    McpServer server(
            [&](const std::string&, const nlohmann::json&) {
                ++calls;
                return ToolCallResult::text("ok");
            },
            "1");
    ASSERT_TRUE(server.start(0, token, true)) << server.getLastError();
    const std::string request =
            makeRawPost("/mcp", R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"add_text"}})",
                        "Authorization: Bearer " + token + "\r\n");
    const size_t bodyStart = request.find("\r\n\r\n") + 4;

    RawClient client(server.getBoundPort());
    ASSERT_TRUE(client.connection);
    ASSERT_TRUE(client.send(request.substr(0, bodyStart)));
    pumpFor(std::chrono::milliseconds(200));
    server.updateRuntimeConfig(generateToken(), true);
    ASSERT_TRUE(client.send(request.substr(bodyStart)));
    EXPECT_EQ(extractHttpStatus(client.readAll()), 401);
    EXPECT_EQ(calls, 0);
}

TEST(McpServerLiveTest, toolsNeverRunOnAWorkerThread) {
    // While the application closes, nobody owns the main context. An empty Control is enough: it must not be used.
    alignas(Control) static std::byte noControl[sizeof(Control)]{};
    const std::string token = generateToken();
    McpServer server(reinterpret_cast<Control*>(noControl));
    ASSERT_TRUE(server.start(0, token, true)) << server.getLastError();
    const std::string request = makeRawPost(
            "/mcp", R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"get_document_info"}})",
            "Authorization: Bearer " + token + "\r\n");
    const size_t bodyStart = request.find("\r\n\r\n") + 4;

    RawClient client(server.getBoundPort());
    ASSERT_TRUE(client.connection);
    ASSERT_TRUE(client.send(request.substr(0, bodyStart)));
    pumpFor(std::chrono::milliseconds(200));

    // From here on the main loop does not run
    auto reply = std::async(std::launch::async, [&] {
        client.send(request.substr(bodyStart));
        return readSome(client.connection);
    });
    EXPECT_EQ(reply.wait_for(std::chrono::milliseconds(500)), std::future_status::timeout);
    server.stop();
    EXPECT_EQ(reply.get().find("No document"), std::string::npos);
}

TEST(McpProofTest, theServerProvesThatItKnowsTheToken) {
    const std::string token = generateToken();
    McpServer server([](const std::string&, const nlohmann::json&) { return ToolCallResult::text("ok"); }, "1");
    ASSERT_TRUE(server.start(0, token, false)) << server.getLastError();
    const uint16_t port = server.getBoundPort();

    EXPECT_EQ(askForProof(port, generateToken(), std::chrono::seconds(5)), ServerProof::WRONG);

    // The request follows on the same connection
    RawClient client(port);
    ASSERT_TRUE(client.connection);
    EXPECT_EQ(pumpUntilReady(std::async(
                      std::launch::async,
                      [&] { return requestServerProof(client.connection, port, token, std::chrono::seconds(5)); })),
              ServerProof::PROVEN);
    ASSERT_TRUE(client.send(makeRawPost("/mcp", R"({"jsonrpc":"2.0","id":1,"method":"ping"})",
                                        "Authorization: Bearer " + token + "\r\n")));
    EXPECT_EQ(extractHttpStatus(client.readAll()), 200);

    // A proof does not replace the token, and web pages can't ask for one
    const std::string ask =
            "GET /mcp/identity HTTP/1.1\r\nHost: 127.0.0.1\r\nMoreXournal-Challenge: " + std::string(64, 'a') + "\r\n";
    const std::string twice =
            sendRawHttp(port, ask + "\r\n" + makeRawPost("/mcp", R"({"jsonrpc":"2.0","id":1,"method":"ping"})"));
    EXPECT_EQ(extractHttpStatus(twice), 200);
    EXPECT_NE(twice.find("401 Unauthorized"), std::string::npos);
    EXPECT_EQ(extractHttpStatus(sendRawHttp(port, ask + "Origin: https://evil.example\r\n\r\n")), 403);
    EXPECT_EQ(extractHttpStatus(sendRawHttp(port, "GET /mcp/identity HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")), 400);
}

TEST(McpProofTest, otherProgramsOnThePortCannotProveAnything) {
    const std::string token = generateToken();
    {
        FakeServer silent([](GSocketConnection* c) {
            readSome(c);
            readSome(c);  // returns when the client gives up
        });
        const auto start = std::chrono::steady_clock::now();
        EXPECT_EQ(askForProof(silent.port, token, std::chrono::milliseconds(500)), ServerProof::NO_ANSWER);
        EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(3));
    }
    {
        FakeServer liar([](GSocketConnection* c) {
            readSome(c);
            const std::string answer = "HTTP/1.1 200 OK\r\nMoreXournal-Proof: " + std::string(64, '0') + "\r\n\r\n";
            g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(c)), answer.data(), answer.size(),
                                      nullptr, nullptr, nullptr);
        });
        EXPECT_EQ(askForProof(liar.port, token, std::chrono::seconds(5)), ServerProof::WRONG);
    }
}

TEST(McpProofTest, aProofFromAnotherConnectionIsWrong) {
    const std::string token = generateToken();
    McpServer server([](const std::string&, const nlohmann::json&) { return ToolCallResult::text("ok"); }, "1");
    ASSERT_TRUE(server.start(0, token, false)) << server.getLastError();

    // Somebody was on the port first and asks the real server for the answer
    std::string relayed;
    {
        FakeServer relay([&](GSocketConnection* c) {
            RawClient upstream(server.getBoundPort());
            upstream.send(readSome(c));
            relayed = readSome(upstream.connection);
            g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(c)), relayed.data(), relayed.size(),
                                      nullptr, nullptr, nullptr);
        });
        EXPECT_EQ(askForProof(relay.port, token, std::chrono::seconds(5)), ServerProof::WRONG);
    }
    EXPECT_NE(relayed.find("morexournal-proof"), std::string::npos);
}

#ifndef _WIN32  // GSubprocess needs a helper program there that may be missing in a test environment
namespace {

/// Send the lines to a new bridge and return its answers
auto runBridge(uint16_t port, const std::string& token, const std::string& input) -> std::vector<nlohmann::json> {
    const std::string portStr = std::to_string(port);
    GSubprocessLauncher* launcher = g_subprocess_launcher_new(static_cast<GSubprocessFlags>(
            G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE));
    g_subprocess_launcher_setenv(launcher, "MOREXOURNAL_MCP_TOKEN", token.c_str(), TRUE);
    GSubprocess* process =
            g_subprocess_launcher_spawn(launcher, nullptr, MCP_BRIDGE_PATH, "--port", portStr.c_str(), nullptr);
    g_object_unref(launcher);
    if (!process) {
        ADD_FAILURE() << "Can't start " << MCP_BRIDGE_PATH;
        return {};
    }
    GBytes* out = pumpUntilReady(std::async(std::launch::async, [&] {
        GBytes* in = g_bytes_new(input.data(), input.size());
        GBytes* res = nullptr;
        g_subprocess_communicate(process, in, nullptr, &res, nullptr, nullptr);
        g_bytes_unref(in);
        return res;
    }));
    EXPECT_TRUE(g_subprocess_get_if_exited(process) && g_subprocess_get_exit_status(process) == 0);
    g_object_unref(process);

    std::vector<nlohmann::json> answers;
    if (out) {
        std::istringstream lines(
                std::string(static_cast<const char*>(g_bytes_get_data(out, nullptr)), g_bytes_get_size(out)));
        for (std::string line; std::getline(lines, line);) {
            answers.push_back(nlohmann::json::parse(line));
        }
        g_bytes_unref(out);
    }
    return answers;
}

auto unusedPort() -> uint16_t {
    GSocketListener* listener = g_socket_listener_new();
    const uint16_t port = g_socket_listener_add_any_inet_port(listener, nullptr, nullptr);
    g_socket_listener_close(listener);
    g_object_unref(listener);
    return port;
}

}  // namespace

TEST(McpBridgeTest, answersWhileTheApplicationIsClosed) {
    const auto answers =
            runBridge(unusedPort(), generateToken(),
                      R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}}
{"jsonrpc":"2.0","method":"notifications/initialized"}
{"jsonrpc":"2.0","id":2,"method":"tools/list"}
{"jsonrpc":"2.0","id":3,"method":"ping"}
{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"get_document_info"}}
)");
    ASSERT_EQ(answers.size(), 4U);
    EXPECT_EQ(answers[0]["result"]["protocolVersion"], "2025-06-18");
    EXPECT_EQ(answers[1]["result"]["tools"], buildToolListJson());
    EXPECT_EQ(answers[2]["id"], 3);
    EXPECT_TRUE(answers[2].contains("result"));
    EXPECT_EQ(answers[3]["id"], 4);
    EXPECT_EQ(answers[3]["error"]["code"], -32000);
}

TEST(McpBridgeTest, survivesHostileMessages) {
    const auto answers = runBridge(unusedPort(), generateToken(),
                                   "{\"id\":1,\"x\":1e999}\n{\"x\":1e999}\n" + deeplyNested("{\"id\":2,\"x\":", "}\n") +
                                           deeplyNested("{\"x\":", "}\n") + "{\"x\":\"" + std::string(9 << 20, 'a') +
                                           "\",\"id\":3}\n{\"x\":\"" + std::string(9 << 20, 'a') +
                                           "\"}\nnot json\n{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"ping\"}\n");
    ASSERT_EQ(answers.size(), 5U);
    EXPECT_EQ(answers[0]["id"], 1);
    EXPECT_EQ(answers[0]["error"]["code"], -32700);
    EXPECT_EQ(answers[1]["id"], 2);
    EXPECT_EQ(answers[1]["error"]["code"], -32600);
    EXPECT_EQ(answers[2]["id"], 3);
    EXPECT_EQ(answers[2]["error"]["code"], -32600);
    EXPECT_EQ(answers[3]["id"], nullptr);
    EXPECT_EQ(answers[3]["error"]["code"], -32700);
    EXPECT_EQ(answers[4]["id"], 4);
}

TEST(McpBridgeTest, forwardsToTheApplicationOnly) {
    const std::string token = generateToken();
    const std::string call =
            R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"get_document_info","arguments":{}}})"
            "\n";

    McpServer server([](const std::string& name, const nlohmann::json&) { return ToolCallResult::text("ran " + name); },
                     "1");
    ASSERT_TRUE(server.start(0, token, false)) << server.getLastError();
    const std::string future =
            R"({"jsonrpc":"2.0","id":8,"method":"ping","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2099-01-01"}}})"
            "\n"
            R"({"jsonrpc":"2.0","method":"ping","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2099-01-01"}}})"
            "\n";
    auto answers = runBridge(server.getBoundPort(), token, call + future);
    ASSERT_EQ(answers.size(), 2U);
    EXPECT_EQ(answers[0]["result"]["content"][0]["text"], "ran get_document_info");
    EXPECT_EQ(answers[1]["id"], 8);
    EXPECT_EQ(answers[1]["error"]["code"], -32600);

    // Something else on the port
    std::string received;
    {
        FakeServer thief([&](GSocketConnection* c) {
            received = readSome(c);
            const std::string answer = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";
            g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(c)), answer.data(), answer.size(),
                                      nullptr, nullptr, nullptr);
            received += readSome(c);
        });
        answers = runBridge(thief.port, token, call);
    }
    ASSERT_EQ(answers.size(), 1U);
    EXPECT_EQ(answers[0]["id"], 1);
    EXPECT_EQ(answers[0]["error"]["code"], -32001);
    EXPECT_FALSE(received.empty());
    EXPECT_EQ(received.find(token), std::string::npos);
    EXPECT_EQ(received.find("get_document_info"), std::string::npos);
}
#endif
