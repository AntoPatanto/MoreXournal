/*
 * Xournal++
 *
 * Audio Recording / Playing controller
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_AUDIO
#ifdef ENABLE_AUDIO

#include <atomic>  // for atomic
#include <cstddef>  // for size_t
#include <memory>   // for make_unique, unique_ptr
#include <vector>   // for vector

#include <glib.h>                         // for gboolean, guint
#include <portaudiocpp/PortAudioCpp.hxx>  // for AutoSystem

#include "filesystem.h"  // for path

class AudioPlayer;
class AudioRecorder;
class Control;
class DeviceInfo;
class Settings;

class AudioController final {
public:
    // Todo convert Pointers to reference (changes to control.cpp are necessary)
    AudioController(const Settings& settings, Control& control);
    ~AudioController();

    bool startRecording();
    bool stopRecording();
    bool isRecording();

    bool isPlaying();
    bool startPlayback(fs::path const& file, unsigned int timestamp);
    void pausePlayback();
    void continuePlayback();
    void stopPlayback();
    void seekForwards();
    void seekBackwards();

    fs::path const& getAudioFilename() const;
    fs::path getAudioFolder() const;
    size_t getStartTime() const;
    std::vector<DeviceInfo> getOutputDevices() const;
    std::vector<DeviceInfo> getInputDevices() const;

private:
    friend struct AudioControllerTestAccess;
    /// PortAudio just ends the stream when the device is unplugged
    static gboolean checkInputDevice(AudioController* self);
    void stopWatchingInputDevice();
    void handleWriteError();

private:
    const Settings& settings;
    Control& control;

    /**
     * RAII initializer don't move below the portaudio::System::instance() calls in
     * AudioRecorder and AudioPlayer
     * */
    portaudio::AutoSystem autoSys;
    std::shared_ptr<char> alive = std::make_shared<char>();
    std::atomic<bool> writeErrorReported{false};
    std::unique_ptr<AudioRecorder> audioRecorder;
    std::unique_ptr<AudioPlayer> audioPlayer;

    fs::path audioFilename;
    size_t timestamp = 0;
    guint inputDeviceWatch = 0;
};
#else
class AudioController final {};
#endif
