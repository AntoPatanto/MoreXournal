#include "McpToken.h"

#include <array>
#include <cstdint>
#include <stdexcept>

#if defined(_WIN32)
// clang-format off
#include <windows.h>
#include <bcrypt.h>
// clang-format on
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#include <stdlib.h>  // arc4random_buf
#else
#include <cerrno>

#include <fcntl.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/random.h>
#endif
#endif

namespace xoj::mcp {

namespace {

void fillRandomBytes(uint8_t* buf, size_t len) {
#if defined(_WIN32)
    NTSTATUS status = BCryptGenRandom(nullptr, buf, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (status != 0) {
        throw std::runtime_error("BCryptGenRandom failed");
    }
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
    arc4random_buf(buf, len);
#else
    size_t filled = 0;
#if defined(__linux__)
    while (filled < len) {
        ssize_t n = getrandom(buf + filled, len - filled, 0);
        if (n > 0) {
            filled += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && errno == ENOSYS) {
            break;  // Fall back to /dev/urandom on older kernels
        }
        throw std::runtime_error("getrandom failed");
    }
    if (filled == len) {
        return;
    }
#endif
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        throw std::runtime_error("Failed to open /dev/urandom");
    }
    while (filled < len) {
        ssize_t n = read(fd, buf + filled, len - filled);
        if (n > 0) {
            filled += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            close(fd);
            throw std::runtime_error("Failed to read from /dev/urandom");
        }
    }
    close(fd);
#endif
}

}  // namespace

auto generateRandomHex() -> std::string {
    std::array<uint8_t, TOKEN_RANDOM_BYTES> bytes{};
    fillRandomBytes(bytes.data(), bytes.size());

    static constexpr char HEX[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (uint8_t b: bytes) {
        out.push_back(HEX[(b >> 4U) & 0x0FU]);
        out.push_back(HEX[b & 0x0FU]);
    }
    return out;
}

auto generateToken() -> std::string { return std::string(TOKEN_PREFIX) + generateRandomHex(); }

auto constantTimeEquals(std::string_view a, std::string_view b) -> bool {
    if (a.size() != b.size()) {
        return false;
    }
    volatile uint8_t diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff = static_cast<uint8_t>(diff | (static_cast<uint8_t>(a[i]) ^ static_cast<uint8_t>(b[i])));
    }
    return diff == 0;
}

auto isRandomHex(std::string_view s) -> bool {
    return s.size() == TOKEN_RANDOM_BYTES * 2 && s.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

auto isValidTokenFormat(std::string_view token) -> bool {
    return token.size() == TOKEN_LENGTH && token.substr(0, TOKEN_PREFIX.size()) == TOKEN_PREFIX &&
           isRandomHex(token.substr(TOKEN_PREFIX.size()));
}

auto redactMcpTokenInSettingsXml(std::string_view xml) -> std::string {
    std::string out;
    out.reserve(xml.size());

    auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };

    size_t cursor = 0;
    while (cursor < xml.size()) {
        size_t tagStart = xml.find("<property", cursor);
        if (tagStart == std::string_view::npos) {
            out.append(xml.substr(cursor));
            break;
        }
        if (tagStart + 9 >= xml.size() || !isSpace(xml[tagStart + 9])) {
            out.append(xml.substr(cursor, tagStart + 9 - cursor));
            cursor = tagStart + 9;
            continue;
        }

        // Find end of this XML start/empty tag while respecting quoted attribute values
        size_t pos = tagStart + 9;
        char quote = '\0';
        size_t tagEnd = std::string_view::npos;
        while (pos < xml.size()) {
            char c = xml[pos];
            if (quote != '\0') {
                if (c == quote) {
                    quote = '\0';
                }
            } else if (c == '"' || c == '\'') {
                quote = c;
            } else if (c == '>') {
                tagEnd = pos;
                break;
            }
            ++pos;
        }
        if (tagEnd == std::string_view::npos) {
            out.append(xml.substr(cursor));
            break;
        }

        // Parse attributes inside <property ...>
        bool isMcpToken = false;
        size_t valStart = std::string_view::npos;
        size_t valEnd = std::string_view::npos;

        size_t p = tagStart + 9;
        while (p < tagEnd) {
            while (p < tagEnd && (isSpace(xml[p]) || xml[p] == '/')) {
                ++p;
            }
            size_t attrNameStart = p;
            while (p < tagEnd && !isSpace(xml[p]) && xml[p] != '=' && xml[p] != '/') {
                ++p;
            }
            std::string_view attrName = xml.substr(attrNameStart, p - attrNameStart);
            while (p < tagEnd && isSpace(xml[p])) {
                ++p;
            }
            if (p >= tagEnd || xml[p] != '=') {
                continue;
            }
            ++p;
            while (p < tagEnd && isSpace(xml[p])) {
                ++p;
            }
            if (p >= tagEnd || (xml[p] != '"' && xml[p] != '\'')) {
                continue;
            }
            char q = xml[p++];
            size_t vStart = p;
            while (p < tagEnd && xml[p] != q) {
                ++p;
            }
            size_t vEnd = p;
            if (p < tagEnd) {
                ++p;
            }
            if (attrName == "name" && xml.substr(vStart, vEnd - vStart) == "mcpToken") {
                isMcpToken = true;
            } else if (attrName == "value") {
                valStart = vStart;
                valEnd = vEnd;
            }
        }

        if (isMcpToken && valStart != std::string_view::npos) {
            out.append(xml.substr(cursor, valStart - cursor));
            out.append("REDACTED");
            out.append(xml.substr(valEnd, tagEnd + 1 - valEnd));
        } else {
            out.append(xml.substr(cursor, tagEnd + 1 - cursor));
        }
        cursor = tagEnd + 1;
    }

    return out;
}

}  // namespace xoj::mcp
