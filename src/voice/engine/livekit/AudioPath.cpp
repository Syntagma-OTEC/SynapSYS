#include "AudioPath.h"

#include "AudioConvert.h"
#include "StreamReader.h"
#include "src/voice/VoiceGate.h"

#include <livekit/livekit.h>

#include <QAudioDevice>
#include <QAudioSink>
#include <QAudioSource>
#include <QDebug>
#include <QTimer>

#include <atomic>
#include <cmath>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <vector>

namespace synapsys::voice::lk {

using audio::kFrameSamples;
using audio::kRate;

namespace {
    /** @brief The longest a remote voice may queue before its oldest sound is dropped: 300 ms. */
    constexpr std::size_t kMaxQueued = kRate * 3 / 10;

    /** @brief How loud the rest of a room is while a priority speaker talks. */
    constexpr float kDucked = 0.3f;

    /** @brief What a voice queues before it starts playing, against jitter: 60 ms. */
    constexpr std::size_t kCushion = kRate * 6 / 100;

    /** @brief How often the level is reported, in 10 ms frames: 20 times a second. */
    constexpr int kLevelEvery = 5;

    QAudioFormat pickFormat(const QAudioDevice& device) {
        QAudioFormat format;
        format.setSampleRate(kRate);
        format.setChannelCount(1);
        format.setSampleFormat(QAudioFormat::Int16);
        if (device.isFormatSupported(format)) return format;

        format.setChannelCount(2);
        if (device.isFormatSupported(format)) return format;
        return device.preferredFormat();
    }

    /** @brief The speakers' format: two channels first, so a stream's stereo stays stereo; one if that is all there is. */
    QAudioFormat pickOutputFormat(const QAudioDevice& device) {
        QAudioFormat format;
        format.setSampleRate(kRate);
        format.setChannelCount(2);
        format.setSampleFormat(QAudioFormat::Int16);
        if (device.isFormatSupported(format)) return format;

        format.setChannelCount(1);
        if (device.isFormatSupported(format)) return format;
        return device.preferredFormat();
    }

    QAudioDevice findDevice(const QList<QAudioDevice>& devices, const QString& id, const QAudioDevice& fallback) {
        for (const QAudioDevice& d : devices)
            if (QString::fromLatin1(d.id()) == id) return d;
        return fallback;
    }

    QList<AudioDevice> listed(const QList<QAudioDevice>& devices) {
        QList<AudioDevice> out;
        for (const QAudioDevice& d : devices) out.append({ QString::fromLatin1(d.id()), d.description() });
        return out;
    }

    /** @brief A short two-note chime, as the test sound. */
    std::vector<float> chime() {
        std::vector<float> out;
        for (const double hz : { 660.0, 880.0 }) {
            const int n = kRate * 15 / 100;
            for (int i = 0; i < n; ++i) {
                const double fade = std::min(1.0, std::min(i, n - i) / (kRate * 0.01));
                out.push_back(float(0.25 * fade * std::sin(6.283185307179586 * hz * i / kRate)));
            }
        }
        return out;
    }
}

// --- Remote voices -----------------------------------------------------------

/**
 * @brief Every remote voice and stream sound into one stereo 48 kHz signal, left and right interleaved.
 *
 * A voice is heard the same on both sides; a stream's sound keeps its two
 * channels. Written from the SDK's reader threads, read from the audio thread.
 */
class RemoteMixer {
public:
    void push(const QString& key, quint64 userId, const livekit::AudioFrame& frame, bool streamSound) {
        thread_local std::vector<float> left, right;
        thread_local std::vector<float> leftOut, rightOut;

        // Only the voices the server routes here are played, whatever arrives; a stream's sound is
        // received only while it is wanted (LiveKitEngine::setStreamSound).
        if (!streamSound) {
            std::lock_guard lock(mutex_);
            if (sources_.find(userId) == sources_.end()) return;
        }

        // A voice to one channel, said on both sides; a stream's sound as its left and right.
        const int channels = std::max(1, frame.numChannels());
        const auto& data = frame.data();
        const std::size_t perChannel = static_cast<std::size_t>(frame.samplesPerChannel());
        left.clear();
        right.clear();
        left.reserve(perChannel);
        right.reserve(perChannel);
        for (std::size_t i = 0; i < perChannel; ++i) {
            const std::size_t at = i * std::size_t(channels);
            if (streamSound && channels >= 2) {
                left.push_back(float(data[at]) / 32768.0f);
                right.push_back(float(data[at + 1]) / 32768.0f);
            } else {
                float sum = 0.0f;
                for (int c = 0; c < channels; ++c) sum += float(data[at + std::size_t(c)]);
                const float v = sum / float(channels) / 32768.0f;
                left.push_back(v);
                right.push_back(v);
            }
        }

        std::lock_guard lock(mutex_);
        Stream& s = streams_[key];
        s.userId = userId;
        s.streamSound = streamSound;
        if (s.rate != frame.sampleRate()) {
            s.rate = frame.sampleRate();
            s.leftResampler.setRates(s.rate, kRate);
            s.rightResampler.setRates(s.rate, kRate);
        }
        leftOut.clear();
        rightOut.clear();
        s.leftResampler.process(left.data(), left.size(), leftOut);
        s.rightResampler.process(right.data(), right.size(), rightOut);
        const std::size_t n = std::min(leftOut.size(), rightOut.size());
        for (std::size_t i = 0; i < n; ++i) {
            s.fifo.push_back(leftOut[i]);
            s.fifo.push_back(rightOut[i]);
        }

        // A stalled output never builds up seconds of delay.
        while (s.fifo.size() > 2 * kMaxQueued) {
            s.fifo.pop_front();
            s.fifo.pop_front();
        }
    }

    /** @brief Sound of this device's own, played once: the test sound, mono. */
    void pushLocal(const std::vector<float>& samples) {
        std::lock_guard lock(mutex_);
        Stream& s = streams_[QStringLiteral("local")];
        for (const float v : samples) {
            s.fifo.push_back(v);
            s.fifo.push_back(v);
        }
        s.playing = true;
    }

    void remove(const QString& key) {
        std::lock_guard lock(mutex_);
        streams_.erase(key);
    }

    void clear() {
        std::lock_guard lock(mutex_);
        streams_.clear();
    }

    void setGain(quint64 userId, double gain) {
        std::lock_guard lock(mutex_);
        gains_[userId] = float(std::clamp(gain, 0.0, 2.0));
    }

    void setStreamGain(quint64 userId, double gain) {
        std::lock_guard lock(mutex_);
        streamGains_[userId] = float(std::clamp(gain, 0.0, 2.0));
    }

    /** @brief Whom to play, and whose talking turns everyone else down. A voice no longer routed here stops at once. */
    void setRoute(const QSet<quint64>& sources, const QSet<quint64>& priority) {
        std::lock_guard lock(mutex_);
        sources_ = std::set<quint64>(sources.cbegin(), sources.cend());
        priority_ = std::set<quint64>(priority.cbegin(), priority.cend());
        for (auto& [key, s] : streams_)
            if (s.userId != 0 && !s.streamSound && sources_.find(s.userId) == sources_.end()) s.fifo.clear();
    }

    /** @return Whether anything is left to play. */
    bool busy() {
        std::lock_guard lock(mutex_);
        for (const auto& [key, s] : streams_)
            if (!s.fifo.empty()) return true;
        return false;
    }

    /**
     * @brief Mixes @p frames stereo frames into @p out (left and right interleaved). A sound starts once it
     *        has a cushion, and waits again after it runs dry.
     */
    void render(float* out, std::size_t frames) {
        std::fill(out, out + 2 * frames, 0.0f);

        std::lock_guard lock(mutex_);

        // A priority speaker talking turns the rest of their room down.
        bool ducking = false;
        for (const auto& [key, s] : streams_)
            if (s.playing && !s.fifo.empty() && priority_.find(s.userId) != priority_.end()) ducking = true;

        for (auto& [key, s] : streams_) {
            if (!s.playing && s.fifo.size() >= 2 * kCushion) s.playing = true;
            if (!s.playing) continue;

            const auto& gains = s.streamSound ? streamGains_ : gains_;
            const auto g = gains.find(s.userId);
            float gain = s.userId == 0 || g == gains.end() ? 1.0f : g->second;
            if (ducking && s.userId != 0 && priority_.find(s.userId) == priority_.end()) gain *= kDucked;
            const std::size_t take = std::min(2 * frames, s.fifo.size() & ~std::size_t(1));
            for (std::size_t i = 0; i < take; ++i) out[i] += s.fifo[i] * gain;
            s.fifo.erase(s.fifo.begin(), s.fifo.begin() + std::ptrdiff_t(take));
            if (take < 2 * frames) s.playing = false;
        }
    }

private:
    struct Stream {
        quint64 userId = 0;  ///< 0 for this device's own sound.
        bool streamSound = false;
        std::deque<float> fifo;  ///< Left and right, interleaved.
        audio::LinearResampler leftResampler;
        audio::LinearResampler rightResampler;
        int rate = 0;
        bool playing = false;
    };

    std::mutex mutex_;
    std::map<QString, Stream> streams_;
    std::map<quint64, float> gains_;
    std::map<quint64, float> streamGains_;
    std::set<quint64> sources_;
    std::set<quint64> priority_;
};

/** @brief One remote voice being read. */
struct RemoteReader {
    StreamReader<livekit::AudioStream, livekit::AudioFrameEvent> reader;
};

// --- The devices, on their own thread ----------------------------------------

/**
 * @brief Owns the Qt audio devices and the audio processing; every method runs on its thread.
 */
class AudioWorker : public QObject {
    Q_OBJECT

public:
    explicit AudioWorker(std::shared_ptr<RemoteMixer> mixer) : mixer_(std::move(mixer)) {}

signals:
    void level(double db);
    void speaking(bool speaking);

public slots:
    void init() {
        pump_ = new QTimer(this);
        pump_->setTimerType(Qt::PreciseTimer);
        pump_->setInterval(5);
        connect(pump_, &QTimer::timeout, this, &AudioWorker::feedOutput);
    }

    void configure(const synapsys::voice::VoiceOptions& options) {
        const bool cleanupChanged = !apm_ || options.echoCancellation != options_.echoCancellation
            || options.noiseSuppression != options_.noiseSuppression || options.autoGain != options_.autoGain;
        const bool inputChanged = options.inputDevice != options_.inputDevice;
        const bool outputChanged = options.outputDevice != options_.outputDevice;
        options_ = options;

        gate_.setVoiceActivity(options.voiceActivity);
        gate_.setThresholdDb(options.activityThresholdDb);

        // The processing is made again for a change of what it does: it takes its options once.
        if (cleanupChanged) {
            livekit::AudioProcessingModule::Options apm;
            apm.echo_cancellation = options.echoCancellation;
            apm.noise_suppression = options.noiseSuppression;
            apm.auto_gain_control = options.autoGain;
            apm.high_pass_filter = true;
            try {
                apm_ = std::make_unique<livekit::AudioProcessingModule>(apm);
            } catch (const std::exception& e) {
                qWarning() << "Voice: audio processing could not start:" << e.what();
                apm_.reset();
            }
            updateDelay();
        }

        if (inputChanged && source_) startInput();
        if (outputChanged && sink_) startOutput();
    }

    void setCapture(bool on) {
        if (on && !source_) startInput();
        else if (!on && source_) stopInput();
    }

    void setOutput(bool on) {
        if (on && !sink_) startOutput();
        else if (!on && sink_ && !mixer_->busy()) stopOutput();
        outputWanted_ = on;
    }

    void setSending(bool sending) {
        sending_ = sending;
        if (!sending) reportSpeaking(false);
    }

    void setPushHeld(bool held) { gate_.setPushHeld(held); }

    void setWithheld(bool withheld) { withheld_ = withheld; }

    void setMicSource(std::shared_ptr<livekit::AudioSource> source) { micSource_ = std::move(source); }

    void playTestSound() {
        mixer_->pushLocal(chime());
        if (!sink_) startOutput();
    }

    void restartInput() { if (source_) startInput(); }
    void restartOutput() { if (sink_) startOutput(); }

    void stopAll() {
        if (pump_) pump_->stop();
        stopInput();
        stopOutput();
        micSource_.reset();
        apm_.reset();
    }

private:
    void startInput() {
        stopInput();
        const QAudioDevice device = findDevice(QMediaDevices::audioInputs(), options_.inputDevice, QMediaDevices::defaultAudioInput());
        inFormat_ = pickFormat(device);
        inResampler_.setRates(inFormat_.sampleRate(), kRate);
        source_ = new QAudioSource(device, inFormat_, this);
        source_->setBufferSize(inFormat_.bytesForDuration(20'000));
        sourceIo_ = source_->start();
        if (!sourceIo_) {
            qWarning() << "Voice: the microphone did not start.";
            return;
        }

        connect(sourceIo_, &QIODevice::readyRead, this, &AudioWorker::readInput);
        updateDelay();
    }

    void startOutput() {
        stopOutput();
        const QAudioDevice device = findDevice(QMediaDevices::audioOutputs(), options_.outputDevice, QMediaDevices::defaultAudioOutput());
        outFormat_ = pickOutputFormat(device);
        outResampler_.setRates(kRate, outFormat_.sampleRate());
        outRightResampler_.setRates(kRate, outFormat_.sampleRate());
        sink_ = new QAudioSink(device, outFormat_, this);
        sink_->setBufferSize(outFormat_.bytesForDuration(40'000));
        sinkIo_ = sink_->start();
        if (!sinkIo_) {
            qWarning() << "Voice: the speakers did not start.";
            return;
        }

        pump_->start();
        updateDelay();
    }

    void stopInput() {
        if (source_) {
            source_->stop();
            delete source_;
            source_ = nullptr;
            sourceIo_ = nullptr;
        }
        micPending_.clear();
        reportSpeaking(false);
    }

    void stopOutput() {
        if (pump_) pump_->stop();
        if (sink_) {
            sink_->stop();
            delete sink_;
            sink_ = nullptr;
            sinkIo_ = nullptr;
        }
    }

    /** @brief Tells the echo canceller how far what the speakers play lags what the microphone hears. */
    void updateDelay() {
        if (!apm_) return;
        int delayMs = 10;
        if (sink_) delayMs += int(outFormat_.durationForBytes(sink_->bufferSize()) / 1000);
        if (source_) delayMs += int(inFormat_.durationForBytes(source_->bufferSize()) / 1000);
        apm_->setStreamDelayMs(delayMs);
    }

    void reportSpeaking(bool now) {
        if (now == speaking_) return;
        speaking_ = now;
        emit speaking(now);
    }

    void readInput() {
        if (!sourceIo_) return;
        const QByteArray bytes = sourceIo_->readAll();
        scratch_.clear();
        audio::deviceToMono(bytes.constData(), bytes.size(), inFormat_, scratch_);
        inResampler_.process(scratch_.data(), scratch_.size(), micPending_);

        // 10 ms at a time: the input volume, the processing, the gate, then out.
        std::size_t offset = 0;
        while (micPending_.size() - offset >= std::size_t(kFrameSamples)) {
            std::vector<std::int16_t> pcm(static_cast<std::size_t>(kFrameSamples));
            for (int i = 0; i < kFrameSamples; ++i)
                pcm[std::size_t(i)] = audio::toInt16(micPending_[offset + std::size_t(i)] * float(options_.inputGain));
            offset += std::size_t(kFrameSamples);

            livekit::AudioFrame frame(std::move(pcm), kRate, 1, kFrameSamples);
            try {
                if (apm_) apm_->processStream(frame);
            } catch (const std::exception&) {
                // A frame the processing refused goes on as it was.
            }

            float levels[kFrameSamples];
            const auto& processed = frame.data();
            for (int i = 0; i < kFrameSamples; ++i) levels[i] = float(processed[std::size_t(i)]) / 32768.0f;
            const double db = VoiceGate::levelDb(levels, std::size_t(kFrameSamples));
            const bool open = gate_.frame(db) && !withheld_;
            if (++levelFrames_ % kLevelEvery == 0) emit level(db);

            if (sending_ && micSource_) {
                reportSpeaking(open);
                try {
                    // A closed gate still sends, silence: the pace of packets says nothing.
                    if (open) micSource_->captureFrame(frame, 50);
                    else micSource_->captureFrame(livekit::AudioFrame(std::vector<std::int16_t>(std::size_t(kFrameSamples), 0), kRate, 1, kFrameSamples), 50);
                } catch (const std::exception&) {
                    // One frame lost; the next goes on.
                }
            }
        }
        micPending_.erase(micPending_.begin(), micPending_.begin() + std::ptrdiff_t(offset));
    }

    /** @brief Writes 10 ms blocks while the speakers have room; each is the echo canceller's reference first. */
    void feedOutput() {
        if (!sink_ || !sinkIo_) return;

        const qsizetype blockBytes = outFormat_.bytesForDuration(10'000);
        while (sink_->bytesFree() >= blockBytes) {
            float mixed[2 * kFrameSamples];
            mixer_->render(mixed, kFrameSamples);

            // The echo canceller hears what the speakers play, as one channel.
            float left[kFrameSamples];
            float right[kFrameSamples];
            std::vector<std::int16_t> pcm(static_cast<std::size_t>(kFrameSamples));
            for (int i = 0; i < kFrameSamples; ++i) {
                left[i] = mixed[2 * i];
                right[i] = mixed[2 * i + 1];
                pcm[std::size_t(i)] = audio::toInt16(0.5f * (left[i] + right[i]));
            }
            livekit::AudioFrame reverse(std::move(pcm), kRate, 1, kFrameSamples);
            try {
                if (apm_) apm_->processReverseStream(reverse);
            } catch (const std::exception&) {
            }

            outScratch_.clear();
            outRightScratch_.clear();
            outResampler_.process(left, kFrameSamples, outScratch_);
            outRightResampler_.process(right, kFrameSamples, outRightScratch_);
            const std::size_t n = std::min(outScratch_.size(), outRightScratch_.size());
            sinkIo_->write(audio::stereoToDevice(outScratch_.data(), outRightScratch_.data(), n, outFormat_));
        }

        // Only the test sound was playing, and it is over.
        if (!outputWanted_ && !mixer_->busy()) stopOutput();
    }

    std::shared_ptr<RemoteMixer> mixer_;
    std::unique_ptr<livekit::AudioProcessingModule> apm_;
    std::shared_ptr<livekit::AudioSource> micSource_;
    synapsys::voice::VoiceOptions options_;
    VoiceGate gate_;
    bool withheld_ = false;  ///< While who hears this device is changing: silence, whatever the gate says.

    QTimer* pump_ = nullptr;
    QAudioSource* source_ = nullptr;
    QIODevice* sourceIo_ = nullptr;
    QAudioSink* sink_ = nullptr;
    QIODevice* sinkIo_ = nullptr;
    QAudioFormat inFormat_;
    QAudioFormat outFormat_;
    audio::LinearResampler inResampler_;
    audio::LinearResampler outResampler_;
    audio::LinearResampler outRightResampler_;
    std::vector<float> scratch_;
    std::vector<float> micPending_;
    std::vector<float> outScratch_;
    std::vector<float> outRightScratch_;
    bool sending_ = false;
    bool speaking_ = false;
    bool outputWanted_ = false;
    quint64 levelFrames_ = 0;
};

// --- AudioPath ----------------------------------------------------------------

AudioPath::AudioPath(QObject* parent) : QObject(parent), mixer_(std::make_shared<RemoteMixer>()) {
    worker_ = new AudioWorker(mixer_);
    thread_.setObjectName(QStringLiteral("voice-audio"));
    worker_->moveToThread(&thread_);
    connect(&thread_, &QThread::finished, worker_, &QObject::deleteLater);
    connect(worker_, &AudioWorker::level, this, &AudioPath::level);
    connect(worker_, &AudioWorker::speaking, this, &AudioPath::speaking);
    thread_.start(QThread::TimeCriticalPriority);
    QMetaObject::invokeMethod(worker_, &AudioWorker::init, Qt::BlockingQueuedConnection);
    QMetaObject::invokeMethod(worker_, [w = worker_, o = options_] { w->configure(o); });

    // A headset unplugged mid-call: what is open again on what is there.
    connect(&devices_, &QMediaDevices::audioInputsChanged, this, [this] {
        QMetaObject::invokeMethod(worker_, &AudioWorker::restartInput);
    });
    connect(&devices_, &QMediaDevices::audioOutputsChanged, this, [this] {
        QMetaObject::invokeMethod(worker_, &AudioWorker::restartOutput);
    });
}

AudioPath::~AudioPath() {
    shutdown();
}

void AudioPath::setOptions(const VoiceOptions& options) {
    options_ = options;
    QMetaObject::invokeMethod(worker_, [w = worker_, options] { w->configure(options); });
}

void AudioPath::setSending(bool sending) {
    sending_ = sending;
    QMetaObject::invokeMethod(worker_, [w = worker_, sending, capture = sending_ || micTest_] {
        w->setSending(sending);
        w->setCapture(capture);
    });
}

void AudioPath::setPlaying(bool playing) {
    if (!playing) mixer_->clear();
    QMetaObject::invokeMethod(worker_, [w = worker_, playing] { w->setOutput(playing); });
}

void AudioPath::setWithheld(bool withheld) {
    QMetaObject::invokeMethod(worker_, [w = worker_, withheld] { w->setWithheld(withheld); });
}

void AudioPath::setPushHeld(bool held) {
    QMetaObject::invokeMethod(worker_, [w = worker_, held] { w->setPushHeld(held); });
}

void AudioPath::setMicTest(bool on) {
    micTest_ = on;
    QMetaObject::invokeMethod(worker_, [w = worker_, capture = sending_ || micTest_] { w->setCapture(capture); });
}

void AudioPath::playTestSound() {
    QMetaObject::invokeMethod(worker_, &AudioWorker::playTestSound);
}

std::shared_ptr<livekit::LocalAudioTrack> AudioPath::createMicTrack() {
    // queue_size_ms 0: real time, paced by the capture thread.
    auto source = std::make_shared<livekit::AudioSource>(kRate, 1, 0);
    QMetaObject::invokeMethod(worker_, [w = worker_, source] { w->setMicSource(source); }, Qt::BlockingQueuedConnection);
    return livekit::LocalAudioTrack::createLocalAudioTrack("mic", source);
}

void AudioPath::dropMicTrack() {
    QMetaObject::invokeMethod(worker_, [w = worker_] { w->setMicSource(nullptr); }, Qt::BlockingQueuedConnection);
}

void AudioPath::remoteSubscribed(quint64 userId, const QString& trackSid, const std::shared_ptr<livekit::Track>& track,
                                 bool streamSound) {
    if (!track) return;

    livekit::AudioStream::Options options;
    options.capacity = 50;  // 500 ms; older frames go if the mixer stalls.
    auto stream = livekit::AudioStream::fromTrack(track, options);
    readers_[trackSid] = std::unique_ptr<RemoteReader>(new RemoteReader{ { stream,
        [mixer = mixer_, trackSid, userId, streamSound](const livekit::AudioFrameEvent& ev) {
            mixer->push(trackSid, userId, ev.frame, streamSound);
        } } });
}

void AudioPath::remoteUnsubscribed(const QString& trackSid) {
    readers_.erase(trackSid);
    mixer_->remove(trackSid);
}

void AudioPath::clearRemote() {
    for (const auto& [sid, reader] : readers_) mixer_->remove(sid);
    readers_.clear();
}

void AudioPath::setGain(quint64 userId, double gain) {
    mixer_->setGain(userId, gain);
}

void AudioPath::setStreamGain(quint64 userId, double gain) {
    mixer_->setStreamGain(userId, gain);
}

void AudioPath::setRoute(const QSet<quint64>& sources, const QSet<quint64>& priority) {
    mixer_->setRoute(sources, priority);
}

QList<AudioDevice> AudioPath::inputDevices() const {
    return listed(QMediaDevices::audioInputs());
}

QList<AudioDevice> AudioPath::outputDevices() const {
    return listed(QMediaDevices::audioOutputs());
}

void AudioPath::shutdown() {
    clearRemote();
    if (!thread_.isRunning()) return;
    QMetaObject::invokeMethod(worker_, &AudioWorker::stopAll, Qt::BlockingQueuedConnection);
    thread_.quit();
    thread_.wait();
}

}

#include "AudioPath.moc"
