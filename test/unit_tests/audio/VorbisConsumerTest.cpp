/*
 * MoreXournal
 *
 * VorbisConsumer writing and write error reporting. Needs no sound card.
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_AUDIO

#ifdef ENABLE_AUDIO

#include <atomic>
#include <cstddef>
#include <string>
#include <system_error>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>
#include <sndfile.h>

#include "audio/AudioQueue.h"
#include "audio/SNDFileCpp.h"
#include "audio/VorbisConsumer.h"
#include "control/settings/Settings.h"

#include "filesystem.h"

namespace {
constexpr int RATE = 44100;
constexpr int CHANNELS = 1;
}  // namespace

TEST(VorbisConsumerTest, writesOggFileWithoutError) {
    const fs::path file = fs::temp_directory_path() /
                          ("morexournal-test-units_VorbisConsumer_" + std::to_string(g_random_int()) + ".ogg");
    Settings settings(fs::path{});
    settings.setAudioSampleRate(RATE);
    AudioQueue<float> queue;
    queue.setAudioAttributes(RATE, CHANNELS);

    std::atomic<int> errorCount{0};
    VorbisConsumer consumer(settings, queue, [&](const std::string&) { ++errorCount; });
    ASSERT_TRUE(consumer.start(file));

    std::vector<float> samples(static_cast<size_t>(RATE) / 2, 0.1f);
    queue.emplace(samples.begin(), samples.end());
    consumer.stop();

    EXPECT_FALSE(consumer.hasWriteError());
    EXPECT_EQ(errorCount.load(), 0);

    {
        SF_INFO info{};
        auto in = xoj::audio::make_snd_file(file, SFM_READ, &info);
        ASSERT_TRUE(in);
        EXPECT_GT(info.frames, 0);
    }

    std::error_code ec;
    fs::remove(file, ec);
}

#ifdef __linux__
TEST(VorbisConsumerTest, reportsWriteErrorOnceWhenDiskIsFull) {
    if (!fs::exists("/dev/full")) {
        GTEST_SKIP() << "/dev/full is not available";
    }

    Settings settings(fs::path{});
    settings.setAudioSampleRate(RATE);
    AudioQueue<float> queue;
    queue.setAudioAttributes(RATE, CHANNELS);

    std::atomic<int> errorCount{0};
    VorbisConsumer consumer(settings, queue, [&](const std::string&) { ++errorCount; });
    ASSERT_TRUE(consumer.start("/dev/full"));

    std::vector<float> samples(static_cast<size_t>(RATE), 0.25f);
    queue.emplace(samples.begin(), samples.end());
    consumer.stop();

    EXPECT_TRUE(consumer.hasWriteError());
    EXPECT_EQ(errorCount.load(), 1);
}
#endif

#endif
