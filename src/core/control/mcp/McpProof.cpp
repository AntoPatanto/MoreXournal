#include "McpProof.h"

#include <algorithm>
#include <memory>

#include <glib.h>

#include "McpToken.h"

namespace xoj::mcp {

namespace {

// In lower case, as HttpRequest::header() needs them
constexpr std::string_view CHALLENGE_HEADER = "morexournal-challenge";
constexpr std::string_view PROOF_HEADER = "morexournal-proof";

/// Takes the ownership of addr
auto addressToString(GSocketAddress* addr) -> std::string {
    std::string res;
    if (addr && G_IS_INET_SOCKET_ADDRESS(addr)) {
        auto* inet = G_INET_SOCKET_ADDRESS(addr);
        gchar* ip = g_inet_address_to_string(g_inet_socket_address_get_address(inet));
        res = std::string(ip) + ":" + std::to_string(g_inet_socket_address_get_port(inet));
        g_free(ip);
    }
    if (addr) {
        g_object_unref(addr);
    }
    return res;
}

auto localAddress(GSocketConnection* connection) -> std::string {
    return addressToString(g_socket_connection_get_local_address(connection, nullptr));
}

auto remoteAddress(GSocketConnection* connection) -> std::string {
    return addressToString(g_socket_connection_get_remote_address(connection, nullptr));
}

}  // namespace

auto computeServerProof(std::string_view token, std::string_view challenge, std::string_view client,
                        std::string_view server) -> std::string {
    std::string message = "morexournal-mcp-server\n";
    message.append(challenge).append("\n").append(client).append("\n").append(server);
    gchar* hmac =
            g_compute_hmac_for_data(G_CHECKSUM_SHA256, reinterpret_cast<const guchar*>(token.data()), token.size(),
                                    reinterpret_cast<const guchar*>(message.data()), message.size());
    std::string res(hmac);
    g_free(hmac);
    return res;
}

auto answerIdentityRequest(GSocketConnection* connection, const HttpRequest& req, std::string_view token)
        -> HttpResponse {
    if (auto err = validateLocalCaller(req); err.has_value()) {
        return std::move(*err);
    }
    const auto challenge = req.header(CHALLENGE_HEADER);
    const std::string client = remoteAddress(connection);
    const std::string server = localAddress(connection);
    if (req.method != "GET" || !challenge || !isRandomHex(*challenge) || token.empty() || client.empty() ||
        server.empty()) {
        return makeJsonErrorResponse(400, "Bad Request", "Invalid identity request");
    }
    HttpResponse resp;
    resp.keepAlive = true;
    resp.extraHeaders[std::string(PROOF_HEADER)] = computeServerProof(token, *challenge, client, server);
    return resp;
}

auto requestServerProof(GSocketConnection* connection, uint16_t port, std::string_view token,
                        std::chrono::milliseconds timeout, GCancellable* cancellable) -> ServerProof {
    const Deadline deadline = std::chrono::steady_clock::now() + timeout;
    const std::string challenge = generateRandomHex();
    const std::string client = localAddress(connection);
    const std::string server = remoteAddress(connection);
    if (token.empty() || client.empty() || server.empty()) {
        return ServerProof::NO_ANSWER;
    }

    std::string request = "GET " + std::string(IDENTITY_PATH) + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
                          "\r\n" + std::string(CHALLENGE_HEADER) + ": " + challenge + "\r\n\r\n";
    // A few hundred bytes on a new connection fit in the socket's buffer, so this doesn't wait for the other end
    if (!g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(connection)), request.data(),
                                   request.size(), nullptr, cancellable, nullptr)) {
        return ServerProof::NO_ANSWER;
    }

    std::string answer;
    size_t end = std::string::npos;
    while ((end = answer.find("\r\n\r\n")) == std::string::npos) {
        if (answer.size() > MAX_HTTP_HEADER_BYTES) {
            return ServerProof::WRONG;
        }
        char buffer[1024];
        const gssize n = readUntilDeadline(connection, buffer, sizeof(buffer), deadline, cancellable);
        if (n <= 0) {
            return ServerProof::NO_ANSWER;
        }
        answer.append(buffer, static_cast<size_t>(n));
    }

    const std::string headers = toLowerAscii(std::string_view(answer).substr(0, end + 2));
    const std::string prefix = "\r\n" + std::string(PROOF_HEADER) + ": ";
    const size_t start = headers.find(prefix);
    // The answer has no body. Anything after the headers would be taken for the answer to the real request.
    if (start == std::string::npos || end + 4 != answer.size()) {
        return ServerProof::WRONG;
    }
    const size_t valueStart = start + prefix.size();
    const std::string_view proof =
            std::string_view(headers).substr(valueStart, headers.find("\r\n", valueStart) - valueStart);
    return constantTimeEquals(proof, computeServerProof(token, challenge, client, server)) ? ServerProof::PROVEN :
                                                                                             ServerProof::WRONG;
}

auto probeMoreXournalOnPort(uint16_t port, std::string_view token, GCancellable* cancellable) -> ServerProof {
    GSocketClient* client = g_socket_client_new();
    g_socket_client_set_enable_proxy(client, FALSE);
    g_socket_client_set_timeout(client, 1);
    GSocketConnection* connection = g_socket_client_connect_to_host(client, "127.0.0.1", port, cancellable, nullptr);
    g_object_unref(client);
    if (!connection) {
        return ServerProof::NO_ANSWER;
    }
    const auto proof = requestServerProof(connection, port, token, std::chrono::milliseconds(1000), cancellable);
    g_object_unref(connection);
    return proof;
}

}  // namespace xoj::mcp
