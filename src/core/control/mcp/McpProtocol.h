/*
 * MoreXournal
 *
 * MCP JSON-RPC 2.0 protocol dispatcher supporting both 2025-11-25 and 2026-07-28 specifications
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "McpHttp.h"

namespace xoj::mcp {

constexpr std::array<std::string_view, 3> SUPPORTED_PROTOCOL_VERSIONS = {"2025-06-18", "2025-11-25", "2026-07-28"};
constexpr std::string_view DEFAULT_INITIALIZE_PROTOCOL_VERSION = "2025-11-25";

/// Nested arrays and objects in a message. Copying JSON values is recursive, so the depth has to be limited.
constexpr size_t MAX_JSON_DEPTH = 64;

struct ToolCallResult {
    bool isError = false;
    nlohmann::json content = nlohmann::json::array();
    /// If set, the slow end of the work that needs neither the document nor GTK. The server calls it on the thread of
    /// the connection and uses its result instead of this one.
    std::function<ToolCallResult()> finish;

    static auto text(std::string message, bool error = false) -> ToolCallResult;
    static auto jsonText(const nlohmann::json& data) -> ToolCallResult;
    static auto pngImage(std::string base64Data) -> ToolCallResult;
};

using ToolCallHandler = std::function<ToolCallResult(const std::string& name, const nlohmann::json& arguments)>;

struct McpDispatchOutcome {
    HttpResponse response;
    /// Populated when initialize provides clientInfo.name
    std::optional<std::string> clientName;
};

/// A JSON-RPC message, or the reason why it can't be read
struct ParsedMessage {
    nlohmann::json value;
    int errorCode = 0;  ///< 0 if value is valid
    std::string errorMessage;
    bool malformed = false;  ///< Not valid JSON, so it is not known whether it is a request or a notification
    /// The id of the request, also if the message can't be read otherwise. Unset for notifications.
    std::optional<nlohmann::json> id;
};

/// Find the id of a JSON-RPC request without parsing the message, for answers to messages that are not parsed.
auto findRequestId(std::string_view message) -> std::optional<nlohmann::json>;

/// Parse a message from a client. Never throws.
auto parseMessage(std::string_view message) -> ParsedMessage;

/// Returns true if the protocol version string is in SUPPORTED_PROTOCOL_VERSIONS.
auto isSupportedProtocolVersion(std::string_view version) -> bool;

/// Returns the JSON array of tool definitions for tools/list.
auto buildToolListJson() -> nlohmann::json;

/// Dispatch a validated POST /mcp HTTP request through JSON-RPC 2.0 / MCP handling.
auto dispatchMcpRequest(const HttpRequest& req, const ToolCallHandler& toolHandler, std::string_view serverVersion)
        -> McpDispatchOutcome;

/// Build the Claude Desktop JSON config snippet, passing the token in env rather than args.
auto buildClaudeDesktopSnippet(std::string_view command, const std::vector<std::string>& prefixArgs, int port,
                               std::string_view token) -> std::string;

}  // namespace xoj::mcp
