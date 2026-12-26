/*
 * MoreXournal
 *
 * Lets a client check that it talks to MoreXournal before it sends the access token
 *
 * The port is fixed and any local program can listen on it while MoreXournal is closed. So the client sends a random
 * challenge first, and the server answers with an HMAC of it, keyed with the token. The HMAC also covers the addresses
 * of both ends of the TCP connection. Without them, a program that listens on the port could keep the connection open
 * until MoreXournal starts, pass the challenge on to it, and get the token for the answer. Two connections never have
 * the same pair of addresses, so an answer made for one is wrong for any other.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

#include <gio/gio.h>

#include "McpHttp.h"

namespace xoj::mcp {

/// A GET on this path with a challenge is answered with the proof. The connection stays open for the real request.
constexpr std::string_view IDENTITY_PATH = "/mcp/identity";

/// The proof for a challenge. Client and server are the addresses of the connection, as "ip:port".
auto computeServerProof(std::string_view token, std::string_view challenge, std::string_view client,
                        std::string_view server) -> std::string;

/// Server side: the answer to a request for IDENTITY_PATH.
auto answerIdentityRequest(GSocketConnection* connection, const HttpRequest& req, std::string_view token)
        -> HttpResponse;

enum class ServerProof {
    PROVEN,     ///< The other end is MoreXournal and knows the same token
    WRONG,      ///< The other end is something else, or its token is another one
    NO_ANSWER,  ///< The connection failed or the time is over
};

/// Client side: ask the other end of a new connection for a proof. The connection can be used for one request after it.
auto requestServerProof(GSocketConnection* connection, uint16_t port, std::string_view token,
                        std::chrono::milliseconds timeout, GCancellable* cancellable = nullptr) -> ServerProof;

/// Probe who listens on the port. Blocks up to a second when nobody answers, unless cancelled.
auto probeMoreXournalOnPort(uint16_t port, std::string_view token, GCancellable* cancellable = nullptr) -> ServerProof;

}  // namespace xoj::mcp
