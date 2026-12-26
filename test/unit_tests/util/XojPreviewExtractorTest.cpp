/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <zlib.h>

#include "util/PathUtil.h"
#include "util/Util.h"
#include "util/XojPreviewExtractor.h"

#include "config-test.h"
#include "filesystem.h"


using namespace std;


TEST(UtilXojPreviewExtractor, testNonExistingFile) {
    XojPreviewExtractor extractor;
    PreviewExtractResult result = extractor.readFile(GET_TESTFILE(u8"THIS FILE DOES NOT EXIST.xoj"));

    EXPECT_EQ(PREVIEW_RESULT_COULD_NOT_OPEN_FILE, result);
}

TEST(UtilXojPreviewExtractor, testHugePngIsRefused) {
    auto extract = [](const string& width, const string& height) {
        const string png = string("\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16) + width + height + string("\x08\x06\0\0\0", 5);
        gchar* base64 = g_base64_encode(reinterpret_cast<const guchar*>(png.data()), png.size());
        string xml = string("<xournal><preview>") + base64 + "</preview>";
        g_free(base64);
        return XojPreviewExtractor{}.readPreview(xml.data(), static_cast<int>(xml.size()));
    };
    const string normal("\0\0\0\x80", 4);
    const string huge("\0\0\x75\x30", 4);  // 30000
    EXPECT_EQ(PREVIEW_RESULT_IMAGE_READ, extract(normal, normal));
    EXPECT_EQ(PREVIEW_RESULT_ERROR_READING_PREVIEW, extract(huge, normal));
    EXPECT_EQ(PREVIEW_RESULT_ERROR_READING_PREVIEW, extract(normal, huge));
}

TEST(UtilXojPreviewExtractor, testExtensionCheck) {
    XojPreviewExtractor extractor;
    PreviewExtractResult result = extractor.readFile(GET_TESTFILE(u8"test.xoi"));

    EXPECT_EQ(PREVIEW_RESULT_BAD_FILE_EXTENSION, result);
}

TEST(UtilXojPreviewExtractor, testLoadGzipped) {
    XojPreviewExtractor extractor;
    PreviewExtractResult result = extractor.readFile(GET_TESTFILE(u8"preview-test.xoj"));

    EXPECT_EQ(PREVIEW_RESULT_IMAGE_READ, result);

    gsize dataLen = 0;
    unsigned char* imageData = extractor.getData(dataLen);
    EXPECT_EQ(string("CppUnitTestString"), string((char*)imageData, (size_t)dataLen));
}

TEST(UtilXojPreviewExtractor, testLoadGzipped2) {
    XojPreviewExtractor extractor;
    PreviewExtractResult result = extractor.readFile(GET_TESTFILE(u8"preview-test2.xoj"));

    EXPECT_EQ(PREVIEW_RESULT_IMAGE_READ, result);

    gsize dataLen = 0;
    extractor.getData(dataLen);
    EXPECT_EQ((std::string::size_type)2856, dataLen);
}

TEST(UtilXojPreviewExtractor, testLoad1Unzipped) {
    XojPreviewExtractor extractor;
    PreviewExtractResult result = extractor.readFile(GET_TESTFILE(u8"preview-test.unzipped.xoj"));

    EXPECT_EQ(PREVIEW_RESULT_IMAGE_READ, result);

    gsize dataLen = 0;
    unsigned char* imageData = extractor.getData(dataLen);
    EXPECT_EQ(string("CppUnitTestString"), string((char*)imageData, (size_t)dataLen));
}

TEST(UtilXojPreviewExtractor, testLoad1Zipped) {
    XojPreviewExtractor extractor;
    PreviewExtractResult result = extractor.readFile(GET_TESTFILE(u8"packaged_xopp/testPreview.xopp"));

    EXPECT_EQ(PREVIEW_RESULT_IMAGE_READ, result);

    gsize dataLen = 0;
    unsigned char* imageData = extractor.getData(dataLen);
    EXPECT_EQ(string("CppUnitTestString \n"), string((char*)imageData, (size_t)dataLen));
}

TEST(UtilXojPreviewExtractor, testLoad2Zipped) {
    XojPreviewExtractor extractor;
    PreviewExtractResult result = extractor.readFile(GET_TESTFILE(u8"packaged_xopp/testPreview2.xopp"));

    EXPECT_EQ(PREVIEW_RESULT_IMAGE_READ, result);

    gsize dataLen = 0;
    extractor.getData(dataLen);
    EXPECT_EQ((std::string::size_type)804, dataLen);
}

TEST(UtilXojPreviewExtractor, testNoPreview) {
    XojPreviewExtractor extractor;
    PreviewExtractResult result = extractor.readFile(GET_TESTFILE(u8"preview-test-no-preview.unzipped.xoj"));

    EXPECT_EQ(PREVIEW_RESULT_NO_PREVIEW, result);
}

TEST(UtilXojPreviewExtractor, testInvalidFile) {
    XojPreviewExtractor extractor;
    PreviewExtractResult result = extractor.readFile(GET_TESTFILE(u8"preview-test-invalid.xoj"));

    EXPECT_EQ(PREVIEW_RESULT_ERROR_READING_PREVIEW, result);
}

namespace {
void appendU16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xffU));
    out.push_back(static_cast<uint8_t>((v >> 8U) & 0xffU));
}

void appendU32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xffU));
    out.push_back(static_cast<uint8_t>((v >> 8U) & 0xffU));
    out.push_back(static_cast<uint8_t>((v >> 16U) & 0xffU));
    out.push_back(static_cast<uint8_t>((v >> 24U) & 0xffU));
}

void appendU64(std::vector<uint8_t>& out, uint64_t v) {
    appendU32(out, static_cast<uint32_t>(v & 0xffffffffULL));
    appendU32(out, static_cast<uint32_t>((v >> 32U) & 0xffffffffULL));
}

std::vector<uint8_t> buildSingleEntryZip(const std::string& entryName, uint16_t method, uint32_t crc,
                                         uint64_t declaredUncompSize, const std::vector<uint8_t>& payload) {
    const bool useZip64 = declaredUncompSize >= 0xffffffffULL || payload.size() >= 0xffffffffULL;
    const uint16_t versionNeeded = useZip64 ? 45 : 20;
    const uint32_t hdrComp = useZip64 ? 0xffffffffU : static_cast<uint32_t>(payload.size());
    const uint32_t hdrUncomp = useZip64 ? 0xffffffffU : static_cast<uint32_t>(declaredUncompSize);

    std::vector<uint8_t> extra;
    if (useZip64) {
        appendU16(extra, 0x0001);
        appendU16(extra, 16);
        appendU64(extra, declaredUncompSize);
        appendU64(extra, payload.size());
    }

    std::vector<uint8_t> zip;
    // Local file header
    appendU32(zip, 0x04034b50U);
    appendU16(zip, versionNeeded);
    appendU16(zip, 0);
    appendU16(zip, method);
    appendU16(zip, 0);
    appendU16(zip, 0);
    appendU32(zip, crc);
    appendU32(zip, hdrComp);
    appendU32(zip, hdrUncomp);
    appendU16(zip, static_cast<uint16_t>(entryName.size()));
    appendU16(zip, static_cast<uint16_t>(extra.size()));
    zip.insert(zip.end(), entryName.begin(), entryName.end());
    zip.insert(zip.end(), extra.begin(), extra.end());
    zip.insert(zip.end(), payload.begin(), payload.end());

    const uint32_t cdOffset = static_cast<uint32_t>(zip.size());
    // Central directory header
    appendU32(zip, 0x02014b50U);
    appendU16(zip, 45);
    appendU16(zip, versionNeeded);
    appendU16(zip, 0);
    appendU16(zip, method);
    appendU16(zip, 0);
    appendU16(zip, 0);
    appendU32(zip, crc);
    appendU32(zip, hdrComp);
    appendU32(zip, hdrUncomp);
    appendU16(zip, static_cast<uint16_t>(entryName.size()));
    appendU16(zip, static_cast<uint16_t>(extra.size()));
    appendU16(zip, 0);
    appendU16(zip, 0);
    appendU16(zip, 0);
    appendU32(zip, 0);
    appendU32(zip, 0);
    zip.insert(zip.end(), entryName.begin(), entryName.end());
    zip.insert(zip.end(), extra.begin(), extra.end());

    const uint32_t cdSize = static_cast<uint32_t>(zip.size()) - cdOffset;
    // End of central directory
    appendU32(zip, 0x06054b50U);
    appendU16(zip, 0);
    appendU16(zip, 0);
    appendU16(zip, 1);
    appendU16(zip, 1);
    appendU32(zip, cdSize);
    appendU32(zip, cdOffset);
    appendU16(zip, 0);
    return zip;
}

struct ScopedTempFile {
    fs::path path;
    ScopedTempFile(const std::string& name, const std::vector<uint8_t>& bytes):
            path(Util::getTmpDirSubfolder() / name) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    ~ScopedTempFile() {
        std::error_code ec;
        fs::remove(path, ec);
    }
};
}  // namespace

TEST(UtilXojPreviewExtractor, testCorruptedDeflateNoDoubleFree) {
    // Corrupted deflate payload triggers zip_fread() == -1; destructor must not double-free.
    const std::vector<uint8_t> badDeflate = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    const auto zipBytes = buildSingleEntryZip("thumbnails/thumbnail.png", 8, 0, 128, badDeflate);
    ScopedTempFile tmp("corrupt_deflate_preview.xopp", zipBytes);

    XojPreviewExtractor extractor;
    EXPECT_EQ(PREVIEW_RESULT_ERROR_READING_PREVIEW, extractor.readFile(tmp.path));
    gsize len = 42;
    EXPECT_EQ(nullptr, extractor.getData(len));
    EXPECT_EQ(0U, len);
}

TEST(UtilXojPreviewExtractor, testTruncatedDeflateDoesNotHang) {
    // Valid stored-deflate block of 10 bytes inside an entry claiming 50000 uncompressed bytes.
    std::vector<uint8_t> payload = {0x01, 0x0a, 0x00, 0xf5, 0xff};
    const std::string content(10, 'A');
    payload.insert(payload.end(), content.begin(), content.end());
    const uint32_t crc = static_cast<uint32_t>(
            crc32(0L, reinterpret_cast<const Bytef*>(content.data()), static_cast<uInt>(content.size())));

    const auto zipBytes = buildSingleEntryZip("thumbnails/thumbnail.png", 8, crc, 50000, payload);
    ScopedTempFile tmp("truncated_deflate_preview.xopp", zipBytes);

    XojPreviewExtractor extractor;
    EXPECT_EQ(PREVIEW_RESULT_ERROR_READING_PREVIEW, extractor.readFile(tmp.path));
    gsize len = 42;
    EXPECT_EQ(nullptr, extractor.getData(len));
    EXPECT_EQ(0U, len);
}

TEST(UtilXojPreviewExtractor, testOversizedZip64ThumbnailRejected) {
    // ZIP64 header claiming a 100 GiB thumbnail must be rejected without aborting in g_malloc.
    const std::vector<uint8_t> payload = {0x03, 0x00};  // empty final deflate block
    const uint64_t hundredGiB = 100ULL * 1024ULL * 1024ULL * 1024ULL;
    const auto zipBytes = buildSingleEntryZip("thumbnails/thumbnail.png", 8, 0, hundredGiB, payload);
    ScopedTempFile tmp("oversized_zip64_preview.xopp", zipBytes);

    XojPreviewExtractor extractor;
    EXPECT_EQ(PREVIEW_RESULT_ERROR_READING_PREVIEW, extractor.readFile(tmp.path));
    gsize len = 42;
    EXPECT_EQ(nullptr, extractor.getData(len));
    EXPECT_EQ(0U, len);
}

TEST(UtilXojPreviewExtractor, testZeroSizeZipThumbnailRejected) {
    const auto zipBytes = buildSingleEntryZip("thumbnails/thumbnail.png", 0, 0, 0, {});
    ScopedTempFile tmp("zero_size_preview.xopp", zipBytes);

    XojPreviewExtractor extractor;
    EXPECT_EQ(PREVIEW_RESULT_ERROR_READING_PREVIEW, extractor.readFile(tmp.path));
}

TEST(UtilXojPreviewExtractor, testMultiChunkZipThumbnailReadsIntact) {
    // Large enough to exercise multi-chunk zip_fread into data + readBytes.
    std::vector<uint8_t> original(128 * 1024);
    for (size_t i = 0; i < original.size(); ++i) {
        original[i] = static_cast<uint8_t>((i * 31U + 7U) & 0xffU);
    }
    const uint32_t crc = static_cast<uint32_t>(
            crc32(0L, reinterpret_cast<const Bytef*>(original.data()), static_cast<uInt>(original.size())));

    z_stream zs{};
    ASSERT_EQ(Z_OK, deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY));
    std::vector<uint8_t> compressed(deflateBound(&zs, static_cast<uLong>(original.size())));
    zs.next_in = original.data();
    zs.avail_in = static_cast<uInt>(original.size());
    zs.next_out = compressed.data();
    zs.avail_out = static_cast<uInt>(compressed.size());
    ASSERT_EQ(Z_STREAM_END, deflate(&zs, Z_FINISH));
    compressed.resize(zs.total_out);
    deflateEnd(&zs);

    const auto zipBytes = buildSingleEntryZip("thumbnails/thumbnail.png", 8, crc, original.size(), compressed);
    ScopedTempFile tmp("multichunk_preview.xopp", zipBytes);

    XojPreviewExtractor extractor;
    ASSERT_EQ(PREVIEW_RESULT_IMAGE_READ, extractor.readFile(tmp.path));
    gsize len = 0;
    unsigned char* out = extractor.getData(len);
    ASSERT_NE(nullptr, out);
    ASSERT_EQ(original.size(), static_cast<size_t>(len));
    EXPECT_EQ(0, std::memcmp(out, original.data(), original.size()));
}
