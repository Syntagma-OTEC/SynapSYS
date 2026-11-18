/**
 * @file VoiceHubCall.cpp
 * @brief VoiceController's hub calls (17g-6c, protocol 67): a Plexus Hub's voice and streaming channels, on the host's
 *        LiveKit, joined directly by the host's own members and through the home tunnel and relay by everyone else.
 *
 * Kept apart from VoiceController.cpp, whose channel and DM calls it shares the engine, the tunnel and the phases with.
 * Everything a frame says is read strictly (hubwire); a frame for another place than the call this device is in is
 * presence at most.
 * @author SashexSRB
 */

#include "VoiceController.h"

#include "src/controllers/MessageController.h"
#include "src/network/PeerRef.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/voice/CallPeers.h"
#include "src/voice/KeyWipe.h"
#include "src/voice/VoiceSettings.h"
#include "src/voice/VoiceTunnel.h"

#include <QDebug>
#include <QJsonArray>
#include <QRandomGenerator>
#include <QTimer>

namespace synapsys::controller {

using voice::VoiceEngine;

namespace {
    /** @brief HUB_CALL_JOINED asked again after NOT_IN_CALL, at most this often, this far apart. */
    constexpr int kHubJoinedTries = 5;
    constexpr int kHubJoinedRetryMs = 1000;

    /** @brief A hub call's voice: the host sets no bitrate, every participant sends the engine's default. */
    constexpr int kHubBitrateKbps = 96;

    /** @brief The most hub calls whose people are kept (every joined hub's call channels fit). */
    constexpr int kHubCallsKept = 256;

    /** @brief How long, after LiveKit took this device out, the host's word on why is awaited. */
    constexpr int kHubEndingWaitMs = 3000;

    /** @brief Keys of one hub call remembered against a replay (a new key per join, leave or kick: hours of a busy call). */
    constexpr int kHubKeysRemembered = 4096;
}

// --- Joining ------------------------------------------------------------------------------------------------

void VoiceController::joinHub(const HubCallPlace& place, bool voice) {
    if (!hubwire::isHostFp(place.hostFp) || !model::ids::isHexId(place.hub) || !model::ids::isHexId(place.channel)) return;
    if (!session_->isAuthenticated()) return;
    if (!available()) {
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceNotBuilt"));
        return;
    }

    // Already in it: only whether to talk along can change (a streaming channel's watcher joining the talk).
    if (place == hub_.place && phase_ != Phase::Out) {
        if (phase_ == Phase::In && place.streaming && voice != inVoice()) setVoiceJoined(voice);
        return;
    }

    // Out of any other call first; this one starts once the engine has let go.
    if (phase_ != Phase::Out) leave();
    if (engine_->state() != VoiceEngine::State::Idle) {
        pendingHub_ = place;
        pendingHubVoice_ = voice;
        engine_->disconnectFrom();
        return;
    }

    hub_ = HubCall{};
    hub_.place = place;
    hub_.joinVoice = !place.streaming || voice;
    setPhase(Phase::Ticket);
    QJsonObject body = hubBody();
    body["voice"] = hub_.joinVoice;
    sendHub(MAGIC_HUB_CALL_TICKET, body);
    emit hubCallsChanged(place.key());
}

void VoiceController::sendHub(quint32 magic, const QJsonObject& body) {
    if (hubSend_) hubSend_(magic, body);
    else socketManager_->sendHubRequest(magic, body);
}

void VoiceController::sendHubSet(const QJsonObject& body, bool stream) {
    // Bounded: a host that never answers leaves at most this many waiting; the oldest kinds go.
    if (hubSets_.size() >= 64) hubSets_.removeFirst();
    hubSets_.append(stream);
    hubStreamAsked_ = hubSets_.contains(true);
    sendHub(MAGIC_HUB_CALL_SET, body);
}

void VoiceController::refreshHubCall() {
    if (inHubCall() && phase_ == Phase::In) applyToEngine();
}

QJsonObject VoiceController::hubBody() const {
    return QJsonObject{ { "hostFp", hub_.place.hostFp }, { "hub", hub_.place.hub }, { "channel", hub_.place.channel } };
}

std::optional<HubCallPlace> VoiceController::placeOf(const QJsonObject& obj) {
    HubCallPlace p;
    p.hostFp = obj.value(QLatin1String("hostFp")).toString();
    p.hub = obj.value(QLatin1String("hub")).toString();
    p.channel = obj.value(QLatin1String("channel")).toString();
    if (!hubwire::isHostFp(p.hostFp) || !model::ids::isHexId(p.hub) || !model::ids::isHexId(p.channel)) return std::nullopt;
    return p;
}

bool VoiceController::namesHubCall(const QJsonObject& obj) const {
    const auto p = placeOf(obj);
    return p && inHubCall() && *p == hub_.place;
}

quint64 VoiceController::hubNumber(const QString& hubKey, const QString& fp, const QString& userId) const {
    return hubSide_.number ? hubSide_.number(hubKey, fp, userId) : 0;
}

bool VoiceController::isMeInHub(const hubwire::CallMember& m) const {
    const QString ownFp = hubSide_.ownFp ? hubSide_.ownFp() : QString();
    return !ownFp.isEmpty() && m.fp == ownFp && m.userId == QString::number(session_->user().userId());
}

void VoiceController::listHubCalls(const QString& hostFp, const QString& hub) {
    if (!hubwire::isHostFp(hostFp) || !model::ids::isHexId(hub)) return;
    sendHub(MAGIC_HUB_CALL_LIST, QJsonObject{ { "hostFp", hostFp }, { "hub", hub } });
}

void VoiceController::moderateHub(const QString& fp, const QString& userId, const QString& action) {
    static const QStringList kActions{ QStringLiteral("mute"), QStringLiteral("unmute"), QStringLiteral("disconnect"),
                                       QStringLiteral("stopstream") };
    if (!inHubCall() || phase_ != Phase::In || !hubwire::isFingerprint(fp) || !model::ids::isUserId(userId) || !kActions.contains(action))
        return;
    QJsonObject body = hubBody();
    body["target"] = QJsonObject{ { "fp", fp }, { "userId", userId } };
    body["action"] = action;
    sendHub(MAGIC_HUB_CALL_MODERATE, body);
}

// --- Frames -------------------------------------------------------------------------------------------------

void VoiceController::handleHubFrame(quint32 magic, const QJsonObject& obj) {
    switch (magic) {
        case MAGIC_HUB_CALL_TICKET_RESPONSE:   onHubTicket(obj); break;
        case MAGIC_HUB_CALL_JOINED_RESPONSE:   onHubJoined(obj); break;
        case MAGIC_HUB_CALL_UPDATE:            onHubUpdate(obj); break;
        case MAGIC_HUB_CALL_LIST_RESPONSE:     onHubList(obj); break;
        case MAGIC_HUB_CALL_KEY:               onHubKey(obj); break;
        case MAGIC_HUB_CALL_ENDED:             onHubEnded(obj); break;
        case MAGIC_HUB_CALL_SET_RESPONSE:      onHubAnswer(QStringLiteral("set"), obj); break;
        case MAGIC_HUB_CALL_MODERATE_RESPONSE: onHubAnswer(QStringLiteral("moderate"), obj); break;
        case MAGIC_HUB_CALL_LEAVE_RESPONSE:    break;  // Left either way: the host forgets a participant who is gone.
        default: break;
    }
}

void VoiceController::onHubTicket(const QJsonObject& obj) {
    if (phase_ != Phase::Ticket || !namesHubCall(obj)) return;
    const HubCallPlace place = hub_.place;

    if (obj.contains("error")) {
        const QString error = hubwire::errorWord(obj["error"]);
        reset();
        emit hubRefused(place, QStringLiteral("ticket"), error.isEmpty() ? QStringLiteral("SERVER_ERROR") : error);
        return;
    }

    // The host's own members get a ticket as for a local call; everyone else the tunnel's (and only then).
    hub_.callId = hubwire::callIdOf(obj);
    const hubwire::CallWay way = hubwire::callWayOf(obj);
    const bool ok = !hub_.callId.isEmpty()
        && ((way == hubwire::CallWay::Direct && place.hostFp.isEmpty()) || (way == hubwire::CallWay::Tunnel && !place.hostFp.isEmpty()));
    if (!ok) {
        qWarning() << "Voice: a hub call's ticket is not shaped right; not joined";
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceConnectFailed"));
        reset();
        return;
    }
    if (way == hubwire::CallWay::Direct) connectWithTicket(obj);
    else connectHubThere(obj);
}

bool VoiceController::connectHubThere(const QJsonObject& obj) {
    const auto relay = voice::callpeers::parseRelay(obj["relay"].toObject());
    const QString hostTag = hubSide_.hostTag ? hubSide_.hostTag(hub_.place.hostFp) : QString();
    const QString ownTag = hubSide_.ownTag ? hubSide_.ownTag() : QString();
    if (!relay || hostTag.isEmpty() || ownTag.isEmpty()) {
        qWarning() << "Voice: a hub call hosted elsewhere cannot be reached: no relay or no server keys";
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceConnectFailed"));
        reset();
        return false;
    }

    // Each connection the SDK makes is a channel to the home server; it never learns where the host's LiveKit is.
    const QString local = tunnel_->openHome(hub_.callId, [this](const QJsonObject& frame) { send(MAGIC_PLEXUS_CALL_TUNNEL, frame); });
    if (local.isEmpty()) {
        prompts_->warn(text("messageBox.voice.title"), text("label.voiceConnectFailed"));
        reset();
        return false;
    }
    hub_.tunneled = true;
    certificateRefused_ = false;

    // The host puts the real token in per connection; this one only has a token's shape.
    QByteArray filler(32, Qt::Uninitialized);
    QRandomGenerator::system()->generate(filler.begin(), filler.end());
    const auto b64 = QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals;
    const QString placeholder = QString::fromLatin1(QByteArray(R"({"alg":"HS256","typ":"JWT"})").toBase64(b64) + '.'
                                                    + QByteArray("{}").toBase64(b64) + '.' + filler.toBase64(b64));

    // The host's people are "u<id>" under its tag; this server's own come back as "r<ownTag>-<id>.<slot>".
    voice::CallReach reach;
    reach.remote = true;
    reach.hostTag = hostTag;
    reach.ownTag = ownTag;
    reach.relay = *relay;
    applyToEngine();
    setPhase(Phase::Connecting);
    engine_->connectTo(local, placeholder, reach);
    return true;
}

void VoiceController::onHubJoined(const QJsonObject& obj) {
    if (phase_ != Phase::Joining || !namesHubCall(obj)) return;
    // The answer echoes the session it is for: another's (an earlier ticket of this device) is not this one's.
    if (obj.contains("callId") && obj["callId"].toString() != hub_.callId) return;
    const HubCallPlace place = hub_.place;

    if (obj.contains("error")) {
        const QString error = hubwire::errorWord(obj["error"]);

        // LiveKit may list a newcomer a moment late: asked again, a second apart, a few times.
        if (error == QLatin1String("NOT_IN_CALL") && hub_.joinedTries < kHubJoinedTries) {
            ++hub_.joinedTries;
            const QString callId = hub_.callId;
            QTimer::singleShot(kHubJoinedRetryMs, this, [this, place, callId] {
                if (phase_ != Phase::Joining || hub_.place != place || hub_.callId != callId) return;
                QJsonObject joined = hubBody();
                joined["callId"] = callId;
                sendHub(MAGIC_HUB_CALL_JOINED, joined);
            });
            return;
        }
        endHubCall(true);
        emit hubRefused(place, QStringLiteral("joined"), error.isEmpty() ? QStringLiteral("SERVER_ERROR") : error);
        return;
    }

    // Who is in it, then the key: without one that is the host's and opens, the call would carry nothing safe to hear.
    onHubUpdate(obj);
    if (takeHubKey(obj) != KeyTake::Taken) {
        qWarning() << "Voice: a hub call's key did not verify or open; left";
        endHubCall(true);
        emit hubCallEnded(place, QStringLiteral("key"));
        return;
    }
    setPhase(Phase::In);
    applyToEngine();
    sendSelf();

    // Live, asked for before the join.
    if (pendingScreen_ || pendingCamera_) sendHubStream(pendingScreen_.has_value(), pendingCamera_.has_value());
}

VoiceController::KeyTake VoiceController::takeHubKey(const QJsonObject& obj) {
    // Another session's key (an earlier ticket of this device) is none of this one's business.
    if (obj.contains("callId") && obj["callId"].toString() != hub_.callId) return KeyTake::Stale;

    const auto strict = [](const QJsonValue& v, int maxBytes) {
        const auto d = QByteArray::fromBase64Encoding(v.toString().toLatin1().left(maxBytes * 2), QByteArray::AbortOnBase64DecodingErrors);
        return d && d.decoded.size() <= maxBytes ? d.decoded : QByteArray();
    };
    const QByteArray sealed = strict(obj["sealedKey"], 128);
    const QByteArray keySig = strict(obj["keySig"], 64);
    const QJsonValue indexValue = obj["keyIndex"];
    const int index = indexValue.isDouble() && indexValue.toDouble() == double(indexValue.toInt(-1)) ? indexValue.toInt(-1) : -1;
    if (index < 0 || index >= hubwire::kCallKeyRing) return KeyTake::Failed;

    // A late copy of the key held, or of one before it, changes nothing; it is not a failure.
    if (!hubwire::takeCallKey(hub_.keyIndex, index)) return hub_.keyIndex >= 0 ? KeyTake::Stale : KeyTake::Failed;

    // A key taken earlier in this call, sent again once the ring came round (review E-L3: its index can look ahead
    // again): stale, never taken twice. The host signs each key once, so its signature tells them apart.
    if (hub_.keySigs.contains(keySig)) return KeyTake::Stale;

    // Only the host's own key for this session: the home server that carries it could otherwise swap in one of its own.
    const QByteArray hostKey = hubSide_.hostKey ? hubSide_.hostKey(hub_.place.hostFp) : QByteArray();
    if (!hubwire::verifyCallKey(hostKey, hub_.place.hub, hub_.place.channel, hub_.callId, index, sealed, keySig)) return KeyTake::Failed;
    if (!hubSide_.openKey) return KeyTake::Failed;
    std::optional<QByteArray> key = hubSide_.openKey(sealed);
    if (!key || key->size() != hubwire::kCallKeyBytes) return KeyTake::Failed;

    hub_.keyIndex = index;
    hub_.keySigs.insert(keySig);
    hub_.keySigOrder.append(keySig);
    if (hub_.keySigOrder.size() > kHubKeysRemembered) hub_.keySigs.remove(hub_.keySigOrder.takeFirst());
    engine_->setKey(*key, index);
    voice::wipeKey(*key);
    return KeyTake::Taken;
}

void VoiceController::onHubKey(const QJsonObject& obj) {
    if ((phase_ != Phase::In && phase_ != Phase::Joining) || !namesHubCall(obj)) return;

    // A key sent while the join's answer is still on its way: the answer's own key comes with it.
    if (phase_ == Phase::Joining) return;

    // A newer key that is not the host's or does not open: the call would go on under a key the others no longer use.
    if (takeHubKey(obj) == KeyTake::Failed) {
        qWarning() << "Voice: a hub call's new key did not verify or open; left";
        const HubCallPlace place = hub_.place;
        endHubCall(true);
        emit hubCallEnded(place, QStringLiteral("key"));
    }
}

void VoiceController::onHubUpdate(const QJsonObject& obj) {
    const auto place = placeOf(obj);
    if (!place) return;
    const QString key = place->key();

    // Only the call channels of hubs this member joined, and only so many.
    if (hubSide_.isCallChannel && !hubSide_.isCallChannel(place->hubKey(), place->channel)) return;
    if (!hubCalls_.contains(key) && hubCalls_.size() >= kHubCallsKept) return;
    const QVector<hubwire::CallMember> members = hubwire::parseCallMembers(obj["members"].toArray());
    if (hubCalls_.value(key) == members && hubCalls_.contains(key) == !members.isEmpty()) return;

    if (members.isEmpty()) hubCalls_.remove(key);
    else hubCalls_.insert(key, members);

    // The call this device is in: a moderator's mute, a stream the host ended, a screen no longer there to watch.
    if (inHubCall() && *place == hub_.place && phase_ == Phase::In) {
        for (const hubwire::CallMember& m : members) {
            if (!isMeInHub(m) || hubStreamAsked_) continue;
            if (!m.screen && screenOn_) engine_->stopScreen();
            if (!m.camera && cameraOn_) engine_->stopCamera();
        }
        if (!hubWatching_.isEmpty() && hubSharer() != hubWatching_) watchHubScreen(false);
        applyToEngine();
    }
    emit hubCallsChanged(key);
}

void VoiceController::onHubList(const QJsonObject& obj) {
    if (obj.contains("error")) return;
    const QString hostFp = obj["hostFp"].toString();
    const QString hub = obj["hub"].toString();
    if (!hubwire::isHostFp(hostFp) || !model::ids::isHexId(hub)) return;

    // Every call of that hub as the host says now: the ones it no longer names are over.
    const QString prefix = hubwire::hubKey(hostFp, hub) + QLatin1Char('/');
    for (auto it = hubCalls_.begin(); it != hubCalls_.end();)
        it = it.key().startsWith(prefix) ? hubCalls_.erase(it) : std::next(it);
    const QHash<QString, QVector<hubwire::CallMember>> calls = hubwire::parseCallList(obj["calls"].toArray());
    const QString hubKey = hubwire::hubKey(hostFp, hub);
    for (auto it = calls.cbegin(); it != calls.cend(); ++it) {
        if (hubSide_.isCallChannel && !hubSide_.isCallChannel(hubKey, it.key())) continue;
        if (hubCalls_.size() >= kHubCallsKept) break;
        hubCalls_.insert(prefix + it.key(), it.value());
    }

    if (inHubCall() && hub_.place.hubKey() + QLatin1Char('/') == prefix && phase_ == Phase::In) applyToEngine();
    emit hubCallsChanged(QString());
}

void VoiceController::onHubEnded(const QJsonObject& obj) {
    // LiveKit took this device out a moment ago: the host's word says why.
    if (!hubEnding_.isEmpty() && placeOf(obj) == std::optional<HubCallPlace>(hubEnding_)
        && (!obj.contains("callId") || obj["callId"].toString() == hubEndingCall_)) {
        const HubCallPlace place = hubEnding_;
        hubEnding_ = HubCallPlace{};
        hubEndingCall_.clear();
        QString reason = hubwire::errorWord(QJsonValue(obj["reason"].toString().toUpper())).toLower();
        emit hubCallEnded(place, reason.isEmpty() ? QStringLiteral("host") : reason);
        return;
    }
    if (!namesHubCall(obj)) return;

    // An earlier session's end (a ticket again from this device) leaves the session held now alone.
    if (obj.contains("callId") && obj["callId"].toString() != hub_.callId) return;
    const HubCallPlace place = hub_.place;
    QString reason = hubwire::errorWord(QJsonValue(obj["reason"].toString().toUpper())).toLower();
    if (reason.isEmpty()) reason = QStringLiteral("host");
    endHubCall(false);
    emit hubCallEnded(place, reason);
}

void VoiceController::onHubAnswer(const QString& what, const QJsonObject& obj) {
    if (!namesHubCall(obj)) return;

    // Sets are answered in the order they went: only the answer to a stream's set grants a stream.
    const bool streamAnswer = what == QLatin1String("set") && !hubSets_.isEmpty() && hubSets_.takeFirst();
    hubStreamAsked_ = hubSets_.contains(true);

    if (obj.contains("error")) {
        const QString error = hubwire::errorWord(obj["error"]);
        if (streamAnswer) {
            pendingScreen_.reset();
            pendingCamera_.reset();
        }
        emit hubRefused(hub_.place, what, error.isEmpty() ? QStringLiteral("SERVER_ERROR") : error);
        return;
    }

    // Granted: what was asked for goes out (the host's LiveKit allows it now), what is no longer shown stops.
    if (!streamAnswer) return;
    if (hubStreamScreen_ && pendingScreen_) engine_->startScreen(*pendingScreen_, pendingQuality_);
    if (hubStreamCamera_ && pendingCamera_) engine_->startCamera(*pendingCamera_, pendingQuality_);
    if (!hubStreamScreen_ && screenOn_) engine_->stopScreen();
    if (!hubStreamCamera_ && cameraOn_) engine_->stopCamera();
    pendingScreen_.reset();
    pendingCamera_.reset();
}

// --- Streams and screens ------------------------------------------------------------------------------------

void VoiceController::goLiveHub(const std::optional<voice::VideoSource>& screen, const std::optional<voice::VideoSource>& camera,
                                int level, const QString& title) {
    if (!inHubCall() || (!screen && !camera)) return;

    // A voice channel shares one screen at a time and no camera (protocol 51 rules).
    if (!hub_.place.streaming && (camera || !screen)) return;
    pendingQuality_ = videoQuality(level);
    if (screen) pendingScreen_ = screen;
    if (camera) pendingCamera_ = camera;
    streamTitle_ = title.trimmed().left(hubwire::kCallTitleMax);
    if (phase_ != Phase::In) return;  // Asked for once the join is in (onHubJoined()).
    sendHubStream(screenOn_ || pendingScreen_.has_value(), cameraOn_ || pendingCamera_.has_value());
}

void VoiceController::sendHubStream(bool screen, bool camera) {
    if (!inHubCall()) return;
    hubStreamScreen_ = screen;
    hubStreamCamera_ = camera && hub_.place.streaming;
    QJsonObject body = hubBody();
    body["screen"] = hubStreamScreen_;
    if (hub_.place.streaming) {
        body["camera"] = hubStreamCamera_;
        body["title"] = streamTitle_;
    }
    sendHubSet(body, true);
}

QString VoiceController::hubSharer() const {
    if (!inHubCall() || hub_.place.streaming || phase_ != Phase::In) return {};
    for (const hubwire::CallMember& m : hubCalls_.value(hub_.place.key()))
        if (m.screen && !isMeInHub(m)) return m.key();
    return {};
}

int VoiceController::hubWatchers() const {
    if (!inHubCall() || hub_.place.streaming) return 0;
    int n = 0;
    for (const hubwire::CallMember& m : hubCalls_.value(hub_.place.key()))
        if (m.watching && !isMeInHub(m)) ++n;
    return n;
}

void VoiceController::watchHubScreen(bool on) {
    if (!inHubCall() || hub_.place.streaming) return;

    // One screen at a time in a voice channel: watching is of the one shared now (protocol 51 rules).
    const QString key = on ? hubSharer() : QString();
    if (on && key.isEmpty()) return;
    if (key == hubWatching_) return;
    hubWatching_ = key;
    QJsonObject body = hubBody();
    body["watching"] = !key.isEmpty();
    sendHubSet(body, false);
    applyToEngine();
    emit watchingChanged();
}

// --- The engine ---------------------------------------------------------------------------------------------

voice::VoiceRoute VoiceController::hubRoute() const {
    // Everyone else in the call, by the numbers the engine reads their identities as; someone whose server's key is not
    // known yet has none, and comes in when it is (refreshHubCall()).
    voice::VoiceRoute route;
    if (!inHubCall()) return route;
    const QString hubKey = hub_.place.hubKey();
    for (const hubwire::CallMember& m : hubCalls_.value(hub_.place.key())) {
        if (isMeInHub(m)) continue;
        const quint64 n = hubNumber(hubKey, m.fp, m.userId);
        if (n != 0) route.members.insert(n);
    }
    route.audience = route.sources = route.screenAudience = route.members;
    return route;
}

void VoiceController::applyHubToEngine(voice::VoiceOptions& options) {
    if (!pushedOptions_ || *pushedOptions_ != options) {
        pushedOptions_ = options;
        engine_->setOptions(options);
    }

    // One's own state as the host lists it: a moderator's mute holds across rejoins.
    bool serverMuted = false;
    bool listed = false;
    bool talking = hub_.joinVoice;
    for (const hubwire::CallMember& m : hubCalls_.value(hub_.place.key())) {
        if (!isMeInHub(m)) continue;
        listed = true;
        serverMuted = m.serverMuted;
        talking = m.voice;
    }
    const voice::VoiceRoute route = hubRoute();

    for (const quint64 id : std::as_const(route.members)) {
        const double gain = voice::settings::mutedForMe(id) ? 0.0 : voice::settings::volumeFor(id);
        const auto pushed = pushedGains_.constFind(id);
        if (pushed != pushedGains_.cend() && *pushed == gain) continue;
        pushedGains_.insert(id, gain);
        engine_->setPeerGain(id, gain);
    }
    engine_->setRoute(route);
    engine_->setBitrate(kHubBitrateKbps);
    engine_->setMayTalk(!serverMuted && (listed ? talking : hub_.joinVoice));
    engine_->setMicMuted(muted_);
    engine_->setDeafened(deafened_);
}

void VoiceController::awaitHubEnding() {
    // No leave: LiveKit has taken this device out, the host knows. Its HUB_CALL_ENDED says why, or the call was lost.
    hubEnding_ = hub_.place;
    hubEndingCall_ = hub_.callId;
    const quint64 gen = ++hubEndingGen_;
    QTimer::singleShot(kHubEndingWaitMs, this, [this, gen] {
        if (gen != hubEndingGen_ || hubEnding_.isEmpty()) return;
        const HubCallPlace place = hubEnding_;
        hubEnding_ = HubCallPlace{};
        hubEndingCall_.clear();
        emit hubCallEnded(place, QStringLiteral("removed"));
    });
}

void VoiceController::endHubCall(bool tell) {
    if (!inHubCall()) return;
    if (tell) sendHub(MAGIC_HUB_CALL_LEAVE, hubBody());

    // Hosted elsewhere and ended there: nothing more goes to the home server. Left here: the engine's leave goes
    // through the tunnel first (engineGone() closes it).
    if (hub_.tunneled && !tell) {
        tunnel_->silence();
        tunnel_->close();
    }
    if (engine_->state() != VoiceEngine::State::Idle) engine_->disconnectFrom();
    reset();
}

}
