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

#include <fstream>
#include <memory>
#include <string>

#include <config-test.h>
#include <glib-object.h>
#include <gtest/gtest.h>

#include "model/Image.h"
#include "model/TexImage.h"

#include "filesystem.h"


TEST(Image, testGetImageApplyOrientation) {
    auto image = Image();

    // Image width is 500px and height 130px - but has exif data saying image should be
    // rotated 90 deg CW to have correct orientation.
    std::ifstream imageFile{fs::path(GET_TESTFILE(u8"images/r90.jpg")), std::ios::binary};
    auto imageData = std::string(std::istreambuf_iterator<char>(imageFile), {});

    GdkPixbufLoader* loader = gdk_pixbuf_loader_new();
    gdk_pixbuf_loader_write(loader, reinterpret_cast<const guchar*>(imageData.c_str()), imageData.length(), nullptr);
    gdk_pixbuf_loader_close(loader, nullptr);

    GdkPixbuf* pixbuf = gdk_pixbuf_loader_get_pixbuf(loader);

    // Image size before  orientation
    auto origImageSize = xoj::util::Size<double>(gdk_pixbuf_get_width(pixbuf), gdk_pixbuf_get_height(pixbuf));
    auto rotatedImageSize = xoj::util::Size<double>(origImageSize.height, origImageSize.width);
    g_object_unref(loader);

    image.setImage(imageData);

    // getImage render the image in a cairo surface
    auto surface = image.getImage();

    // Test image now have the correct size - which is the image has been rotated.
    EXPECT_EQ(image.getNaturalSize(), rotatedImageSize);
    EXPECT_EQ(image.getNaturalSize(), xoj::util::Size<double>(130, 500));
    EXPECT_EQ(xoj::util::Size<double>(cairo_image_surface_get_width(surface), cairo_image_surface_get_height(surface)),
              rotatedImageSize);
}

TEST(Image, testOversizedImageKeepsAspectRatio) {
    // Reproduces FILES-16: an image over 33.5 MP (8000x4500 = 36 MP) must not swap width and height.
    cairo_surface_t* src = cairo_image_surface_create(CAIRO_FORMAT_A8, 8000, 4500);
    ASSERT_EQ(cairo_surface_status(src), CAIRO_STATUS_SUCCESS);

    std::string pngBytes;
    const cairo_write_func_t writeFunc = [](void* closure, const unsigned char* data,
                                            unsigned int length) -> cairo_status_t {
        static_cast<std::string*>(closure)->append(reinterpret_cast<const char*>(data), length);
        return CAIRO_STATUS_SUCCESS;
    };
    ASSERT_EQ(cairo_surface_write_to_png_stream(src, writeFunc, &pngBytes), CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy(src);

    Image img;
    img.setImage(std::move(pngBytes));
    cairo_surface_t* rendered = img.getImage();
    ASSERT_NE(rendered, nullptr);

    const int w = cairo_image_surface_get_width(rendered);
    const int h = cairo_image_surface_get_height(rendered);
    EXPECT_GT(w, h);
    EXPECT_NEAR(static_cast<double>(w) / static_cast<double>(h), 8000.0 / 4500.0, 0.02);
}

TEST(TexImage, testGetNativeSizeDoesNotLeakPopplerDocument) {
    // Reproduces MODEL-19 / FILES-27: getNativeSize() must release the PopplerPage reference.
    std::ifstream pdfFile{fs::path(GET_TESTFILE(u8"cjk/测试.pdf")), std::ios::binary};
    std::string pdfBytes((std::istreambuf_iterator<char>(pdfFile)), {});
    ASSERT_FALSE(pdfBytes.empty());

    gpointer weakDoc = nullptr;
    {
        auto tex = std::make_unique<TexImage>();
        ASSERT_TRUE(tex->loadData(std::move(pdfBytes), nullptr));
        PopplerDocument* pdf = tex->getPdf();
        ASSERT_NE(pdf, nullptr);
        weakDoc = pdf;
        g_object_add_weak_pointer(G_OBJECT(pdf), &weakDoc);

        const auto sz = tex->getNativeSize();
        EXPECT_GT(sz.width, 0.0);
        EXPECT_GT(sz.height, 0.0);
    }
    EXPECT_EQ(weakDoc, nullptr);
}
