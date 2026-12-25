/*
 * MoreXournal
 *
 * Tests of the stream that writes compressed files, and of how numbers are written
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <limits>
#include <random>
#include <string>

#include <glib.h>
#include <gtest/gtest.h>
#include <zlib.h>

#include "util/GzUtil.h"
#include "util/OutputStream.h"
#include "util/PathUtil.h"
#include "util/Util.h"

#include "filesystem.h"

#ifdef __linux__
TEST(GzOutputStream, reportsAFullDisk) {
    if (!fs::exists("/dev/full")) {
        GTEST_SKIP() << "No /dev/full here";
    }
    // Random data: zeros would be compressed to almost nothing
    std::mt19937 gen(1);
    std::string data(1024 * 1024, '\0');
    for (char& c: data) {
        c = static_cast<char>(gen());
    }
    GzOutputStream large("/dev/full");
    large.write(data);
    large.close();
    EXPECT_FALSE(large.getLastError().empty());

    // Small enough to be written only when the file is closed
    GzOutputStream small("/dev/full");
    small.write("content");
    small.close();
    EXPECT_FALSE(small.getLastError().empty());
}
#endif

TEST(GzOutputStream, keepsOrder) {
    // Pieces that are smaller and larger than the buffer
    const auto path = Util::getTmpDirSubfolder() / "output-stream-test.gz";
    std::string expected;
    GzOutputStream out(path);
    for (size_t len: {1U, 100U, 65535U, 65536U, 65537U, 200000U, 3U, 65536U, 7U}) {
        const std::string piece(len, static_cast<char>('a' + expected.size() % 26));
        out.write(piece);
        expected += piece;
    }
    out.close();
    EXPECT_EQ(out.getLastError(), "");

    gzFile in = GzUtil::openPath(path, "rb");
    ASSERT_TRUE(in);
    std::string content(expected.size() + 1, '\0');
    content.resize(static_cast<size_t>(gzread(in, content.data(), static_cast<unsigned int>(content.size()))));
    gzclose(in);
    fs::remove(path);
    EXPECT_TRUE(content == expected);
}

namespace {
class StringStream: public OutputStream {
public:
    using OutputStream::write;
    void write(const char* data, size_t len) override { str.append(data, len); }
    void close() override {}
    std::string str;
};

void expectSameAsPrintf(double value) {
    char expected[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_formatd(expected, G_ASCII_DTOSTR_BUF_SIZE, Util::PRECISION_FORMAT_STRING, value);
    StringStream out;
    Util::writeDouble(&out, value);
    ASSERT_EQ(out.str, expected);
}
}  // namespace

TEST(UtilWriteDouble, sameAsPrintf) {
    using Limits = std::numeric_limits<double>;
    for (double v: {0.,
                    1.,
                    0.1,
                    1. / 3,
                    0.5,
                    2.5,
                    1.41,
                    612.,
                    841.88976,
                    100.,
                    99999999.,
                    99999999.5,
                    999999995.,
                    1e8,
                    123456789.,
                    12345678.5,
                    1234567.85,
                    1e-4,
                    1e-5,
                    9.9999999e-5,
                    0.00012345678,
                    1e15,
                    1e100,
                    1e-100,
                    0.000099999999951,
                    4.35,
                    1.0000000050000001,
                    Limits::max(),
                    Limits::min(),
                    Limits::denorm_min(),
                    Limits::epsilon(),
                    Limits::infinity()}) {
        expectSameAsPrintf(v);
        expectSameAsPrintf(-v);
    }

    std::mt19937_64 gen(42);
    std::uniform_real_distribution<double> coordinates(-2000, 2000);
    std::uniform_real_distribution<double> exponents(-20, 20);
    for (int i = 0; i < 100'000; ++i) {
        const double v = coordinates(gen);
        expectSameAsPrintf(v);
        // Halves are where the rounding could differ
        expectSameAsPrintf(std::round(v * 1e5) / 1e5 + 0.5e-5);
        expectSameAsPrintf(v * std::pow(10., exponents(gen)));
    }
}
