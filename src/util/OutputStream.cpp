#include "util/OutputStream.h"

#include <cassert>
#include <cerrno>
#include <cstring>      // for strlen
#include <string_view>  // for string_view
#include <utility>      // for move

#include "util/GzUtil.h"  // for GzUtil
#include "util/i18n.h"    // for FS, _F
#include "util/safe_casts.h"

OutputStream::OutputStream() = default;

OutputStream::~OutputStream() = default;

void OutputStream::write(const char* str) { write(str, std::strlen(str)); }

void OutputStream::write(const std::string_view sv) { write(sv.data(), sv.length()); }

void OutputStream::write(const std::u8string_view sv) { write(char_cast(sv.data()), sv.length()); }

////////////////////////////////////////////////////////
/// GzOutputStream /////////////////////////////////////
////////////////////////////////////////////////////////

/// A document is written in many tiny pieces, and every gzwrite() has a cost: collect them first
static constexpr size_t BUFFER_SIZE = 64 * 1024;

GzOutputStream::GzOutputStream(fs::path file): file(std::move(file)) {
    // Compression level 4 takes half the time of the default level 6, for files that are about 4% bigger
    this->fp = GzUtil::openPath(this->file, "wb4");
    if (this->fp == nullptr) {
        this->error = FS(_F("Error opening file: \"{1}\"") % this->file.u8string());
        this->error = this->error + "\n" + std::strerror(errno);
        return;
    }
    gzbuffer(this->fp, BUFFER_SIZE);
    this->buffer.reserve(BUFFER_SIZE);
}

GzOutputStream::~GzOutputStream() {
    if (this->fp) {
        close();
    }
    this->fp = nullptr;
}

auto GzOutputStream::getLastError() const -> const std::string& { return this->error; }

void GzOutputStream::write(const char* data, size_t len) {
    if (this->buffer.size() + len > BUFFER_SIZE) {
        flush();
    }
    if (len > BUFFER_SIZE) {
        compress(data, len);
    } else {
        this->buffer.append(data, len);
    }
}

void GzOutputStream::flush() {
    if (!this->buffer.empty()) {
        compress(this->buffer.data(), this->buffer.size());
        this->buffer.clear();
    }
}

void GzOutputStream::compress(const char* data, size_t len) {
    xoj_assert(len != 0 && this->fp);
    if (!this->error.empty()) {
        // The file is already incomplete
        return;
    }
    auto written = gzwrite(this->fp, data, strict_cast<unsigned int>(len));
    if (as_unsigned(written) != len) {
        int errnum = 0;
        const char* error = gzerror(this->fp, &errnum);
        this->error = FS(_F("Error writing data to file: \"{1}\"") % this->file.u8string());
        this->error += "\n" + FS(_F("Error code {1}. Message:") % errnum) + "\n";
        if (errnum == Z_ERRNO) {
            // fs error. Fetch the precise message
            this->error += std::strerror(errno);
        } else {
            this->error += error;
        }
    }
}

void GzOutputStream::close() {
    if (!this->fp) {
        return;
    }

    flush();
    auto errnum = gzclose(this->fp);
    this->fp = nullptr;

    if (errnum != Z_OK && this->error.empty()) {
        this->error = FS(_F("Error occurred while closing file: \"{1}\"") % this->file.u8string());
        this->error += "\n" + FS(_F("Error code {1}") % errnum);
        if (errnum == Z_ERRNO) {
            // fs error. Fetch the precise message
            this->error = this->error + "\n" + std::strerror(errno);
        }
    }
}
