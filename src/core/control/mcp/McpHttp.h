/*
 * MoreXournal
 *
 * Minimal HTTP/1.1 request parser, security checks and response serializer for the MCP server
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <chrono>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include <gio/gio.h>

namespace xoj::mcp {

constexpr size_t MAX_HTTP_HEADER_BYTES = 16 * 1024;
constexpr size_t MAX_HTTP_BODY_BYTES = 8 * 1024 * 1024;
/// For all the headers of a connection. Local clients send them at once.
constexpr unsigned int HTTP_HEADER_TIMEOUT_SECONDS = 5;
/// For the whole body, and for each write of the answer
constexpr unsigned int HTTP_BODY_TIMEOUT_SECONDS = 30;
/// Connections that have not shown the token yet. One more closes the oldest of them.
constexpr size_t MAX_UNAUTHORIZED_CONNECTIONS = 8;
/// Requests with the token at the same time. More than an assistant makes in parallel, as they wait for each other.
constexpr size_t MAX_AUTHORIZED_CONNECTIONS = 32;

struct HttpRequest {
    std::string method;
    std::string target;
    std::string path;
    std::string httpVersion;
    /// Lowercase header name -> value
    std::map<std::string, std::string> headers;
    std::string body;

    auto header(std::string_view lowerName) const -> std::optional<std::string_view>;
};

struct HttpResponse {
    int status = 200;
    std::string reason = "OK";
    std::string contentType;
    std::string body;
    std::map<std::string, std::string> extraHeaders;
    /// Announce that the client can send another request on the same connection
    bool keepAlive = false;
};

struct HttpHeaderParseResult {
    bool ok = false;
    int errorStatus = 400;
    std::string errorMessage;
    HttpRequest request;
    size_t contentLength = 0;
    size_t headerEndOffset = 0;
};

/// Convert an ASCII string to lowercase.
auto toLowerAscii(std::string_view s) -> std::string;

/// Parse the HTTP/1.1 request line and headers from raw bytes up to "\r\n\r\n".
/// Enforces MAX_HTTP_HEADER_BYTES, MAX_HTTP_BODY_BYTES, Content-Length on POST, and rejects chunked transfer encoding.
auto parseHttpHeaders(std::string_view rawHeaders) -> HttpHeaderParseResult;

/// Validate the Host header value (must be 127.0.0.1, localhost, or [::1], with optional valid port).
auto isAllowedHost(std::string_view host) -> bool;

/// Validate the Origin header value (must be http://127.0.0.1[:port], http://localhost[:port], or http://[::1][:port]).
auto isAllowedOrigin(std::string_view origin) -> bool;

/// Validate the Authorization header ("Bearer <token>") using constant-time comparison.
auto isAuthorizedBearer(std::string_view authHeader, std::string_view expectedToken) -> bool;

/// Run the Host and Origin checks, which keep web pages out. Returns std::nullopt if the request passes.
auto validateLocalCaller(const HttpRequest& req) -> std::optional<HttpResponse>;

/// Run Host, Origin, Authorization, path, and method checks on a parsed request.
/// Returns std::nullopt if the request is allowed to proceed to JSON-RPC handling, or an error HttpResponse otherwise.
auto validateHttpRequest(const HttpRequest& req, std::string_view expectedToken) -> std::optional<HttpResponse>;

/// Serialize an HttpResponse into HTTP/1.1 wire bytes.
auto serializeHttpResponse(const HttpResponse& resp) -> std::string;

/// Helper to build a JSON error HTTP response.
auto makeJsonErrorResponse(int status, std::string_view reason, std::string_view message,
                           std::map<std::string, std::string> extraHeaders = {}) -> HttpResponse;

using Deadline = std::chrono::steady_clock::time_point;

/// Read what is available, waiting for it until the deadline. Returns 0 at the end of the stream, -1 on errors.
auto readUntilDeadline(GSocketConnection* connection, char* buffer, size_t size, Deadline deadline,
                       GCancellable* cancellable = nullptr) -> gssize;

}  // namespace xoj::mcp
