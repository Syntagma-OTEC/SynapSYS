#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QVector>

#include <memory>

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }
namespace synapsys::voice { class VoiceEngine; }

namespace synapsys::controller {

    class MessageController;

    /** @brief One person in a call, as the server lists them. */
    struct CallMember {
        quint64 userId = 0;
        bool muted = false;           ///< By themselves.
        bool deafened = false;        ///< By themselves.
        bool serverMuted = false;     ///< By a moderator, in every call.
        bool serverDeafened = false;  ///< Likewise.
    };

    /**
     * @class VoiceController
     * @brief Calls in voice channels: who is in which, joining and leaving, muting, and the engine that carries the sound.
     *
     * Joining goes ticket (MAGIC_CALL_TICKET) → the media server
     * (VoiceEngine::connectTo) → MAGIC_CALL_JOINED, whose answer carries the
     * call's key; only then does the microphone go out. Who is in each call
     * comes from MAGIC_CALL_LIST after login and MAGIC_CALL_UPDATE after that;
     * the engine hears and is heard by those people only.
     *
     * The push-to-talk and mute keys work while the window has focus.
     */
    class VoiceController : public QObject {
        Q_OBJECT

    public:
        /** @brief Where this device stands with a call. */
        enum class Phase { Out, Ticket, Connecting, Joining, In };

        /** @brief Most people a call lists that are taken in; the server's cap is 99. */
        static constexpr int kMaxMembersRead = 200;

        VoiceController(MessageController* messageController, network::SocketManager* socketManager,
                        session::ClientSession* session, ui::IUserPrompts* prompts, QObject* parent = nullptr);
        ~VoiceController() override;

        void connectSignals();

        /** @return Whether this build can make calls. */
        bool available() const;

        Phase phase() const { return phase_; }

        /** @return The channel of the call this device is in or joining; 0 when out. */
        quint64 channel() const { return channel_; }

        /** @return Who is in @p channelId's call, as last listed. */
        QVector<CallMember> members(quint64 channelId) const { return calls_.value(channelId); }

        bool speaking(quint64 userId) const { return speaking_.contains(userId); }

        /** @return Whether the media connection is finding its way back after a drop. */
        bool reconnecting() const;
        bool muted() const { return muted_; }
        bool deafened() const { return deafened_; }

        /** @return The last round trip to the media server, in ms; -1 before the first. */
        int roundTripMs() const { return roundTripMs_; }

        voice::VoiceEngine* engine() const { return engine_.get(); }

        /** @brief Joins @p channelId's call, leaving any other first. */
        void join(quint64 channelId);
        void leave();
        void setMuted(bool muted);
        void setDeafened(bool deafened);

        /** @brief How loud @p userId is for this device, kept on it. */
        void setVolume(quint64 userId, double gain);
        void setMutedForMe(quint64 userId, bool muted);

        /** @brief A moderator's action on @p userId in @p channelId's call: mute, unmute, deafen, undeafen, disconnect. */
        void moderate(quint64 channelId, quint64 userId, const QString& action);

        /** @brief The Voice and video settings changed: applied at once. */
        void reloadSettings();

    signals:
        /** @brief Who is in @p channelId's call changed; 0 for every call at once. */
        void callsChanged(quint64 channelId);

        /** @brief The phase, the mute or deafen, or the round trip changed. */
        void stateChanged();

        void speakingChanged();

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        void handleFrame(quint32 magic, const QJsonObject& obj);
        void onTicket(const QJsonObject& obj);
        void onJoined(const QJsonObject& obj);
        void onUpdate(const QJsonObject& obj);
        void onList(const QJsonObject& obj);
        void onKey(const QJsonObject& obj);
        void onEnded(const QJsonObject& obj);
        void onRefused(quint32 magic, const QJsonObject& obj);

        void engineConnected();
        void engineGone(const QString& reason, bool failed);

        /** @brief Back to out of any call, here only. */
        void reset();

        /** @brief What the engine may do now: hear whom, talk or not. */
        void applyToEngine();

        void sendSelf();
        void send(quint32 magic, const QJsonObject& body);
        void setPhase(Phase phase);
        QString text(const char* key) const;

        MessageController* messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        ui::IUserPrompts* prompts_;
        std::unique_ptr<voice::VoiceEngine> engine_;

        Phase phase_ = Phase::Out;
        quint64 channel_ = 0;
        quint64 pendingJoin_ = 0;  ///< A call to join once the engine has let go of the last one.
        bool muted_ = false;
        bool deafened_ = false;
        bool pushHeld_ = false;
        int roundTripMs_ = -1;
        QHash<quint64, QVector<CallMember>> calls_;
        QSet<quint64> speaking_;
        QSet<quint64> remoteSpeaking_;
    };

}
