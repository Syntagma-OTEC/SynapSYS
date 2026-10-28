#include "VoiceController.h"

#include "src/controllers/MessageController.h"
#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/voice/VoiceSettings.h"
#include "src/voice/engine/VoiceEngine.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>

namespace synapsys::controller {

using voice::VoiceEngine;

namespace {
    /** @return A positive id given as text, or 0. */
    quint64 idFrom(const QJsonValue& v) {
        bool ok = false;
        const quint64 id = v.toString().toULongLong(&ok);
        return ok ? id : 0;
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
    engine_->setOptions(voice::settings::options());
}

VoiceController::~VoiceController() {
    if (qApp) qApp->removeEventFilter(this);
}

void VoiceController::connectSignals() {
    connect(messageController_, &MessageController::callFrame, this, &VoiceController::handleFrame);

    // A fresh connection: whatever call there was, the server ended it with the old one.
    connect(messageController_, &MessageController::loginSuccessful, this, [this] {
        reset();
        calls_.clear();
        emit callsChanged(0);
        send(MAGIC_CALL_LIST, {});
    });
    connect(socketManager_, &network::SocketManager::reconnecting, this, [this] { reset(); });
    connect(socketManager_, &network::SocketManager::connectionEnded, this, [this] { reset(); });
    connect(session_, &session::ClientSession::cleared, this, [this] {
        reset();
        calls_.clear();
        emit callsChanged(0);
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

void VoiceController::join(quint64 channelId) {
    if (channelId == 0 || !session_->isAuthenticated()) return;
    if (!available()) {
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceNotBuilt"));
        return;
    }
    if (channelId == channel_ && phase_ != Phase::Out) return;

    // One call at a time: the server takes us out of the other when this one is joined.
    // The engine lets go of the old one first; the new one starts once it has.
    if (phase_ != Phase::Out) reset();
    if (engine_->state() != VoiceEngine::State::Idle) {
        pendingJoin_ = channelId;
        engine_->disconnectFrom();
        return;
    }

    channel_ = channelId;
    setPhase(Phase::Ticket);
    send(MAGIC_CALL_TICKET, { {"channelId", QString::number(channelId)} });
}

void VoiceController::leave() {
    pendingJoin_ = 0;
    if (phase_ == Phase::Out) return;
    send(MAGIC_CALL_LEAVE, {});
    engine_->disconnectFrom();
    reset();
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
    if (phase_ == Phase::In) send(MAGIC_CALL_SELF, { {"muted", muted_ || deafened_}, {"deafened", deafened_} });
}

void VoiceController::setVolume(quint64 userId, double gain) {
    voice::settings::setVolumeFor(userId, gain);
    if (!voice::settings::mutedForMe(userId)) engine_->setPeerGain(userId, voice::settings::volumeFor(userId));
}

void VoiceController::setMutedForMe(quint64 userId, bool muted) {
    voice::settings::setMutedForMe(userId, muted);
    engine_->setPeerGain(userId, muted ? 0.0 : voice::settings::volumeFor(userId));
    emit callsChanged(channel_);
}

void VoiceController::moderate(quint64 channelId, quint64 userId, const QString& action) {
    send(MAGIC_CALL_MODERATE, { {"channelId", QString::number(channelId)}, {"userId", QString::number(userId)},
                                {"action", action} });
}

void VoiceController::reloadSettings() {
    applyToEngine();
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
        case MAGIC_CALL_SELF_RESPONSE:
        case MAGIC_CALL_MODERATE_RESPONSE: onRefused(magic, obj); break;
        default: break;
    }
}

void VoiceController::onTicket(const QJsonObject& obj) {
    if (phase_ != Phase::Ticket || idFrom(obj["channelId"]) != channel_) return;

    if (obj.contains("error")) {
        prompts_->warn(text("messageBox.voice.title"), messageController_->getErrorMessage(obj["error"].toString()));
        reset();
        return;
    }

    const QString url = obj["url"].toString();
    const QString token = obj["token"].toString();
    if (url.isEmpty() || url.size() > 512 || token.isEmpty() || token.size() > 8192) {
        reset();
        return;
    }

    applyToEngine();
    setPhase(Phase::Connecting);
    engine_->connectTo(url, token);
}

void VoiceController::engineConnected() {
    if (phase_ != Phase::Connecting) return;
    setPhase(Phase::Joining);
    send(MAGIC_CALL_JOINED, { {"channelId", QString::number(channel_)}, {"muted", muted_ || deafened_}, {"deafened", deafened_} });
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
}

void VoiceController::onKey(const QJsonObject& obj) {
    if (phase_ == Phase::Out || idFrom(obj["channelId"]) != channel_) return;

    const auto decoded = QByteArray::fromBase64Encoding(obj["key"].toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    const int index = obj["keyIndex"].toInt(-1);
    if (!decoded || decoded.decoded.size() != 32 || index < 0 || index > 15) return;
    engine_->setKey(decoded.decoded, index);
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
        members.append(member);
    }

    if (members.isEmpty()) calls_.remove(channelId);
    else calls_.insert(channelId, members);
    if (channelId == channel_) applyToEngine();
    emit callsChanged(channelId);
}

void VoiceController::onList(const QJsonObject& obj) {
    calls_.clear();
    for (const QJsonValue& v : obj["calls"].toArray()) onUpdate(v.toObject());
    emit callsChanged(0);
}

void VoiceController::onEnded(const QJsonObject& obj) {
    if (phase_ == Phase::Out || idFrom(obj["channelId"]) != channel_) return;

    const QString reason = obj["reason"].toString();
    engine_->disconnectFrom();
    reset();

    if (reason == QLatin1String("disconnected")) prompts_->info(text("messageBox.voice.title"), text("label.voiceEndedModerator"));
    else if (reason == QLatin1String("permissions")) prompts_->info(text("messageBox.voice.title"), text("label.voiceEndedPermissions"));
    else prompts_->info(text("messageBox.voice.title"), text("label.voiceEndedChannel"));
}

void VoiceController::onRefused(quint32 magic, const QJsonObject& obj) {
    Q_UNUSED(magic);
    const QString error = obj["error"].toString();
    if (error.isEmpty() || error == QLatin1String("NOT_IN_CALL")) return;
    prompts_->warn(text("messageBox.voice.title"), messageController_->getErrorMessage(error));
}

void VoiceController::engineGone(const QString& reason, bool failed) {
    // The old call let go for a new one: on to it, with nothing to say.
    if (pendingJoin_ != 0) {
        const quint64 next = pendingJoin_;
        pendingJoin_ = 0;
        join(next);
        return;
    }
    if (phase_ == Phase::Out) return;

    // The media server let go of us: the call is over for this device, also at the server.
    send(MAGIC_CALL_LEAVE, {});
    reset();

    if (failed) {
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
    pushHeld_ = false;
    speaking_.clear();
    remoteSpeaking_.clear();
    roundTripMs_ = -1;
    engine_->setPeers({});
    setPhase(Phase::Out);
    if (wasIn) {
        emit speakingChanged();
        emit stateChanged();
    }
}

void VoiceController::applyToEngine() {
    voice::VoiceOptions options = voice::settings::options();

    // Without Use voice activity in this channel, push to talk it is.
    if (channel_ != 0 && !session_->canIn(channel_, model::UseVoiceActivity)) options.voiceActivity = false;
    engine_->setOptions(options);
    if (channel_ == 0) return;

    const quint64 me = quint64(session_->user().userId());
    bool serverMuted = false;
    QSet<quint64> peers;
    for (const CallMember& m : calls_.value(channel_)) {
        if (m.userId == me) serverMuted = m.serverMuted;
        else peers.insert(m.userId);
    }

    for (const quint64 id : std::as_const(peers))
        engine_->setPeerGain(id, voice::settings::mutedForMe(id) ? 0.0 : voice::settings::volumeFor(id));
    engine_->setPeers(peers);
    engine_->setMayTalk(session_->canIn(channel_, model::Speak) && !serverMuted);
    engine_->setMicMuted(muted_);
    engine_->setDeafened(deafened_);
}

// --- Keys ---------------------------------------------------------------------------

bool VoiceController::eventFilter(QObject* watched, QEvent* event) {
    if (phase_ == Phase::Out || (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease))
        return QObject::eventFilter(watched, event);

    // Every widget sees a key once on its way up; only the window's first sighting counts.
    auto* key = static_cast<QKeyEvent*>(event);
    if (key->isAutoRepeat() || !watched->isWindowType()) return QObject::eventFilter(watched, event);

    if (event->type() == QEvent::KeyPress && isKey(key, voice::settings::muteKey())) {
        setMuted(!muted_);
        return true;
    }

    const QKeySequence push = voice::settings::pushToTalkKey();
    if (!push.isEmpty() && key->key() == push[0].key()) {
        const bool wasHeld = pushHeld_;
        const bool held = event->type() == QEvent::KeyPress ? isKey(key, push) : false;
        if (held != pushHeld_) {
            pushHeld_ = held;
            engine_->setPushToTalkHeld(held);
        }
        // Only the key's own presses and releases are kept from the window; typed, it is a letter as ever.
        if (held || (event->type() == QEvent::KeyRelease && wasHeld)) return true;
    }
    return QObject::eventFilter(watched, event);
}

}
