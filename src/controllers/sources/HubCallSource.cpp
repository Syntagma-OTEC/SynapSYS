#include "HubCallSource.h"

#include "src/controllers/hub/HubController.h"
#include "src/store/PlexusPeersStore.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/media/AvatarCache.h"
#include "src/store/AvatarStore.h"
#include "src/ui/base/Avatars.h"
#include "src/ui/base/rows/PersonPicture.h"

#include <QCoreApplication>
#include <QTimer>

#include <algorithm>

namespace synapsys::controller {

using namespace hubwire;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("HubCallSource", key); }

    /** @return The words of another view's own context: the local call views say the same things. */
    QString wordsOf(const char* context, const char* key) { return QCoreApplication::translate(context, key); }

    /** @brief How long after a call ended "left" the hub list is looked at: a hub left or an out comes with it. */
    constexpr int kLeftWaitMs = 1500;
}

HubCallSource::HubCallSource(HubController* hubs, VoiceController* voice, session::ClientSession* session, ui::IUserPrompts* prompts,
                             QObject* parent)
    : CallSource(voice, parent), hubs_(hubs), session_(session), prompts_(prompts) {
    connect(voice_, &VoiceController::hubCallsChanged, this, [this](const QString& key) {
        for (const Hub& h : hubs_->hubs())
            for (const Channel& c : h.channels)
                if (c.isCall() && (key.isEmpty() || key == channelKey(h.hostFp, h.hub, c.id))) emit peopleChanged(h.key(), c.id);
        emit changed();
    });
    connect(voice_, &VoiceController::hubRefused, this, &HubCallSource::onRefused);
    connect(voice_, &VoiceController::hubCallEnded, this, &HubCallSource::onEnded);

    // A host back, or a hub's list, asks for the calls the rows show.
    connect(session_, &session::ClientSession::cleared, this, [this] { listed_.clear(); });
    connect(hubs_, &HubController::hubsChanged, this, [this] {
        for (const Hub& h : hubs_->hubs())
            if (h.joined && std::any_of(h.channels.cbegin(), h.channels.cend(), [](const Channel& c) { return c.isCall(); })) listCalls(h.key());
        checkGone();
        emit changed();
    });
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serversChanged, voice_, &VoiceController::refreshHubCall);
    connect(hubs_, &HubController::hostBack, this, [this](const QString& key) { listCalls(key, true); });
    connect(hubs_, &HubController::membersChanged, this, [this](const QString& key) {
        // A server's key learnt: its people in the call are heard (and hear) from now on.
        if (voice_->inHubCall() && voice_->hubPlace().hubKey() == key) voice_->refreshHubCall();
        sayPeople(key);
        emit changed();
    });
    // A picture stored or drawn: the faces under the rows again. Who talks: only the rings of the call this device is in.
    const auto pictures = [this] {
        sayPeople();
        emit changed();
    };
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, pictures);
    connect(hubs_, &HubController::pictureStored, this, pictures);
    connect(voice_, &VoiceController::speakingChanged, this, [this] {
        if (voice_->inHubCall()) emit peopleChanged(voice_->hubPlace().hubKey(), voice_->hubPlace().channel);
    });
}

void HubCallSource::setOwnFlags(Flags flags) {
    own_ = flags;
    sayPeople();
    emit changed();
}

void HubCallSource::sayPeople(const QString& hubKey) {
    for (const Hub& h : hubs_->hubs())
        if (hubKey.isEmpty() || h.key() == hubKey)
            for (const Channel& c : h.channels)
                if (c.isCall()) emit peopleChanged(h.key(), c.id);
}

// --- Places and names ------------------------------------------------------------------------------------------

HubCallPlace HubCallSource::placeOf(const QString& hubKey, const QString& channelId) const {
    const Hub* h = hubs_->hub(hubKey);
    const Channel* c = hubs_->channel(hubKey, channelId);
    if (!h || !h->joined || !c || !c->isCall()) return {};
    HubCallPlace place;
    place.hostFp = h->hostFp;
    place.hub = h->hub;
    place.channel = c->id;
    place.streaming = c->kind == model::ChannelType::Streaming;
    return place;
}

QString HubCallSource::hubName(const QString& hubKey) const {
    const Hub* h = hubs_->hub(hubKey);
    return h ? h->name : QString();
}

QString HubCallSource::name(const model::Place& place) const {
    const Channel* c = hubs_->channel(place.hubId, place.id);
    return c ? c->name : QString();
}

QString HubCallSource::where(const model::Place& place) const {
    // One call: names holding "%2" stay names.
    return text("label.hubCallWhere").arg(name(place), hubName(place.hubId));
}

QString HubCallSource::encryptedBy(const model::Place& place) const {
    const Hub* h = hubs_->hub(place.hubId);
    return h ? hubs_->hostName(*h) : QString(QChar(0x2014));
}

QString HubCallSource::blockedWhy(const QString& hubKey) const {
    const Hub* h = hubs_->hub(hubKey);
    if (!h) return {};

    // Hosted here: this server's own voice. Elsewhere: the host's voice and this server's relay (PEERS calls).
    if (h->hostFp.isEmpty()) {
        if (own_.host) return {};
        // One call each: names holding "%2" stay names.
        return text("label.hubCallNoHost").arg(h->name, hubs_->homeName());
    }
    const auto server = network::PlexusPeersStore::instance().byFingerprint(h->hostFp);
    if (server && server->callHost) return {};
    if (!own_.relay) return text("label.hubCallNeedsRelay").arg(h->name, hubs_->homeName());
    return text("label.hubCallNoHost").arg(h->name, hubs_->hostName(*h));
}

// --- Who is in a call ------------------------------------------------------------------------------------------

QVector<QPair<quint64, hubwire::CallMember>> HubCallSource::numbered(const HubCallPlace& place) const {
    QVector<QPair<quint64, hubwire::CallMember>> out;
    for (const hubwire::CallMember& m : voice_->hubMembers(place.key())) {
        quint64 n = voice_->hubNumber(place.hubKey(), m.fp, m.userId);
        out.append({ n != 0 ? n : standInNumber(m.fp, m.userId), m });
    }
    return out;
}

QVector<controller::CallMember> HubCallSource::members(const model::Place& place) const {
    QVector<controller::CallMember> out;
    const HubCallPlace hp = placeOf(place);
    if (hp.isEmpty()) return out;

    // A voice channel's one shared screen: those watching it watch its sharer.
    const auto list = numbered(hp);
    quint64 sharing = 0;
    for (const auto& [n, m] : list)
        if (!hp.streaming && m.screen) sharing = n;
    for (const auto& [n, m] : list) {
        controller::CallMember c;
        c.userId = n;
        c.muted = m.muted;
        c.deafened = m.deafened;
        c.serverMuted = m.serverMuted;
        c.voice = m.voice;
        c.screen = m.screen;
        c.camera = m.camera;
        c.title = m.title;
        c.liveSinceMs = m.liveSince;
        c.watching = m.watching ? sharing : 0;
        out.append(c);
    }
    return out;
}

void HubCallSource::nameFaces(const model::Place& place, QVector<CallFace>& faces) const {
    const HubCallPlace hp = placeOf(place);
    QHash<quint64, hubwire::CallMember> byNumber;
    for (const auto& [n, m] : numbered(hp)) byNumber.insert(n, m);

    // Only what a verified card says; another server's people as name@alias.
    const QString ownFp = hubs_->ownFingerprint();
    bool unknown = false;
    for (CallFace& f : faces) {
        const hubwire::CallMember m = byNumber.value(f.userId);
        const Card* card = hubs_->card(place.hubId, m.fp, m.userId);
        const QString base = card ? (card->displayName.isEmpty() ? card->username : card->displayName) : QString();
        if (base.isEmpty()) {
            f.name = wordsOf("VoiceViewController", "label.voiceSomeone");
            unknown = true;
        } else {
            f.name = m.fp == ownFp ? base : base + QLatin1Char('@') + hubs_->serverName(place.hubId, m.fp);
        }
        f.username = card ? card->username : f.name;
        if (!card || card->avatarHash.isEmpty()) continue;
        f.avatar = utils::AvatarStore::instance().get(card->avatarHash);
        if (f.avatar.isEmpty()) hubs_->wantPicture(place.hubId, *card);
    }

    // People nobody here has a card of yet: the hub's first members page, once (it holds the ranks too).
    if (unknown) hubs_->fetchRanks(place.hubId);
}

QVector<CallFace> HubCallSource::peopleOf(const QString& hubKey, const QString& channelId) const {
    const model::Place place = model::Place::hubChannel(hubKey, channelId);
    QVector<CallFace> out = faces(place);
    const auto list = numbered(placeOf(place));
    for (int i = 0; i < out.size() && i < list.size(); ++i) {
        const Card* card = hubs_->card(hubKey, list[i].second.fp, list[i].second.userId);
        const QString linked = card && !out[i].avatar.isEmpty() ? ui::personpicture::linkedKey(card->avatarHash) : QString();
        out[i].picture = ui::avatar::of(out[i].username, out[i].avatar, 20, true, linked);
    }
    return out;
}

quint64 HubCallSource::me(const model::Place& place) const {
    for (const auto& [n, m] : numbered(placeOf(place)))
        if (voice_->isMeInHub(m)) return n;
    return 0;
}

bool HubCallSource::here(const model::Place& place) const {
    const HubCallPlace hp = placeOf(place);
    return !hp.isEmpty() && voice_->inHubCall() && voice_->hubPlace() == hp;
}

quint64 HubCallSource::sharer(const model::Place& place) const {
    const QString key = here(place) ? voice_->hubSharer() : QString();
    for (const auto& [n, m] : numbered(placeOf(place)))
        if (!key.isEmpty() && m.key() == key) return n;
    return 0;
}

quint64 HubCallSource::watching(const model::Place& place) const {
    const QString key = here(place) ? voice_->watchingHubScreen() : QString();
    for (const auto& [n, m] : numbered(placeOf(place)))
        if (!key.isEmpty() && m.key() == key) return n;
    return 0;
}

void HubCallSource::watch(const model::Place&, quint64 number) {
    voice_->watchHubScreen(number != 0);
}

VoiceChannelSetup HubCallSource::setup(const model::Place& place) const {
    // The lobby alone: no rooms, talk modes or stage in a hub; the host holds a streaming channel's most at once.
    VoiceChannelSetup setup;
    const Channel* c = hubs_->channel(place.hubId, place.id);
    setup.maxStreams = c && c->kind == model::ChannelType::Streaming ? std::max(1, c->maxStreams) : 1;
    return setup;
}

// --- Asking ---------------------------------------------------------------------------------------------------

void HubCallSource::listCalls(const QString& hubKey, bool again) {
    const Hub* h = hubs_->hub(hubKey);
    if (!h || !h->joined || !h->up || (!again && listed_.contains(hubKey))) return;
    listed_.insert(hubKey);
    voice_->listHubCalls(h->hostFp, h->hub);
}

void HubCallSource::checkGone() {
    if (!voice_->inHubCall()) return;
    const HubCallPlace place = voice_->hubPlace();
    if (placeOf(place.hubKey(), place.channel).isEmpty()) voice_->leave();
}

void HubCallSource::join(const model::Place& place, bool voice) {
    const HubCallPlace hp = placeOf(place);
    if (hp.isEmpty() || !blockedWhy(place.hubId).isEmpty()) return;
    // Everyone in the call needs their server's key to be heard: the hub's first members page holds the servers.
    hubs_->fetchRanks(place.hubId);
    voice_->joinHub(hp, voice);
}

void HubCallSource::goLive(const model::Place& place, const std::optional<voice::VideoSource>& screen,
                           const std::optional<voice::VideoSource>& camera, int level, const QString& title) {
    // From outside a streaming channel's call: joined to watch first; what goes live waits in VoiceController until then.
    if (!here(place) && streaming(place)) join(place, false);
    if (!here(place)) return;
    voice_->goLiveHub(screen, streaming(place) ? camera : std::nullopt, level, title);
}

void HubCallSource::moderate(const model::Place& place, quint64 number, const QString& action) {
    for (const auto& [n, m] : numbered(placeOf(place)))
        if (n == number) voice_->moderateHub(m.fp, m.userId, action);
}

bool HubCallSource::may(const model::Place& place, ChannelAction action, quint64 whom) const {
    if (placeOf(place).isEmpty()) return false;
    switch (action) {
        case ChannelAction::Join: return blockedWhy(place.hubId).isEmpty();
        case ChannelAction::Speak:
        case ChannelAction::Camera:
        case ChannelAction::ShareScreen: return true;
        case ChannelAction::MuteMembers:
        case ChannelAction::MoveMembers: break;
        default: return false;
    }

    // A hub moderator and up, on a lower rank only, while in the call: the host checks again.
    if (whom == 0 || !here(place) || voice_->phase() != VoiceController::Phase::In) return false;
    for (const auto& [n, m] : numbered(placeOf(place)))
        if (n == whom) return hubs_->myRank(place.hubId) >= Rank::Moderator && hubs_->rankOf(place.hubId, m.fp, m.userId) < hubs_->myRank(place.hubId);
    return false;
}

// --- What the host says ------------------------------------------------------------------------------------------

void HubCallSource::onRefused(const HubCallPlace& place, const QString& what, const QString& error) {
    if (!prompts_) return;
    const QString hub = hubName(place.hubKey());
    const Hub* h = hubs_->hub(place.hubKey());
    const QString host = h ? hubs_->hostName(*h) : QString();
    QString line;
    // One call each: names holding "%2" stay names.
    if (error == QLatin1String("NOT_SUPPORTED") || error == QLatin1String("NOT_LINKED")) {
        const QString why = blockedWhy(place.hubKey());
        line = why.isEmpty() ? text("label.hubCallNotHere").arg(hub) : why;
    } else if (error == QLatin1String("CALL_UNAVAILABLE") || error == QLatin1String("VOICE_UNAVAILABLE")) {
        line = text("label.hubCallNotHere").arg(hub);
    } else if (error == QLatin1String("HOST_OFFLINE") || error == QLatin1String("PEER_UNREACHABLE")) {
        line = text("label.hubCallHostOffline").arg(host);
    } else if (error == QLatin1String("RELAY_UNAVAILABLE")) {
        line = text("label.hubCallRelayDown");
    } else if (error == QLatin1String("MOVING") || error == QLatin1String("MOVED")) {
        // Calls pause while the hub moves, and live on the new host after.
        line = (error == QLatin1String("MOVING") ? text("label.hubCallMoving") : text("label.hubCallMovedAway")).arg(hub);
    } else if (error == QLatin1String("BANNED")) {
        line = text("label.hubCallBanned").arg(hub);
    } else if (error == QLatin1String("NOT_MEMBER")) {
        line = text("label.hubCallNotMember").arg(hub);
    } else if (error == QLatin1String("NOT_ALLOWED")) {
        line = what == QLatin1String("moderate") ? text("label.hubCallModerateRefused") : text("label.hubCallNotAllowed");
    } else if (error == QLatin1String("CALLS_FULL")) {
        line = text("label.hubCallsBusy");
    } else {
        // CALL_FULL, STREAMS_FULL, ROOM_SHARE_TAKEN, RATE_LIMITED, DEVICE_NOT_LINKED ... as a local call says them.
        line = errorText_ ? errorText_(error) : QCoreApplication::translate("MessageController", "messageBox.unknownError.error");
    }
    prompts_->warn(wordsOf("VoiceController", "messageBox.voice.title"), line);
}

void HubCallSource::onEnded(const HubCallPlace& place, const QString& reason) {
    if (!prompts_) return;
    const QString hub = hubName(place.hubKey());
    const Hub* h = hubs_->hub(place.hubKey());
    const QString host = h ? hubs_->hostName(*h) : QString();

    // Banned: HUB_OUT says it. Left: said unless the hub was left or this member taken out of it (that says it already);
    // the list comes a moment after the end, so it is looked at then.
    if (reason == QLatin1String("banned")) return;
    if (reason == QLatin1String("left")) {
        const QString key = place.hubKey();
        QTimer::singleShot(kLeftWaitMs, this, [this, key, hub] {
            const Hub* still = hubs_->hub(key);
            if (!prompts_ || !still || !still->joined) return;
            prompts_->info(wordsOf("VoiceController", "messageBox.voice.title"), text("label.hubCallLeft").arg(hub));
        });
        return;
    }
    QString line;
    // One call each: names holding "%2" stay names.
    if (reason == QLatin1String("disconnected")) line = text("label.hubCallDisconnected").arg(hub);
    else if (reason == QLatin1String("host") || reason == QLatin1String("link")) line = text("label.hubCallLost").arg(host);
    else if (reason == QLatin1String("time")) line = text("label.hubCallTime");
    else if (reason == QLatin1String("channel")) line = wordsOf("VoiceController", "label.voiceEndedChannel");
    else if (reason == QLatin1String("relay")) line = text("label.hubCallRelayDown");
    else if (reason == QLatin1String("key")) line = text("label.hubCallKeyFailed");
    else if (reason == QLatin1String("moved")) line = text("label.hubCallEndedMoving").arg(hub);
    else line = wordsOf("VoiceController", "label.voiceConnectionLost");
    prompts_->info(wordsOf("VoiceController", "messageBox.voice.title"), line);
}

}
