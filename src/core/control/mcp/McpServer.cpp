#include "McpServer.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <exception>
#include <future>
#include <list>
#include <mutex>
#include <unordered_map>
#include <utility>

#include "control/Control.h"
#include "control/mcp/McpHttp.h"
#include "control/mcp/McpProof.h"
#include "control/mcp/McpToken.h"
#include "control/mcp/McpTools.h"
#include "control/settings/Settings.h"

#include "config.h"

namespace xoj::mcp {

namespace {

constexpr auto CLIENT_ACTIVE_WINDOW = std::chrono::minutes(2);
constexpr size_t MAX_UA_CACHE_ENTRIES = 64;

struct PendingMainCall {
    std::promise<ToolCallResult> promise;
    std::atomic<bool> completed{false};
};

struct ClientConnection {
    /// Ends the reads and writes of this connection
    GCancellable* cancellable = g_cancellable_new();
    bool authorized = false;

    ClientConnection() = default;
    ClientConnection(const ClientConnection&) = delete;
    ClientConnection& operator=(const ClientConnection&) = delete;
    ~ClientConnection() { g_object_unref(cancellable); }
};

// Reads up to the end of the headers and parses them within an overall deadline. The body is read separately, after
// the request has passed the Host, Origin and token checks, so an unauthenticated client can't make the server
// allocate or wait for a body of up to MAX_HTTP_BODY_BYTES. On entry, raw contains bytes that were already received.
auto readHttpHeaders(GSocketConnection* connection, GCancellable* cancellable, Deadline deadline, std::string& raw,
                     HttpHeaderParseResult& outParsed, HttpResponse& outError) -> bool {
    char chunk[4096];
    while (raw.find("\r\n\r\n") == std::string::npos) {
        if (raw.size() > MAX_HTTP_HEADER_BYTES) {
            outError = makeJsonErrorResponse(431, "Request Header Fields Too Large",
                                             "Request headers exceed 16 KiB limit");
            return false;
        }
        const gssize n = readUntilDeadline(connection, chunk, sizeof(chunk), deadline, cancellable);
        if (n <= 0) {
            return false;
        }
        raw.append(chunk, static_cast<size_t>(n));
    }

    outParsed = parseHttpHeaders(raw);
    if (!outParsed.ok) {
        outError = makeJsonErrorResponse(outParsed.errorStatus, "", outParsed.errorMessage);
        return false;
    }
    return true;
}

// Reads the body announced by Content-Length, starting with the bytes that arrived together with the headers.
auto readHttpBody(GSocketConnection* connection, GCancellable* cancellable, const std::string& raw,
                  const HttpHeaderParseResult& parsed, HttpRequest& request) -> bool {
    const Deadline deadline = std::chrono::steady_clock::now() + std::chrono::seconds(HTTP_BODY_TIMEOUT_SECONDS);
    char chunk[4096];
    request.body = raw.substr(parsed.headerEndOffset, parsed.contentLength);
    request.body.reserve(parsed.contentLength);

    while (request.body.size() < parsed.contentLength) {
        const size_t want = std::min(parsed.contentLength - request.body.size(), sizeof(chunk));
        const gssize n = readUntilDeadline(connection, chunk, want, deadline, cancellable);
        if (n <= 0) {
            return false;
        }
        request.body.append(chunk, static_cast<size_t>(n));
    }
    return true;
}

void writeHttpResponseToStream(GOutputStream* out, GCancellable* cancellable, const HttpResponse& resp) {
    std::string wire = serializeHttpResponse(resp);
    gsize written = 0;
    GError* err = nullptr;
    g_output_stream_write_all(out, wire.data(), wire.size(), &written, cancellable, &err);
    if (err) {
        g_error_free(err);
    }
    g_output_stream_flush(out, cancellable, nullptr);
}

}  // namespace

struct McpServer::SharedState {
    Control* control = nullptr;
    ToolCallHandler directToolHandler;
    std::string serverVersion;

    mutable std::mutex mutex;
    std::string token;
    bool allowEdits = false;
    bool running = false;
    uint16_t boundPort = 0;
    std::string lastError;
    bool bindAddressInUse = false;

    // Connected client tracking (pruned to last 2 minutes)
    std::unordered_map<std::string, ConnectedClient> clients;
    std::unordered_map<std::string, std::string> uaToClientName;

    // Shutdown / cancellation coordination
    std::atomic<bool> stopped{false};
    std::mutex pendingMutex;
    std::vector<std::shared_ptr<PendingMainCall>> pendingCalls;

    /// Open connections, the oldest first
    std::mutex connectionsMutex;
    std::list<std::shared_ptr<ClientConnection>> connections;

    /// Register a new connection. If too many have not shown the token yet, closes the oldest of them, so that silent
    /// clients can't keep the others out. Returns nullptr when the server is stopping.
    auto admitConnection() -> std::shared_ptr<ClientConnection> {
        std::lock_guard lock(connectionsMutex);
        if (stopped.load()) {
            return nullptr;
        }
        const auto isUnauthorized = [](const auto& c) { return !c->authorized; };
        if (std::count_if(connections.begin(), connections.end(), isUnauthorized) >=
            static_cast<std::ptrdiff_t>(MAX_UNAUTHORIZED_CONNECTIONS)) {
            auto oldest = std::find_if(connections.begin(), connections.end(), isUnauthorized);
            g_cancellable_cancel((*oldest)->cancellable);
            connections.erase(oldest);
        }
        return connections.emplace_back(std::make_shared<ClientConnection>());
    }

    /// Returns false if too many requests are running
    auto authorizeConnection(ClientConnection& connection) -> bool {
        std::lock_guard lock(connectionsMutex);
        if (std::count_if(connections.begin(), connections.end(), [](const auto& c) { return c->authorized; }) >=
            static_cast<std::ptrdiff_t>(MAX_AUTHORIZED_CONNECTIONS)) {
            return false;
        }
        connection.authorized = true;
        return true;
    }

    void releaseConnection(const std::shared_ptr<ClientConnection>& connection) {
        std::lock_guard lock(connectionsMutex);
        connections.remove(connection);
    }

    void cancelAllConnections() {
        std::lock_guard lock(connectionsMutex);
        for (const auto& c: connections) {
            g_cancellable_cancel(c->cancellable);
        }
    }

    auto currentToken() const -> std::string {
        std::lock_guard lock(mutex);
        return token;
    }

    void recordClientActivity(const std::optional<std::string>& initClientName,
                              const std::optional<std::string_view>& userAgent) {
        const auto now = std::chrono::steady_clock::now();
        std::lock_guard lock(mutex);

        // Prune expired entries first
        for (auto it = clients.begin(); it != clients.end();) {
            if (now - it->second.lastSeen > CLIENT_ACTIVE_WINDOW) {
                it = clients.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = uaToClientName.begin(); it != uaToClientName.end();) {
            if (!clients.contains(it->second)) {
                it = uaToClientName.erase(it);
            } else {
                ++it;
            }
        }

        std::string ua = userAgent.has_value() ? std::string(*userAgent) : std::string();
        std::string displayName;
        if (initClientName.has_value() && !initClientName->empty()) {
            displayName = *initClientName;
            if (!ua.empty()) {
                if (!uaToClientName.contains(ua) && uaToClientName.size() >= MAX_UA_CACHE_ENTRIES) {
                    uaToClientName.erase(uaToClientName.begin());
                }
                uaToClientName[ua] = displayName;
            }
        } else if (!ua.empty()) {
            auto mapped = uaToClientName.find(ua);
            displayName = (mapped != uaToClientName.end()) ? mapped->second : ua;
        } else {
            displayName = "MCP client";
        }

        clients[displayName] = ConnectedClient{displayName, now};
    }

    void cancelAllPendingMainCalls() {
        std::vector<std::shared_ptr<PendingMainCall>> toCancel;
        {
            std::lock_guard lock(pendingMutex);
            toCancel.swap(pendingCalls);
        }
        for (auto& call: toCancel) {
            if (!call->completed.exchange(true)) {
                call->promise.set_value(ToolCallResult::text("MCP server is stopping", true));
            }
        }
    }
};

McpServer::McpServer(Control* control): state(std::make_shared<SharedState>()) {
    state->control = control;
    state->serverVersion = PROJECT_VERSION;
}

McpServer::McpServer(ToolCallHandler directToolHandler, std::string serverVersion):
        state(std::make_shared<SharedState>()) {
    state->directToolHandler = std::move(directToolHandler);
    state->serverVersion = std::move(serverVersion);
}

McpServer::~McpServer() { stop(); }

auto McpServer::start(uint16_t port, const std::string& token, bool allowEdits) -> bool {
    const bool wasInUse = isBindAddressInUse();
    stop();

    auto nextState = std::make_shared<SharedState>();
    nextState->control = state->control;
    nextState->directToolHandler = state->directToolHandler;
    nextState->serverVersion = state->serverVersion;
    nextState->token = token;
    nextState->allowEdits = allowEdits;
    state = nextState;

    // Without a limit: GLib keeps its limit by stopping and starting the service from the worker threads, which can
    // start it again after stop() has closed it, and then it never stops again. admitConnection() has the limit.
    GSocketService* threaded = g_threaded_socket_service_new(-1);
    if (!threaded) {
        std::lock_guard lock(state->mutex);
        state->lastError = "Could not create local socket service.";
        return false;
    }

    GInetAddress* loopback = g_inet_address_new_loopback(G_SOCKET_FAMILY_IPV4);
    GSocketAddress* bindAddr = g_inet_socket_address_new(loopback, port);
    g_object_unref(loopback);

    GSocketAddress* effectiveAddr = nullptr;
    GError* err = nullptr;
    gboolean ok = g_socket_listener_add_address(G_SOCKET_LISTENER(threaded), bindAddr, G_SOCKET_TYPE_STREAM,
                                                G_SOCKET_PROTOCOL_TCP, nullptr, &effectiveAddr, &err);
    g_object_unref(bindAddr);

    if (!ok) {
        const bool addrInUse = err != nullptr && g_error_matches(err, G_IO_ERROR, G_IO_ERROR_ADDRESS_IN_USE);
        std::string msg = "Could not listen on port " + std::to_string(port) + ". Another program may be using it.";
        if (err) {
            // The port is tried again every few seconds while another window has it
            if (!wasInUse) {
                g_warning("MCP server failed to bind 127.0.0.1:%u: %s", static_cast<unsigned>(port), err->message);
            }
            g_error_free(err);
        }
        g_socket_listener_close(G_SOCKET_LISTENER(threaded));
        g_object_unref(threaded);
        std::lock_guard lock(state->mutex);
        state->lastError = std::move(msg);
        state->bindAddressInUse = addrInUse;
        return false;
    }

    uint16_t actualPort = port;
    if (effectiveAddr && G_IS_INET_SOCKET_ADDRESS(effectiveAddr)) {
        actualPort = g_inet_socket_address_get_port(G_INET_SOCKET_ADDRESS(effectiveAddr));
    }
    if (effectiveAddr) {
        g_object_unref(effectiveAddr);
    }

    // Hold a shared_ptr copy for the signal handler, released via destroy notify when the service is disposed.
    auto* statePtr = new std::shared_ptr<SharedState>(state);
    g_signal_connect_data(
            threaded, "run", G_CALLBACK(&McpServer::onIncomingConnection), statePtr,
            +[](gpointer data, GClosure*) { delete static_cast<std::shared_ptr<SharedState>*>(data); },
            static_cast<GConnectFlags>(0));

    service = threaded;
    {
        std::lock_guard lock(state->mutex);
        state->running = true;
        state->boundPort = actualPort;
        state->lastError.clear();
        state->bindAddressInUse = false;
    }

    g_socket_service_start(service);
    return true;
}

void McpServer::stop() {
    if (state) {
        state->stopped.store(true);
        state->cancelAllConnections();
        state->cancelAllPendingMainCalls();
        std::lock_guard lock(state->mutex);
        state->running = false;
        state->boundPort = 0;
        state->bindAddressInUse = false;
        state->clients.clear();
        state->uaToClientName.clear();
    }

    if (service) {
        g_socket_service_stop(service);
        g_socket_listener_close(G_SOCKET_LISTENER(service));
        g_object_unref(service);
        service = nullptr;
    }
}

void McpServer::updateRuntimeConfig(const std::string& token, bool allowEdits) {
    std::lock_guard lock(state->mutex);
    state->token = token;
    state->allowEdits = allowEdits;
}

void McpServer::applySettings(Settings& settings) {
    if (!settings.isMcpEnabled()) {
        stop();
        std::lock_guard lock(state->mutex);
        state->lastError.clear();
        state->bindAddressInUse = false;
        return;
    }

    const std::string& token = settings.ensureMcpToken();
    const uint16_t desiredPort = static_cast<uint16_t>(settings.getMcpPort());
    const bool allowEdits = settings.isMcpAllowEdits();

    if (isRunning() && getBoundPort() == desiredPort) {
        updateRuntimeConfig(token, allowEdits);
        return;
    }

    start(desiredPort, token, allowEdits);
}

auto McpServer::isRunning() const -> bool {
    std::lock_guard lock(state->mutex);
    return state->running;
}

auto McpServer::getBoundPort() const -> uint16_t {
    std::lock_guard lock(state->mutex);
    return state->boundPort;
}

auto McpServer::getLastError() const -> std::string {
    std::lock_guard lock(state->mutex);
    return state->lastError;
}

auto McpServer::isBindAddressInUse() const -> bool {
    std::lock_guard lock(state->mutex);
    return state->bindAddressInUse;
}

auto McpServer::getRecentClients() const -> std::vector<ConnectedClient> {
    const auto now = std::chrono::steady_clock::now();
    std::vector<ConnectedClient> active;
    std::lock_guard lock(state->mutex);
    for (const auto& [key, entry]: state->clients) {
        if (now - entry.lastSeen <= CLIENT_ACTIVE_WINDOW) {
            active.push_back(entry);
        }
    }
    std::sort(active.begin(), active.end(),
              [](const ConnectedClient& a, const ConnectedClient& b) { return a.lastSeen > b.lastSeen; });
    return active;
}

gboolean McpServer::onIncomingConnection(GThreadedSocketService*, GSocketConnection* connection, GObject*,
                                         gpointer userData) {
    auto stateCopy = *static_cast<std::shared_ptr<SharedState>*>(userData);
    handleConnection(stateCopy, connection);
    return TRUE;
}

void McpServer::handleConnection(const std::shared_ptr<SharedState>& state, GSocketConnection* connection) {
    if (!state || state->stopped.load()) {
        return;
    }

    const auto client = state->admitConnection();
    if (!client) {
        return;
    }
    handleRequest(state, connection, client->cancellable, [&] { return state->authorizeConnection(*client); });
    state->releaseConnection(client);
}

void McpServer::handleRequest(const std::shared_ptr<SharedState>& state, GSocketConnection* connection,
                              GCancellable* cancellable, const std::function<bool()>& authorize) {
    const Deadline headerDeadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(HTTP_HEADER_TIMEOUT_SECONDS);
    g_socket_set_timeout(g_socket_connection_get_socket(connection), HTTP_BODY_TIMEOUT_SECONDS);

    GOutputStream* out = g_io_stream_get_output_stream(G_IO_STREAM(connection));

    std::string raw;
    HttpHeaderParseResult parsed;
    HttpResponse parseErr;
    parseErr.status = 0;
    auto readHeaders = [&] {
        if (readHttpHeaders(connection, cancellable, headerDeadline, raw, parsed, parseErr)) {
            return true;
        }
        if (parseErr.status != 0) {
            writeHttpResponseToStream(out, cancellable, parseErr);
        }
        return false;
    };

    if (!readHeaders()) {
        return;
    }

    if (parsed.request.path == IDENTITY_PATH) {
        // The client wants to know who we are before it sends the token. The real request follows on this connection.
        const HttpResponse proof = answerIdentityRequest(connection, parsed.request, state->currentToken());
        writeHttpResponseToStream(out, cancellable, proof);
        if (!proof.keepAlive) {
            return;
        }
        raw.erase(0, parsed.headerEndOffset);
        if (!readHeaders()) {
            return;
        }
    }

    HttpRequest req = std::move(parsed.request);
    if (auto errResp = validateHttpRequest(req, state->currentToken()); errResp.has_value()) {
        writeHttpResponseToStream(out, cancellable, *errResp);
        return;
    }
    if (!authorize()) {
        writeHttpResponseToStream(out, cancellable,
                                  makeJsonErrorResponse(503, "", "Too many requests at the same time. Try again."));
        return;
    }

    if (!readHttpBody(connection, cancellable, raw, parsed, req)) {
        return;
    }

    // The user may have made a new token while the client held back the body
    const std::string token = state->currentToken();
    if (auto errResp = validateHttpRequest(req, token); errResp.has_value()) {
        writeHttpResponseToStream(out, cancellable, *errResp);
        return;
    }

    ToolCallHandler toolHandler = [state, token](const std::string& name,
                                                 const nlohmann::json& arguments) -> ToolCallResult {
        if (state->directToolHandler) {
            return state->directToolHandler(name, arguments);
        }
        if (state->stopped.load() || !state->control) {
            return ToolCallResult::text("MCP server is unavailable", true);
        }

        auto call = std::make_shared<PendingMainCall>();
        auto future = call->promise.get_future();
        {
            std::lock_guard lock(state->pendingMutex);
            if (state->stopped.load()) {
                return ToolCallResult::text("MCP server is stopping", true);
            }
            state->pendingCalls.push_back(call);
        }

        struct InvokeData {
            std::shared_ptr<SharedState> state;
            std::shared_ptr<PendingMainCall> call;
            std::string name;
            nlohmann::json arguments;
            std::string token;
        };

        // Not g_main_context_invoke(): while the application closes, nobody owns the main context, and that function
        // would then run the tool on this thread.
        GSource* source = g_idle_source_new();
        g_source_set_priority(source, G_PRIORITY_DEFAULT);
        g_source_set_callback(
                source,
                +[](gpointer data) -> gboolean {
                    auto* d = static_cast<InvokeData*>(data);
                    ToolCallResult res;
                    // The settings change on this thread, so they can't change any more before the tool runs
                    std::string currentToken;
                    bool allowEdits = false;
                    {
                        std::lock_guard lock(d->state->mutex);
                        currentToken = d->state->token;
                        allowEdits = d->state->allowEdits;
                    }
                    if (d->state->stopped.load() || !d->state->control) {
                        res = ToolCallResult::text("MCP server is stopping", true);
                    } else if (!constantTimeEquals(currentToken, d->token)) {
                        res = ToolCallResult::text("The access token has changed", true);
                    } else {
                        try {
                            res = executeMcpToolOnMainThread(d->state->control, d->name, d->arguments, allowEdits);
                        } catch (const std::exception& e) {
                            g_warning("MCP tool '%s' threw: %s", d->name.c_str(), e.what());
                            res = ToolCallResult::text(std::string("Internal error: ") + e.what(), true);
                        } catch (...) {
                            g_warning("MCP tool '%s' threw an unknown exception", d->name.c_str());
                            res = ToolCallResult::text("Internal error", true);
                        }
                    }
                    if (!d->call->completed.exchange(true)) {
                        d->call->promise.set_value(std::move(res));
                    }
                    {
                        std::lock_guard lock(d->state->pendingMutex);
                        auto& list = d->state->pendingCalls;
                        list.erase(std::remove(list.begin(), list.end(), d->call), list.end());
                    }
                    return G_SOURCE_REMOVE;
                },
                new InvokeData{state, call, name, arguments, token},
                +[](gpointer data) { delete static_cast<InvokeData*>(data); });
        g_source_attach(source, nullptr);
        g_source_unref(source);

        ToolCallResult res = future.get();
        return res.finish ? res.finish() : res;
    };

    McpDispatchOutcome outcome;
    try {
        outcome = dispatchMcpRequest(req, toolHandler, state->serverVersion);
    } catch (const std::exception& e) {
        g_warning("MCP request dispatch threw: %s", e.what());
        nlohmann::json err = {
                {"jsonrpc", "2.0"},
                {"id", findRequestId(req.body).value_or(nullptr)},
                {"error", {{"code", -32603}, {"message", std::string("Internal error: ") + e.what()}}},
        };
        outcome.response.status = 500;
        outcome.response.reason = "Internal Server Error";
        outcome.response.contentType = "application/json";
        outcome.response.body = err.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    } catch (...) {
        g_warning("MCP request dispatch threw an unknown exception");
        nlohmann::json err = {
                {"jsonrpc", "2.0"},
                {"id", findRequestId(req.body).value_or(nullptr)},
                {"error", {{"code", -32603}, {"message", "Internal error"}}},
        };
        outcome.response.status = 500;
        outcome.response.reason = "Internal Server Error";
        outcome.response.contentType = "application/json";
        outcome.response.body = err.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    }
    state->recordClientActivity(outcome.clientName, req.header("user-agent"));

    if (!state->stopped.load()) {
        writeHttpResponseToStream(out, cancellable, outcome.response);
    }
}

}  // namespace xoj::mcp
