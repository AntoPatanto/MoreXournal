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


#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <glib.h>
#include <gtest/gtest.h>

#include "util/PathUtil.h"
#include "util/StringUtils.h"
#include "util/raii/CStringWrapper.h"

#include "filesystem.h"


TEST(UtilPath, testUnsupportedUri) {
    auto a = Util::fromUri("http://localhost/test.txt");
    EXPECT_EQ(true, !a);
    auto b = Util::fromUri("file://invalid");
    EXPECT_EQ(true, !b);
}

TEST(UtilPath, testPathFromUri) {
    auto b = Util::fromUri("file:///tmp/test.txt");
    EXPECT_EQ(false, !b);
    EXPECT_EQ(G_DIR_SEPARATOR_S + std::string("tmp") + G_DIR_SEPARATOR_S + std::string("test.txt"), b->string());
}

TEST(UtilPath, testPathIsChildOf) {
    EXPECT_TRUE(Util::isChildOrEquivalent("C:/Users/Subdir", "C:/Users"));
    EXPECT_TRUE(Util::isChildOrEquivalent("C:/Users/Subdir", "C:/Users/"));
    EXPECT_TRUE(Util::isChildOrEquivalent("C:/Users/Subdir/", "C:/Users/"));
    EXPECT_TRUE(Util::isChildOrEquivalent("C:/Users/Subdir/", "C:/Users"));
    EXPECT_TRUE(Util::isChildOrEquivalent("C:/Users/Subdir/", "C:/Users/Subdir/"));
    EXPECT_TRUE(Util::isChildOrEquivalent("D:/Users/Subdir", "D:/Users"));
    EXPECT_TRUE(!Util::isChildOrEquivalent("D:/Users/Subdir", "D:/users"));

    EXPECT_TRUE(!Util::isChildOrEquivalent("C:/A/B", "C:/B/A"));
    EXPECT_TRUE(!Util::isChildOrEquivalent("C:/B/A", "C:/A/B"));

    EXPECT_TRUE(!Util::isChildOrEquivalent("D:/Users/Subdir", "C:/Users"));
    EXPECT_TRUE(!Util::isChildOrEquivalent("D:/Users/Subdir", "C:/Users"));

    // Todo add a symlink test
}

TEST(UtilPath, testClearExtensions) {
    // These tests use the preferred separator (i.e. "\\" on Windows and "/" on POSIX)
    auto a = fs::path("C:") / "test" / "abc" / "xyz.txt";
    fs::path old_path(a);
    Util::clearExtensions(a);
    EXPECT_EQ(old_path.string(), a.string());

    a = fs::path("C:") / "test" / "abc" / "xyz";
    old_path = a;
    a += ".xopp";
    Util::clearExtensions(a);
    EXPECT_EQ(old_path.string(), a.string());


    // The following tests use the generic separator which works on all systems
    auto b = fs::path("/test/asdf.TXT");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.TXT"), b.string());
    Util::clearExtensions(b, ".txt");
    EXPECT_EQ(std::string("/test/asdf"), b.string());

    b = fs::path("/test/asdf.asdf/asdf");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.asdf/asdf"), b.string());

    b = fs::path("/test/asdf.PDF");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.PDF"), b.string());
    Util::clearExtensions(b, ".pdf");
    EXPECT_EQ(std::string("/test/asdf"), b.string());

    b = fs::path("/test/asdf.PDF.xoj");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.PDF"), b.string());

    b = fs::path("/test/asdf.PDF.xoj");
    Util::clearExtensions(b, ".Pdf");
    EXPECT_EQ(std::string("/test/asdf"), b.string());

    b = fs::path("/test/asdf.pdf.pdf");
    Util::clearExtensions(b, ".pdf");
    EXPECT_EQ(std::string("/test/asdf.pdf"), b.string());

    b = fs::path("/test/asdf.xopp.xopp");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.xopp"), b.string());

    b = fs::path("/test/asdf.PDF.xopp");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.PDF"), b.string());

    b = fs::path("/test/asdf.SVG.xopp");
    Util::clearExtensions(b, ".svg");
    EXPECT_EQ(std::string("/test/asdf"), b.string());

    b = fs::path("/test/asdf.xoj");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf"), b.string());

    b = fs::path("/test/asdf.xopp");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf"), b.string());

    b = fs::path("/test/asdf.pdf");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.pdf"), b.string());
}

TEST(UtilPath, normalizeAssetPath) {
    auto p = fs::path();

#ifdef _WIN32
    // Test \\ to / conversion + not relative

    // Test, if the implementation of std::filesystem::proximate and std::filesystem::relative resolves "/" and "\\" to
    // the same path
    EXPECT_EQ(std::filesystem::proximate("D:/home/freddy", "C:/home"),
              std::filesystem::proximate("D:\\home\\freddy", "C:\\home"));
    EXPECT_EQ(std::filesystem::relative("D:/home/freddy", "C:/home"),
              std::filesystem::relative("D:\\home\\freddy", "C:\\home"));

    p = Util::normalizeAssetPath("C:\\dir\\file.txt", "D:", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"C:/dir/file.txt"), p.u8string());
    p = Util::normalizeAssetPath("C:\\dir\\file.txt", "D:\\base", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"C:/dir/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("C:/dir/file.txt", "D:", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"C:/dir/file.txt"), p.u8string());
    p = Util::normalizeAssetPath("C:/dir/file.txt", "D:/base", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"C:/dir/file.txt"), p.u8string());

    // Test \\ to / conversion + relative
    p = Util::normalizeAssetPath("C:\\dir\\file.txt", "C:\\dir", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"file.txt"), p.u8string());
    p = Util::normalizeAssetPath("C:\\dir\\file.txt", "C:\\base", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"../dir/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("C:\\dir\\..\\dir2\\.\\dir3\\..\\file.txt", "C:\\base",
                                 Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"../dir2/file.txt"), p.u8string());
    p = Util::normalizeAssetPath("C:\\dir\\..\\dir2\\.\\dir3\\..\\file.txt", "C:\\base",
                                 Util::PathStorageMode::AS_ABSOLUTE_PATH);
    EXPECT_EQ(std::u8string_view(u8"C:/dir2/file.txt"), p.u8string());

    auto current = fs::current_path();
    auto gen = fs::weakly_canonical((current / "..\\dir\\file.txt")).generic_u8string();
    // relative asset path
    p = Util::normalizeAssetPath("..\\dir\\file.txt", "H:", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(gen, p.u8string());

    p = Util::normalizeAssetPath(".\\file.txt", fs::current_path(), Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"file.txt"), p.u8string());
#else
    p = Util::normalizeAssetPath("/dir/file.txt", "/", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"dir/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("/dir/file.txt", "/base", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"../dir/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("/dir/../dir2/./dir3/../file.txt", "/base", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"../dir2/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("../../dir/../dir2/./dir3/../file.txt", {}, Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"../../dir2/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("/dir/../dir2/./dir3/../file.txt", "/base", Util::PathStorageMode::AS_ABSOLUTE_PATH);
    EXPECT_EQ(std::u8string_view(u8"/dir2/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("dir/file.txt", "dir/..", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"dir/file.txt"), p.u8string());

    // do not return empty if asset_path is relative
    p = Util::normalizeAssetPath("../dir/file.txt", "/", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_TRUE(!p.empty());

    p = Util::normalizeAssetPath("../dir/file.txt", "/base", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_TRUE(!p.empty());

    // symlinks are not resolved
    if (!fs::exists("xournalpp-test-symlink")) {
        fs::create_directory_symlink("../dir", "xournalpp-test-symlink");
        p = Util::normalizeAssetPath("xournalpp-test-symlink/file.txt", "base",
                                     Util::PathStorageMode::AS_RELATIVE_PATH);
        EXPECT_EQ(std::u8string_view(u8"../xournalpp-test-symlink/file.txt"), p.u8string());
        fs::remove("xournalpp-test-symlink");
    } else {
        FAIL() << "File named \"xournalpp-test-symlink\" already exists";
    }

#endif
}

TEST(UtilPath, pathGFilenameConvertion) {
    auto test = [](const char8_t* str) {
        fs::path p = fs::path(str);
        auto gf = xoj::util::OwnedCString::assumeOwnership(
                g_filename_from_utf8(char_cast(str), -1, nullptr, nullptr, nullptr));

        EXPECT_EQ(p.u8string(), str);
        EXPECT_STREQ(Util::toGFilename(p).c_str(), gf.get());
        EXPECT_EQ(p, Util::fromGFilename(gf.get()));

        xoj::util::GObjectSPtr<GFile> gfile(g_file_new_for_path(gf.get()), xoj::util::adopt);
        EXPECT_TRUE(g_file_equal(Util::toGFile(p).get(), gfile.get()));
        EXPECT_EQ(fs::absolute(p), fs::absolute(Util::fromGFile(gfile.get())));

        EXPECT_EQ(fs::absolute(p), fs::absolute(Util::fromUri(Util::toUri(p).value()).value()));
    };
    test(u8"foo/µbar/Ñ/ë€ds测试q.pdf");
    test(u8"/foo/µbar/Ñ/ë€ds测试q.pdf");
}

TEST(UtilPath, testConfigFolderIsNotSharedWithXournalpp) {
    // MoreXournal must not read or write the configuration of an installed Xournal++
    EXPECT_EQ(Util::getConfigFolder().filename(), fs::path("morexournal"));
}

TEST(UtilPath, tmpDirIsPrivate) {
    const auto tex = Util::getTmpDirSubfolder("tex");
    const auto base = tex.parent_path();
    EXPECT_TRUE(fs::is_directory(tex));
    EXPECT_EQ(base, Util::getTmpDirSubfolder("other").parent_path()) << "one folder per process";
    EXPECT_TRUE(Util::isChildOrEquivalent(base, Util::fromGFilename(g_get_tmp_dir())));

#ifndef _WIN32
    struct stat st{};
    ASSERT_EQ(lstat(base.c_str(), &st), 0);
    EXPECT_EQ(st.st_mode & 0777, 0700);
    EXPECT_EQ(st.st_uid, geteuid());

    // The system cleaned up, and somebody else took the name
    const auto trap = Util::getTmpDirSubfolder("trap");
    const auto moved = fs::path(base) += "-moved";
    fs::rename(base, moved);
    fs::create_directory_symlink(moved / "trap", base);
    const auto newTex = Util::getTmpDirSubfolder("tex");
    EXPECT_NE(newTex.parent_path(), base);
    EXPECT_TRUE(fs::is_directory(newTex));
    EXPECT_TRUE(fs::is_empty(moved / "trap"));
    fs::remove(base);
    fs::remove_all(moved);
#endif
}

TEST(UtilPath, listFilesSortedDoesNotThrow) {
    const auto dir = Util::getTmpDirSubfolder("list");
    std::ofstream(dir / "b") << "b";
    std::ofstream(dir / "a") << "a";
    EXPECT_EQ(Util::listFilesSorted(dir), (std::vector<fs::path>{dir / "a", dir / "b"}));

    EXPECT_TRUE(Util::listFilesSorted(dir / "missing").empty());
    EXPECT_TRUE(Util::listFilesSorted(dir / "a").empty()) << "a regular file";
    fs::remove_all(dir);
}

#ifndef _WIN32
TEST(UtilPath, normalizeAssetPathThroughSymlinkedBase) {
    const fs::path root = Util::getTmpDirSubfolder() / "files10_symlink_path_test";
    std::error_code ec;
    fs::remove_all(root, ec);

    const fs::path realDocs = root / "disk2" / "Documents";
    const fs::path uniDir = realDocs / "uni";
    const fs::path downloadsDir = root / "home" / "Downloads";
    const fs::path homeDir = root / "home";
    const fs::path docsLink = homeDir / "Documents";

    fs::create_directories(uniDir);
    fs::create_directories(downloadsDir);
    fs::create_directory_symlink(realDocs, docsLink);

    const fs::path pdfPath = downloadsDir / "x.pdf";
    {
        std::ofstream out(pdfPath);
        out << "%PDF-1.4\n";
    }

    const fs::path relPath =
            Util::normalizeAssetPath(pdfPath, docsLink / "uni", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_TRUE(fs::equivalent(docsLink / "uni" / relPath, pdfPath));
    EXPECT_TRUE(fs::equivalent(uniDir / relPath, pdfPath));

    // A PDF that is a symlink itself is stored by its own name, not by the one of its target
    const fs::path pdfLink = realDocs / "uni" / "current.pdf";
    fs::create_symlink(pdfPath, pdfLink);
    for (const auto& asset: {pdfLink, docsLink / "uni" / "current.pdf"}) {
        EXPECT_EQ(Util::normalizeAssetPath(asset, docsLink / "uni", Util::PathStorageMode::AS_RELATIVE_PATH),
                  u8"current.pdf");
    }

    fs::remove_all(root, ec);
}
#endif

TEST(UtilPath, encodeAndDecodeNonUtf8Path) {
    // Valid UTF-8 paths (including literal '%' and CJK) must pass through unchanged.
    EXPECT_EQ(Util::encodeNonUtf8Path(u8"notes/50% file%20name.pdf"), u8"notes/50% file%20name.pdf");
    EXPECT_EQ(Util::encodeNonUtf8Path(u8"cjk/测试.pdf"), u8"cjk/测试.pdf");
    EXPECT_FALSE(Util::decodeNonUtf8Path(fs::path(u8"notes/50% file%20name.pdf")).has_value());
    EXPECT_FALSE(Util::decodeNonUtf8Path(fs::path(u8"notes/file%20name.pdf")).has_value());

    // Raw Latin-1 byte 0xE9 in "perché.pdf" must be percent-encoded into valid UTF-8.
    const std::string rawLatin1 = "dir/50% perch\xe9.pdf";
    const std::u8string rawU8(rawLatin1.begin(), rawLatin1.end());
    const std::u8string encoded = Util::encodeNonUtf8Path(rawU8);
    EXPECT_EQ(encoded, u8"dir/50%25 perch%E9.pdf");
    EXPECT_TRUE(g_utf8_validate(char_cast(encoded.data()), static_cast<gssize>(encoded.size()), nullptr));

#ifndef _WIN32
    const auto decoded = Util::decodeNonUtf8Path(fs::path(encoded));
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->generic_string(), rawLatin1);
#endif
}
