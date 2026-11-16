#pragma once

#include "src/voice/engine/TrackPermissions.h"
#include "src/voice/engine/VoiceEngine.h"
#include "SoundCapture.h"

#include <QHash>
#include <QThreadPool>

#include <memory>
#include <optional>
#include <string>

class QTimer;

namespace livekit {
    class LocalAudioTrack;
    class LocalVideoTrack;
    class VideoStream;
    struct VideoFrameEvent;
    class RemoteTrackPublication;
    class Room;
    class Track;
}

namespace synapsys::voice::lk {

    class AudioPath;
    class VideoPublisher;
    template <class Stream, class Event> class StreamReader;
    class SoundFeed;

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

        using VoiceEngine::connectTo;
        void connectTo(const QString& url, const QString& token, const CallReach& reach) override;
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

        void startScreen(const VideoSource& source, const VideoQuality& quality) override;
        void stopScreen() override;
        void startCamera(const VideoSource& source, const VideoQuality& quality) override;
        void stopCamera() override;
        void setWatched(const QList<VideoWant>& wants) override;
        void setStreamSound(const QHash<quint64, double>& gains) override;
        bool hasStreamSound(quint64 userId) const override;
        QSet<quint64> peers() const override { return peers_; }
        bool sends(quint64 userId, VideoKind kind) const override;

    private:
        class Delegate;
        friend class Delegate;

        /** @brief A remote voice LiveKit announced. */
        struct Remote {
            quint64 userId = 0;
            bool audio = false;
            int source = 0;       ///< livekit::TrackSource.
            int quality = -1;     ///< A picture's livekit::VideoQuality as last asked; -1: not yet.
            bool subscribed = false;
            bool oversized = false;  ///< A picture whose frames were beyond the size limit: no longer received.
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

        /** @brief This device's picture of @p kind: its publisher, made on first use. */
        VideoPublisher* publisher(VideoKind kind);
        void startVideo(VideoKind kind, const VideoSource& source, const VideoQuality& quality);
        void stopVideo(VideoKind kind, const QString& reason);
        /** @brief Publishes the picture of @p kind once there is a track, a key and a connection. */
        void publishVideo(VideoKind kind);
        void unpublishVideo(VideoKind kind);
        /** @brief The wanted entry for a remote picture, if it is wanted. */
        const VideoWant* wantFor(const Remote& r) const;
        void startReader(const QString& sid, quint64 userId, VideoKind kind, const std::shared_ptr<livekit::Track>& track);
        /** @brief Asks for a subscribed picture's size; LiveKit ignores it before the subscription stands. */
        void askQuality(const QString& sid);

        /** @brief The shared screen's or window's sound, as @p source asks: started, retargeted, or stopped. */
        void startSound(const VideoSource& source);
        void stopSound();

        /** @brief Publishes the stream sound once there is a track, a key and a connection; reading starts then. */
        void publishSound();
        void unpublishSound();

        // Replayed on the GUI thread.
        void onConnected(bool ok, const QString& error, const QList<QPair<QString, Remote>>& present,
                         const QHash<QString, quint64>& people);
        void onPeer(const QString& identity, quint64 userId, bool here);
        /** @brief Finds what @p identity publishes; its own event may not say. */
        void lookUp(const std::string& identity);
        void onPublished(const QString& sid, const Remote& remote);
        void onUnpublished(const QString& sid);
        void onSubscribed(const QString& sid, quint64 userId, const std::shared_ptr<livekit::Track>& track);
        void onUnsubscribed(const QString& sid);
        void onOversized(const QString& sid);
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
        callpeers::IdentityTags hostTag_;  ///< CallReach's tags of the call joined last: whose identities are remote.
        bool keyed_ = false;
        bool leaving_ = false;
        bool mayTalk_ = false;
        bool micMuted_ = false;
        bool deafened_ = false;
        bool hardwareVideo_ = true;  ///< VoiceOptions::hardwareVideo; taken up the next time a picture is published.
        bool micLive_ = false;
        bool callerWithheld_ = false;   ///< setWithheld(): who hears this device is changing.
        bool constantBitrate_ = false;  ///< The published microphone is known to go out at a constant bitrate.
        bool bitrateRefused_ = false;   ///< It could not: no microphone for the rest of the call.
        int bitrateChecks_ = 0;
        VoiceRoute route_;
        std::optional<QVector<TrackPermission>> lastPermissions_;  ///< As last sent to LiveKit for this room.
        QString micSid_;  ///< The microphone's track, once published: some may hear it without seeing the pictures.
        int bitrateKbps_ = 96;
        QHash<QString, Remote> remotes_;  ///< By track sid.
        QSet<quint64> peers_;             ///< Who else is in the room.
        QHash<QString, quint64> identities_;  ///< Their identities in the room: permissions name these, a DM call's carry a device or slot.

        /** @brief This device's pictures: Screen at 0, Camera at 1. */
        struct OwnVideo {
            VideoPublisher* publisher = nullptr;
            std::shared_ptr<livekit::LocalVideoTrack> track;  ///< Once the first frame came.
            QString sid;                                      ///< Once published.
            bool publishing = false;
        };
        OwnVideo video_[2];

        /** @brief This device's stream sound: read from PipeWire, sent beside its screen. */
        struct OwnSound {
            std::unique_ptr<SoundCapture> capture;
            std::shared_ptr<SoundFeed> feed;
            std::shared_ptr<livekit::LocalAudioTrack> track;
            SoundCapture::Target target;
            QString sid;           ///< Once published.
            bool publishing = false;
        };
        OwnSound sound_;
        QHash<quint64, double> streamGains_;  ///< Whose stream sound is received, at what volume.
        QList<VideoWant> wants_;
        using VideoReader = StreamReader<livekit::VideoStream, livekit::VideoFrameEvent>;
        QHash<QString, std::shared_ptr<VideoReader>> readers_;  ///< By track sid, while subscribed.
    };

}
