#include "AudioPlayer.h"

#include "audio/AudioQueue.h"                // for AudioQueue
#include "audio/DeviceInfo.h"                // for DeviceInfo
#include "audio/PortAudioConsumer.h"         // for PortAudioConsumer
#include "audio/VorbisProducer.h"            // for VorbisProducer
#include "control/Control.h"                 // for Control
#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "gui/MainWindow.h"                  // for MainWindow
#include "util/Util.h"                       // for execInUiThread

class Settings;

AudioPlayer::AudioPlayer(Control& control, const Settings& settings):
        control(control),
        settings(settings),
        audioQueue(std::make_unique<AudioQueue<float>>()),
        portAudioConsumer(std::make_unique<PortAudioConsumer>(*this, *audioQueue)),
        vorbisProducer(std::make_unique<VorbisProducer>(*audioQueue)) {}

AudioPlayer::~AudioPlayer() { this->abortPlayback(); }

auto AudioPlayer::start(fs::path const& file, unsigned int timestamp) -> bool {
    this->abortPlayback();
    this->currentPlayback = std::make_shared<char>();

    // Start the producer for reading the data
    bool status = this->vorbisProducer->start(file, timestamp);

    // Start playing
    if (status) {
        status = this->play();
    }

    if (!status) {
        this->stop();
    }

    return status;
}

auto AudioPlayer::isPlaying() -> bool { return this->portAudioConsumer->isPlaying(); }

void AudioPlayer::pause() {
    if (!this->portAudioConsumer->isPlaying()) {
        return;
    }

    // Stop playing audio
    this->portAudioConsumer->stopPlaying();
}

auto AudioPlayer::play() -> bool {
    if (this->portAudioConsumer->isPlaying()) {
        return false;
    }

    if (this->startOutputHook) {
        return this->startOutputHook();
    }

    return this->portAudioConsumer->startPlaying();
}

void AudioPlayer::disableAudioPlaybackButtons() {
    auto* actionDB = this->control.getActionDatabase();
    actionDB->enableAction(Action::AUDIO_PAUSE_PLAYBACK, false);
    actionDB->enableAction(Action::AUDIO_STOP_PLAYBACK, false);
    actionDB->enableAction(Action::AUDIO_SEEK_FORWARDS, false);
    actionDB->enableAction(Action::AUDIO_SEEK_BACKWARDS, false);
    actionDB->setActionState(Action::AUDIO_PAUSE_PLAYBACK, false);
}

void AudioPlayer::playbackEnded() {
    // GTK may only be used from the main thread. By then, the player may be gone or play something else.
    Util::execInUiThread([this, playback = std::weak_ptr<char>(this->currentPlayback)]() {
        if (!playback.expired()) {
            disableAudioPlaybackButtons();
        }
    });
}

void AudioPlayer::stop() {
    abortPlayback();
    disableAudioPlaybackButtons();
}

void AudioPlayer::abortPlayback() {
    // Stop playing audio
    this->portAudioConsumer->stopPlaying();
    this->currentPlayback.reset();  // playbackEnded() is not called any more

    this->audioQueue->signalEndOfStream();

    // Abort libsox
    this->vorbisProducer->abort();

    // Reset the queue for the next playback
    this->audioQueue->reset();
}

void AudioPlayer::seek(int seconds) {
    // set seek flag here in vorbisProducer
    this->vorbisProducer->seek(seconds);
}

auto AudioPlayer::getOutputDevices() -> std::vector<DeviceInfo> { return this->portAudioConsumer->getOutputDevices(); }

auto AudioPlayer::getSettings() const -> const Settings& { return this->settings; }
