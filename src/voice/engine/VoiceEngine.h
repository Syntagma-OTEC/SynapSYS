#pragma once

#include "src/voice/call/CallPeers.h"
#include "src/voice/engine/VideoFrames.h"

#include <QByteArray>
#include <QHash>
#include <QCapturableWindow>
#include <QList>
#include <QObject>
#include <QSet>
#include <QSize>
#include <QString>

#include <memory>

namespace synapsys::voice {

    /** @brief A microphone or a speaker, as the system names it. */
    struct AudioDevice {
        QString id;    ///< Empty for the system default.
        QString name;
    };

    /** @brief How someone wants to sound and hear; the Voice and video settings. */
    struct VoiceOptions {
        QString inputDevice;              ///< Empty: the system default.
        QString outputDevice;             ///< Likewise.
        double inputGain = 1.0;           ///< 0 to 2, applied before anything else.
        bool voiceActivity = true;        ///< Else push to talk.
        double activityThresholdDb = -50; ///< Where voice activity opens the microphone, in dBFS.
        bool echoCancellation = true;
        bool noiseSuppression = true;
        bool autoGain = true;
        bool hardwareVideo = true;        ///< Camera and screen through the graphics card's encoder when there is one.

        bool operator==(const VoiceOptions& o) const {
            return inputDevice == o.inputDevice && outputDevice == o.outputDevice && inputGain == o.inputGain
                && voiceActivity == o.voiceActivity && activityThresholdDb == o.activityThresholdDb
                && echoCancellation == o.echoCancellation && noiseSuppression == o.noiseSuppression
                && autoGain == o.autoGain && hardwareVideo == o.hardwareVideo;
        }
        bool operator!=(const VoiceOptions& o) const { return !(*this == o); }
    };

    /**
     * @brief Who this device hears and is heard by in its call, as the server routes it.
     *
     * The server works the route out from rooms and held talk keys; the engine
     * enforces both ends of it: the microphone is allowed only to the audience,
     * and only the sources are played, whatever else arrives.
     */
    struct VoiceRoute {
        QSet<quint64> members;   ///< Everyone else in the call: their voices are asked for.
        QSet<quint64> audience;  ///< May hear this device.
        QSet<quint64> sources;   ///< Played.
        QSet<quint64> priority;  ///< Priority speakers of this room: everyone else is turned down while they talk.
        QSet<quint64> screenAudience;  ///< May receive this device's pictures and their sound.

        bool operator==(const VoiceRoute& o) const {
            return members == o.members && audience == o.audience && sources == o.sources && priority == o.priority
                && screenAudience == o.screenAudience;
        }
        bool operator!=(const VoiceRoute& o) const { return !(*this == o); }
    };

    /** @brief How large a picture goes out at most: the channel's cap, or less if the sender picked less. */
    struct VideoQuality {
        QSize box{ 1920, 1080 };  ///< The picture is scaled down into it, never up.
        int fps = 30;
        int maxKbps = 3500;       ///< The top layer's bitrate.
    };

    /** @brief What to show: a whole screen, one window, or a camera. */
    struct VideoSource {
        enum class Kind : quint8 { Screen, Window, Camera };
        Kind kind = Kind::Screen;
        int screen = 0;               ///< Index into QGuiApplication::screens().
        QCapturableWindow window;
        quint64 nativeWindow = 0;     ///< On X11, the window's own id (x11::shareableWindows()); then window is unused.
        QByteArray camera;            ///< A QCameraDevice id; empty: the default camera.
        bool sound = false;           ///< A screen or window: its sound goes with it (streamSoundAvailable()).
        qint64 soundPid = 0;          ///< A window: its program's process, whose sound it brings; 0 for a screen's.
    };

    /**
     * @brief How a DM call with someone on a linked server is reached (17g-4); default for every other call.
     *
     * Hosted here, only the peer's identity reads differently. Hosted by the peer's server, the signalling goes
     * through the home server (VoiceTunnel's home mode) and the media only through this server's relay: the
     * media server never sees this device's address.
     */
    struct CallReach {
        bool remote = false;        ///< A call across servers: one peer connection each way, as the tunnel expects.
        QString hostTag;            ///< The hosting server's tag when it is the peer's; empty when this server hosts.
        QString ownTag;             ///< A hub call hosted elsewhere (17g-6c): this server's tag there; its people read as ids here.
        QList<RelayServer> relay;   ///< When not empty: relay only, through exactly these ICE servers.
    };

    /** @brief How large to receive someone's picture: the size the sender sends closest to it. */
    enum class VideoSize : quint8 { Small, Medium, Full };

    /** @brief One picture to receive. */
    struct VideoWant {
        quint64 userId = 0;
        VideoKind kind = VideoKind::Screen;
        VideoSize size = VideoSize::Medium;

        bool operator==(const VideoWant& o) const { return userId == o.userId && kind == o.kind && size == o.size; }
    };

    /**
     * @class VoiceEngine
     * @brief One call's sound: the connection to the media server, the microphone, the speakers.
     *
     * The rest of the client sees calls only through this class; the LiveKit
     * SDK stays behind it (src/voice/engine/livekit), or a stand-in for builds
     * without voice (src/voice/engine/stub). Every method is called on the GUI
     * thread and every signal arrives there.
     *
     * People are account ids here. The engine knows them at the media server as
     * "u<id>" and passes on nothing else about them. In a DM call with someone on
     * a linked server they are the numbers the message models use (CallPeers.h).
     *
     * The microphone is published only once setKey() has given the call's key:
     * nothing leaves this device unencrypted, nor under a key the others lack.
     */
    class VoiceEngine : public QObject {
        Q_OBJECT

    public:
        /** @brief Where the connection stands. */
        enum class State { Idle, Connecting, Connected, Reconnecting };

        /** @return Whether this build can make calls at all. */
        static bool available();

        /** @return Whether a shared screen or window can bring its sound (PipeWire). */
        static bool streamSoundAvailable();

        /** @return The graphics card's video encoder pictures can go through ("VA-API", "NVENC"); empty for none. */
        static QString hardwareVideoEncoder();

        /** @return A new engine; the stand-in in builds without voice. */
        static std::unique_ptr<VoiceEngine> create(QObject* parent = nullptr);

        using QObject::QObject;
        ~VoiceEngine() override = default;

        /** @brief Joins the call the ticket is for; ends in connected() or failed(). */
        void connectTo(const QString& url, const QString& token) { connectTo(url, token, CallReach{}); }

        /** @brief Likewise, for a DM call across servers as @p reach says (17g-4). */
        virtual void connectTo(const QString& url, const QString& token, const CallReach& reach) = 0;

        /** @brief The call's key and its index; the first one publishes the microphone. A later one replaces it. */
        virtual void setKey(const QByteArray& key, int index) = 0;

        /** @brief Leaves the call; ends in disconnected(). Nothing happens when not in one. */
        virtual void disconnectFrom() = 0;

        virtual State state() const = 0;

        /** @brief The settings; applied at once, also during a call. */
        virtual void setOptions(const VoiceOptions& options) = 0;

        /** @brief Whether the microphone may be published at all (Speak, and no moderator's mute). */
        virtual void setMayTalk(bool mayTalk) = 0;

        virtual void setMicMuted(bool muted) = 0;
        virtual void setDeafened(bool deafened) = 0;

        /** @brief The push-to-talk key, held or let go. */
        virtual void setPushToTalkHeld(bool held) = 0;

        /**
         * @brief While who hears this device is changing (a talk key went down or up): silence goes out,
         *        so nothing meant for some reaches the others.
         */
        virtual void setWithheld(bool withheld) = 0;

        /** @brief Who is heard and who may hear; see VoiceRoute. Before the first one, nobody either way. */
        virtual void setRoute(const VoiceRoute& route) = 0;

        /** @brief The call's voice bitrate, in kbps; a change sends the microphone again. */
        virtual void setBitrate(int kbps) = 0;

        /** @brief How loud someone is for this device: 0 is muted for me, 1 as they come, up to 2. */
        virtual void setPeerGain(quint64 userId, double gain) = 0;

        /** @brief Measures the microphone outside a call, for the settings' meter; levels come as inputLevel(). */
        virtual void setMicTest(bool on) = 0;

        /** @brief Plays a short sound on the chosen speakers. */
        virtual void playTestSound() = 0;

        virtual QList<AudioDevice> inputDevices() const = 0;
        virtual QList<AudioDevice> outputDevices() const = 0;

        // --- Pictures (streaming channels) ---------------------------------
        //
        // A picture goes out only once the server granted it (CALL_STREAM)
        // and the call's key is known, encrypted like the voice. Several
        // sizes go out (simulcast) with the full one on top; each viewer
        // receives the size it asks for in setWatched().

        /** @brief Shows @p source (a screen or a window), replacing what was shown; ends in videoStarted() or videoStopped(). */
        virtual void startScreen(const VideoSource& source, const VideoQuality& quality) = 0;
        virtual void stopScreen() = 0;

        /** @brief Shows a camera; likewise. */
        virtual void startCamera(const VideoSource& source, const VideoQuality& quality) = 0;
        virtual void stopCamera() = 0;

        /** @brief The pictures to receive, and how large; every other is not received at all. */
        virtual void setWatched(const QList<VideoWant>& wants) = 0;

        /** @brief Whose stream sound to receive, each at its volume (0 to 2); every other is not received at all. */
        virtual void setStreamSound(const QHash<quint64, double>& gains) = 0;

        /** @return Whether @p userId's stream carries sound now, as LiveKit announces it. */
        virtual bool hasStreamSound(quint64 userId) const = 0;

        /** @return Whether @p userId sends a picture of @p kind now, as LiveKit announces it (DM calls have no server list). */
        virtual bool sends(quint64 userId, VideoKind kind) const = 0;

        /** @return Who else is in the media server's room now, whatever they send. */
        virtual QSet<quint64> peers() const = 0;

        /** @brief The newest frame of each picture received, and of this device's own (account 0). */
        VideoFrames& frames() { return frames_; }

    signals:
        void connected();
        void failed(const QString& reason);
        void disconnected(const QString& reason);
        void stateChanged(synapsys::voice::VoiceEngine::State state);

        /** @brief The others talking now. */
        void speakersChanged(const QSet<quint64>& userIds);

        /** @brief Whether this device's microphone is sending voice now. */
        void localSpeaking(bool speaking);

        /** @brief The microphone's level, in dBFS, about 20 times a second while measured. */
        void inputLevel(double db);

        /** @brief Someone's frames cannot be read: a key mismatch. */
        void decryptionFailed(quint64 userId);

        /** @brief How long a round trip to the media server takes, every few seconds. */
        void roundTrip(int ms);

        /** @brief A picture of this device goes out now. */
        void videoStarted(synapsys::voice::VideoKind kind);

        /** @brief One stopped going out: asked to, or the capture ended (@p reason empty when asked to). */
        void videoStopped(synapsys::voice::VideoKind kind, const QString& reason);

        /** @brief Who sends which picture, or a stream's sound, now, as LiveKit announces them. */
        void videosChanged();

        /** @brief Someone came into the media server's room or left it; see peers(). */
        void peersChanged();

        /** @brief This device's stream sound could not be read; the picture goes on without it. */
        void streamSoundFailed(const QString& reason);

        /**
         * @brief The microphone was taken back for the rest of the call: voice could not be sent at a
         *        constant bitrate, which would show anyone on the way when this device speaks.
         */
        void constantBitrateMissing();

    private:
        VideoFrames frames_;
    };

}
