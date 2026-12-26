/*
 * MoreXournal
 *
 * Which part of an audio file is played after a start in the middle or a seek. Needs no sound card.
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_AUDIO

#ifdef ENABLE_AUDIO

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <iterator>
#include <numeric>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>
#include <sndfile.h>

#include "audio/AudioQueue.h"
#include "audio/SNDFileCpp.h"
#include "audio/VorbisProducer.h"

#include "filesystem.h"

namespace {
constexpr int RATE = 44100;
constexpr int SECONDS = 20;

class VorbisProducerTest: public ::testing::Test {
protected:
    void SetUp() override {
        // Every sample is its own position in the file
        std::vector<float> samples(static_cast<size_t>(RATE) * SECONDS);
        std::iota(samples.begin(), samples.end(), 0.f);
        SF_INFO info{};
        info.samplerate = RATE;
        info.channels = 1;
        info.format = SF_FORMAT_WAV | SF_FORMAT_FLOAT;
        auto out = xoj::audio::make_snd_file(file, SFM_WRITE, &info);
        ASSERT_TRUE(out);
        ASSERT_EQ(sf_writef_float(out.get(), samples.data(), static_cast<sf_count_t>(samples.size())),
                  static_cast<sf_count_t>(samples.size()));
    }
    void TearDown() override {
        queue.signalEndOfStream();
        producer.abort();
        std::error_code ec;
        fs::remove(file, ec);
    }

    /// Like a pause: the producer has filled the queue and waits
    void waitUntilQueueIsFull() {
        size_t last = 0;
        for (int i = 0; i < 500; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            const size_t now = queue.size();
            if (now != 0 && now == last) {
                return;
            }
            last = now;
        }
        FAIL() << "nothing was read";
    }
    /// Everything that is played from now on
    std::vector<float> playToTheEnd() {
        std::vector<float> res;
        while (!queue.hasStreamEnded() || !queue.empty()) {
            if (queue.empty()) {
                std::this_thread::yield();
            }
            queue.pop(std::back_inserter(res), 4096);
        }
        return res;
    }
    /// Plays to the end. @return The positions before and after the only jump, or an empty vector if there is none
    std::vector<float> playAndFindJump() {
        const auto played = playToTheEnd();
        const auto it = std::adjacent_find(played.begin(), played.end(), [](float a, float b) { return b != a + 1; });
        if (it == played.end()) {
            return {};
        }
        EXPECT_EQ(std::adjacent_find(std::next(it), played.end(), [](float a, float b) { return b != a + 1; }),
                  played.end());
        return {*it, *std::next(it)};
    }

    // Tests may run in parallel processes
    const fs::path file = fs::temp_directory_path() /
                          ("morexournal-test-units_VorbisProducer_" + std::to_string(g_random_int()) + ".wav");
    AudioQueue<float> queue;
    VorbisProducer producer{queue};
};
}  // namespace

TEST_F(VorbisProducerTest, startsAtTheTimestamp) {
    ASSERT_TRUE(producer.start(file, 15000));
    const auto played = playToTheEnd();
    ASSERT_FALSE(played.empty());
    EXPECT_EQ(played.front(), 15 * RATE);
    EXPECT_EQ(played.back(), SECONDS * RATE - 1);
}

TEST_F(VorbisProducerTest, seeksInAPauseAddUp) {
    ASSERT_TRUE(producer.start(file, 0));
    waitUntilQueueIsFull();
    producer.seek(3);
    producer.seek(3);
    producer.seek(3);
    const auto jump = playAndFindJump();
    ASSERT_EQ(jump.size(), 2U);
    // The block that waits for the queue is played after the jump
    EXPECT_NEAR(jump[1] - jump[0], 9 * RATE, 1024);
}

TEST_F(VorbisProducerTest, seekingBackAtTheBeginningGoesToTheStart) {
    ASSERT_TRUE(producer.start(file, 1000));
    waitUntilQueueIsFull();
    producer.seek(-5);
    const auto jump = playAndFindJump();
    ASSERT_EQ(jump.size(), 2U);
    EXPECT_EQ(jump[1], 0);
}

TEST_F(VorbisProducerTest, seekingPastTheEndEndsThePlayback) {
    ASSERT_TRUE(producer.start(file, 0));
    waitUntilQueueIsFull();
    producer.seek(SECONDS * 2);
    EXPECT_LT(playToTheEnd().size(), static_cast<size_t>(RATE));
}

TEST_F(VorbisProducerTest, aSeekDoesNotCarryOverToTheNextFile) {
    producer.seek(5);  // Nothing is playing
    ASSERT_TRUE(producer.start(file, 0));
    EXPECT_TRUE(playAndFindJump().empty());
}

TEST_F(VorbisProducerTest, seekingBackAtTheEndContinuesPlayback) {
    // 10s + 16384 frames so starting at 10s fills the queue with the last 16384 frames and blocks at EOF (numFrames=0)
    const size_t totalFrames = static_cast<size_t>(10 * RATE) + 16384;
    const fs::path eofFile = fs::temp_directory_path() /
                             ("morexournal-test-units_VorbisProducer_eof_" + std::to_string(g_random_int()) + ".wav");
    {
        std::vector<float> samples(totalFrames);
        std::iota(samples.begin(), samples.end(), 0.f);
        SF_INFO info{};
        info.samplerate = RATE;
        info.channels = 1;
        info.format = SF_FORMAT_WAV | SF_FORMAT_FLOAT;
        auto out = xoj::audio::make_snd_file(eofFile, SFM_WRITE, &info);
        ASSERT_TRUE(out);
        ASSERT_EQ(sf_writef_float(out.get(), samples.data(), static_cast<sf_count_t>(samples.size())),
                  static_cast<sf_count_t>(samples.size()));
    }

    ASSERT_TRUE(producer.start(eofFile, 10000));
    waitUntilQueueIsFull();
    producer.seek(-5);
    const auto played = playToTheEnd();
    producer.abort();

    std::error_code ec;
    fs::remove(eofFile, ec);

    EXPECT_GT(played.size(), static_cast<size_t>(16384 + 4 * RATE));
    EXPECT_EQ(played.back(), static_cast<float>(totalFrames - 1));
}

#endif
