/**
 * @file HubCallUi.cpp
 * @brief Implementation of HubCallUi.h.
 * @author SashexSRB
 */

#include "HubCallUi.h"

#include "src/controllers/hub/HubController.h"
#include "src/network/PlexusPeersStore.h"
#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/Menu.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/dialogs/GoLiveDialog.h"
#include "src/ui/components/elements/Hub/HubView.h"
#include "src/ui/components/elements/Voice/RoomSharePanel.h"
#include "src/ui/components/elements/Voice/StreamGrid.h"
#include "src/ui/components/elements/Voice/StreamPanel.h"
#include "src/ui/components/elements/Voice/VoiceConnectedPanel.h"
#include "src/ui/components/elements/Voice/VoiceRoomsPanel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"
#include "src/voice/VoiceSettings.h"

#include <QCoreApplication>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <sodium.h>

#include <algorithm>

namespace synapsys::controller {

using namespace hubwire;

namespace {
    /** @return A stand-in number for a participant whose server's key is not known: bit 62 set, never an engine's. */
    quint64 standIn(const QString& fp, const QString& userId) {
        const QByteArray key = memberKey(fp, userId).toUtf8();
        unsigned char h[8];
        crypto_generichash(h, sizeof(h), reinterpret_cast<const unsigned char*>(key.constData()), static_cast<unsigned long long>(key.size()),
                           nullptr, 0);
        quint64 n = 0;
        for (unsigned char b : h) n = (n << 8) | b;
        return (n & 0x3FFFFFFFFFFFFFFFULL) | 0x4000000000000000ULL;
    }

    /** @return The words of another view's own context: the local call views say the same things. */
    QString wordsOf(const char* context, const char* key) { return QCoreApplication::translate(context, key); }

    /** @brief How long after a call ended "left" the hub list is looked at: a hub left or an out comes with it. */
    constexpr int kLeftWaitMs = 1500;

    /** @brief How large a picture is received for a tile of @p height px. */
    voice::VideoSize sizeFor(int height) {
        if (height <= 240) return voice::VideoSize::Small;
        if (height <= 540) return voice::VideoSize::Medium;
        return voice::VideoSize::Full;
    }
}

HubCallUi::HubCallUi(HubController* hubs, VoiceController* voice, ChatPage* page, session::ClientSession* session,
                     ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), hubs_(hubs), voice_(voice), page_(page), session_(session), prompts_(prompts) {
    Q_ASSERT(hubs_ && voice_ && page_ && session_);
}

QString HubCallUi::text(const char* key) const {
    return QCoreApplication::translate("HubCallUi", key);
}

QString HubCallUi::homeName() const {
    return homeName_ ? homeName_() : QString();
}

void HubCallUi::setOwnFlags(Flags flags) {
    own_ = flags;
    for (const Hub& h : hubs_->hubs())
        for (const Channel& c : h.channels)
            if (c.isCall()) emit peopleChanged(h.key(), c.id);
    showOpen();
}

void HubCallUi::connectSignals() {
    HubView* view = page_->hubView();
    view->callStreams()->setFrames(&voice_->engine()->frames());
    view->callShare()->setFrames(&voice_->engine()->frames());

    // Who is in which call: the rows under the list, the open page, the panel.
    connect(voice_, &VoiceController::hubCallsChanged, this, [this](const QString& key) {
        for (const Hub& h : hubs_->hubs())
            for (const Channel& c : h.channels)
                if (c.isCall() && (key.isEmpty() || key == channelKey(h.hostFp, h.hub, c.id))) emit peopleChanged(h.key(), c.id);
        refreshPage();
        refreshPanel();
    });
    connect(voice_, &VoiceController::stateChanged, this, [this] {
        refreshPage();
        refreshPanel();
    });
    connect(voice_, &VoiceController::liveChanged, this, [this] {
        refreshPage();
        refreshPanel();
    });
    connect(voice_, &VoiceController::watchingChanged, this, &HubCallUi::refreshPage);
    connect(voice_, &VoiceController::speakingChanged, this, &HubCallUi::refreshSpeaking);
    connect(voice_->engine(), &voice::VoiceEngine::videosChanged, this, &HubCallUi::refreshPage);
    connect(voice_, &VoiceController::hubRefused, this, &HubCallUi::onRefused);
    connect(voice_, &VoiceController::hubCallEnded, this, &HubCallUi::onEnded);

    // A host back, or a hub's list, asks for the calls the rows show (a fresh connection: onConnected()).
    connect(session_, &session::ClientSession::cleared, this, [this] { listed_.clear(); });
    connect(hubs_, &HubController::hubsChanged, this, [this] {
        for (const Hub& h : hubs_->hubs())
            if (h.joined && std::any_of(h.channels.cbegin(), h.channels.cend(), [](const Channel& c) { return c.isCall(); })) listCalls(h.key());
        checkGone();
        showOpen();
    });
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serversChanged, voice_, &VoiceController::refreshHubCall);
    connect(hubs_, &HubController::hostBack, this, [this](const QString& key) { listCalls(key, true); });
    connect(hubs_, &HubController::membersChanged, this, [this](const QString& key) {
        // A server's key learnt: its people in the call are heard (and hear) from now on.
        if (voice_->inHubCall() && voice_->hubPlace().hubKey() == key) voice_->refreshHubCall();
        for (const Hub& h : hubs_->hubs())
            if (h.key() == key)
                for (const Channel& c : h.channels)
                    if (c.isCall()) emit peopleChanged(h.key(), c.id);
        refreshPage();
        refreshPanel();
    });
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] {
        // Pictures land: the page's faces again (the list's rows repaint on their own).
        refreshPage();
    });
    connect(hubs_, &HubController::pictureStored, this, [this] {
        for (const Hub& h : hubs_->hubs())
            for (const Channel& c : h.channels)
                if (c.isCall()) emit peopleChanged(h.key(), c.id);
        refreshPage();
    });

    // The voice page: the lobby joins, a person's menu, Watch and back.
    VoiceRoomsPanel* rooms = view->callRooms();
    connect(rooms, &VoiceRoomsPanel::roomActivated, this, [this](quint64) {
        const HubCallPlace place = placeOf(hubs_->openHub(), hubs_->openChannel());
        if (!place.isEmpty() && blockedWhy(place.hubKey()).isEmpty()) join(place, true);
    });
    connect(rooms, &VoiceRoomsPanel::personMenuRequested, this, [this](quint64 number, const QPoint& at) { openPersonMenu(number, at); });
    connect(rooms, &VoiceRoomsPanel::watchRequested, this, [this](quint64) { voice_->watchHubScreen(true); });
    connect(view->callShare(), &RoomSharePanel::backClicked, this, [this] { voice_->watchHubScreen(false); });
    connect(view->callShare()->grid(), &StreamGrid::resized, this, &HubCallUi::updateWatched);
    connect(view->callShare()->grid(), &StreamGrid::optionsRequested, this, [this](quint64 number, const QPoint& at) { openPersonMenu(number, at); });

    // The streaming page: Watch or Join voice, the round controls, the tiles.
    StreamPanel* streams = view->callStreams();
    const auto openPlace = [this] { return placeOf(hubs_->openHub(), hubs_->openChannel()); };
    connect(streams, &StreamPanel::watchRequested, this, [this, openPlace] {
        const HubCallPlace place = openPlace();
        if (!place.isEmpty() && blockedWhy(place.hubKey()).isEmpty()) join(place, false);
    });
    connect(streams, &StreamPanel::joinVoiceRequested, this, [this, openPlace] {
        const HubCallPlace place = openPlace();
        if (!place.isEmpty() && blockedWhy(place.hubKey()).isEmpty()) join(place, true);
    });
    connect(streams, &StreamPanel::tilesResized, this, &HubCallUi::updateWatched);
    connect(streams, &StreamPanel::tileClicked, this, [this](quint64 number) {
        focus_ = true;
        focused_ = number;
        refreshPage();
    });
    connect(streams, &StreamPanel::optionsRequested, this, [this](quint64 number, const QPoint& at) { openPersonMenu(number, at); });
    connect(streams, &StreamPanel::resumeClicked, this, [this](quint64 number) {
        paused_.remove(number);
        refreshPage();
    });
    connect(streams, &StreamPanel::showPicked, this, [this](quint64 number, StreamShow show) {
        voice::settings::setStreamShowFor(number, voice::settings::StreamShow(int(show)));
        refreshPage();
    });
    connect(streams, &StreamPanel::soundClicked, this, [this](quint64 number) {
        voice::settings::setStreamMutedFor(number, !voice::settings::streamMutedFor(number));
        refreshPage();
    });
    connect(streams, &StreamPanel::shareScreenClicked, this, [this] {
        if (voice_->showing(voice::VideoKind::Screen)) voice_->stopLive(voice::VideoKind::Screen);
        else openGoLive(false);
    });
    connect(streams, &StreamPanel::cameraClicked, this, [this] {
        if (voice_->showing(voice::VideoKind::Camera)) voice_->stopLive(voice::VideoKind::Camera);
        else openGoLive(true);
    });
    connect(streams, &StreamPanel::microphoneClicked, this, [this] {
        if (!voice_->inVoice()) voice_->setVoiceJoined(true);
        else voice_->setMuted(!(voice_->muted() || voice_->deafened()));
    });
    connect(streams, &StreamPanel::deafenClicked, this, [this] { voice_->setDeafened(!voice_->deafened()); });
    connect(streams, &StreamPanel::leaveClicked, voice_, &VoiceController::leave);
    connect(streams, &StreamPanel::settingsClicked, this, &HubCallUi::voiceSettingsRequested);

    // No windows of its own, no theatre in a hub's streaming page: the tiles, their menus and the round controls.
    streams->setWindowButtonsShown(false);

    // The call panel at the foot of the left column, while a hub call is on.
    VoiceConnectedPanel* panel = page_->voiceConnected();
    connect(panel, &VoiceConnectedPanel::shareRequested, this, [this] {
        if (!voice_->inHubCall() || voice_->hubPlace().streaming) return;
        if (voice_->showing(voice::VideoKind::Screen)) voice_->stopLive(voice::VideoKind::Screen);
        else openGoLive(false);
    });
    connect(panel, &VoiceConnectedPanel::openRequested, this, [this] {
        if (!voice_->inHubCall()) return;
        const HubCallPlace place = voice_->hubPlace();
        emit openChannelRequested(place.hubKey(), place.channel);
    });
}

// --- Places and names ------------------------------------------------------------------------------------------

HubCallPlace HubCallUi::placeOf(const QString& hubKey, const QString& channelId) const {
    const Hub* h = hubs_->hub(hubKey);
    const Channel* c = hubs_->channel(hubKey, channelId);
    if (!h || !h->joined || !c || !c->isCall()) return {};
    HubCallPlace place;
    place.hostFp = h->hostFp;
    place.hub = h->hub;
    place.channel = c->id;
    place.streaming = c->kind == ChannelKind::Streaming;
    return place;
}

QString HubCallUi::hubName(const QString& hubKey) const {
    const Hub* h = hubs_->hub(hubKey);
    return h ? h->name : QString();
}

QString HubCallUi::channelName(const HubCallPlace& place) const {
    const Channel* c = hubs_->channel(place.hubKey(), place.channel);
    return c ? c->name : QString();
}

QString HubCallUi::whereOf(const HubCallPlace& place) const {
    // One call: names holding "%2" stay names.
    return text("label.hubCallWhere").arg(channelName(place), hubName(place.hubKey()));
}

QString HubCallUi::blockedWhy(const QString& hubKey) const {
    const Hub* h = hubs_->hub(hubKey);
    if (!h) return {};

    // Hosted here: this server's own voice. Elsewhere: the host's voice and this server's relay (PEERS calls).
    if (h->hostFp.isEmpty()) {
        if (own_.host) return {};
        // One call each: names holding "%2" stay names.
        return text("label.hubCallNoHost").arg(h->name, homeName());
    }
    const auto server = network::PlexusPeersStore::instance().byFingerprint(h->hostFp);
    if (server && server->callHost) return {};
    if (!own_.relay) return text("label.hubCallNeedsRelay").arg(h->name, homeName());
    return text("label.hubCallNoHost").arg(h->name, hubs_->hostName(*h));
}

QVector<HubCallUi::Face> HubCallUi::facesOf(const HubCallPlace& place) const {
    QVector<Face> out;
    const QString hubKey = place.hubKey();
    const QString ownFp = hubs_->ownFingerprint();
    bool unknown = false;
    for (const hubwire::CallMember& m : voice_->hubMembers(place.key())) {
        Face f;
        f.member = m;
        f.you = voice_->isMeInHub(m);
        f.number = voice_->hubNumber(hubKey, m.fp, m.userId);
        if (f.number == 0) f.number = standIn(m.fp, m.userId);

        // Only what a verified card says; another server's people as name@alias.
        const bool home = m.fp == ownFp;
        const Card* card = hubs_->card(hubKey, m.fp, m.userId);
        const QString base = card ? (card->displayName.isEmpty() ? card->username : card->displayName) : QString();
        if (base.isEmpty()) {
            f.name = wordsOf("VoiceViewController", "label.voiceSomeone");
            unknown = true;
        } else {
            f.name = home ? base : base + QLatin1Char('@') + hubs_->serverName(hubKey, m.fp);
        }
        f.letter = card ? card->username : f.name;
        if (card) {
            f.pictureHash = card->avatarHash;
            if (!card->avatarHash.isEmpty() && synapsys::utils::AvatarStore::instance().get(card->avatarHash).isEmpty())
                hubs_->wantPicture(hubKey, *card);
        }
        out.append(f);
    }

    // People nobody here has a card of yet: the hub's first members page, once (it holds the ranks too).
    if (unknown) hubs_->fetchRanks(hubKey);
    return out;
}

VoiceFace HubCallUi::voiceFace(const Face& face) const {
    VoiceFace f;
    f.userId = face.number;
    f.name = face.name;
    f.username = face.letter;
    f.avatar = face.pictureHash.isEmpty() ? QString() : synapsys::utils::AvatarStore::instance().get(face.pictureHash);
    f.you = face.you;
    f.speaking = voice_->speaking(face.number);
    f.muted = face.member.muted;
    f.deafened = face.member.deafened;
    f.serverMuted = face.member.serverMuted;
    f.live = face.member.live();
    return f;
}

QVector<HubList::CallPerson> HubCallUi::peopleOf(const QString& hubKey, const QString& channelId) const {
    const HubCallPlace place = placeOf(hubKey, channelId);
    QVector<HubList::CallPerson> out;
    if (place.isEmpty()) return out;
    for (const Face& f : facesOf(place)) out.append({ f.name, f.letter, f.pictureHash, f.member.voice });
    return out;
}

bool HubCallUi::inCall(const HubCallPlace& place) const {
    return !place.isEmpty() && voice_->inHubCall() && voice_->hubPlace() == place;
}

// --- Asking ---------------------------------------------------------------------------------------------------

void HubCallUi::listCalls(const QString& hubKey, bool again) {
    const Hub* h = hubs_->hub(hubKey);
    if (!h || !h->joined || !h->up || (!again && listed_.contains(hubKey))) return;
    listed_.insert(hubKey);
    voice_->listHubCalls(h->hostFp, h->hub);
}

void HubCallUi::checkGone() {
    if (!voice_->inHubCall()) return;
    const HubCallPlace place = voice_->hubPlace();
    if (placeOf(place.hubKey(), place.channel).isEmpty()) voice_->leave();
}

void HubCallUi::join(const HubCallPlace& place, bool voice) {
    // Everyone in the call needs their server's key to be heard: the hub's first members page holds the servers.
    hubs_->fetchRanks(place.hubKey());
    voice_->joinHub(place, voice);
}

void HubCallUi::activate(const QString& hubKey, const QString& channelId) {
    const HubCallPlace place = placeOf(hubKey, channelId);
    if (place.isEmpty()) return;
    listCalls(hubKey);

    // A voice channel's row joins its call (board HubSidebar); a streaming channel's only opens it: Watch or Join voice.
    if (!place.streaming && !inCall(place) && blockedWhy(hubKey).isEmpty()) join(place, true);
    showOpen();
}

// --- The pages -------------------------------------------------------------------------------------------------

void HubCallUi::showOpen() {
    if (!page_) return;
    HubView* view = page_->hubView();
    const HubCallPlace place = placeOf(hubs_->openHub(), hubs_->openChannel());
    if (place.isEmpty()) {
        if (view->mode() != HubView::Mode::Posts) view->setMode(HubView::Mode::Posts);
        view->setCallNote(QString());
        return;
    }
    view->setMode(place.streaming ? HubView::Mode::Streaming : HubView::Mode::Voice);
    view->setCallNote(blockedWhy(place.hubKey()));
    listCalls(place.hubKey());
    refreshPage();
}

void HubCallUi::refreshPage() {
    if (!page_ || !page_->isHubShown()) {
        updateWatched();
        applyStreamSound();
        return;
    }
    const HubCallPlace place = placeOf(hubs_->openHub(), hubs_->openChannel());
    if (!place.isEmpty()) {
        if (place.streaming) refreshStreamPage(place);
        else refreshVoicePage(place);
    }
    updateWatched();
    applyStreamSound();
}

void HubCallUi::refreshVoicePage(const HubCallPlace& place) {
    HubView* view = page_->hubView();
    const QVector<Face> faces = facesOf(place);
    const bool here = inCall(place);
    const bool connected = here && voice_->phase() == VoiceController::Phase::In;

    // The lobby alone: no rooms, talk modes or stage in a hub (protocol 67).
    VoiceRoomView lobby;
    for (const Face& f : faces) lobby.people.append(voiceFace(f));

    // Someone else's screen in the call: Watch it; one's own: how many watch (boards VSShare, VSLive).
    const QString sharer = connected ? voice_->hubSharer() : QString();
    QString sharerName;
    for (const Face& f : faces)
        if (f.member.key() == sharer) sharerName = f.name;
    const int watchers = voice_->hubWatchers();
    if (!sharer.isEmpty() && voice_->watchingHubScreen() != sharer) {
        if (sharerName.size() > 16) sharerName = sharerName.left(15) + QChar(0x2026);
        lobby.watch = wordsOf("VoiceViewController", "button.roomShareWatch").arg(sharerName);
    } else if (connected && voice_->showing(voice::VideoKind::Screen)) {
        lobby.watching = wordsOf("VoiceViewController", "label.roomShareWatching").arg(watchers);
    }

    const bool joinable = !here && voice_->available() && blockedWhy(place.hubKey()).isEmpty();
    const Hub* h = hubs_->hub(place.hubKey());
    view->callRooms()->setEncryptedBy(h ? hubs_->hostName(*h) : QString(QChar(0x2014)));
    view->callRooms()->setRooms({ lobby }, 0, here, joinable, 96, false, {});
    view->callRooms()->setBroadcast(QString(), QString());
    view->callRooms()->setStagePlace(VoiceRoomsPanel::StagePlace::None, 0, false);

    // While one watches, the picture takes the lobby's place (board VSWatch).
    const QString watched = connected ? voice_->watchingHubScreen() : QString();
    view->setWatching(!watched.isEmpty());
    if (watched.isEmpty()) {
        view->callShare()->setTile(StreamView{});
        return;
    }
    int watching = 0;
    StreamView tile;
    for (const Face& f : faces) {
        if (f.member.watching) ++watching;
        if (f.member.key() != watched) continue;
        tile.userId = f.number;
        tile.name = f.name;
        tile.username = f.letter;
        tile.avatar = voiceFace(f).avatar;
        tile.screen = true;
        tile.liveSinceMs = f.member.liveSince;
        tile.speaking = voice_->speaking(f.number);
        tile.watching = watching;
        tile.sound = voice_->engine()->hasStreamSound(f.number);
        tile.soundMuted = voice::settings::streamMutedFor(f.number);
    }
    view->callShare()->setRoom(channelName(place),
                               wordsOf("VoiceViewController", "label.roomShareFacts").arg(QString::number(faces.size())).arg(watching),
                               lobby.people);
    view->callShare()->setTile(tile);
}

void HubCallUi::refreshStreamPage(const HubCallPlace& place) {
    HubView* view = page_->hubView();
    StreamPanel* panel = view->callStreams();
    const QVector<Face> faces = facesOf(place);
    const bool here = inCall(place);

    // What this device picked for the tiles lasts for the call.
    if (streamsOf_ != (here ? place.key() : QString())) {
        streamsOf_ = here ? place.key() : QString();
        focus_ = false;
        focused_ = 0;
        paused_.clear();
    }

    QVector<StreamView> live;
    QVector<VoiceFace> inVoice;
    const int others = std::max(0, int(faces.size()) - 1);
    for (const Face& f : faces) {
        if (f.member.voice) inVoice.append(voiceFace(f));
        if (!f.member.live()) continue;
        StreamView s;
        s.userId = f.number;
        s.name = f.name;
        s.username = f.letter;
        s.avatar = voiceFace(f).avatar;
        s.title = f.member.title;
        s.liveSinceMs = f.member.liveSince;
        s.screen = f.member.screen;
        s.camera = f.member.camera;
        s.you = f.you;
        s.speaking = voice_->speaking(f.number);
        s.watching = others;
        s.paused = paused_.contains(f.number);
        s.show = StreamShow(int(voice::settings::streamShowFor(f.number)));
        s.sound = !s.you && voice_->engine()->hasStreamSound(f.number);
        s.soundMuted = voice::settings::streamMutedFor(f.number);
        live.append(s);
    }

    const bool open = blockedWhy(place.hubKey()).isEmpty();
    if (!here || voice_->phase() != VoiceController::Phase::In) {
        panel->showOutside(live, voice_->available() && open, open);
        return;
    }
    StreamPanel::Controls c;
    c.sharing = voice_->showing(voice::VideoKind::Screen);
    c.camera = voice_->showing(voice::VideoKind::Camera);
    c.canShare = true;
    c.canCamera = true;
    c.inVoice = voice_->inVoice();
    c.canSpeak = true;
    c.muted = voice_->muted();
    c.deafened = voice_->deafened();
    panel->setLayout(focus_ ? StreamPanel::Layout::Focus : StreamPanel::Layout::Grid, focused_);
    panel->showInside(live, inVoice, c);
}

void HubCallUi::refreshSpeaking() {
    if (!page_ || !voice_->inHubCall()) return;
    QSet<quint64> talking;
    const HubCallPlace place = voice_->hubPlace();
    for (const hubwire::CallMember& m : voice_->hubMembers(place.key())) {
        const quint64 n = voice_->hubNumber(place.hubKey(), m.fp, m.userId);
        if (n != 0 && voice_->speaking(n)) talking.insert(n);
    }
    HubView* view = page_->hubView();
    view->callRooms()->setSpeaking(talking);
    view->callStreams()->setSpeaking(talking);
    view->callShare()->setSpeaking(talking);
}

void HubCallUi::refreshPanel() {
    if (!page_ || !voice_->inHubCall()) return;
    VoiceConnectedPanel* panel = page_->voiceConnected();
    const HubCallPlace place = voice_->hubPlace();
    const auto status = voice_->reconnecting() ? VoiceConnectedPanel::Status::Reconnecting
                      : voice_->phase() == VoiceController::Phase::In ? VoiceConnectedPanel::Status::Connected
                                                                      : VoiceConnectedPanel::Status::Connecting;
    panel->setVisible(true);
    panel->setTitle(QString());
    panel->setCall(status, whereOf(place), voice_->roundTripMs());

    // A voice channel: Share screen beside Leave, one screen at a time (boards VSShare, VSLive).
    if (place.streaming) {
        panel->setShare(false, false, false, QString());
        return;
    }
    const bool connected = voice_->phase() == VoiceController::Phase::In;
    const bool sharing = voice_->showing(voice::VideoKind::Screen);
    const QString sharer = voice_->hubSharer();
    QString tip;
    if (!sharer.isEmpty())
        for (const Face& f : facesOf(place))
            if (f.member.key() == sharer) tip = wordsOf("VoiceViewController", "tooltip.roomShareTaken").arg(f.name);
    panel->setShare(true, sharing, connected && (sharing || tip.isEmpty()), tip);
}

// --- Pictures and sound ------------------------------------------------------------------------------------------

void HubCallUi::updateWatched() {
    if (!voice_->inHubCall() || voice_->phase() != VoiceController::Phase::In || !page_) return;

    // Each tile's picture at its size; a camera in a screen's corner small; a paused one not at all.
    QHash<QPair<quint64, int>, voice::VideoSize> sizes;
    auto add = [&](quint64 number, voice::VideoKind kind, voice::VideoSize size) {
        const QPair<quint64, int> key{ number, int(kind) };
        if (!sizes.contains(key) || int(size) > int(sizes.value(key))) sizes.insert(key, size);
    };
    auto take = [&](quint64 number, bool screen, bool camera, const QSize& size) {
        if (paused_.contains(number)) return;
        const auto show = screen && camera ? voice::settings::streamShowFor(number) : voice::settings::StreamShow::Both;
        const bool wantScreen = screen && show != voice::settings::StreamShow::Camera;
        const bool wantCamera = camera && show != voice::settings::StreamShow::Screen;
        if (wantScreen) add(number, voice::VideoKind::Screen, sizeFor(size.height()));
        if (wantCamera) add(number, voice::VideoKind::Camera, wantScreen ? voice::VideoSize::Small : sizeFor(size.height()));
    };
    HubView* view = page_->hubView();
    const bool shown = page_->isHubShown() && placeOf(hubs_->openHub(), hubs_->openChannel()) == voice_->hubPlace();
    if (shown && view->callStreams()->isVisible())
        for (const StreamPanel::TileSize& tile : view->callStreams()->tileSizes()) take(tile.userId, tile.screen, tile.camera, tile.size);
    if (shown && view->callShare()->isVisible())
        for (const StreamGrid::Place& p : view->callShare()->grid()->layoutTiles()) {
            const StreamView& v = view->callShare()->grid()->tiles()[p.index];
            take(v.userId, v.screen, v.camera, p.rect.size());
        }

    QList<voice::VideoWant> wants;
    for (auto it = sizes.cbegin(); it != sizes.cend(); ++it) wants.append({ it.key().first, voice::VideoKind(it.key().second), it.value() });
    voice_->engine()->setWatched(wants);
}

void HubCallUi::applyStreamSound() {
    if (!voice_->inHubCall()) return;

    // Everyone live in a streaming call but those muted here; in a voice call only the screen one watches.
    QHash<quint64, double> gains;
    if (voice_->phase() == VoiceController::Phase::In) {
        const HubCallPlace place = voice_->hubPlace();
        for (const hubwire::CallMember& m : voice_->hubMembers(place.key())) {
            if (!m.live() || voice_->isMeInHub(m)) continue;
            if (!place.streaming && m.key() != voice_->watchingHubScreen()) continue;
            const quint64 n = voice_->hubNumber(place.hubKey(), m.fp, m.userId);
            if (n == 0 || voice::settings::streamMutedFor(n)) continue;
            gains.insert(n, voice::settings::streamVolumeFor(n));
        }
    }
    voice_->engine()->setStreamSound(gains);
}

void HubCallUi::openGoLive(bool camera) {
    if (!voice_->inHubCall() || voice_->phase() != VoiceController::Phase::In || !page_) return;
    const HubCallPlace place = voice_->hubPlace();
    const Channel* c = hubs_->channel(place.hubKey(), place.channel);
    if (!c) return;

    // Someone else live already counts against the channel's most at once.
    int liveNow = 0;
    for (const hubwire::CallMember& m : voice_->hubMembers(place.key()))
        if (m.live() && !voice_->isMeInHub(m)) ++liveNow;

    auto* dialog = place.streaming
        ? new GoLiveDialog(c->name, 2, liveNow, std::max(1, c->maxStreams), camera ? GoLiveDialog::Tab::Camera : GoLiveDialog::Tab::Screens,
                           voice_->showing(camera ? voice::VideoKind::Camera : voice::VideoKind::Screen), lastLevel_)
        : new GoLiveDialog(c->name, 2, 0, 1, GoLiveDialog::Tab::Screens, false, lastLevel_);
    // A voice channel's screen is for everyone in its call: the picker says so (board VSPicker).
    if (!place.streaming)
        dialog->forRoom(wordsOf("VoiceViewController", "label.roomShareWhere").arg(c->name, hubName(place.hubKey())),
                        wordsOf("VoiceViewController", "label.roomShareNobody").arg(c->name));
    connect(dialog, &QDialog::finished, this, [this, dialog, place](int result) {
        if (result != QDialog::Accepted || !inCall(place)) return;
        lastLevel_ = dialog->level();
        voice_->goLiveHub(dialog->screenSource(), place.streaming ? dialog->cameraSource() : std::nullopt, dialog->level(), dialog->title());
    });
    ui::OverlayOptions options;
    options.heading = false;
    ui::Overlay::open(dialog, page_->window(), options);
}

// --- A participant's menu ----------------------------------------------------------------------------------------

QMenu* HubCallUi::openPersonMenu(quint64 number, const QPoint& globalPos) {
    const HubCallPlace place = placeOf(hubs_->openHub(), hubs_->openChannel());
    if (place.isEmpty() || number == 0) return nullptr;
    Face face;
    for (const Face& f : facesOf(place))
        if (f.number == number) face = f;
    if (face.member.userId.isEmpty()) return nullptr;

    using ui::Menu;
    using ui::menuIcon;
    auto* menu = new Menu(page_);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    Menu::addHeading(*menu, face.name);

    // For this device alone: how loud they are, and Mute for me (board VCVoiceMenu).
    if (!face.you) {
        auto* box = new QWidget(menu);
        box->setObjectName(QStringLiteral("voiceMenuVolume"));
        auto* column = new QVBoxLayout(box);
        column->setContentsMargins(10, 4, 10, 4);
        column->setSpacing(6);
        auto* row = new QHBoxLayout;
        auto* label = new QLabel(wordsOf("VoiceViewController", "label.voiceVolumeForYou"), box);
        label->setObjectName(QStringLiteral("menuHeading"));
        auto* value = new QLabel(box);
        row->addWidget(label, 1);
        row->addWidget(value);
        column->addLayout(row);
        auto* slider = new QSlider(Qt::Horizontal, box);
        slider->setRange(0, int(voice::settings::kMaxPeerGain * 100));
        slider->setSingleStep(5);
        slider->setPageStep(25);
        slider->setValue(int(voice::settings::volumeFor(number) * 100 + 0.5));
        slider->setAccessibleName(label->text());
        value->setText(QStringLiteral("%1 %").arg(slider->value()));
        connect(slider, &QSlider::valueChanged, this, [this, number, value](int v) {
            value->setText(QStringLiteral("%1 %").arg(v));
            voice_->setVolume(number, v / 100.0);
        });
        column->addWidget(slider);
        auto* volume = new QWidgetAction(menu);
        volume->setDefaultWidget(box);
        menu->addAction(volume);

        QAction* mute = menu->addAction(menuIcon(u"mic-off"), wordsOf("VoiceViewController", "action.voiceMuteForMe"));
        mute->setCheckable(true);
        mute->setChecked(voice::settings::mutedForMe(number));
        connect(mute, &QAction::toggled, this, [this, number](bool on) { voice_->setMutedForMe(number, on); });
    }

    // A hub moderator and up, on a lower rank only (E1), while in the call: the host checks again.
    const QString hubKey = place.hubKey();
    const Rank mine = hubs_->myRank(hubKey);
    const Rank theirs = hubs_->rankOf(hubKey, face.member.fp, face.member.userId);
    if (!face.you && inCall(place) && voice_->phase() == VoiceController::Phase::In && mine >= Rank::Moderator && theirs < mine) {
        Menu::addHeading(*menu, wordsOf("VoiceViewController", "label.voiceModeration"));
        const QString fp = face.member.fp, userId = face.member.userId;
        const bool muted = face.member.serverMuted;
        menu->addAction(menuIcon(u"mic-off"), muted ? wordsOf("VoiceViewController", "action.voiceUnmuteForEveryone")
                                                    : wordsOf("VoiceViewController", "action.voiceMuteForEveryone"),
                        this, [this, fp, userId, muted] { voice_->moderateHub(fp, userId, muted ? QStringLiteral("unmute") : QStringLiteral("mute")); });
        if (face.member.live()) {
            QAction* stop = menu->addAction(Menu::fitted(*menu, ui::literalMnemonic(text("action.hubCallStopStream").arg(face.name))), this,
                                            [this, fp, userId] { voice_->moderateHub(fp, userId, QStringLiteral("stopstream")); });
            stop->setIcon(menuIcon(u"screen-stop"));
        }
        QAction* out = menu->addAction(wordsOf("VoiceViewController", "action.voiceDisconnect"), this,
                                       [this, fp, userId] { voice_->moderateHub(fp, userId, QStringLiteral("disconnect")); });
        Menu::markDanger(out, u"hangup");
    }

    if (menu->actions().size() <= 1) {
        delete menu;
        return nullptr;
    }
    menu->popup(globalPos);
    return menu;
}

// --- What the host says ------------------------------------------------------------------------------------------

void HubCallUi::onRefused(const HubCallPlace& place, const QString& what, const QString& error) {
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
        // Protocol 68: calls pause while the hub moves, and live on the new host after.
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

void HubCallUi::onEnded(const HubCallPlace& place, const QString& reason) {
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
