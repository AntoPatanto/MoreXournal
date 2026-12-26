/*
 * Xournal++
 *
 * Class to play audio from a MP3-file
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for make_unique, shared_ptr, unique_ptr
#include <vector>      // for vector

#include "filesystem.h"  // for path

template <typename T>
class AudioQueue;
class Control;
class DeviceInfo;
class PortAudioConsumer;
class Settings;
class VorbisProducer;


class AudioPlayer final {
public:
    explicit AudioPlayer(Control& control, const Settings& settings);
    AudioPlayer(AudioPlayer const&) = delete;
    AudioPlayer(AudioPlayer&&) = delete;
    auto operator=(AudioPlayer const&) -> AudioPlayer& = delete;
    auto operator=(AudioPlayer&&) -> AudioPlayer& = delete;
    ~AudioPlayer();

    bool start(fs::path const& file, unsigned int timestamp = 0);
    bool isPlaying();
    void stop();
    bool play();
    void pause();
    void seek(int seconds);

    std::vector<DeviceInfo> getOutputDevices();

    const Settings& getSettings() const;
    /// To be called from the audio thread when there is nothing left to play
    void playbackEnded();

private:
    friend struct AudioPlayerTestAccess;
    void disableAudioPlaybackButtons();
    void abortPlayback();

private:
    Control& control;
    const Settings& settings;

    /// Expires when the playback is stopped
    std::shared_ptr<char> currentPlayback;
    std::function<bool()> startOutputHook;

    std::unique_ptr<AudioQueue<float>> audioQueue;
    std::unique_ptr<PortAudioConsumer> portAudioConsumer;
    std::unique_ptr<VorbisProducer> vorbisProducer;
};
