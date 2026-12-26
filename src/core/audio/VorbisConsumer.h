/*
 * Xournal++
 *
 * Class to save audio data in an opus file
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>      // for atomic
#include <functional>  // for function
#include <string>      // for string
#include <thread>      // for thread
#include <utility>     // for move

#include "filesystem.h"  // for path

class Settings;
template <typename T>
class AudioQueue;

class VorbisConsumer final {
public:
    using ErrorCallback = std::function<void(const std::string&)>;

    explicit VorbisConsumer(const Settings& settings, AudioQueue<float>& audioQueue, ErrorCallback onError = {}):
            settings(settings), audioQueue(audioQueue), onError(std::move(onError)) {}

public:
    bool start(fs::path const& file);
    void join();
    void stop();
    [[nodiscard]] bool hasWriteError() const { return this->writeError.load(); }

private:
    const Settings& settings;
    AudioQueue<float>& audioQueue;
    ErrorCallback onError;

    std::thread consumerThread{};
    std::atomic<bool> stopConsumer{false};
    std::atomic<bool> writeError{false};
};
