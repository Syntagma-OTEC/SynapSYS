#pragma once

#include "src/voice/engine/VoiceEngine.h"

#include <QMediaDevices>
#include <QObject>
#include <QSet>
#include <QString>
#include <QThread>

#include <map>
#include <memory>

namespace livekit {
    class AudioSource;
    class LocalAudioTrack;
    class Track;
}

namespace synapsys::voice::lk {

    class AudioWorker;
    class RemoteMixer;
    struct RemoteReader;

    /**
     * @class AudioPath
     * @brief The microphone and the speakers, through Qt's devices and WebRTC's audio processing.
     *
     * Microphone: QAudioSource, the input volume, echo cancellation, noise
     * suppression and automatic volume (LiveKit's AudioProcessingModule), the
     * voice gate, then the call's AudioSource. Speakers: every remote voice and
     * stream sound as PCM, mixed with a gain per person (one for the voice, one
     * for the stream), given to the echo canceller as what the speakers play,
     * then QAudioSink.
     *
     * The devices live on a thread of their own. Capture runs only while it is
     * needed: in a call with the microphone open to talking, or while the
     * settings measure it; muted or deafened, it stops, and costs nothing.
     */
    class AudioPath : public QObject {
        Q_OBJECT

    public:
        explicit AudioPath(QObject* parent = nullptr);
        ~AudioPath() override;

        void setOptions(const VoiceOptions& options);

        /** @brief Whether this device sends its voice now: in a call, may talk, not muted or deafened. */
        void setSending(bool sending);

        /** @brief Whether the speakers play the call. */
        void setPlaying(bool playing);

        void setPushHeld(bool held);

        /** @brief While true the microphone sends silence, open or not. */
        void setWithheld(bool withheld);
        void setMicTest(bool on);
        void playTestSound();

        /** @brief A track for the call; frames reach it only once the key is in (see VoiceEngine::setKey). */
        std::shared_ptr<livekit::LocalAudioTrack> createMicTrack();

        /** @brief Drops the call's microphone source; capture for the meter may go on. */
        void dropMicTrack();

        /** @param streamSound A stream's own sound: its own volume, and played whatever the voice route says. */
        void remoteSubscribed(quint64 userId, const QString& trackSid, const std::shared_ptr<livekit::Track>& track,
                              bool streamSound = false);
        void remoteUnsubscribed(const QString& trackSid);
        void clearRemote();
        void setGain(quint64 userId, double gain);

        /** @brief How loud @p userId's stream sound is; apart from their voice. */
        void setStreamGain(quint64 userId, double gain);

        /** @brief Whom to play, and the priority speakers who turn the rest down while they talk. */
        void setRoute(const QSet<quint64>& sources, const QSet<quint64>& priority);

        QList<AudioDevice> inputDevices() const;
        QList<AudioDevice> outputDevices() const;

        /** @brief Stops everything and the thread; before the room goes. */
        void shutdown();

    signals:
        void level(double db);
        void speaking(bool speaking);

    private:
        void restartDevices();

        std::shared_ptr<RemoteMixer> mixer_;
        AudioWorker* worker_ = nullptr;
        QThread thread_;
        QMediaDevices devices_;
        VoiceOptions options_;
        bool sending_ = false;
        bool micTest_ = false;
        std::map<QString, std::unique_ptr<RemoteReader>> readers_;  ///< By track sid.
    };

}
