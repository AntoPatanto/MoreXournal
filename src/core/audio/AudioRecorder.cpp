#include "AudioRecorder.h"

#include <utility>

#include "audio/AudioQueue.h"         // for AudioQueue
#include "audio/DeviceInfo.h"         // for DeviceInfo
#include "audio/PortAudioProducer.h"  // for PortAudioProducer
#include "audio/VorbisConsumer.h"     // for VorbisConsumer

AudioRecorder::AudioRecorder(const Settings& settings, std::function<void(const std::string&)> onWriteError):
        audioQueue(std::make_unique<AudioQueue<float>>()),
        portAudioProducer(std::make_unique<PortAudioProducer>(settings, *audioQueue)),
        vorbisConsumer(std::make_unique<VorbisConsumer>(settings, *audioQueue, std::move(onWriteError))) {}

AudioRecorder::~AudioRecorder() { this->stop(); }

auto AudioRecorder::start(fs::path const& file) -> bool {
    if (this->isRecording()) {
        return false;
    }
    this->stop();  // Closes a recording whose input device went away

    bool status = this->portAudioProducer->startRecording();
    // Start the consumer for writing the data
    status = status && this->vorbisConsumer->start(file);
    if (!status) {
        this->stop();  // Nobody would read what the microphone delivers
    }
    return status;
}

void AudioRecorder::stop() {
    this->portAudioProducer->stopRecording();
    this->vorbisConsumer->join();  // libsox must write all the data before we can continue
    this->audioQueue->reset();     // next recording requires empty queue
}

auto AudioRecorder::isRecording() const -> bool { return this->portAudioProducer->isRecording(); }

auto AudioRecorder::getInputDevices() const -> std::vector<DeviceInfo> {
    return this->portAudioProducer->getInputDevices();
}
