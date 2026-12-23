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

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <thread>
#include <unordered_set>
#include <vector>

#include <cairo.h>
#include <config-test.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "control/PdfCache.h"
#include "pdf/base/XojPdfDocument.h"

#include "filesystem.h"

namespace {

auto renderPageToBytes(PdfCache& cache, size_t pageNo, double zoom, double pageWidth, double pageHeight)
        -> std::vector<uint8_t> {
    const int width = static_cast<int>(std::ceil(pageWidth * zoom));
    const int height = static_cast<int>(std::ceil(pageHeight * zoom));

    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cairo_t* cr = cairo_create(surface);
    cairo_scale(cr, zoom, zoom);

    cache.render(cr, pageNo, zoom, pageWidth, pageHeight);
    cairo_surface_flush(surface);

    const int stride = cairo_image_surface_get_stride(surface);
    const unsigned char* data = cairo_image_surface_get_data(surface);
    std::vector<uint8_t> bytes(static_cast<size_t>(stride) * static_cast<size_t>(height));
    std::memcpy(bytes.data(), data, bytes.size());

    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    return bytes;
}

class PdfCacheTest: public ::testing::Test {
protected:
    void SetUp() override {
        GError* error = nullptr;
        const fs::path pdfPath = GET_TESTFILE(u8"packaged_xopp/pdfBackground/old.xopp.bg.pdf");
        const bool loaded = doc.load(pdfPath, "", &error);
        if (error != nullptr) {
            const std::string msg = error->message ? error->message : "unknown error";
            g_error_free(error);
            FAIL() << "Failed to load test PDF: " << msg;
        }
        ASSERT_TRUE(loaded);
        ASSERT_GT(doc.getPageCount(), 0U);

        auto page = doc.getPage(0);
        ASSERT_NE(page, nullptr);
        pageWidth = page->getWidth();
        pageHeight = page->getHeight();
        ASSERT_GT(pageWidth, 0.0);
        ASSERT_GT(pageHeight, 0.0);
    }

    XojPdfDocument doc;
    double pageWidth = 0.0;
    double pageHeight = 0.0;
};

}  // namespace

TEST_F(PdfCacheTest, renderDrawsNonBlankPixels) {
    PdfCache cache(doc, nullptr);
    cache.setMaxSize(4);
    cache.setRefreshThreshold(50.0);

    const auto pixels = renderPageToBytes(cache, 0, 1.0, pageWidth, pageHeight);
    ASSERT_FALSE(pixels.empty());

    const bool hasNonZeroByte = std::any_of(pixels.begin(), pixels.end(), [](uint8_t b) { return b != 0; });
    EXPECT_TRUE(hasNonZeroByte);

    // Confirm actual PDF content is drawn rather than only a uniform white fill.
    bool hasNonWhitePixel = false;
    for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
        if (pixels[i] != 0xff || pixels[i + 1] != 0xff || pixels[i + 2] != 0xff || pixels[i + 3] != 0xff) {
            hasNonWhitePixel = true;
            break;
        }
    }
    EXPECT_TRUE(hasNonWhitePixel);
}

TEST_F(PdfCacheTest, renderAfterEvictAllExceptMatchesOriginalPixels) {
    PdfCache cache(doc, nullptr);
    cache.setMaxSize(4);
    cache.setRefreshThreshold(50.0);

    const auto initial = renderPageToBytes(cache, 0, 1.0, pageWidth, pageHeight);

    cache.evictAllExcept({});
    const auto afterFullEvict = renderPageToBytes(cache, 0, 1.0, pageWidth, pageHeight);
    EXPECT_EQ(afterFullEvict, initial);

    cache.evictAllExcept({0});
    const auto afterRetainedEvict = renderPageToBytes(cache, 0, 1.0, pageWidth, pageHeight);
    EXPECT_EQ(afterRetainedEvict, initial);
}

TEST_F(PdfCacheTest, maxSizeZeroStillRenders) {
    PdfCache cached(doc, nullptr);
    cached.setMaxSize(4);
    cached.setRefreshThreshold(50.0);
    const auto expected = renderPageToBytes(cached, 0, 1.0, pageWidth, pageHeight);

    PdfCache uncached(doc, nullptr);
    uncached.setMaxSize(0);
    uncached.setRefreshThreshold(50.0);
    const auto actual = renderPageToBytes(uncached, 0, 1.0, pageWidth, pageHeight);

    EXPECT_EQ(actual, expected);
}

TEST_F(PdfCacheTest, rendersCorrectlyWhileEntriesAreEvictedFromAnotherThread) {
    PdfCache cache(doc, nullptr);
    cache.setMaxSize(4);
    cache.setRefreshThreshold(50.0);
    const auto expected = renderPageToBytes(cache, 0, 1.0, pageWidth, pageHeight);

    std::atomic<bool> done = false;
    std::thread evicter([&]() {
        while (!done) {
            cache.evictAllExcept({});
            cache.setMaxSize(0);
            cache.setMaxSize(4);
        }
    });
    int mismatches = 0;
    for (int i = 0; i < 50; i++) {
        mismatches += renderPageToBytes(cache, 0, 1.0, pageWidth, pageHeight) != expected;
    }
    done = true;
    evicter.join();
    EXPECT_EQ(mismatches, 0);
}
