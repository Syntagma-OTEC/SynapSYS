#include "VoiceController.h"

#include "src/controllers/chat/MessageController.h"
#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/model/PeerRef.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/crypto/SecretWipe.h"
#include "src/prefs/VoiceSettings.h"
#include "src/voice/net/VoiceTunnel.h"
#include "src/voice/engine/VoiceEngine.h"

#include <QApplication>
#include <QCoreApplication>
#include <QHostAddress>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QRandomGenerator>
#include <QTimer>
#include <QWidget>

#include <algorithm>

namespace synapsys::controller {

using voice::VoiceEngine;

namespace {
    /** @return A positive id given as text, or 0. */
    quint64 idFrom(const QJsonValue& v) {
        bool ok = false;
        const quint64 id = v.toString().toULongLong(&ok);
        return ok ? id : 0;
    }

    /** @return Most rooms a channel lists that are taken in; the server's cap is 25. */
    constexpr int kMaxRoomsRead = 50;

    /** @return Whether a text field has the keyboard: a bare letter there is typing. */
    bool typing() {
        const QWidget* focus = QApplication::focusWidget();
        return focus && focus->testAttribute(Qt::WA_InputMethodEnabled);
    }

    /** @return Whether @p key is one letter or sign without Ctrl, Alt or Meta. */
    bool bare(const QKeySequence& key) {
        return !key.isEmpty()
            && (key[0].keyboardModifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) == 0;
    }

    /** @return Whether @p event is @p key: the same key with at least its modifiers. */
    bool isKey(const QKeyEvent* event, const QKeySequence& key) {
        if (key.isEmpty()) return false;
        const QKeyCombination combo = key[0];
        return event->key() == combo.key() && (event->modifiers() & combo.keyboardModifiers()) == combo.keyboardModifiers();
    }
}

VoiceController::VoiceController(MessageController* messageController, network::SocketManager* socketManager,
                                 session::ClientSession* session, ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), messageController_(messageController), socketManager_(socketManager), session_(session),
      prompts_(prompts), engine_(VoiceEngine::create()) {
    Q_ASSERT(messageController_ && socketManager_ && session_ && prompts_);
    pushedOptions_ = voice::settings::options();
    engine_->setOptions(*pushedOptions_);

    // A talk key let go: its last words still go where it sent them, then the route changes.
    talkRelease_ = new QTimer(this);
    talkRelease_->setSingleShot(true);
    talkRelease_->setInterval(230);
    connect(talkRelease_, &QTimer::timeout, this, &VoiceController::sendTalk);
}

VoiceController::~VoiceController() {
    if (qApp) qApp->removeEventFilter(this);

    // The engine's destructor waits for the SDK's threads, one of which may be waiting on a reply through the tunnel,
    // which only this thread serves: the tunnel goes first, and that connect fails at once.
    if (tunnel_) {
        tunnel_->silence();
        tunnel_->close();
    }
    synapsys::crypto::wipeShared(dmKey_);
    synapsys::crypto::wipeShared(pendingDmKey_);
}

void VoiceController::connectSignals() {
    connect(messageController_, &MessageController::callFrame, this, &VoiceController::handleFrame);
    connect(messageController_, &MessageController::hubFrame, this, &VoiceController::handleHubFrame);

    // Who is in which call, as the old connection or account knew it.
    const auto forgetCalls = [this] {
        calls_.clear();
        setups_.clear();
        roomsAsked_.clear();
        hubCalls_.clear();
        emit callsChanged(0);
        emit hubCallsChanged(QString());
    };

    // A fresh connection: whatever call there was, the server ended it with the old one.
    connect(messageController_, &MessageController::loginSuccessful, this, [this, forgetCalls] {
        reset();
        forgetCalls();
        send(MAGIC_CALL_LIST, {});
    });
    // A DM call's room is the media server's alone: without the connection it is left, not only forgotten.
    auto drop = [this] {
        // What waited for the engine goes with the connection: nothing is left to join it with.
        pendingJoin_ = 0;
        pendingRoom_ = 0;
        pendingHub_ = HubCallPlace{};
        pendingDm_.clear();
        synapsys::crypto::wipeShared(pendingDmKey_);
        hubEnding_ = HubCallPlace{};

        // A hub call lived on this connection too: on the host's LiveKit, reached through this server.
        if (inHubCall()) {
            pendingHub_ = HubCallPlace{};
            endHubCall(false);
            hubCalls_.clear();
            emit hubCallsChanged(QString());
            return;
        }
        const QString dm = dmPeer_;
        if (dm.isEmpty()) {
            reset();
            return;
        }
        pendingDm_.clear();
        synapsys::crypto::wipeShared(pendingDmKey_);

        // A call hosted elsewhere lived on this connection: its tunnel has nobody left to tell.
        if (dmTunneled_) {
            tunnel_->silence();
            tunnel_->close();
        }
        engine_->disconnectFrom();
        reset();
        emit dmDropped(dm);
    };
    connect(socketManager_, &network::SocketManager::reconnecting, this, drop);
    connect(socketManager_, &network::SocketManager::connectionEnded, this, drop);
    connect(session_, &session::ClientSession::cleared, this, [drop, forgetCalls] {
        drop();
        forgetCalls();
    });

    // Roles change what one may do in the call one is in.
    connect(messageController_, &MessageController::rolesReceived, this, &VoiceController::applyToEngine);
    connect(messageController_, &MessageController::memberRolesChanged, this, &VoiceController::applyToEngine);
    connect(messageController_, &MessageController::channelsLoaded, this, &VoiceController::applyToEngine);

    connect(engine_.get(), &VoiceEngine::connected, this, &VoiceController::engineConnected);
    connect(engine_.get(), &VoiceEngine::failed, this, [this](const QString& reason) { engineGone(reason, true); });
    connect(engine_.get(), &VoiceEngine::disconnected, this, [this](const QString& reason) { engineGone(reason, false); });
    connect(engine_.get(), &VoiceEngine::speakersChanged, this, [this](const QSet<quint64>& ids) {
        remoteSpeaking_ = ids;
        const quint64 me = quint64(session_->user().userId());
        const bool meToo = speaking_.contains(me);
        speaking_ = ids;
        if (meToo) speaking_.insert(me);
        emit speakingChanged();
    });
    connect(engine_.get(), &VoiceEngine::localSpeaking, this, [this](bool on) {
        const quint64 me = quint64(session_->user().userId());
        if (on == speaking_.contains(me)) return;
        if (on) speaking_.insert(me);
        else speaking_.remove(me);
        emit speakingChanged();
    });
    connect(engine_.get(), &VoiceEngine::stateChanged, this, &VoiceController::stateChanged);
    connect(engine_.get(), &VoiceEngine::roundTrip, this, [this](int ms) {
        roundTripMs_ = ms;
        emit stateChanged();
    });
    connect(engine_.get(), &VoiceEngine::videoStarted, this, [this](voice::VideoKind kind) {
        (kind == voice::VideoKind::Camera ? cameraOn_ : screenOn_) = true;
        emit liveChanged();
    });
    connect(engine_.get(), &VoiceEngine::videoStopped, this, [this](voice::VideoKind kind, const QString& reason) {
        (kind == voice::VideoKind::Camera ? cameraOn_ : screenOn_) = false;
        emit liveChanged();

        // A capture that ended by itself (a closed window, a lost camera): the stream goes on without it.
        if (reason.isEmpty() || phase_ != Phase::In) return;
        sendStream(screenOn_, cameraOn_);
        prompts_->warn(text("messageBox.voice.title"), text("label.streamCaptureEnded"));
    });
    // The picture goes on without its sound.
    connect(engine_.get(), &VoiceEngine::streamSoundFailed, this, [this](const QString& reason) {
        qWarning() << "Voice: the stream's sound could not be read:" << reason;
        prompts_->warn(text("messageBox.voice.title"), text("label.streamSoundFailed"));
    });
    connect(engine_.get(), &VoiceEngine::constantBitrateMissing, this, [this] {
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceVariableBitrate"));
    });

    tunnel_ = new voice::VoiceTunnel(this);
    connect(tunnel_, &voice::VoiceTunnel::certificateRefused, this, [this] { certificateRefused_ = true; });

    qApp->installEventFilter(this);
}

bool VoiceController::reconnecting() const {
    return engine_->state() == VoiceEngine::State::Reconnecting;
}

bool VoiceController::available() const {
    return VoiceEngine::available();
}

QString VoiceController::text(const char* key) const {
    return QCoreApplication::translate("VoiceController", key);
}

void VoiceController::send(quint32 magic, const QJsonObject& body) {
    if (!socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(magic, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

void VoiceController::setPhase(Phase phase) {
    if (phase == phase_) return;
    phase_ = phase;
    emit stateChanged();
}

// --- Actions ---------------------------------------------------------------------

void VoiceController::join(quint64 channelId, bool voice) {
    if (channelId == 0 || !session_->isAuthenticated()) return;
    if (!available()) {
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceNotBuilt"));
        return;
    }

    // A DM call or a hub call ends for a channel's: one call at a time.
    if (!dmPeer_.isEmpty() || inHubCall()) leave();

    // Already in it: only whether to talk along can change.
    if (channelId == channel_ && phase_ != Phase::Out) {
        if (phase_ == Phase::In && voice != inVoice()) setVoiceJoined(voice);
        return;
    }

    // One call at a time: the server takes us out of the other when this one is joined.
    // The engine lets go of the old one first; the new one starts once it has.
    if (phase_ != Phase::Out) reset();
    joinVoice_ = voice;
    if (engine_->state() != VoiceEngine::State::Idle) {
        pendingJoin_ = channelId;
        engine_->disconnectFrom();
        return;
    }

    channel_ = channelId;
    setPhase(Phase::Ticket);
    send(MAGIC_CALL_TICKET, { {"channelId", QString::number(channelId)}, {"voice", voice} });
}

bool VoiceController::inVoice() const {
    if (inHubCall()) {
        for (const hubwire::CallMember& m : hubCalls_.value(hub_.place.key()))
            if (isMeInHub(m)) return m.voice;
        return hub_.joinVoice;
    }
    const quint64 me = quint64(session_->user().userId());
    for (const CallMember& m : calls_.value(channel_))
        if (m.userId == me) return m.voice;
    return joinVoice_;
}

void VoiceController::setVoiceJoined(bool on) {
    if (phase_ != Phase::In) return;

    // A hub streaming channel's watcher joins the talk through the host.
    if (inHubCall()) {
        if (!hub_.place.streaming) return;
        hub_.joinVoice = on;
        QJsonObject body = hubBody();
        body["voice"] = on;
        sendHubSet(body, false);
        return;
    }
    joinVoice_ = on;
    send(MAGIC_CALL_VOICE, { {"on", on} });
}

voice::VideoQuality VoiceController::videoQuality(int level) {
    voice::VideoQuality q;
    switch (std::clamp(level, 0, 2)) {
        case 0: q.box = QSize(1280, 720); q.fps = 30; q.maxKbps = 2000; break;
        case 1: q.box = QSize(1920, 1080); q.fps = 30; q.maxKbps = 3500; break;
        default: q.box = QSize(1920, 1080); q.fps = 60; q.maxKbps = 6000; break;
    }
    return q;
}

void VoiceController::goLive(quint64 channelId, const std::optional<voice::VideoSource>& screen,
                             const std::optional<voice::VideoSource>& camera, int level, const QString& title) {
    if (channelId == 0 || (!screen && !camera)) return;

    // Streaming from outside the call joins it to watch first (which resets what was pending);
    // the stream follows the join.
    const bool joining = channelId != channel_ || phase_ == Phase::Out;
    if (joining) join(channelId, false);
    if (channel_ != channelId && pendingJoin_ != channelId) return;  // The join did not start.

    // Never above what the channel allows.
    const VoiceChannelSetup setup = setups_.value(channelId);
    pendingQuality_ = videoQuality(std::min(level, setup.videoCap));
    if (screen) pendingScreen_ = screen;
    if (camera) pendingCamera_ = camera;
    streamTitle_ = title.trimmed().left(64);

    if (phase_ != Phase::In || channel_ != channelId) {
        goLiveAfterJoin_ = channelId;
        return;
    }
    sendStream(screenOn_ || pendingScreen_.has_value(), cameraOn_ || pendingCamera_.has_value());
}

void VoiceController::stopLive(voice::VideoKind kind) {
    if (kind == voice::VideoKind::Camera) {
        pendingCamera_.reset();
        engine_->stopCamera();
    } else {
        pendingScreen_.reset();
        engine_->stopScreen();
    }
    if (phase_ == Phase::In) sendStream(kind != voice::VideoKind::Screen && screenOn_, kind != voice::VideoKind::Camera && cameraOn_);
}

void VoiceController::joinDm(const QString& peer, const QByteArray& key, const QString& callId, bool hostedHere) {
    namespace peers = synapsys::network::peer;
    const bool remote = peers::isRemote(peer);
    if (!peers::isKey(peer) || peers::isUnanswered(peer) || key.size() != 32 || !session_->isAuthenticated()) return;
    if (remote && (callId.size() != 32 || QByteArray::fromHex(callId.toLatin1()).toHex() != callId.toLatin1())) return;
    if (!available()) {
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceNotBuilt"));
        return;
    }
    if (peer == dmPeer_ && key == dmKey_ && phase_ != Phase::Out) return;

    // Out of any other call first; the new one starts once the engine has let go.
    if (phase_ != Phase::Out) leave();
    if (engine_->state() != VoiceEngine::State::Idle) {
        pendingDm_ = peer;
        synapsys::crypto::wipeShared(pendingDmKey_);
        pendingDmKey_ = synapsys::crypto::ownedCopy(key);
        pendingDmCall_ = callId;
        pendingDmHere_ = hostedHere;
        engine_->disconnectFrom();
        return;
    }

    dmPeer_ = peer;
    synapsys::crypto::wipeShared(dmKey_);
    dmKey_ = synapsys::crypto::ownedCopy(key);
    dmCall_ = remote ? callId : QString();
    dmHere_ = !remote || hostedHere;
    dmTunneled_ = false;
    setPhase(Phase::Ticket);

    // Across servers: the peer's server by its fingerprint, the call, and whose LiveKit it lives on.
    if (remote) {
        const QString server = dmServer();
        if (server.isEmpty()) {
            reset();
            emit dmRefused(peer, QStringLiteral("NOT_LINKED"), messageController_->getErrorMessage(QStringLiteral("NOT_LINKED")));
            return;
        }
        send(MAGIC_CALL_DM_TICKET, { {"peerId", peers::userIdOf(peer)}, {"toServer", server}, {"callId", callId},
                                     {"host", dmHere_ ? QStringLiteral("here") : QStringLiteral("there")} });
        return;
    }
    send(MAGIC_CALL_DM_TICKET, { {"peerId", peer} });
}

quint64 VoiceController::dmPeer() const {
    return dmPeer_.isEmpty() ? 0 : synapsys::network::peer::numericId(dmPeer_);
}

QString VoiceController::dmServer() const {
    if (!synapsys::network::peer::isRemote(dmPeer_)) return {};
    return socketManager_->fingerprintOfPeer(dmPeer_);
}

void VoiceController::showInDm(const std::optional<voice::VideoSource>& screen, const std::optional<voice::VideoSource>& camera,
                               int level) {
    if (dmPeer_.isEmpty() || phase_ != Phase::In) return;
    const voice::VideoQuality quality = videoQuality(level);
    if (screen) engine_->startScreen(*screen, quality);
    if (camera) engine_->startCamera(*camera, quality);
}

void VoiceController::onDmTicket(const QJsonObject& obj) {
    namespace peers = synapsys::network::peer;
    if (phase_ != Phase::Ticket || dmPeer_.isEmpty()) return;

    // The answer names whom it is for: the peer's userId, and across servers their server and the call.
    const bool remote = peers::isRemote(dmPeer_);
    if (obj["peerId"].toString() != peers::userIdOf(dmPeer_)) return;
    if (remote && (peers::normalFingerprint(obj["toServer"].toString()) != peers::normalFingerprint(dmServer())
                   || obj["callId"].toString() != dmCall_))
        return;
    if (!remote && obj.contains("toServer")) return;

    const QString peer = dmPeer_;
    if (obj.contains("error")) {
        const QString error = obj["error"].toString();

        // Across servers the call's controller says it, in the call's words; the general line goes with it.
        if (remote) {
            const QString general = error == QLatin1String("CALLS_FULL") ? QStringLiteral("CALL_FULL") : error;
            reset();
            emit dmRefused(peer, error, messageController_->getErrorMessage(general));
            return;
        }
        prompts_->warn(text("messageBox.voice.title"), messageController_->getErrorMessage(error));
        reset();
        emit dmLeft(peer, false);
        return;
    }

    // Hosted by the peer's server: through the home tunnel. Hosted here: as any ticket, the peer read as remote.
    voice::CallReach reach;
    reach.remote = remote;
    const bool ok = remote && !dmHere_ ? connectThere(obj) : connectWithTicket(obj, reach);
    if (!ok) emit dmLeft(peer, false);
}

bool VoiceController::connectThere(const QJsonObject& obj) {
    namespace peers = synapsys::network::peer;
    const auto relay = voice::callpeers::parseRelay(obj["relay"].toObject());
    if (!obj["tunnel"].toBool() || !relay || obj.contains("token") || obj.contains("url")) {
        qWarning() << "Voice: a ticket for a call hosted elsewhere is not shaped right; not joined";
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceConnectFailed"));
        reset();
        return false;
    }

    voice::CallReach reach;
    reach.remote = true;
    reach.hostTag = peers::tagOf(dmPeer_);
    reach.relay = *relay;
    dmTunneled_ = true;
    return connectThroughHome(dmCall_, reach);
}

bool VoiceController::connectThroughHome(const QString& callId, const voice::CallReach& reach) {
    // Each connection the SDK makes is a channel to the home server; it never learns where the host's LiveKit is.
    const QString local = tunnel_->openHome(callId, [this](const QJsonObject& frame) { send(MAGIC_PLEXUS_CALL_TUNNEL, frame); });
    if (local.isEmpty()) {
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceConnectFailed"));
        reset();
        return false;
    }
    certificateRefused_ = false;

    // The SDK wants a token; the host puts in the real one per connection, so this one only has a token's shape.
    QByteArray filler(32, Qt::Uninitialized);
    QRandomGenerator::system()->generate(filler.begin(), filler.end());
    const auto b64 = QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals;
    const QString placeholder = QString::fromLatin1(QByteArray(R"({"alg":"HS256","typ":"JWT"})").toBase64(b64) + '.'
                                                    + QByteArray("{}").toBase64(b64) + '.' + filler.toBase64(b64));
    applyToEngine();
    setPhase(Phase::Connecting);
    engine_->connectTo(local, placeholder, reach);
    return true;
}

void VoiceController::onCallTunnel(const QJsonObject& obj) {
    // A hub call hosted elsewhere goes through the same tunnel, by its own call id.
    if (hub_.tunneled && !hub_.callId.isEmpty() && obj["callId"].toString() == hub_.callId) {
        tunnel_->fromHome(obj);
        return;
    }
    if (!dmTunneled_ || dmCall_.isEmpty() || obj["callId"].toString() != dmCall_) return;
    tunnel_->fromHome(obj);
}

void VoiceController::onCallEnded(const QJsonObject& obj) {
    namespace peers = synapsys::network::peer;

    // A hub call hosted elsewhere: its home server lost the host, or the relay.
    if (hub_.tunneled && !hub_.callId.isEmpty() && obj["callId"].toString() == hub_.callId) {
        if (peers::normalFingerprint(obj["server"].toString()) != peers::normalFingerprint(hub_.place.hostFp)) return;
        const HubCallPlace place = hub_.place;
        QString reason = hubwire::errorWord(QJsonValue(obj["reason"].toString().toUpper())).toLower();
        if (reason.isEmpty()) reason = QStringLiteral("link");
        endHubCall(false);
        emit hubCallEnded(place, reason);
        return;
    }
    if (!dmTunneled_ || dmCall_.isEmpty() || obj["callId"].toString() != dmCall_) return;
    if (peers::normalFingerprint(obj["server"].toString()) != peers::normalFingerprint(dmServer())) return;

    // The channels are closed already: nothing more goes to the home server, and the call is lost.
    qWarning() << "Voice: the call hosted elsewhere ended:" << obj["reason"].toString().left(16);
    const QString peer = dmPeer_;
    tunnel_->silence();
    tunnel_->close();
    engine_->disconnectFrom();
    reset();
    emit dmLeft(peer, true);
    prompts_->warn(text("messageBox.voice.title"), text("label.voiceConnectionLost"));
}

void VoiceController::sendStream(bool screen, bool camera) {
    if (inHubCall()) return sendHubStream(screen, camera);
    if (!dmPeer_.isEmpty()) return;
    streamAsked_ = true;
    send(MAGIC_CALL_STREAM, { {"screen", screen}, {"camera", camera}, {"title", streamTitle_} });
}

void VoiceController::onStream(const QJsonObject& obj) {
    streamAsked_ = false;
    if (obj.contains("error")) {
        pendingScreen_.reset();
        pendingCamera_.reset();
        prompts_->warn(text("messageBox.voice.title"), messageController_->getErrorMessage(obj["error"].toString()));
        return;
    }

    // Granted: what was asked for goes out, what is no longer shown stops.
    const bool screen = obj["screen"].toBool();
    const bool camera = obj["camera"].toBool();
    if (screen && pendingScreen_) engine_->startScreen(*pendingScreen_, pendingQuality_);
    if (camera && pendingCamera_) engine_->startCamera(*pendingCamera_, pendingQuality_);
    if (!screen && screenOn_) engine_->stopScreen();
    if (!camera && cameraOn_) engine_->stopCamera();
    pendingScreen_.reset();
    pendingCamera_.reset();
}

void VoiceController::leave() {
    pendingJoin_ = 0;
    pendingRoom_ = 0;
    pendingDm_.clear();
    synapsys::crypto::wipeShared(pendingDmKey_);
    pendingHub_ = HubCallPlace{};
    if (phase_ == Phase::Out) return;

    // A hub call: the host is told, the home tunnel stays for the engine's own leave.
    if (inHubCall()) {
        endHubCall(true);
        return;
    }

    // The server keeps no DM call: only the media server is left.
    const QString dm = dmPeer_;
    if (dm.isEmpty()) send(MAGIC_CALL_LEAVE, {});
    engine_->disconnectFrom();
    reset();
    if (!dm.isEmpty()) emit dmLeft(dm, false);
}

void VoiceController::setMuted(bool muted) {
    // Unmuting while deafened hears again too, as one would expect of the button.
    muted_ = muted;
    if (!muted) deafened_ = false;
    engine_->setMicMuted(muted_);
    engine_->setDeafened(deafened_);
    sendSelf();
    emit stateChanged();
}

void VoiceController::setDeafened(bool deafened) {
    deafened_ = deafened;
    engine_->setDeafened(deafened_);
    sendSelf();
    emit stateChanged();
}

void VoiceController::sendSelf() {
    if (phase_ != Phase::In) return;
    if (inHubCall()) {
        QJsonObject body = hubBody();
        body["muted"] = muted_ || deafened_;
        body["deafened"] = deafened_;
        sendHubSet(body, false);
        return;
    }
    if (dmPeer_.isEmpty()) send(MAGIC_CALL_SELF, { {"muted", muted_ || deafened_}, {"deafened", deafened_} });
}

void VoiceController::setVolume(quint64 userId, double gain) {
    voice::settings::setVolumeFor(userId, gain);
    if (!voice::settings::mutedForMe(userId)) {
        const double now = voice::settings::volumeFor(userId);
        pushedGains_.insert(userId, now);
        engine_->setPeerGain(userId, now);
    }
}

void VoiceController::setMutedForMe(quint64 userId, bool muted) {
    voice::settings::setMutedForMe(userId, muted);
    const double now = muted ? 0.0 : voice::settings::volumeFor(userId);
    pushedGains_.insert(userId, now);
    engine_->setPeerGain(userId, now);
    emit callsChanged(channel_);
}

void VoiceController::stageSelf(const QString& action) {
    if (phase_ == Phase::In && dmPeer_.isEmpty()) send(MAGIC_CALL_HAND, { {"action", action} });
}

void VoiceController::moderate(quint64 channelId, quint64 userId, const QString& action) {
    send(MAGIC_CALL_MODERATE, { {"channelId", QString::number(channelId)}, {"userId", QString::number(userId)},
                                {"action", action} });
}

void VoiceController::reloadSettings() {
    applyToEngine();
}

void VoiceController::requestRooms(quint64 channelId) {
    if (channelId == 0 || roomsAsked_.contains(channelId)) return;
    roomsAsked_.insert(channelId);
    send(MAGIC_CALL_ROOMS, { {"channelId", QString::number(channelId)} });
}

void VoiceController::moveTo(quint64 channelId, quint64 roomId, quint64 userId) {
    if (channelId == 0) return;

    // Into a room of a call this device is not in: join, then move.
    if (userId == 0 && (channel_ != channelId || phase_ == Phase::Out)) {
        join(channelId);
        if (channel_ == channelId || pendingJoin_ == channelId) pendingRoom_ = roomId;
        return;
    }
    if (userId == 0 && phase_ != Phase::In) {
        pendingRoom_ = roomId;
        return;
    }

    send(MAGIC_CALL_MOVE, { {"channelId", QString::number(channelId)}, {"roomId", QString::number(roomId)},
                            {"userId", QString::number(userId)} });
}

void VoiceController::saveRoom(quint64 channelId, const VoiceRoomInfo& room, bool temporary) {
    QJsonArray roles;
    for (const quint64 role : room.roles) roles.append(QString::number(role));
    QJsonObject body{ {"channelId", QString::number(channelId)}, {"roomId", QString::number(room.id)},
                      {"name", room.name}, {"limit", room.limit}, {"roles", roles},
                      {"pttOnly", room.pttOnly}, {"temporary", temporary}, {"stage", room.stage} };
    if (room.stage) {
        QJsonArray speakers;
        for (const quint64 role : room.speakerRoles) speakers.append(QString::number(role));
        body["speakerRoles"] = speakers;
        body["maxSpeakers"] = room.maxSpeakers;
        body["hands"] = room.hands;
    }
    send(MAGIC_CALL_ROOM_SAVE, body);
}

void VoiceController::deleteRoom(quint64 channelId, quint64 roomId) {
    send(MAGIC_CALL_ROOM_DELETE, { {"channelId", QString::number(channelId)}, {"roomId", QString::number(roomId)} });
}

void VoiceController::saveVoiceSettings(quint64 channelId, const VoiceChannelSetup& setup) {
    send(MAGIC_CALL_VOICE_SETTINGS, { {"channelId", QString::number(channelId)}, {"bitrate", setup.bitrate},
                                      {"tempRooms", setup.tempRooms}, {"maxRooms", setup.maxRooms},
                                      {"defaultLimit", setup.defaultLimit}, {"videoCap", setup.videoCap},
                                      {"maxStreams", setup.maxStreams} });
}

void VoiceController::pickWhisperTarget(int keyId, quint64 channelId, quint64 target) {
    voice::settings::setWhisperTarget(keyId, channelId, target);

    // Picked while the key is held: it reaches the new target at once.
    if (whisperHeld_.contains(keyId)) talkKeysChanged(false);
}

// --- Frames -------------------------------------------------------------------------

void VoiceController::handleFrame(quint32 magic, const QJsonObject& obj) {
    switch (magic) {
        case MAGIC_CALL_TICKET_RESPONSE:   onTicket(obj); break;
        case MAGIC_CALL_JOINED_RESPONSE:   onJoined(obj); break;
        case MAGIC_CALL_UPDATE:            onUpdate(obj); break;
        case MAGIC_CALL_LIST_RESPONSE:     onList(obj); break;
        case MAGIC_CALL_KEY:               onKey(obj); break;
        case MAGIC_CALL_ENDED:             onEnded(obj); break;
        case MAGIC_CALL_ROOMS_RESPONSE:
        case MAGIC_CALL_ROOMS_UPDATE:      onRooms(obj); break;
        case MAGIC_CALL_ROUTE:             onRoute(obj); break;
        case MAGIC_CALL_TALK_RESPONSE:     onTalk(obj); break;
        case MAGIC_CALL_SELF_RESPONSE:
        case MAGIC_CALL_MODERATE_RESPONSE:
        case MAGIC_CALL_ROOM_SAVE_RESPONSE:
        case MAGIC_CALL_ROOM_DELETE_RESPONSE:
        case MAGIC_CALL_MOVE_RESPONSE:
        case MAGIC_CALL_VOICE_SETTINGS_RESPONSE:
        case MAGIC_CALL_VOICE_RESPONSE:
        case MAGIC_CALL_HAND_RESPONSE:     onRefused(magic, obj); break;
        case MAGIC_CALL_STREAM_RESPONSE:   onStream(obj); break;
        case MAGIC_CALL_WATCH_RESPONSE:    break;  // A refusal only means the screen went meanwhile; the update says so.
        case MAGIC_CALL_DM_TICKET_RESPONSE: onDmTicket(obj); break;
        case MAGIC_PLEXUS_CALL_TUNNEL:     onCallTunnel(obj); break;
        case MAGIC_PLEXUS_CALL_ENDED:      onCallEnded(obj); break;
        default: break;
    }
}

void VoiceController::onTicket(const QJsonObject& obj) {
    if (phase_ != Phase::Ticket || !dmPeer_.isEmpty() || idFrom(obj["channelId"]) != channel_) return;

    if (obj.contains("error")) {
        prompts_->warn(text("messageBox.voice.title"), messageController_->getErrorMessage(obj["error"].toString()));
        reset();
        return;
    }

    connectWithTicket(obj);
}

bool VoiceController::connectWithTicket(const QJsonObject& obj, const voice::CallReach& reach) {
    const QString address = obj["url"].toString();
    const QString token = obj["token"].toString();
    const QUrl url(address, QUrl::StrictMode);
    const bool bare = url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty() && !url.hasQuery()
                      && !url.hasFragment() && (url.path().isEmpty() || url.path() == QLatin1String("/"));
    const bool secure = url.scheme() == QLatin1String("wss");
    if (address.size() > 512 || !bare || (!secure && url.scheme() != QLatin1String("ws")) || token.isEmpty()
        || token.size() > 8192) {
        reset();
        return false;
    }

    // Plain ws:// shows the ticket and who joins to anyone on the way: only here or on the local network.
    if (!secure && !nearby(url)) {
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceNotEncrypted"));
        reset();
        return false;
    }

    // Pinned: the tunnel makes the TLS connection, to that certificate only.
    QList<QByteArray> pins;
    for (const QJsonValue& v : obj["tlsPins"].toArray()) {
        const QByteArray hex = v.toString().toLatin1();
        if (pins.size() >= kMaxTlsPins || hex.size() != 64) break;
        const auto decoded = QByteArray::fromHex(hex);
        if (decoded.size() == 32 && decoded.toHex() == hex) pins.append(decoded);
    }
    QString connectTo = address;
    certificateRefused_ = false;
    if (secure && !pins.isEmpty()) {
        connectTo = tunnel_->open(url, pins);
        if (connectTo.isEmpty()) {
            prompts_->warn(text("messageBox.voice.title"), text("label.voiceConnectFailed"));
            reset();
            return false;
        }
    }

    applyToEngine();
    setPhase(Phase::Connecting);
    engine_->connectTo(connectTo, token, reach);
    return true;
}

bool VoiceController::nearby(const QUrl& url) {
    if (url.host() == QLatin1String("localhost")) return true;
    const QHostAddress address(url.host());
    return !address.isNull() && (address.isLoopback() || address.isPrivateUse() || address.isLinkLocal());
}

void VoiceController::engineConnected() {
    if (phase_ != Phase::Connecting) return;

    // A hub call: the host confirms the join with LiveKit, then seals the key to this account.
    if (inHubCall()) {
        QJsonObject joined = hubBody();
        joined["callId"] = hub_.callId;
        setPhase(Phase::Joining);
        sendHub(MAGIC_HUB_CALL_JOINED, joined);
        return;
    }

    // A DM call: the key is the caller's, and only the two of them are in the room.
    if (!dmPeer_.isEmpty()) {
        engine_->setKey(dmKey_, 0);
        setPhase(Phase::In);
        applyToEngine();
        return;
    }

    // A room picked before the join goes with it: the server puts us straight in, never through the lobby.
    QJsonObject joined{ {"channelId", QString::number(channel_)}, {"muted", muted_ || deafened_}, {"deafened", deafened_} };
    if (pendingRoom_ != 0) joined["roomId"] = QString::number(pendingRoom_);
    pendingRoom_ = 0;
    setPhase(Phase::Joining);
    send(MAGIC_CALL_JOINED, joined);
}

void VoiceController::onJoined(const QJsonObject& obj) {
    if (phase_ != Phase::Joining || idFrom(obj["channelId"]) != channel_) return;

    if (obj.contains("error")) {
        prompts_->warn(text("messageBox.voice.title"), messageController_->getErrorMessage(obj["error"].toString()));
        engine_->disconnectFrom();
        reset();
        return;
    }

    onUpdate(obj);
    onKey(obj);
    setPhase(Phase::In);
    requestRooms(channel_);

    // Go live, asked for before the join.
    if (goLiveAfterJoin_ == channel_) {
        goLiveAfterJoin_ = 0;
        sendStream(pendingScreen_.has_value(), pendingCamera_.has_value());
    }

    // The room asked for with the join was refused: in the lobby, and told why.
    if (const QString roomError = obj["roomError"].toString(); !roomError.isEmpty())
        prompts_->warn(text("messageBox.voice.title"), messageController_->getErrorMessage(roomError));

    // One picked while the join was on its way: a move, now that we are in.
    if (pendingRoom_ != 0) {
        const quint64 room = pendingRoom_;
        pendingRoom_ = 0;
        moveTo(channel_, room);
    }
}

void VoiceController::onKey(const QJsonObject& obj) {
    // A DM call's key is the caller's, sent sealed in the conversation: the server never gives one.
    if (phase_ == Phase::Out || !dmPeer_.isEmpty() || channel_ == 0 || idFrom(obj["channelId"]) != channel_) return;

    const auto decoded = QByteArray::fromBase64Encoding(obj["key"].toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    const int index = obj["keyIndex"].toInt(-1);
    if (!decoded || decoded.decoded.size() != 32 || index < 0 || index > 15) return;
    QByteArray key = decoded.decoded;
    engine_->setKey(key, index);
    synapsys::crypto::wipeShared(key);
}

void VoiceController::onUpdate(const QJsonObject& obj) {
    const quint64 channelId = idFrom(obj["channelId"]);
    if (channelId == 0) return;

    QVector<CallMember> members;
    for (const QJsonValue& v : obj["members"].toArray()) {
        if (members.size() >= kMaxMembersRead) break;
        const QJsonObject m = v.toObject();
        CallMember member;
        member.userId = idFrom(m["id"]);
        if (member.userId == 0) continue;
        member.muted = m["muted"].toBool();
        member.deafened = m["deafened"].toBool();
        member.serverMuted = m["serverMuted"].toBool();
        member.serverDeafened = m["serverDeafened"].toBool();
        member.roomId = idFrom(m["room"]);
        member.broadcasting = m["broadcasting"].toBool();
        member.priority = m["priority"].toBool();
        member.voice = m["voice"].toBool(true);
        member.screen = m["screen"].toBool();
        member.camera = m["camera"].toBool();
        member.title = m["title"].toString().left(64);
        member.liveSinceMs = m["liveSince"].toInteger(0);
        member.onStage = m["stage"].toBool();
        member.stageRole = m["stageRole"].toBool();
        member.handSinceMs = m["hand"].toInteger(0);
        member.watching = idFrom(m["watching"]);
        members.append(member);
    }

    // Brought up by a moderator, one starts muted: the microphone opens only when they choose.
    if (channelId == channel_ && phase_ == Phase::In) {
        const quint64 me = quint64(session_->user().userId());
        bool wasOn = false;
        for (const CallMember& m : calls_.value(channelId))
            if (m.userId == me) wasOn = m.onStage;
        for (const CallMember& m : std::as_const(members))
            if (m.userId == me && m.onStage && !wasOn && !m.stageRole && !muted_) setMuted(true);
    }

    if (members.isEmpty()) calls_.remove(channelId);
    else calls_.insert(channelId, members);

    // A stream the server ended (a moderator, a lost permission) stops going out here too.
    if (channelId == channel_ && !streamAsked_) {
        const quint64 me = quint64(session_->user().userId());
        for (const CallMember& m : std::as_const(members)) {
            if (m.userId != me) continue;
            if (!m.screen && screenOn_) engine_->stopScreen();
            if (!m.camera && cameraOn_) engine_->stopCamera();
        }
    }
    if (channelId == channel_) applyToEngine();

    // Watching a room's screen ends with it: they stopped, or one of the two moved.
    if (channelId == channel_ && watching_ != 0 && roomSharer() != watching_) {
        watching_ = 0;
        send(MAGIC_CALL_WATCH, { {"userId", QStringLiteral("0")} });
        emit watchingChanged();
    }
    emit callsChanged(channelId);
}

quint64 VoiceController::roomSharer() const {
    if (channel_ == 0 || phase_ != Phase::In || session_->channelType(channel_) != model::ChannelType::Voice) return 0;
    const quint64 me = quint64(session_->user().userId());
    const QVector<CallMember> members = calls_.value(channel_);
    const auto mine = std::find_if(members.cbegin(), members.cend(), [me](const CallMember& m) { return m.userId == me; });
    if (mine == members.cend()) return 0;
    for (const CallMember& m : members)
        if (m.userId != me && m.screen && m.roomId == mine->roomId) return m.userId;
    return 0;
}

void VoiceController::watchScreen(quint64 sharer) {
    if (sharer != 0 && sharer != roomSharer()) return;
    if (sharer == watching_) return;
    watching_ = sharer;
    send(MAGIC_CALL_WATCH, { {"userId", QString::number(sharer)} });
    emit watchingChanged();
}

void VoiceController::onList(const QJsonObject& obj) {
    calls_.clear();
    for (const QJsonValue& v : obj["calls"].toArray()) onUpdate(v.toObject());
    emit callsChanged(0);
}

void VoiceController::onEnded(const QJsonObject& obj) {
    // The server keeps no DM call, so it has no word to end one.
    if (phase_ == Phase::Out || !dmPeer_.isEmpty() || channel_ == 0 || idFrom(obj["channelId"]) != channel_) return;

    const QString reason = obj["reason"].toString();
    engine_->disconnectFrom();
    reset();

    if (reason == QLatin1String("disconnected")) prompts_->info(text("messageBox.voice.title"), text("label.voiceEndedModerator"));
    else if (reason == QLatin1String("permissions")) prompts_->info(text("messageBox.voice.title"), text("label.voiceEndedPermissions"));
    else prompts_->info(text("messageBox.voice.title"), text("label.voiceEndedChannel"));
}

void VoiceController::onRooms(const QJsonObject& obj) {
    const quint64 channelId = idFrom(obj["channelId"]);
    if (channelId == 0) return;
    if (obj.contains("error")) {
        roomsAsked_.remove(channelId);
        return;
    }

    VoiceChannelSetup setup;
    const QJsonObject settings = obj["settings"].toObject();
    setup.bitrate = std::clamp(settings["bitrate"].toInt(96), 8, 512);
    setup.tempRooms = settings["tempRooms"].toBool(true);
    setup.maxRooms = std::clamp(settings["maxRooms"].toInt(25), 1, kMaxRoomsRead);
    setup.defaultLimit = std::clamp(settings["defaultLimit"].toInt(0), 0, 99);
    setup.videoCap = std::clamp(settings["videoCap"].toInt(2), 0, 2);
    setup.maxStreams = std::clamp(settings["maxStreams"].toInt(16), 1, 16);
    for (const QJsonValue& v : obj["rooms"].toArray()) {
        if (setup.rooms.size() >= kMaxRoomsRead) break;
        const QJsonObject r = v.toObject();
        VoiceRoomInfo room;
        room.id = idFrom(r["id"]);
        room.name = r["name"].toString().left(96);
        if (room.id == 0 || room.name.isEmpty()) continue;
        room.limit = std::clamp(r["limit"].toInt(), 0, 99);
        for (const QJsonValue& role : r["roles"].toArray())
            if (const quint64 id = idFrom(role); id != 0 && room.roles.size() < 10) room.roles.append(id);
        room.pttOnly = r["pttOnly"].toBool();
        room.temporary = r["temporary"].toBool();
        room.createdBy = idFrom(r["createdBy"]);
        room.stage = r["stage"].toBool();
        if (room.stage) {
            room.limit = std::clamp(r["limit"].toInt(), 1, 200);
            for (const QJsonValue& role : r["speakerRoles"].toArray())
                if (const quint64 id = idFrom(role); id != 0 && room.speakerRoles.size() < 10) room.speakerRoles.append(id);
            room.maxSpeakers = std::clamp(r["maxSpeakers"].toInt(6), 1, 8);
            room.hands = r["hands"].toBool(true);
        }
        setup.rooms.append(room);
    }
    setup.known = true;

    setups_.insert(channelId, setup);
    if (channelId == channel_) applyToEngine();
    emit roomsChanged(channelId);
}

void VoiceController::onRoute(const QJsonObject& obj) {
    if (phase_ == Phase::Out || !dmPeer_.isEmpty() || channel_ == 0 || idFrom(obj["channelId"]) != channel_) return;

    auto ids = [](const QJsonValue& v) {
        QSet<quint64> out;
        for (const QJsonValue& id : v.toArray()) {
            if (out.size() >= kMaxMembersRead) break;
            if (const quint64 n = idFrom(id); n != 0) out.insert(n);
        }
        return out;
    };
    audience_ = ids(obj["audience"]);
    sources_ = ids(obj["sources"]);
    priority_ = ids(obj["priority"]);
    const QSet<quint64> whisperers = ids(obj["whisperers"]);
    applyToEngine();

    if (whisperers != whisperers_) {
        whisperers_ = whisperers;
        emit routeChanged();
    }
}

void VoiceController::onTalk(const QJsonObject& obj) {
    if (talkInFlight_ > 0) --talkInFlight_;

    // Refused: the server kept whatever it had, which is taken to be talking normally.
    if (obj.contains("error")) sentTalk_ = TalkRequest{};
    if (talkInFlight_ == 0) engine_->setWithheld(false);
}

void VoiceController::onRefused(quint32 magic, const QJsonObject& obj) {
    Q_UNUSED(magic);
    const QString error = obj["error"].toString();
    if (error.isEmpty() || error == QLatin1String("NOT_IN_CALL")) return;
    prompts_->warn(text("messageBox.voice.title"), messageController_->getErrorMessage(error));
}

void VoiceController::engineGone(const QString& reason, bool failed) {
    // Its leave message has gone through the tunnel by now, if it was to: only then does the tunnel close.
    tunnel_->close();

    // The old call let go for a new one: on to it, with nothing to say.
    if (!pendingHub_.isEmpty()) {
        const HubCallPlace next = pendingHub_;
        pendingHub_ = HubCallPlace{};
        joinHub(next, pendingHubVoice_);
        return;
    }
    if (!pendingDm_.isEmpty()) {
        const QString peer = pendingDm_;
        const QString callId = pendingDmCall_;
        QByteArray key = std::move(pendingDmKey_);
        pendingDmKey_.clear();
        pendingDm_.clear();
        pendingDmCall_.clear();
        joinDm(peer, key, callId, pendingDmHere_);
        synapsys::crypto::wipeShared(key);
        return;
    }
    if (pendingJoin_ != 0) {
        const quint64 next = pendingJoin_;
        pendingJoin_ = 0;
        join(next, joinVoice_);
        return;
    }
    if (phase_ == Phase::Out) return;

    // The media server let go of us: the call is over for this device, also at the server.
    const bool refused = certificateRefused_;
    const QString dm = dmPeer_;
    if (inHubCall() && reason == QLatin1String("removed")) {
        // Taken out by the host (a moderator, another device, absent): no leave; its HUB_CALL_ENDED says why.
        awaitHubEnding();
        hubWatching_.clear();
        reset();
        return;
    } else if (inHubCall()) {
        sendHub(MAGIC_HUB_CALL_LEAVE, hubBody());
        hubWatching_.clear();
    } else if (dm.isEmpty()) {
        send(MAGIC_CALL_LEAVE, {});
    }
    reset();
    if (!dm.isEmpty()) emit dmLeft(dm, true);

    if (refused) {
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceCertificateRefused"));
    } else if (failed) {
        prompts_->warn(text("messageBox.voice.title"),
                       reason == QLatin1String("unsupported") ? text("label.voiceNotBuilt") : text("label.voiceConnectFailed"));
    } else if (reason == QLatin1String("elsewhere")) {
        prompts_->info(text("messageBox.voice.title"), text("label.voiceEndedElsewhere"));
    } else if (reason != QLatin1String("left") && reason != QLatin1String("removed")) {
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceConnectionLost"));
    }
}

void VoiceController::reset() {
    const bool wasIn = phase_ != Phase::Out;
    channel_ = 0;
    const bool wasWatching = watching_ != 0;
    watching_ = 0;
    if (wasWatching) emit watchingChanged();
    dmPeer_.clear();
    synapsys::crypto::wipeShared(dmKey_);
    dmCall_.clear();
    dmHere_ = true;
    dmTunneled_ = false;
    const bool wasHub = inHubCall();
    hub_ = HubCall{};
    hubStreamAsked_ = false;
    hubSets_.clear();
    hubStreamScreen_ = hubStreamCamera_ = false;
    if (!hubWatching_.isEmpty()) {
        hubWatching_.clear();
        emit watchingChanged();
    }
    pushedGains_.clear();
    pushHeld_ = false;
    speaking_.clear();
    remoteSpeaking_.clear();
    roundTripMs_ = -1;
    audience_.clear();
    sources_.clear();
    priority_.clear();
    const bool whispered = !whisperers_.isEmpty();
    whisperers_.clear();
    priorityHeld_ = false;
    broadcastHeld_ = false;
    whisperHeld_.clear();
    sentTalk_ = TalkRequest{};
    talkInFlight_ = 0;
    pendingRoom_ = 0;
    talkRelease_->stop();
    pendingScreen_.reset();
    pendingCamera_.reset();
    streamAsked_ = false;
    goLiveAfterJoin_ = 0;

    // The tunnel stays for the engine's leave message while it still goes on (engineGone()).
    if (engine_->state() == VoiceEngine::State::Idle) tunnel_->close();
    certificateRefused_ = false;
    engine_->setRoute({});
    engine_->setWithheld(false);
    engine_->setPushToTalkHeld(false);
    setPhase(Phase::Out);
    if (whispered) emit routeChanged();
    if (wasIn) {
        emit speakingChanged();
        emit stateChanged();
    }
    if (wasHub) emit hubCallsChanged(QString());
}

void VoiceController::applyToEngine() {
    voice::VoiceOptions options = voice::settings::options();

    // Without Use voice activity in this channel, or in a push-to-talk room, push to talk it is.
    const quint64 me = quint64(session_->user().userId());
    static const VoiceChannelSetup kNoSetup;
    const auto setupAt = setups_.constFind(channel_);
    const VoiceChannelSetup& setup = setupAt != setups_.cend() ? *setupAt : kNoSetup;
    bool serverMuted = false;
    voice::VoiceRoute route;
    const VoiceRoomInfo* room = nullptr;
    quint64 here = 0;
    bool listed = false;
    for (const CallMember& m : calls_.value(channel_)) {
        if (m.userId == me) {
            serverMuted = m.serverMuted;
            here = m.roomId;
            listed = true;
            room = setup.room(m.roomId);
        } else {
            route.members.insert(m.userId);
        }
    }
    if (channel_ != 0 && (!session_->canIn(channel_, model::UseVoiceActivity) || (room && room->pttOnly)))
        options.voiceActivity = false;

    // A hub call: everyone in it hears everyone; the host's tokens decide who may publish what.
    if (inHubCall()) {
        applyHubToEngine(options);
        return;
    }

    // What the engine already has is not said again: each word reaches the audio thread.
    if (!pushedOptions_ || *pushedOptions_ != options) {
        pushedOptions_ = options;
        engine_->setOptions(options);
    }
    auto pushGain = [this](quint64 id) {
        const double gain = voice::settings::mutedForMe(id) ? 0.0 : voice::settings::volumeFor(id);
        const auto pushed = pushedGains_.constFind(id);
        if (pushed != pushedGains_.cend() && *pushed == gain) return;
        pushedGains_.insert(id, gain);
        engine_->setPeerGain(id, gain);
    };

    // A DM call: the two of them hear each other, nobody else.
    if (!dmPeer_.isEmpty()) {
        const quint64 peer = dmPeer();
        route.members = route.audience = route.sources = route.screenAudience = { peer };
        pushGain(peer);
        engine_->setRoute(route);
        engine_->setMayTalk(true);
        engine_->setMicMuted(muted_);
        engine_->setDeafened(deafened_);
        return;
    }
    if (channel_ == 0) return;

    // Only people still in the call, whatever the route says.
    route.audience = audience_ & route.members;
    route.sources = sources_ & route.members;
    route.priority = priority_ & route.members;

    // A shared screen: in a voice channel for one's room only (whisper and broadcast are for voices), else for everyone.
    if (session_->channelType(channel_) == model::ChannelType::Voice) {
        // Not listed yet: one's room is unknown, so nobody, never the lobby by default.
        for (const CallMember& m : listed ? calls_.value(channel_) : QVector<CallMember>())
            if (m.userId != me && m.roomId == here) route.screenAudience.insert(m.userId);
    } else {
        route.screenAudience = route.members;
    }

    for (const quint64 id : std::as_const(route.members)) pushGain(id);
    engine_->setRoute(route);
    if (setup.known) engine_->setBitrate(setup.bitrate);
    engine_->setMayTalk(session_->canIn(channel_, model::Speak) && !serverMuted && inVoice());
    engine_->setMicMuted(muted_);
    engine_->setDeafened(deafened_);
}

// --- Keys ---------------------------------------------------------------------------

bool VoiceController::trackHold(const QKeyEvent* key, const QKeySequence& sequence, bool& held) {
    if (sequence.isEmpty() || key->key() != sequence[0].key()) return false;
    if (!held && bare(sequence) && typing()) return false;

    const bool wasHeld = held;
    held = key->type() == QEvent::KeyPress ? isKey(key, sequence) : false;

    // Only the key's own presses and releases are kept from the window; typed, it is a letter as ever.
    return held || (key->type() == QEvent::KeyRelease && wasHeld);
}

VoiceController::TalkRequest VoiceController::wantedTalk() const {
    TalkRequest want;
    if (phase_ != Phase::In || channel_ == 0) return want;

    if (broadcastHeld_ && session_->canIn(channel_, model::Broadcast)) {
        want.mode = QStringLiteral("broadcast");
        return want;
    }

    if (!whisperHeld_.isEmpty() && session_->canIn(channel_, model::Whisper)) {
        const VoiceChannelSetup setup = setups_.value(channel_);
        for (const voice::settings::WhisperKey& k : voice::settings::whisperKeys()) {
            if (!whisperHeld_.contains(k.id)) continue;
            const quint64 target = voice::settings::whisperTarget(k.id, channel_);
            if (target == 0) continue;  // Nothing picked for it in this channel yet.
            if (k.room && setup.room(target) && !want.rooms.contains(QString::number(target)))
                want.rooms.append(QString::number(target));
            else if (!k.room && !want.users.contains(QString::number(target)))
                want.users.append(QString::number(target));
        }
        if (!want.users.isEmpty() || !want.rooms.isEmpty()) {
            want.mode = QStringLiteral("whisper");
            want.users.sort();
            want.rooms.sort();
            return want;
        }
    }

    if (priorityHeld_ && session_->canIn(channel_, model::PrioritySpeaker)) want.mode = QStringLiteral("priority");
    return want;
}

void VoiceController::talkKeysChanged(bool released) {
    const bool anyTalkKey = priorityHeld_ || broadcastHeld_ || !whisperHeld_.isEmpty();
    engine_->setPushToTalkHeld(pushHeld_ || anyTalkKey);

    if (released) {
        talkRelease_->start();
        return;
    }
    talkRelease_->stop();
    sendTalk();
}

void VoiceController::sendTalk() {
    const TalkRequest want = wantedTalk();
    if (want == sentTalk_ || phase_ != Phase::In) return;

    sentTalk_ = want;
    ++talkInFlight_;
    engine_->setWithheld(true);
    send(MAGIC_CALL_TALK, { {"mode", want.mode}, {"users", QJsonArray::fromStringList(want.users)},
                            {"rooms", QJsonArray::fromStringList(want.rooms)} });
}

bool VoiceController::eventFilter(QObject* watched, QEvent* event) {
    if (phase_ == Phase::Out || (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease))
        return QObject::eventFilter(watched, event);

    // Every widget sees a key once on its way up; only the window's first sighting counts.
    auto* key = static_cast<QKeyEvent*>(event);
    if (key->isAutoRepeat() || !watched->isWindowType()) return QObject::eventFilter(watched, event);

    const QKeySequence mute = voice::settings::muteKey();
    if (event->type() == QEvent::KeyPress && isKey(key, mute) && !(bare(mute) && typing())) {
        setMuted(!muted_);
        return true;
    }

    bool held = pushHeld_;
    if (trackHold(key, voice::settings::pushToTalkKey(), held)) {
        if (held != pushHeld_) {
            pushHeld_ = held;
            engine_->setPushToTalkHeld(pushHeld_ || priorityHeld_ || broadcastHeld_ || !whisperHeld_.isEmpty());
        }
        return true;
    }

    // Talk keys: each changes whom this device reaches while it is held.
    bool consumed = false;
    bool released = false;
    auto follow = [&](const QKeySequence& sequence, bool& state) {
        const bool before = state;
        if (!consumed && trackHold(key, sequence, state)) {
            consumed = true;
            released = released || (before && !state);
        }
    };
    follow(voice::settings::broadcastKey(), broadcastHeld_);
    follow(voice::settings::priorityKey(), priorityHeld_);
    for (const voice::settings::WhisperKey& k : voice::settings::whisperKeys()) {
        bool on = whisperHeld_.contains(k.id);
        follow(k.key, on);
        if (on) whisperHeld_.insert(k.id);
        else whisperHeld_.remove(k.id);
    }

    if (consumed) {
        talkKeysChanged(released);
        return true;
    }
    return QObject::eventFilter(watched, event);
}

}
