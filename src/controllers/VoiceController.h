#pragma once

#include "src/controllers/hub/HubWire.h"
#include "src/voice/engine/VoiceEngine.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QUrl>
#include <QVector>

#include <functional>
#include <memory>
#include <optional>

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }
namespace synapsys::voice { class VoiceTunnel; }

class QKeyEvent;
class QKeySequence;
class QTimer;

namespace synapsys::controller {

    class MessageController;

    /** @brief One person in a call, as the server lists them. */
    struct CallMember {
        quint64 userId = 0;
        bool muted = false;           ///< By themselves.
        bool deafened = false;        ///< By themselves.
        bool serverMuted = false;     ///< By a moderator, in every call.
        bool serverDeafened = false;  ///< Likewise.
        quint64 roomId = 0;           ///< 0: the lobby.
        bool broadcasting = false;    ///< Talking to every room now.
        bool priority = false;        ///< Holding the priority speaker key now.
        bool voice = true;            ///< Talking along; false: only watching (streaming channels).
        bool screen = false;          ///< Showing a screen or a window.
        bool camera = false;          ///< Showing their camera.
        QString title;                ///< Their stream's title; may be empty.
        qint64 liveSinceMs = 0;       ///< When they went live; 0 while not.
        bool onStage = false;         ///< In a stage room: heard by it. Off it, only listening.
        bool stageRole = false;       ///< On stage for a speaker role, not brought up by a moderator.
        qint64 handSinceMs = 0;       ///< When they raised a hand; 0 for none.
        quint64 watching = 0;         ///< In a voice room: whose shared screen they watch; 0 for none.

        bool live() const { return screen || camera; }
    };

    /** @brief A room of a voice channel, as the server lists it. */
    struct VoiceRoomInfo {
        quint64 id = 0;
        QString name;
        int limit = 0;               ///< 0: no limit.
        QVector<quint64> roles;      ///< Empty: everyone who may connect.
        bool pttOnly = false;
        bool temporary = false;
        quint64 createdBy = 0;
        bool stage = false;              ///< Speakers and an audience; limit is then the audience's.
        QVector<quint64> speakerRoles;   ///< Holders go straight on stage.
        int maxSpeakers = 6;
        bool hands = true;               ///< Whether the audience may raise a hand.
    };

    /** @brief A voice channel's settings and rooms. */
    struct VoiceChannelSetup {
        int bitrate = 96;            ///< kbps.
        bool tempRooms = true;
        int maxRooms = 25;
        int defaultLimit = 0;
        int videoCap = 2;            ///< Streaming: 0 720p30, 1 1080p30, 2 1080p60.
        int maxStreams = 16;         ///< Streaming: most people live at once.
        QVector<VoiceRoomInfo> rooms;
        bool known = false;          ///< Whether the server has said yet.

        /** @return Room @p id, or nullptr; the lobby is never in the list. */
        const VoiceRoomInfo* room(quint64 id) const {
            for (const VoiceRoomInfo& r : rooms)
                if (r.id == id) return &r;
            return nullptr;
        }
    };

    /** @brief Where a hub call is (17g-6c): a voice or streaming channel of a Plexus Hub. */
    struct HubCallPlace {
        QString hostFp;              ///< The host's fingerprint; empty for a hub hosted here.
        QString hub;
        QString channel;
        bool streaming = false;      ///< A streaming channel (watchers, streams); else a voice channel (one screen).

        /** @return Its key in maps: hubwire::channelKey(). */
        QString key() const { return hubwire::channelKey(hostFp, hub, channel); }
        /** @return Its hub's key: hubwire::hubKey(). */
        QString hubKey() const { return hubwire::hubKey(hostFp, hub); }
        bool isEmpty() const { return hub.isEmpty(); }
        bool operator==(const HubCallPlace& o) const { return hostFp == o.hostFp && hub == o.hub && channel == o.channel; }
        bool operator!=(const HubCallPlace& o) const { return !(*this == o); }
    };

    /**
     * @brief What a hub call needs from the hub side (HubController), asked when needed.
     *
     * A hub call's people are global ids (fp, userId); the engine and the views name them by number (hubwire::callNumber()).
     */
    struct HubCallSide {
        /** @return A participant's number in a hub; 0 when their server's key is not known. */
        std::function<quint64(const QString& hubKey, const QString& fp, const QString& userId)> number;
        /** @return The call key the host sealed to this account's card key; nullopt when it does not open. */
        std::function<std::optional<QByteArray>(const QByteArray& sealed)> openKey;
        /** @return The tag (peer::tagOfServerKey) of a host's key; empty when it is not known. */
        std::function<QString(const QString& hostFp)> hostTag;
        /** @return This server's tag (peer::tagOfServerKey of its own key). */
        std::function<QString()> ownTag;
        /** @return This server's fingerprint (64 hex). */
        std::function<QString()> ownFp;
        /** @return A host's identity key (this server's own for ""); empty when it is not known. */
        std::function<QByteArray(const QString& hostFp)> hostKey;
        /** @return Whether a hub this member joined has this call channel; frames for anything else are dropped. */
        std::function<bool(const QString& hubKey, const QString& channel)> isCallChannel;
    };

    /**
     * @class VoiceController
     * @brief Calls in voice channels: who is in which, joining and leaving, muting, and the engine that carries the sound.
     *
     * Joining goes ticket (MAGIC_CALL_TICKET) → the media server
     * (VoiceEngine::connectTo) → MAGIC_CALL_JOINED, whose answer carries the
     * call's key; only then does the microphone go out. Who is in each call
     * comes from MAGIC_CALL_LIST after login and MAGIC_CALL_UPDATE after that.
     * Whom this device hears and is heard by comes from MAGIC_CALL_ROUTE: the
     * server works it out from rooms and held talk keys, the engine keeps to it.
     *
     * Talk keys (priority speaker, broadcast, whisper) change the route while
     * held. The change asks the server first; until it answers, the microphone
     * sends silence, so the first words of a whisper never reach the room.
     *
     * The keys work while the window has focus; a key without Ctrl, Alt or
     * Meta does nothing while a text field has it, so typing stays typing.
     */
    class VoiceController : public QObject {
        Q_OBJECT

    public:
        /** @brief Where this device stands with a call. */
        enum class Phase { Out, Ticket, Connecting, Joining, In };

        /** @brief Most people a call lists that are taken in; the server's cap is 250. */
        static constexpr int kMaxMembersRead = 250;

        /** @brief The most certificate fingerprints read from a ticket. */
        static constexpr int kMaxTlsPins = 4;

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

        /**
         * @brief Joins @p channelId's call, leaving any other first.
         * @param voice false: only watch a streaming channel, the microphone stays off.
         */
        void join(quint64 channelId, bool voice = true);

        /** @return Whether this device talks in its call (false: only watching). */
        bool inVoice() const;

        /** @brief Joins the talk of the streaming channel this device watches, or leaves it watching. */
        void setVoiceJoined(bool on);

        /** @return The picture each streaming quality (0 720p30, 1 1080p30, 2 1080p60) sends at most. */
        static voice::VideoQuality videoQuality(int level);

        /**
         * @brief Goes live in the streaming channel this device is in (joining it to watch first if needed).
         * @param screen What to share, if anything; @param camera likewise.
         * @param level 0 to 2, kept under the channel's cap.
         */
        void goLive(quint64 channelId, const std::optional<voice::VideoSource>& screen,
                    const std::optional<voice::VideoSource>& camera, int level, const QString& title);

        /** @brief Stops one picture this device shows; the stream ends with the last. */
        void stopLive(voice::VideoKind kind);

        // --- DM calls ----------------------------------------------------------------
        //
        // A DM call has no channel: the server gives a ticket for the room of the two
        // of them (CALL_DM_TICKET) and nothing else; the key comes from the caller,
        // sealed in the conversation (DmCallController), and the room holds only them.
        //
        // With someone on a linked server (17g-4) the call lives on one of the two
        // servers' LiveKit: hosted here, the ticket is as for a local call; hosted
        // there, this device reaches it only through its home server (the tunnel's
        // home mode) and its media only through this server's relay.

        /**
         * @brief Joins the call with @p peer (a DM store key) under @p key (32 bytes), leaving any other call first.
         * @param callId The call's id (32 hex digits): asked for in the ticket of a call across servers.
         * @param hostedHere Across servers: whether this server hosts it (else the peer's does).
         */
        void joinDm(const QString& peer, const QByteArray& key, const QString& callId = {}, bool hostedHere = true);

        /** @return The number (peer::numericId()) of the other person of the DM call this device is in or joining; 0 for none. */
        quint64 dmPeer() const;

        /** @return Their DM store key; empty for none. */
        QString dmPeerKey() const { return dmPeer_; }

        /** @brief Shows a screen or a camera in the DM call; the room allows both, nobody grants them. */
        void showInDm(const std::optional<voice::VideoSource>& screen, const std::optional<voice::VideoSource>& camera, int level);

        /** @return Whether this device's picture of @p kind goes out now. */
        bool showing(voice::VideoKind kind) const { return kind == voice::VideoKind::Camera ? cameraOn_ : screenOn_; }

        /**
         * @brief Watches the screen @p sharer shares in this device's voice room, or stops (0); the server counts it.
         *
         * Ends by itself once that screen is no longer shown in one's room (they stopped, or either moved).
         */
        void watchScreen(quint64 sharer);
        /** @return Whose room screen this device watches; 0 for none. */
        quint64 watchingScreen() const { return watching_; }
        /** @return Who shares a screen in this device's voice room, other than this device; 0 for nobody. */
        quint64 roomSharer() const;
        void leave();
        void setMuted(bool muted);
        void setDeafened(bool deafened);

        /** @brief How loud @p userId is for this device, kept on it. */
        void setVolume(quint64 userId, double gain);
        void setMutedForMe(quint64 userId, bool muted);

        /** @brief A moderator's action on @p userId in @p channelId's call: mute, unmute, deafen, undeafen, disconnect. */
        void moderate(quint64 channelId, quint64 userId, const QString& action);

        // --- Hub calls (17g-6c, protocol 67) ----------------------------------------------
        //
        // A hub's voice or streaming channel has one call on its host's LiveKit. The host's own members connect
        // directly with their ticket; everyone else through the home tunnel and the home relay, as a DM call hosted
        // elsewhere. The key comes sealed to this account's card key (HUB_CALL_JOINED, HUB_CALL_KEY) and changes
        // whenever someone leaves. Who is in each call: HUB_CALL_LIST when a hub is opened, HUB_CALL_UPDATE after.

        /** @brief What hub calls ask of the hub side. Call before the first hub call. */
        void setHubSide(HubCallSide side) { hubSide_ = std::move(side); }

        /** @brief Where hub call frames go; SocketManager::sendHubRequest (its list of hub frames) unless set otherwise. */
        void setHubSender(std::function<bool(quint32, const QJsonObject&)> send) { hubSend_ = std::move(send); }

        /**
         * @brief Joins the call of a hub's voice or streaming channel, leaving any other call first.
         * @param voice false: only watch a streaming channel, the microphone stays off.
         */
        void joinHub(const HubCallPlace& place, bool voice = true);

        /** @return Whether this device is in a hub call or joining one. */
        bool inHubCall() const { return !hub_.place.isEmpty(); }

        /** @return The hub call this device is in or joining; empty for none. */
        HubCallPlace hubPlace() const { return hub_.place; }

        /** @return Who is in a hub channel's call (hubwire::channelKey()), as last listed. */
        QVector<hubwire::CallMember> hubMembers(const QString& channelKey) const { return hubCalls_.value(channelKey); }

        /** @return A participant's number in a hub (HubCallSide::number); 0 when not known. */
        quint64 hubNumber(const QString& hubKey, const QString& fp, const QString& userId) const;

        /** @return Whether a participant is this account. */
        bool isMeInHub(const hubwire::CallMember& m) const;

        /** @brief The hub side learnt more (a server's key, the members): the engine is told again who is who. */
        void refreshHubCall();

        /** @return Whom the engine hears and is heard by in this device's hub call, as applyToEngine() gives it. */
        voice::VoiceRoute hubRoute() const;

        /** @brief Asks who is in each call of a hub (the hub was opened, or its host came back). */
        void listHubCalls(const QString& hostFp, const QString& hub);

        /** @brief A hub moderator's action on a participant of this device's hub call: mute, unmute, disconnect, stopstream. */
        void moderateHub(const QString& fp, const QString& userId, const QString& action);

        /**
         * @brief Goes live in the streaming channel's call this device is in, or shares a screen in its voice channel's.
         * @param level 0 to 2 (720p30, 1080p30, 1080p60); the host's own cap holds above it.
         */
        void goLiveHub(const std::optional<voice::VideoSource>& screen, const std::optional<voice::VideoSource>& camera, int level,
                       const QString& title);

        /** @brief In a hub voice channel: watches the one screen shared there, or stops. */
        void watchHubScreen(bool on);

        /** @return Whose shared screen this device watches in its hub voice call: memberKey(); empty for none. */
        QString watchingHubScreen() const { return hubWatching_; }

        /** @return How many others in this device's hub voice call watch its shared screen. */
        int hubWatchers() const;

        /** @return Who shares a screen in this device's hub voice call other than this device: memberKey(); empty for nobody. */
        QString hubSharer() const;

        /** @brief In a stage room: raises or lowers one's own hand, or leaves its stage ("raise", "lower", "leave"). */
        void stageSelf(const QString& action);

        /** @brief The Voice and video settings changed: applied at once. */
        void reloadSettings();

        /** @return @p channelId's rooms and voice settings, as last heard; ask with requestRooms(). */
        VoiceChannelSetup setup(quint64 channelId) const { return setups_.value(channelId); }

        /** @brief Asks for @p channelId's rooms, once; later changes come by themselves. */
        void requestRooms(quint64 channelId);

        /**
         * @brief Moves @p userId (0: this device) into room @p roomId (0: the lobby) of @p channelId.
         *
         * Moving oneself into a call one is not in joins it first.
         */
        void moveTo(quint64 channelId, quint64 roomId, quint64 userId = 0);

        /** @brief Adds (id 0) or changes a room; a new one is temporary when @p temporary. */
        void saveRoom(quint64 channelId, const VoiceRoomInfo& room, bool temporary);
        void deleteRoom(quint64 channelId, quint64 roomId);

        /** @brief Changes @p channelId's bitrate and room settings. */
        void saveVoiceSettings(quint64 channelId, const VoiceChannelSetup& setup);

        /** @return Whether @p userId is whispering to this device now. */
        bool whisperingToMe(quint64 userId) const { return whisperers_.contains(userId); }

        /** @brief Makes @p target whom (or which room) whisper key @p keyId reaches in @p channelId. */
        void pickWhisperTarget(int keyId, quint64 channelId, quint64 target);

    signals:
        /** @brief Who is in @p channelId's call changed; 0 for every call at once. */
        void callsChanged(quint64 channelId);

        /** @brief The phase, the mute or deafen, or the round trip changed. */
        void stateChanged();

        void speakingChanged();

        /** @brief @p channelId's rooms or voice settings changed. */
        void roomsChanged(quint64 channelId);

        /** @brief Who whispers to this device changed. */
        void routeChanged();

        /** @brief What this device shows changed. */
        void liveChanged();

        /** @brief Whose room screen this device watches changed. */
        void watchingChanged();

        /** @brief The DM call with @p peer is over for this device: left, refused, or lost (@p lost). */
        void dmLeft(const QString& peer, bool lost);

        /**
         * @brief The DM call with @p peer was dropped with the connection to the server (or the app closing).
         *        Meant for queued connections: when the app closes, nothing is left to tell.
         */
        void dmDropped(const QString& peer);

        /**
         * @brief The server refused the ticket of a call across servers (17g-4); this device is out of it, nothing said yet.
         * @param error Its code (CALL_UNAVAILABLE, RELAY_UNAVAILABLE ...).
         * @param message The general line for it, for a code the call's controller has no words of its own for.
         */
        void dmRefused(const QString& peer, const QString& error, const QString& message);

        /** @brief Who is in a hub channel's call changed (its hubwire::channelKey()); empty for every call at once. */
        void hubCallsChanged(const QString& channelKey);

        /**
         * @brief The host or the home server refused something of a hub call (a ticket, a join, a stream, a moderation):
         *        nothing said yet; @p what is "ticket", "joined", "set" or "moderate".
         */
        void hubRefused(const HubCallPlace& place, const QString& what, const QString& error);

        /**
         * @brief The hub call this device was in ended without its asking (HUB_CALL_ENDED, PLEXUS_CALL_ENDED, a key that
         *        would not open): @p reason disconnected, left, banned, host, link, time, channel, relay or key.
         */
        void hubCallEnded(const HubCallPlace& place, const QString& reason);

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        void handleFrame(quint32 magic, const QJsonObject& obj);

        /** @brief One hub frame (0x1D): the call frames of protocol 67 are taken, the rest left to HubController. */
        void handleHubFrame(quint32 magic, const QJsonObject& obj);
        void onHubTicket(const QJsonObject& obj);
        void onHubJoined(const QJsonObject& obj);
        void onHubUpdate(const QJsonObject& obj);
        void onHubList(const QJsonObject& obj);
        void onHubKey(const QJsonObject& obj);
        void onHubEnded(const QJsonObject& obj);
        void onHubAnswer(const QString& what, const QJsonObject& obj);

        /** @return The place a hub frame names, its channel's kind taken from the call this device is in; nullopt when malformed. */
        static std::optional<HubCallPlace> placeOf(const QJsonObject& obj);

        /** @return Whether a hub frame names the hub call this device is in. */
        bool namesHubCall(const QJsonObject& obj) const;

        /** @brief Joins a hub call hosted elsewhere through the home tunnel, relay only; false when the ticket is off. */
        bool connectHubThere(const QJsonObject& obj);

        /** @brief What became of a key a frame carried. */
        enum class KeyTake { Taken, Stale, Failed };

        /**
         * @brief Takes a sealed key of the hub call when it is newer, signed by the host for this session and opens:
         *        Stale for a late copy or another session's, Failed for one that does not verify or open.
         */
        KeyTake takeHubKey(const QJsonObject& obj);

        /** @brief LiveKit took this device out of its hub call: the host's HUB_CALL_ENDED is awaited a moment, else "removed". */
        void awaitHubEnding();

        /** @brief The hub call ends here: the tunnel, the engine, the state; @p tell says it to the host first (HUB_CALL_LEAVE). */
        void endHubCall(bool tell);

        /** @brief The hub call's frame body: hostFp, hub, channel. */
        QJsonObject hubBody() const;

        /** @brief Sends a hub call frame (setHubSender()). */
        void sendHub(quint32 magic, const QJsonObject& body);

        /** @brief Sends HUB_CALL_SET, its kind kept in order: answers come in the order the sets went (@p stream: asks a stream). */
        void sendHubSet(const QJsonObject& body, bool stream);

        /** @brief What the engine may do in a hub call (applyToEngine()'s part). */
        void applyHubToEngine(voice::VoiceOptions& options);

        /** @brief Asks the host for the stream this device wants to show in its hub call (HUB_CALL_SET). */
        void sendHubStream(bool screen, bool camera);
        void onTicket(const QJsonObject& obj);
        void onJoined(const QJsonObject& obj);
        void onUpdate(const QJsonObject& obj);
        void onList(const QJsonObject& obj);
        void onKey(const QJsonObject& obj);
        void onEnded(const QJsonObject& obj);
        void onRefused(quint32 magic, const QJsonObject& obj);
        void onRooms(const QJsonObject& obj);
        void onRoute(const QJsonObject& obj);
        void onTalk(const QJsonObject& obj);
        void onStream(const QJsonObject& obj);
        void onDmTicket(const QJsonObject& obj);
        /** @brief PLEXUS_CALL_TUNNEL from the home server: for the tunnel of the call hosted elsewhere. */
        void onCallTunnel(const QJsonObject& obj);
        /** @brief PLEXUS_CALL_ENDED: the call hosted elsewhere is gone; lost, as a dropped media connection is. */
        void onCallEnded(const QJsonObject& obj);

        /** @brief Joins a call hosted by the peer's server through the home tunnel, relay only; false if the ticket is off. */
        bool connectThere(const QJsonObject& obj);

        /** @return The fingerprint of the peer's server for a call across servers; empty otherwise. */
        QString dmServer() const;

        /** @brief Connects to the media server a ticket names, through the pinned tunnel when it asks; false if refused. */
        bool connectWithTicket(const QJsonObject& obj, const voice::CallReach& reach = {});

        /** @brief Connects to a call hosted elsewhere through the home tunnel under @p callId; false if it cannot open. */
        bool connectThroughHome(const QString& callId, const voice::CallReach& reach);
        /** @brief Asks the server (a hub call: the host) for what this device should show: the request, or what still goes out. */
        void sendStream(bool screen, bool camera);

        /** @brief What the held talk keys ask for now, as CALL_TALK sends it. */
        struct TalkRequest {
            QString mode = QStringLiteral("normal");
            QStringList users;
            QStringList rooms;

            bool operator==(const TalkRequest& o) const { return mode == o.mode && users == o.users && rooms == o.rooms; }
            bool operator!=(const TalkRequest& o) const { return !(*this == o); }
        };
        TalkRequest wantedTalk() const;

        /**
         * @brief The held talk keys changed: a press asks the server at once, a let-go once its
         *        last words are out (the push-to-talk release time).
         */
        void talkKeysChanged(bool released);
        void sendTalk();

        /** @return Whether @p key, held or let go, is consumed here; @p held follows it. */
        bool trackHold(const QKeyEvent* key, const QKeySequence& sequence, bool& held);

        void engineConnected();
        void engineGone(const QString& reason, bool failed);

        /** @return Whether @p url is this machine or the local network: close enough for plain ws://. */
        static bool nearby(const QUrl& url);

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
        voice::VoiceTunnel* tunnel_ = nullptr;

        Phase phase_ = Phase::Out;
        quint64 channel_ = 0;
        quint64 pendingJoin_ = 0;  ///< A call to join once the engine has let go of the last one.
        bool muted_ = false;
        bool deafened_ = false;
        bool joinVoice_ = true;                       ///< What the last join asked for.
        std::optional<voice::VideoSource> pendingScreen_;  ///< Shown once the server grants the stream.
        std::optional<voice::VideoSource> pendingCamera_;
        voice::VideoQuality pendingQuality_;
        QString streamTitle_;
        bool streamAsked_ = false;                    ///< A CALL_STREAM is on its way.
        quint64 goLiveAfterJoin_ = 0;                 ///< A goLive() waits for this channel's join.
        bool screenOn_ = false;
        quint64 watching_ = 0;                        ///< See watchingScreen().
        bool cameraOn_ = false;
        bool pushHeld_ = false;
        bool certificateRefused_ = false;  ///< The tunnel met a certificate that was not pinned.
        int roundTripMs_ = -1;
        QHash<quint64, QVector<CallMember>> calls_;
        QHash<quint64, VoiceChannelSetup> setups_;
        QSet<quint64> roomsAsked_;
        quint64 pendingRoom_ = 0;     ///< A room to go into: sent with the join, or moved into once joined.
        QString dmPeer_;              ///< The DM call's other person (store key); empty in a channel's call or none.
        QByteArray dmKey_;
        QString dmCall_;              ///< Across servers: the call's id, as the ticket names it.
        bool dmHere_ = true;          ///< Across servers: this server hosts it.
        bool dmTunneled_ = false;     ///< Joined through the home tunnel (hosted by the peer's server).
        QString pendingDm_;           ///< A DM call to join once the engine has let go of the last call.
        QByteArray pendingDmKey_;
        QString pendingDmCall_;
        bool pendingDmHere_ = true;

        // The route the server sent, and talking.
        QSet<quint64> audience_;
        QSet<quint64> sources_;
        QSet<quint64> priority_;
        QSet<quint64> whisperers_;
        bool priorityHeld_ = false;
        bool broadcastHeld_ = false;
        QSet<int> whisperHeld_;       ///< By whisper key id.
        TalkRequest sentTalk_;
        int talkInFlight_ = 0;        ///< CALL_TALK requests not answered yet.
        QTimer* talkRelease_ = nullptr;
        QSet<quint64> speaking_;
        QSet<quint64> remoteSpeaking_;

        // A hub call (17g-6c).
        struct HubCall {
            HubCallPlace place;
            QString callId;           ///< The ticket's id; the tunnel's channels carry it.
            bool tunneled = false;    ///< Joined through the home tunnel (hosted elsewhere).
            bool joinVoice = true;    ///< What the join asked for.
            int keyIndex = -1;        ///< The newest key's index taken (0-15, a ring); -1 before the first.
            QSet<QByteArray> keySigs; ///< The host's signatures of every key taken in this call: one seen before is a replay.
            QVector<QByteArray> keySigOrder;   ///< keySigs oldest first, for the cap (kHubKeysRemembered).
            int joinedTries = 0;      ///< HUB_CALL_JOINED asked again after NOT_IN_CALL (LiveKit lists a newcomer late).
        };
        HubCallSide hubSide_;
        std::function<bool(quint32, const QJsonObject&)> hubSend_;
        HubCall hub_;
        HubCallPlace pendingHub_;     ///< A hub call to join once the engine has let go of the last call.
        bool pendingHubVoice_ = true;
        QHash<QString, QVector<hubwire::CallMember>> hubCalls_;   ///< By hubwire::channelKey().
        QString hubWatching_;         ///< memberKey() of the room screen watched in a hub voice call.
        bool hubStreamAsked_ = false; ///< A HUB_CALL_SET for a stream is on its way.
        QList<bool> hubSets_;         ///< HUB_CALL_SETs not answered yet, oldest first: true for a stream's.
        HubCallPlace hubEnding_;      ///< LiveKit took this device out of a hub call: its HUB_CALL_ENDED is awaited a moment.
        QString hubEndingCall_;
        quint64 hubEndingGen_ = 0;
        bool hubStreamScreen_ = false;
        bool hubStreamCamera_ = false;

        // What the engine was last told, so an update that changes nothing of it says nothing (applyToEngine()).
        std::optional<voice::VoiceOptions> pushedOptions_;
        QHash<quint64, double> pushedGains_;
    };

}
