#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QSet>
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

        bool operator==(const VoiceRoute& o) const {
            return members == o.members && audience == o.audience && sources == o.sources && priority == o.priority;
        }
        bool operator!=(const VoiceRoute& o) const { return !(*this == o); }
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
     * "u<id>" and passes on nothing else about them.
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

        /** @return A new engine; the stand-in in builds without voice. */
        static std::unique_ptr<VoiceEngine> create(QObject* parent = nullptr);

        using QObject::QObject;
        ~VoiceEngine() override = default;

        /** @brief Joins the call the ticket is for; ends in connected() or failed(). */
        virtual void connectTo(const QString& url, const QString& token) = 0;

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

        /**
         * @brief The microphone was taken back for the rest of the call: voice could not be sent at a
         *        constant bitrate, which would show anyone on the way when this device speaks.
         */
        void constantBitrateMissing();
    };

}
