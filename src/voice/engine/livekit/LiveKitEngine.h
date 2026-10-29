#pragma once

#include "src/voice/engine/VoiceEngine.h"

#include <QHash>
#include <QThreadPool>

#include <memory>
#include <string>

class QTimer;

namespace livekit {
    class LocalAudioTrack;
    class RemoteTrackPublication;
    class Room;
    class Track;
}

namespace synapsys::voice::lk {

    class AudioPath;

    /**
     * @class LiveKitEngine
     * @brief VoiceEngine on LiveKit's C++ SDK.
     *
     * The SDK's callbacks arrive on its threads; the delegate copies what they
     * carry and replays it on the GUI thread, so everything here runs there.
     * The calls that block (connect, publish, disconnect) run in order on a
     * pool of one thread.
     *
     * Nothing is subscribed by itself: only the voices of people the server
     * lists in the call (setRoute()), and the microphone is published for its
     * audience alone; of what arrives, only the sources are played. A
     * participant LiveKit shows that the server does not list is neither heard
     * nor allowed to hear.
     */
    class LiveKitEngine final : public VoiceEngine {
        Q_OBJECT

    public:
        explicit LiveKitEngine(QObject* parent = nullptr);
        ~LiveKitEngine() override;

        void connectTo(const QString& url, const QString& token) override;
        void setKey(const QByteArray& key, int index) override;
        void disconnectFrom() override;
        State state() const override { return state_; }

        void setOptions(const VoiceOptions& options) override;
        void setMayTalk(bool mayTalk) override;
        void setMicMuted(bool muted) override;
        void setDeafened(bool deafened) override;
        void setPushToTalkHeld(bool held) override;
        void setWithheld(bool withheld) override;
        void setRoute(const VoiceRoute& route) override;
        void setBitrate(int kbps) override;
        void setPeerGain(quint64 userId, double gain) override;
        void setMicTest(bool on) override;
        void playTestSound() override;

        QList<AudioDevice> inputDevices() const override;
        QList<AudioDevice> outputDevices() const override;

    private:
        class Delegate;
        friend class Delegate;

        /** @brief A remote voice LiveKit announced. */
        struct Remote {
            quint64 userId = 0;
            bool audio = false;
            bool subscribed = false;
            bool reask = false;   ///< Allowed again: ask once more after LiveKit's own new subscription (see setRoute()).
            std::shared_ptr<livekit::RemoteTrackPublication> publication;
            std::shared_ptr<livekit::Track> track;  ///< While subscribed.
        };

        void setState(State state);
        void finish(const QString& reason, bool failedToJoin);
        void publishMic();
        void unpublishMic();
        void applySending();
        void applyPermissions();
        void applySubscription(const QString& sid);
        void askAgain(const QString& sid, int delayMs);
        void pollRoundTrip();
        void checkConstantBitrate();
        void applyWithheld();

        // Replayed on the GUI thread.
        void onConnected(bool ok, const QString& error, const QList<QPair<QString, Remote>>& present);
        /** @brief Finds what @p identity publishes; its own event may not say. */
        void lookUp(const std::string& identity);
        void onPublished(const QString& sid, const Remote& remote);
        void onUnpublished(const QString& sid);
        void onSubscribed(const QString& sid, quint64 userId, const std::shared_ptr<livekit::Track>& track);
        void onUnsubscribed(const QString& sid);
        void onSpeakers(const QStringList& identities);
        void onDisconnected(const QString& reason);

        std::unique_ptr<Delegate> delegate_;
        std::unique_ptr<livekit::Room> room_;
        AudioPath* audio_ = nullptr;
        std::shared_ptr<livekit::LocalAudioTrack> micTrack_;
        QThreadPool sdk_;
        QTimer* roundTripTimer_ = nullptr;
        QTimer* bitrateTimer_ = nullptr;

        State state_ = State::Idle;
        bool keyed_ = false;
        bool leaving_ = false;
        bool mayTalk_ = false;
        bool micMuted_ = false;
        bool deafened_ = false;
        bool micLive_ = false;
        bool callerWithheld_ = false;   ///< setWithheld(): who hears this device is changing.
        bool constantBitrate_ = false;  ///< The published microphone is known to go out at a constant bitrate.
        bool bitrateRefused_ = false;   ///< It could not: no microphone for the rest of the call.
        int bitrateChecks_ = 0;
        VoiceRoute route_;
        int bitrateKbps_ = 96;
        QHash<QString, Remote> remotes_;  ///< By track sid.
    };

}
