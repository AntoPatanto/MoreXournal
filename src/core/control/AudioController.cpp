#include "AudioController.h"

#include <array>   // for array
#include <cstdio>  // for snprintf
#include <ctime>   // for tm, localtime, time
#include <string>  // for string, allocator

#include <glib.h>  // for g_get_monotonic_time

#include "audio/AudioPlayer.h"               // for AudioPlayer
#include "audio/AudioRecorder.h"             // for AudioRecorder
#include "audio/DeviceInfo.h"                // for DeviceInfo
#include "control/Control.h"                 // for Control
#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "control/settings/Settings.h"       // for Settings
#include "gui/MainWindow.h"                  // for MainWindow
#include "util/Util.h"                       // for execInUiThread
#include "util/XojMsgBox.h"                  // for XojMsgBox
#include "util/i18n.h"                       // for _
#include "util/safe_casts.h"                 // for as_signed

using std::string;
using std::vector;

AudioController::AudioController(const Settings& settings, Control& control):
        settings(settings),
        control(control),
        audioRecorder(std::make_unique<AudioRecorder>(settings, [this](const std::string&) { handleWriteError(); })),
        audioPlayer(std::make_unique<AudioPlayer>(control, settings)) {}

AudioController::~AudioController() {
    stopWatchingInputDevice();
    this->audioRecorder.reset();  // Joins the thread that calls handleWriteError()
    this->alive.reset();
}


auto AudioController::startRecording() -> bool {
    if (!this->isRecording()) {
        if (getAudioFolder().empty()) {
            return false;
        }
        stopRecording();  // The last one may have lost its device and not been noticed yet

        this->timestamp = static_cast<size_t>(g_get_monotonic_time() / 1000);

        std::array<char, 50> buffer{};
        time_t secs = time(nullptr);
        tm* t = localtime(&secs);
        // This prints the date and time in ISO format.
        snprintf(buffer.data(), buffer.size(), "%04d-%02d-%02d_%02d-%02d-%02d", t->tm_year + 1900, t->tm_mon + 1,
                 t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec);
        string data(buffer.data());
        data += ".ogg";

        audioFilename = data;

        g_message("Start recording");

        this->writeErrorReported = false;
        bool isRecording = this->audioRecorder->start(getAudioFolder() / data);

        if (!isRecording) {
            audioFilename = "";
            this->timestamp = 0;
        } else {
            this->inputDeviceWatch = g_timeout_add_seconds(1, G_SOURCE_FUNC(checkInputDevice), this);
        }

        return isRecording;
    }
    return false;
}

auto AudioController::stopRecording() -> bool {
    stopWatchingInputDevice();
    if (!audioFilename.empty()) {
        g_message("Stop recording");
    }
    audioFilename = "";
    this->timestamp = 0;

    // Even if the device is gone and isRecording() is false: this completes the file
    this->audioRecorder->stop();
    return true;
}

auto AudioController::checkInputDevice(AudioController* self) -> gboolean {
    if (self->writeErrorReported.load()) {
        self->inputDeviceWatch = 0;
        return G_SOURCE_REMOVE;
    }
    if (self->isRecording()) {
        return G_SOURCE_CONTINUE;
    }
    self->inputDeviceWatch = 0;  // Removed by the return value
    self->stopRecording();
    self->control.getActionDatabase()->setActionState(Action::AUDIO_RECORD, false);
    XojMsgBox::showErrorToUser(self->control.getGtkWindow(),
                               _("The recording has stopped because the audio input device is no longer available. "
                                 "The audio recorded up to that point has been saved."));
    return G_SOURCE_REMOVE;
}

void AudioController::handleWriteError() {
    if (this->writeErrorReported.exchange(true)) {
        return;
    }
    // GTK may only be used on the main thread, and stopRecording() joins the consumer thread.
    Util::execInUiThread([this, token = std::weak_ptr<char>(this->alive)]() {
        if (token.expired()) {
            return;
        }
        this->stopRecording();
        this->control.getActionDatabase()->setActionState(Action::AUDIO_RECORD, false);
        XojMsgBox::showErrorToUser(this->control.getGtkWindow(),
                                   _("The recording has stopped because writing to the audio file failed. "
                                     "The audio recorded up to that point has been kept."));
    });
}

void AudioController::stopWatchingInputDevice() {
    if (this->inputDeviceWatch) {
        g_source_remove(this->inputDeviceWatch);
        this->inputDeviceWatch = 0;
    }
}

auto AudioController::isRecording() -> bool { return this->audioRecorder->isRecording(); }

auto AudioController::isPlaying() -> bool { return this->audioPlayer->isPlaying(); }

auto AudioController::startPlayback(fs::path const& file, unsigned int timestamp) -> bool {
    this->audioPlayer->stop();
    bool status = this->audioPlayer->start(file, timestamp);
    if (status) {
        auto* actionDB = this->control.getActionDatabase();
        actionDB->enableAction(Action::AUDIO_PAUSE_PLAYBACK, true);
        actionDB->enableAction(Action::AUDIO_STOP_PLAYBACK, true);
        actionDB->enableAction(Action::AUDIO_SEEK_FORWARDS, true);
        actionDB->enableAction(Action::AUDIO_SEEK_BACKWARDS, true);
    }
    return status;
}

void AudioController::pausePlayback() {
    this->control.getActionDatabase()->setActionState(Action::AUDIO_PAUSE_PLAYBACK, true);

    this->audioPlayer->pause();
}

void AudioController::seekForwards() { this->audioPlayer->seek(as_signed(this->settings.getDefaultSeekTime())); }

void AudioController::seekBackwards() { this->audioPlayer->seek(-1 * as_signed(this->settings.getDefaultSeekTime())); }

void AudioController::continuePlayback() {
    this->control.getActionDatabase()->setActionState(Action::AUDIO_PAUSE_PLAYBACK, false);

    this->audioPlayer->play();
}

void AudioController::stopPlayback() { this->audioPlayer->stop(); }

auto AudioController::getAudioFilename() const -> fs::path const& { return this->audioFilename; }

auto AudioController::getAudioFolder() const -> fs::path {
    auto const& af = this->settings.getAudioFolder();

    if (!fs::is_directory(af)) {
        string msg = _("Audio folder not set or invalid! Recording won't work!\nPlease set the "
                       "recording folder under \"Preferences > Audio recording\"");
        XojMsgBox::showErrorToUser(this->control.getGtkWindow(), msg);
        return fs::path{};
    }
    return af;
}

auto AudioController::getStartTime() const -> size_t { return this->timestamp; }

auto AudioController::getOutputDevices() const -> vector<DeviceInfo> { return this->audioPlayer->getOutputDevices(); }

auto AudioController::getInputDevices() const -> vector<DeviceInfo> { return this->audioRecorder->getInputDevices(); }
