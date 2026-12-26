/*
 * MoreXournal
 *
 * Tests of the names of the autosave files, and of finding those that a crash left behind
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <chrono>
#include <fstream>
#include <string>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>

#include "control/AutosaveFiles.h"
#include "util/FileLock.h"
#include "util/PathUtil.h"

#include "filesystem.h"

using namespace std::chrono_literals;
using xoj::util::FileLock;

namespace {
class AutosaveFilesTest: public ::testing::Test {
protected:
    void SetUp() override {
        dir = Util::getTmpDirSubfolder() / ("autosave-files-" + std::to_string(g_random_int()));
        fs::create_directories(dir);
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    /// @param age How long ago the file was written
    static fs::path write(const fs::path& path, const std::string& content, std::chrono::seconds age = 0s) {
        std::ofstream(path, std::ios::binary) << content;
        fs::last_write_time(path, fs::file_time_type::clock::now() - age);
        return path;
    }

    fs::path dir;
};
using Paths = std::vector<fs::path>;
}  // namespace

TEST_F(AutosaveFilesTest, lockIsExclusiveAndLeavesTheFileReadable) {
    const auto file = write(dir / "file", "content");
    EXPECT_FALSE(FileLock::tryLock(dir / "missing"));

    auto lock = FileLock::tryLock(file);
    ASSERT_TRUE(lock);
    EXPECT_FALSE(FileLock::tryLock(file));
    std::string content;
    std::ifstream(file) >> content;
    EXPECT_EQ(content, "content");

    // Only the last owner releases it
    FileLock other = std::move(*lock);
    lock.reset();
    EXPECT_FALSE(FileLock::tryLock(file));
    other.release();
    EXPECT_TRUE(FileLock::tryLock(file));
}

TEST_F(AutosaveFilesTest, windowsHaveDifferentFiles) {
    const auto note = write(dir / "a.xopp", "note", 1h);
    AutosaveFiles first;
    const auto file = first.getPath(note);
    EXPECT_EQ(file.parent_path(), dir);
    EXPECT_EQ(first.getPath(note), file);
    EXPECT_NE(first.getPath(dir / "b.xopp"), file);
    write(file, "changes");
    {
        AutosaveFiles second;
        const auto other = write(second.getPath(note), "other changes");
        EXPECT_NE(other, file);
        EXPECT_NE(first.getPath({}), second.getPath({}));
        EXPECT_EQ(AutosaveFiles::findAbandoned(note), Paths{});
    }
    // The second window is gone, but its file is still there
    const auto found = AutosaveFiles::findAbandoned(note);
    ASSERT_EQ(found.size(), 1U);
    EXPECT_NE(found[0], file);
}

TEST_F(AutosaveFilesTest, findsTheFilesOfANoteThatHaveChanges) {
    const auto note = write(dir / "a.xopp", "note", 1h);
    const auto left = write(dir / ".a.autosave-0123abcd.xopp", "changes");
    const auto old = write(dir / ".a.autosave.xopp", "changes from 0.3.0");
    const auto outdated = write(dir / ".a.autosave-0123abce.xopp", "outdated", 2h);
    const auto ancient = write(dir / ".a.autosave-0123abcf.xopp", "ancient", 24h * 40);
    const auto same = write(dir / ".a.autosave-0123abd0.xopp", "note");
    // Not ours
    write(dir / ".a.autosave-mine.xopp", "x");
    write(dir / ".a.autosave-0123abcd.old.xopp", "x");
    write(dir / ".ab.autosave.xopp", "x");
    write(dir / "a.autosave.xopp", "x");

    auto found = AutosaveFiles::findAbandoned(note);
    std::sort(found.begin(), found.end());
    EXPECT_EQ(found, (Paths{left, old}));
    EXPECT_TRUE(fs::exists(outdated));
    EXPECT_FALSE(fs::exists(ancient));
    EXPECT_FALSE(fs::exists(same));
    EXPECT_EQ(AutosaveFiles::findAbandoned(dir / "missing.xopp"), Paths{});
    EXPECT_EQ(AutosaveFiles::findAbandoned(dir / "missing" / "a.xopp"), Paths{});
}

TEST_F(AutosaveFilesTest, findsTheFilesOfNotesThatWereNeverSaved) {
    AutosaveFiles window;
    const auto used = write(window.getPath({}), "in use");
    const auto folder = used.parent_path();
    const auto left = write(folder / "0123abcd.autosave.xopp", "changes");
    const auto old = write(folder / "4242.autosave.xopp", "changes from 0.3.0");
    const auto lock = write(folder / "0123abcd.lock", "");

    const auto found = AutosaveFiles::findAbandoned({});
    for (const auto& path: {left, old}) {
        EXPECT_NE(std::find(found.begin(), found.end(), path), found.end()) << path;
        fs::remove(path);
    }
    EXPECT_EQ(std::find(found.begin(), found.end(), used), found.end());
    EXPECT_FALSE(fs::exists(lock));
    fs::remove(used);
}

TEST_F(AutosaveFilesTest, removesPdfsWhoseDocumentIsGone) {
    write(dir / "with.xopp", "");
    const auto recent = write(dir / "recent.xopp.bg.pdf", "");
    const auto left = write(dir / "left.xopp.bg.pdf", "", 48h);
    const auto needed = write(dir / "with.xopp.bg.pdf", "", 48h);
    const auto other = write(dir / "other.pdf", "", 48h);
    for (const auto& path: {recent, left, needed, other}) {
        AutosaveFiles::removeIfLeftoverPdf(path);
    }
    EXPECT_TRUE(fs::exists(recent));  // its document may be about to be written
    EXPECT_FALSE(fs::exists(left));
    EXPECT_TRUE(fs::exists(needed));
    EXPECT_TRUE(fs::exists(other));
}
