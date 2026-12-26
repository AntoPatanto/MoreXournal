/*
 * MoreXournal
 *
 * Tests of the safe replacement of files
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <fstream>
#include <iterator>
#include <string>

#include <glib.h>
#include <gtest/gtest.h>

#ifdef __linux__
#include <cerrno>
#include <cstdio>
#include <functional>

#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "util/AtomicFile.h"
#include "util/PathUtil.h"

#include "filesystem.h"

using xoj::util::AtomicFile;
using xoj::util::FileStamp;

#ifdef __linux__
/// Returns an error number, or 0 to rename the file
static std::function<int(const fs::path& from, const fs::path& to)> renameError;

/// Takes the place of the function of the C library, to imitate file systems that cannot do everything
extern "C" int rename(const char* from, const char* to) noexcept {
    if (const int error = renameError ? renameError(from, to) : 0; error != 0) {
        errno = error;
        return -1;
    }
    return static_cast<int>(syscall(SYS_renameat2, AT_FDCWD, from, AT_FDCWD, to, 0));
}
#endif

namespace {
class AtomicFileTest: public ::testing::Test {
protected:
    void SetUp() override {
        dir = Util::getTmpDirSubfolder() / ("atomic-file-" + std::to_string(g_random_int()));
        fs::create_directories(dir);
    }
    void TearDown() override {
#ifdef __linux__
        renameError = nullptr;
#endif
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    static void write(const fs::path& path, const std::string& content) {
        std::ofstream(path, std::ios::binary) << content;
    }
    static std::string read(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }
    size_t countFiles() const {
        return static_cast<size_t>(std::distance(fs::directory_iterator(dir), fs::directory_iterator{}));
    }

    fs::path dir;
};
}  // namespace

TEST_F(AtomicFileTest, replacesOnlyOnCommit) {
    const auto target = dir / u8"nöte.xopp";
    write(target, "old");
    {
        AtomicFile file(target);
        EXPECT_EQ(file.getTempPath().parent_path(), dir);
        EXPECT_EQ(file.getTempPath().extension(), ".tmp");
        write(file.getTempPath(), "half written");
    }
    EXPECT_EQ(read(target), "old");
    EXPECT_EQ(countFiles(), 1U);

    AtomicFile file(target);
    write(file.getTempPath(), "new content");
    EXPECT_EQ(read(target), "old");
    const auto stamp = file.commit();
    EXPECT_EQ(read(target), "new content");
    EXPECT_EQ(countFiles(), 1U);
    ASSERT_TRUE(stamp);
    EXPECT_EQ(stamp, FileStamp::of(target));
}

TEST_F(AtomicFileTest, createsANewFile) {
    const auto target = dir / "new.xopp";
    AtomicFile file(target);
    write(file.getTempPath(), "content");
    EXPECT_FALSE(fs::exists(target));
    file.commit();
    EXPECT_EQ(read(target), "content");
}

TEST_F(AtomicFileTest, failsIfTheFolderDoesNotExist) {
    EXPECT_THROW(AtomicFile(dir / "missing" / "a.xopp"), fs::filesystem_error);
}

TEST_F(AtomicFileTest, keepsTheOldFileIfItCannotBeReplaced) {
    // A folder in the place of the file makes the renaming fail
    const auto target = dir / "a.xopp";
    AtomicFile file(target);
    write(file.getTempPath(), "content");
    fs::create_directories(target / "child");
    EXPECT_THROW(file.commit(), fs::filesystem_error);
    EXPECT_TRUE(fs::exists(target / "child"));
}

TEST_F(AtomicFileTest, stampTellsVersionsApart) {
    const auto path = dir / "a.xopp";
    EXPECT_FALSE(FileStamp::of(path));
    write(path, "one");
    const auto first = FileStamp::of(path);
    ASSERT_TRUE(first);
    EXPECT_EQ(first, FileStamp::of(path));

    write(path, "longer");
    EXPECT_NE(first, FileStamp::of(path));

    write(path, "two");
    fs::last_write_time(path, first->mtime + std::chrono::seconds(10));
    EXPECT_NE(first, FileStamp::of(path));
}

#ifndef _WIN32
TEST_F(AtomicFileTest, keepsPermissions) {
    const auto target = dir / "a.xopp";
    write(target, "old");
    for (const auto mode: {fs::perms(0600), fs::perms(0664), fs::perms(0444)}) {
        fs::permissions(target, mode);
        AtomicFile file(target);
        EXPECT_EQ(fs::status(file.getTempPath()).permissions() & fs::perms::others_all, mode & fs::perms::others_all);
        write(file.getTempPath(), "new");
        file.commit();
        EXPECT_EQ(fs::status(target).permissions(), mode);
        EXPECT_EQ(read(target), "new");
    }
}

TEST_F(AtomicFileTest, writesThroughSymlinks) {
    fs::create_directories(dir / "real");
    const auto target = dir / "real" / "a.xopp";
    write(target, "old");
    fs::create_symlink(fs::path("real") / "a.xopp", dir / "relative");
    fs::create_symlink(dir / "relative", dir / "chain");

    AtomicFile file(dir / "chain");
    write(file.getTempPath(), "new");
    file.commit();
    EXPECT_TRUE(fs::is_symlink(dir / "relative"));
    EXPECT_TRUE(fs::is_symlink(dir / "chain"));
    EXPECT_FALSE(fs::is_symlink(target));
    EXPECT_EQ(read(target), "new");
}
#endif

#ifdef __linux__
TEST_F(AtomicFileTest, fallbackKeepsAnExistingBackup) {
    renameError = [](const fs::path&, const fs::path& to) { return fs::exists(to) ? EEXIST : 0; };
    const auto target = dir / "a.xopp";
    const auto backup = dir / "a.xopp~";
    write(target, "old");
    write(backup, "a file of the user");
    AtomicFile file(target);
    write(file.getTempPath(), "new");
    file.commit();
    EXPECT_EQ(read(target), "new");
    EXPECT_EQ(read(backup), "a file of the user");
    EXPECT_EQ(countFiles(), 2U);
}

TEST_F(AtomicFileTest, fallbackPutsTheOldFileBack) {
    renameError = [](const fs::path& from, const fs::path&) { return from.extension() == ".tmp" ? EIO : 0; };
    const auto target = dir / "a.xopp";
    write(target, "old");
    {
        AtomicFile file(target);
        write(file.getTempPath(), "new");
        EXPECT_THROW(file.commit(), fs::filesystem_error);
    }
    EXPECT_EQ(read(target), "old");
    EXPECT_EQ(countFiles(), 1U);
}

TEST_F(AtomicFileTest, fallbackTellsWhereTheOldFileIs) {
    const auto target = dir / "a.xopp";
    renameError = [&](const fs::path&, const fs::path& to) { return to == target ? EIO : 0; };
    write(target, "old");
    AtomicFile file(target);
    write(file.getTempPath(), "new");
    try {
        file.commit();
        FAIL() << "No exception";
    } catch (const xoj::util::TargetLostError& e) {
        EXPECT_EQ(e.path1(), target);
        EXPECT_EQ(read(e.path2()), "old");
    }
}
#endif
