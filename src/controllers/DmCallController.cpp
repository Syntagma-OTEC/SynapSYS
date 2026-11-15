#include "DmCallController.h"

#include "AppLockController.h"
#include "VoiceController.h"

#include "src/controllers/dm/DmConversationController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/network/NotifySettings.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/ui/Menu.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/dialogs/GoLiveDialog.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/Voice/CallComparePanel.h"
#include "src/ui/components/elements/Voice/DmCallPanel.h"
#include "src/ui/components/elements/Voice/IncomingCallCard.h"
#include "src/ui/components/elements/Voice/StreamGrid.h"
#include "src/ui/components/elements/Voice/StreamWindow.h"
#include "src/ui/components/elements/Voice/VoiceConnectedPanel.h"
#include "src/ui/components/models/DmConversationsModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/notify/RingSound.h"
#include "src/ui/pages/ChatColumns.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"
#include "src/voice/KeyWipe.h"
#include "src/voice/VoiceSettings.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QLabel>
#include <QRandomGenerator>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <sodium.h>

namespace synapsys::controller {

namespace peers = network::peer;
using voice::callpeers::Host;

namespace {
    QString text(const char* key) {
        return QCoreApplication::translate("DmCallController", key);
    }

    /** @return A ring older or newer than this, by the sender's clock, never rings: a missed call. */
    constexpr qint64 kFreshMs = DmCallController::kRingMs + 15'000;

    /** @brief How many call ids are kept to drop a ring that repeats one. */
    constexpr int kHandledMax = 256;

    QString newCallId() {
        QByteArray bytes(16, Qt::Uninitialized);
        randombytes_buf(bytes.data(), size_t(bytes.size()));
        return QString::fromLatin1(bytes.toHex());
    }

    bool validId(const QString& id) {
        if (id.size() != 32) return false;
        for (const QChar c : id)
            if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f')))) return false;
        return true;
    }

    /** @return "4:12" or "1:02:05". */
    QString clock(qint64 ms) {
        const qint64 s = std::max<qint64>(0, ms / 1000);
        if (s < 3600) return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
        return QStringLiteral("%1:%2:%3").arg(s / 3600).arg((s / 60) % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
    }
}

DmCallController::DmCallController(VoiceController* voice, DmMessageController* messages, DmConversationController* conversations,
                                   ChatPage* page, UsersTreeModel* members, session::ClientSession* session,
                                   ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), voice_(voice), messages_(messages), conversations_(conversations), page_(page), members_(members),
      session_(session), prompts_(prompts) {}

DmCallController::~DmCallController() {
    voice::wipeKey(call_.key);
    voice::wipeKey(offer_.key);
}

void DmCallController::connectSignals() {
    ringTimer_ = new QTimer(this);
    ringTimer_->setSingleShot(true);
    ringTimer_->setInterval(kRingMs);
    offerTimer_ = new QTimer(this);
    offerTimer_->setSingleShot(true);
    offerTimer_->setInterval(kRingMs);
    goneTimer_ = new QTimer(this);
    goneTimer_->setSingleShot(true);
    goneTimer_->setInterval(kGoneMs);
    tick_ = new QTimer(this);
    tick_->setInterval(1000);
    ring_ = new ui::RingSound(this);

    card_ = new IncomingCallCard(page_->window());
    connect(card_, &IncomingCallCard::accepted, this, &DmCallController::accept);
    connect(card_, &IncomingCallCard::declined, this, &DmCallController::decline);

    connect(messages_, &DmMessageController::callSignalReceived, this, &DmCallController::onSignal);
    connect(messages_, &DmMessageController::ownCallSignalReceived, this, &DmCallController::onOwnSignal);
    connect(messages_, &DmMessageController::verifyCallReceived, this, &DmCallController::onVerifyCall);

    // The lock covers the window: no card and no ring over it, and a ring still live shows again once it opens.
    connect(&AppLockGate::instance(), &AppLockGate::locked, this, &DmCallController::presentOffer);
    connect(&AppLockGate::instance(), &AppLockGate::unlocked, this, &DmCallController::presentOffer);

    // Nobody answered this side's ring: it is cancelled at the other end, and so missed there.
    connect(ringTimer_, &QTimer::timeout, this, [this] {
        if (call_.peer.isEmpty() || !call_.outgoing || call_.answered) return;
        const QString peer = call_.peer;
        send(peer, QStringLiteral("cancel"), call_.id);
        line(peer, QStringLiteral("noanswer"), true);
        finish();
    });
    connect(offerTimer_, &QTimer::timeout, this, [this] {
        if (offer_.peer.isEmpty()) return;
        line(offer_.peer, QStringLiteral("missed"), false);
        dismissOffer();
    });

    // The other side gone from the room for good, without a word: a crash, a lost connection.
    connect(goneTimer_, &QTimer::timeout, this, [this] {
        if (call_.peer.isEmpty() || !call_.answered) return;
        send(call_.peer, QStringLiteral("end"), call_.id);
        line(call_.peer, QStringLiteral("ended:%1").arg(call_.since.elapsed() / 1000), true);
        finish();
    });
    connect(voice_->engine(), &voice::VoiceEngine::peersChanged, this, [this] {
        if (call_.peer.isEmpty() || voice_->dmPeerKey() != call_.peer) return;
        if (voice_->engine()->peers().contains(peerNumber())) {
            call_.seenPeer = true;
            goneTimer_->stop();
        } else if (call_.seenPeer && call_.answered) {
            goneTimer_->start();
        }
    });

    connect(tick_, &QTimer::timeout, this, [this] {
        if (!offer_.peer.isEmpty()) card_->setRingingFor(int(offer_.since.elapsed() / 1000));
        refreshPanel();
        refreshLeftPanel();
    });

    connect(voice_, &VoiceController::dmLeft, this, &DmCallController::onVoiceLeft);
    connect(voice_, &VoiceController::dmRefused, this, &DmCallController::onVoiceRefused);

    // Dropped with the connection: over here, said to them when it can be. Queued, so an app that is
    // closing has nothing left to do.
    connect(voice_, &VoiceController::dmDropped, this, [this](const QString& peer) {
        if (call_.peer.isEmpty() || call_.peer != peer) return;
        if (call_.answered) line(peer, QStringLiteral("ended:%1").arg(call_.since.isValid() ? call_.since.elapsed() / 1000 : 0), call_.outgoing);
        finish();
    }, Qt::QueuedConnection);
    connect(voice_, &VoiceController::stateChanged, this, [this] {
        // In the room: the camera asked for goes on now.
        if (cameraPending_ && !call_.peer.isEmpty() && voice_->dmPeerKey() == call_.peer
            && voice_->phase() == VoiceController::Phase::In) {
            cameraPending_ = false;
            voice::VideoSource camera;
            camera.kind = voice::VideoSource::Kind::Camera;
            voice_->showInDm(std::nullopt, camera, lastLevel_);
        }
        refresh();
    });
    connect(voice_, &VoiceController::liveChanged, this, &DmCallController::refresh);
    connect(voice_, &VoiceController::speakingChanged, this, [this] {
        if (!page_ || call_.peer.isEmpty()) return;
        QSet<quint64> talking;
        for (const quint64 id : { peerNumber(), quint64(session_->user().userId()) })
            if (voice_->speaking(id)) talking.insert(id);
        page_->dmCallPanel()->setSpeaking(talking);
        if (window_) window_->grid()->setSpeaking(talking);
    });
    connect(voice_->engine(), &voice::VoiceEngine::videosChanged, this, &DmCallController::refresh);

    // The bar's buttons, and the panel's.
    ChannelBar* bar = page_->channelBar();
    connect(bar->callButton(), &QToolButton::clicked, this, [this] { call(session_->currentDmPeerId(), false); });
    connect(bar->videoCallButton(), &QToolButton::clicked, this, [this] { call(session_->currentDmPeerId(), true); });
    auto later = [this] { QMetaObject::invokeMethod(this, &DmCallController::refresh, Qt::QueuedConnection); };
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(session_, &session::ClientSession::currentChannelChanged, this, later);
    connect(members_, &UsersTreeModel::membersChanged, this, &DmCallController::refresh);

    // Whether a call with a linked server's person can be made follows its link (PEERS calls, 17g-4).
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serversChanged, this, later);

    // A picture decoded off the paint (a linked server's person's, 17g-4b): the card and the call drawn again with it.
    // Queued, so the faces drawn so far (voicepaint::FaceCache) are let go of first.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, &DmCallController::picturesChanged, Qt::QueuedConnection);

    DmCallPanel* panel = page_->dmCallPanel();
    panel->setFrames(&voice_->engine()->frames());
    connect(panel, &DmCallPanel::endClicked, this, &DmCallController::hangUp);
    connect(panel, &DmCallPanel::microphoneClicked, this, [this] { voice_->setMuted(!(voice_->muted() || voice_->deafened())); });
    connect(panel, &DmCallPanel::deafenClicked, this, [this] { voice_->setDeafened(!voice_->deafened()); });
    connect(panel, &DmCallPanel::cameraClicked, this, [this] {
        if (voice_->showing(voice::VideoKind::Camera)) {
            voice_->stopLive(voice::VideoKind::Camera);
            return;
        }
        voice::VideoSource camera;
        camera.kind = voice::VideoSource::Kind::Camera;
        voice_->showInDm(std::nullopt, camera, lastLevel_);
    });
    connect(panel, &DmCallPanel::shareScreenClicked, this, [this] {
        if (!voice_->showing(voice::VideoKind::Screen)) {
            openGoLive();
            return;
        }
        ui::Menu menu;
        menu.addAction(ui::menuIcon(u"screen-share"), text("action.callShareOther"), this, [this] { openGoLive(); });
        menu.addAction(ui::menuIcon(u"screen"), text("action.callStopSharing"), this, [this] { voice_->stopLive(voice::VideoKind::Screen); });
        QWidget* anchor = page_->dmCallPanel()->shareButton();
        menu.exec(anchor->mapToGlobal(QPoint(0, -menu.sizeHint().height() - 4)));
    });
    connect(panel, &DmCallPanel::popOutClicked, this, [this] { openWindow(false); });
    connect(panel, &DmCallPanel::fullScreenClicked, this, [this] { openWindow(true); });
    connect(panel, &DmCallPanel::theatreClicked, this, [this] {
        page_->columns()->setTheatre(!page_->columns()->theatre());
        refresh();
    });
    connect(panel, &DmCallPanel::settingsClicked, this, &DmCallController::voiceSettingsRequested);

    // Comparing safety words (board CallCompare): They match marks this side verified; They differ changes nothing.
    connect(panel, &DmCallPanel::compareClicked, this, &DmCallController::toggleCompare);
    connect(panel->comparePanel(), &CallComparePanel::closed, this, &DmCallController::closeCompare);
    connect(panel->comparePanel(), &CallComparePanel::matched, this, [this] {
        const QString peer = call_.peer;

        // Verified only for the keys the words were of: pinned keys that changed meanwhile get their own words.
        const QByteArray now = !peer.isEmpty() && pinnedKeys_ ? pinnedKeys_(peer) : QByteArray();
        if (!peer.isEmpty() && (now.isEmpty() || now != compareKeys_)) {
            qWarning() << "DM call: the keys of" << peer << "changed while the safety words were up; shown again";
            compareKeys_ = now;
            compareWords_ = now.isEmpty() || !safetyWords_ ? QStringList() : safetyWords_(peer);
            if (compareWords_.isEmpty()) {
                closeCompare();
                return;
            }
            page_->dmCallPanel()->comparePanel()->open(nameOf(call_.peer), compareWords_, compareAsked_);
            refresh();
            return;
        }
        if (!peer.isEmpty() && verifier_) verifier_(peer);
        closeCompare();
    });
    StreamGrid* grid = panel->grid();
    connect(grid, &StreamGrid::resized, this, &DmCallController::updateWatched);
    connect(grid, &StreamGrid::optionsRequested, this, &DmCallController::showPeerMenu);
    connect(grid, &StreamGrid::tileDoubleClicked, this, [this](quint64 userId) { if (userId == peerNumber()) openWindow(true); });
    connect(grid, &StreamGrid::soundClicked, this, [this](quint64 userId) {
        voice::settings::setStreamMutedFor(userId, !voice::settings::streamMutedFor(userId));
        refresh();
    });
    connect(grid, &StreamGrid::showPicked, this, [this](quint64 userId, StreamShow show) {
        voice::settings::setStreamShowFor(userId, voice::settings::StreamShow(int(show)));
        refresh();
    });

    // The left panel's own click goes to the conversation.
    connect(page_->voiceConnected(), &VoiceConnectedPanel::openRequested, this, [this] {
        if (!call_.peer.isEmpty() && voice_->dmPeerKey() == call_.peer) conversations_->switchToDmConversation(call_.peer);
    });

    // Signed out or gone: nothing of a call survives it.
    connect(session_, &session::ClientSession::cleared, this, [this] {
        dismissOffer();
        voice::wipeKey(call_.key);
        call_ = Call{};
        compareOpen_ = compareAsked_ = false;
        compareWords_.clear();
        compareKeys_.clear();
        compareWordsFor_.clear();
        cameraPending_ = false;
        ringTimer_->stop();
        goneTimer_->stop();
        tick_->stop();
        if (window_) window_->close();
        refresh();
    });
}

// --- Actions ---------------------------------------------------------------------

void DmCallController::call(const QString& peer, bool video) {
    if (!peers::isKey(peer) || peers::isUnanswered(peer) || peer == ownKey() || AppLockController::isLocked()) return;
    if (!voice_->available()) {
        prompts_->warn(text("messageBox.call.title"), text("label.callNotBuilt"));
        return;
    }
    if (call_.peer == peer) return;

    // They ring this side already: calling them answers them.
    if (offer_.peer == peer) {
        accept(video);
        return;
    }

    // Across servers: on whose LiveKit the call lives, or none at all (17g-4).
    const bool remote = peers::isRemote(peer);
    const Host host = remote ? hostFor(peer) : Host::Mine;
    if (host == Host::None) {
        prompts_->warn(text("messageBox.call.title"), text("label.callRemoteUnavailable").arg(serverOf(peer)));
        return;
    }
    if (!call_.peer.isEmpty()) hangUp();

    Call c;
    c.peer = peer;
    c.id = newCallId();
    c.key = QByteArray(32, Qt::Uninitialized);
    randombytes_buf(c.key.data(), size_t(c.key.size()));
    c.video = video;
    c.outgoing = true;
    c.hostedHere = host == Host::Mine;

    // The ring carries the key, sealed in the conversation; nobody else ever has it. Across servers it says who hosts.
    QByteArray encoded = c.key.toBase64();
    QJsonObject ring{ {"t", QStringLiteral("ring")}, {"id", c.id}, {"key", QString::fromLatin1(encoded)},
                      {"video", video}, {"at", QString::number(QDateTime::currentMSecsSinceEpoch())} };
    voice::wipeKey(encoded);
    if (remote) ring["host"] = voice::callpeers::ringWord(host);
    if (!messages_->sendCallSignal(peer, ring)) {
        voice::wipeKey(c.key);
        prompts_->warn(text("messageBox.call.title"), text("label.callNotSent"));
        return;
    }

    call_ = c;
    cameraPending_ = video;
    ringTimer_->start();
    tick_->start();
    switching_ = true;
    voice_->joinDm(peer, c.key, c.id, c.hostedHere);
    switching_ = false;
    refresh();
}

void DmCallController::setOwnCallFlags(voice::callpeers::Flags flags) {
    ownFlags_ = flags;
    if (page_) refresh();
}

Host DmCallController::hostFor(const QString& peer) const {
    if (!peers::isRemote(peer) || peers::isUnanswered(peer)) return Host::None;
    const auto server = network::PlexusPeersStore::instance().byTag(peers::tagOf(peer));
    if (!server || !server->linked) return Host::None;
    return voice::callpeers::chooseHost(ownFlags_, { server->callHost, server->callRelay });
}

QString DmCallController::serverOf(const QString& peer) const {
    const QString alias = aliasOf(peer);
    return alias.isEmpty() ? text("label.callTheirServer") : alias;
}

QString DmCallController::aliasOf(const QString& peer) const {
    const auto server = network::PlexusPeersStore::instance().byTag(peers::tagOf(peer));
    return server ? server->alias : QString();
}

void DmCallController::accept(bool withCamera) {
    if (offer_.peer.isEmpty() || AppLockController::isLocked()) return;

    // The offer's key moves out with it: the call gets a buffer of its own, and the offer's is wiped.
    Offer o = std::move(offer_);
    offer_ = Offer{};
    dismissOffer();
    if (!call_.peer.isEmpty()) hangUp();

    Call c;
    c.peer = o.peer;
    c.id = o.id;
    c.key = voice::ownedKey(o.key);
    voice::wipeKey(o.key);
    c.video = withCamera;
    c.hostedHere = o.hostedHere;
    c.answered = true;
    c.since.start();
    call_ = c;
    cameraPending_ = withCamera;
    send(c.peer, QStringLiteral("accept"), c.id);
    tick_->start();
    switching_ = true;
    voice_->joinDm(c.peer, c.key, c.id, c.hostedHere);
    switching_ = false;

    // To the conversation, where the call is.
    conversations_->switchToDmConversation(c.peer);
    refresh();
}

void DmCallController::decline() {
    if (offer_.peer.isEmpty() || AppLockController::isLocked()) return;
    send(offer_.peer, QStringLiteral("decline"), offer_.id);
    line(offer_.peer, QStringLiteral("declined"), true);
    dismissOffer();
}

void DmCallController::hangUp() {
    if (call_.peer.isEmpty()) return;
    const Call c = call_;

    // Cancelled before an answer: missed at the other end, nothing here. Ended after one: a line on both sides.
    if (c.outgoing && !c.answered) {
        send(c.peer, QStringLiteral("cancel"), c.id);
        remember(c.id);
    } else {
        send(c.peer, QStringLiteral("end"), c.id);
        line(c.peer, QStringLiteral("ended:%1").arg(c.since.isValid() ? c.since.elapsed() / 1000 : 0), c.outgoing);
    }
    finish();
}

// --- Signals from the other side ----------------------------------------------------

void DmCallController::onSignal(const QString& from, const QJsonObject& signal, qint64 sentAtMs) {
    Q_UNUSED(sentAtMs);
    const QString& peer = from;
    const QString type = signal["t"].toString();
    const QString id = signal["id"].toString();
    if (!peers::isKey(peer) || !validId(id)) return;

    if (type == QLatin1String("ring")) {
        QByteArray key = QByteArray::fromBase64(signal["key"].toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (key.size() != 32) {
            voice::wipeKey(key);
            return;
        }

        // Across servers the ring says whose server hosts the call; one that does not is missed (17g-4).
        const Host host = peers::isRemote(peer) ? voice::callpeers::hostOfRing(signal["host"].toString(), false) : Host::Mine;
        if (host == Host::None) {
            if (!handled_.contains(id)) {
                remember(id);
                line(peer, QStringLiteral("missed"), false);
            }
            voice::wipeKey(key);
            return;
        }

        // Hosted here it needs this server's voice, hosted there its relay (17g-4b): without it nothing rings, and the
        // conversation says why it was missed.
        // Not while this side rings them too: that is glare, which onRing settles.
        const bool glare = call_.peer == peer && call_.outgoing;
        if (peers::isRemote(peer) && !glare && !voice::callpeers::canAnswer(host, ownFlags_)) {
            if (!handled_.contains(id) && offer_.id != id && call_.id != id) {
                remember(id);
                line(peer, QStringLiteral("unavailable:") + aliasOf(peer), false);
            }
            voice::wipeKey(key);
            return;
        }

        // A ring that comes again with an id already dealt with, or in hand, is dropped: no line, no card.
        if (!handled_.contains(id) && offer_.id != id && call_.id != id)
            onRing(peer, id, key, signal["video"].toBool(), signal["at"].toString().toLongLong(), host == Host::Mine);
        voice::wipeKey(key);
        return;
    }

    const bool ours = call_.peer == peer && call_.id == id;
    if (type == QLatin1String("accept") && ours && call_.outgoing && !call_.answered) {
        call_.answered = true;
        call_.since.start();
        ringTimer_->stop();

        // The ticket was refused while it rang (17g-4): asked again now that they are in.
        if (call_.joinLater) {
            call_.joinLater = false;
            switching_ = true;
            voice_->joinDm(call_.peer, call_.key, call_.id, call_.hostedHere);
            switching_ = false;
        }
        refresh();
        emit peerAnswered();
    } else if (type == QLatin1String("decline") && ours && !call_.answered) {
        line(peer, QStringLiteral("declined"), false);
        emit peerEnded();
        finish();
    } else if (type == QLatin1String("end") && ours) {
        emit peerEnded();
        line(peer, QStringLiteral("ended:%1").arg(call_.since.isValid() ? call_.since.elapsed() / 1000 : 0), call_.outgoing);
        finish();
    } else if (type == QLatin1String("cancel") && offer_.peer == peer && offer_.id == id) {
        line(peer, QStringLiteral("missed"), false);
        dismissOffer();
    }
}

void DmCallController::onOwnSignal(const QString& peer, const QJsonObject& signal) {
    const QString& to = peer;
    const QString type = signal["t"].toString();
    const QString id = signal["id"].toString();
    if (!peers::isKey(to) || !validId(id)) return;

    // Answered, or refused, on another device of this account: this one stops ringing.
    if ((type == QLatin1String("accept") || type == QLatin1String("decline")) && offer_.peer == to && offer_.id == id) {
        dismissOffer();
        refresh();
        return;
    }

    // What another device of one's own starts or ends is that device's call: nothing here rings.
    remember(id);
}

void DmCallController::onRing(const QString& from, const QString& id, const QByteArray& key, bool video, qint64 atMs,
                              bool hostedHere) {
    // Late (from the mailbox, after a while offline): it never rings, it was missed.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (atMs <= 0 || now - atMs > kFreshMs || atMs - now > kFreshMs) {
        remember(id);
        line(from, QStringLiteral("missed"), false);
        return;
    }

    // A build without voice cannot answer: missed, and the caller is told it was declined.
    if (!voice_->available()) {
        remember(id);
        send(from, QStringLiteral("decline"), id);
        line(from, QStringLiteral("missed"), false);
        return;
    }

    // Behind the app lock nothing shows or rings, and nobody can answer: a missed call, as it is for any ring not taken.
    if (AppLockController::isLocked()) {
        remember(id);
        line(from, QStringLiteral("missed"), false);
        return;
    }

    // Both called each other at once: the call with the smaller id goes on, the other is dropped without a line.
    if (call_.peer == from && call_.outgoing && !call_.answered) {
        if (call_.id < id) {
            remember(id);
            return;
        }
        const bool withCamera = call_.video;
        remember(call_.id);
        voice::wipeKey(call_.key);
        call_ = Call{};
        ringTimer_->stop();
        offer_ = { from, id, voice::ownedKey(key), video, {}, hostedHere };
        offer_.since.start();
        accept(withCamera);
        return;
    }
    if (call_.peer == from) return;

    // One ring at a time: another one meanwhile is simply missed.
    if (!offer_.peer.isEmpty() && offer_.peer != from) {
        remember(id);
        line(from, QStringLiteral("missed"), false);
        return;
    }

    voice::wipeKey(offer_.key);
    offer_ = { from, id, voice::ownedKey(key), video, {}, hostedHere };
    offer_.since.start();
    offerTimer_->start();
    tick_->start();
    presentOffer();
    refresh();
}

void DmCallController::presentOffer() {
    if (offer_.peer.isEmpty() || AppLockController::isLocked()) {
        ring_->stop();
        card_->hide();
        return;
    }

    const VoiceFace face = faceOf(offer_.peer);
    cardAvatar_ = face.avatar;
    card_->setCall(face, offer_.video, acceptNote());
    card_->setRingingFor(int(offer_.since.elapsed() / 1000));
    card_->show();
    card_->raise();

    // A muted conversation, or Do Not Disturb, shows the card without the ring.
    const bool silent = session_->presenceChoice() == model::Presence::DoNotDisturb
        || network::NotifySettings::instance().isMuted(network::NotifySettings::Kind::Dm, offer_.peer);
    if (silent) ring_->stop();
    else ring_->start();
}

QString DmCallController::acceptNote() const {
    // What accepting would end, if anything.
    if (!call_.peer.isEmpty()) return text("label.callAcceptEnds").arg(nameOf(call_.peer));
    if (voice_->channel() != 0 && channelNames_) return text("label.callAcceptLeaves").arg(channelNames_(voice_->channel()));
    return {};
}

// --- Ends -----------------------------------------------------------------------------

void DmCallController::send(const QString& peer, const QString& type, const QString& id, const QJsonObject& more) {
    QJsonObject signal = more;
    signal["t"] = type;
    signal["id"] = id;
    messages_->sendCallSignal(peer, signal);
}

void DmCallController::line(const QString& peer, const QString& outcome, bool byMe) {
    messages_->recordCall(peer, outcome, byMe);
}

void DmCallController::remember(const QString& id) {
    if (id.isEmpty() || handled_.contains(id)) return;
    handled_.append(id);
    while (handled_.size() > kHandledMax) handled_.removeFirst();
}

void DmCallController::toggleCompare() {
    if (compareOpen_) {
        closeCompare();
        return;
    }
    if (call_.peer.isEmpty() || !call_.answered || compareWords_.isEmpty()) {
        refresh();
        return;
    }

    // The other side's call view opens the same panel: one control, a fresh nonce each time.
    QByteArray nonce(16, '\0');
    randombytes_buf(nonce.data(), static_cast<size_t>(nonce.size()));
    compareNonce_ = QString::fromLatin1(nonce.toHex());
    messages_->sendVerifyCall(call_.peer, compareNonce_);

    compareOpen_ = true;
    compareAsked_ = false;
    page_->dmCallPanel()->comparePanel()->open(nameOf(call_.peer), compareWords_, false);
    refresh();
}

void DmCallController::onVerifyCall(const QString& from, const QString& nonce) {
    // Only for the call going on with them, answered; one opening at a time.
    if (!page_ || from != call_.peer || call_.peer.isEmpty() || !call_.answered || nonce == compareNonce_) return;
    if (compareWords_.isEmpty() || compareOpen_) return;

    compareNonce_ = nonce;
    compareOpen_ = true;
    compareAsked_ = true;
    page_->dmCallPanel()->comparePanel()->open(nameOf(call_.peer), compareWords_, true);
    refresh();
}

void DmCallController::closeCompare() {
    compareOpen_ = false;
    compareAsked_ = false;
    if (page_) page_->dmCallPanel()->showCompare(false);
    refresh();
}

void DmCallController::finish() {
    const QString peer = call_.peer;
    compareOpen_ = false;
    compareAsked_ = false;
    compareWords_.clear();
    compareKeys_.clear();
    compareWordsFor_.clear();
    remember(call_.id);
    voice::wipeKey(call_.key);
    call_ = Call{};
    cameraPending_ = false;
    ringTimer_->stop();
    goneTimer_->stop();
    if (offer_.peer.isEmpty()) tick_->stop();
    if (window_) window_->close();
    if (page_ && page_->columns()->theatre()) page_->columns()->setTheatre(false);

    // Out of the room; the voice controller's word of it finds nothing left to end.
    if (!peer.isEmpty() && voice_->dmPeerKey() == peer) voice_->leave();
    refresh();
}

void DmCallController::dismissOffer() {
    remember(offer_.id);
    voice::wipeKey(offer_.key);
    offer_ = Offer{};
    offerTimer_->stop();
    ring_->stop();
    card_->hide();
    if (call_.peer.isEmpty()) tick_->stop();
    refresh();
}

void DmCallController::onVoiceLeft(const QString& peer, bool lost) {
    Q_UNUSED(lost);
    if (switching_ || call_.peer.isEmpty() || call_.peer != peer) return;

    // Left from the left panel, or the room lost: the call is over for both.
    hangUp();
}

void DmCallController::onVoiceRefused(const QString& peer, const QString& error, const QString& message) {
    if (call_.peer.isEmpty() || call_.peer != peer) return;

    using voice::callpeers::Refusal;
    const Refusal refusal = voice::callpeers::refusalOf(error);

    // Their side out of reach for it (a block, no conversation there, their server away): to the caller it looks like
    // no answer. While it rings it goes on ringing, and the ticket is asked for again at an answer.
    if (refusal == Refusal::NoAnswer) {
        if (call_.outgoing && !call_.answered) {
            call_.joinLater = true;
            refresh();
            return;
        }

        // Answered, and still out of reach: over, with the line a call nobody took leaves on this side.
        const Call c = call_;
        send(c.peer, QStringLiteral("end"), c.id);
        line(c.peer, c.outgoing ? QStringLiteral("noanswer") : QStringLiteral("missed"), c.outgoing);
        finish();
        return;
    }

    // Anything else as a local call's refusal shows: its words, then the call ends.
    QString shown = message;
    if (refusal == Refusal::Unavailable) shown = text("label.callRemoteUnavailable").arg(serverOf(peer));
    else if (refusal == Refusal::RelayDown) shown = text("label.callRelayUnavailable");
    prompts_->warn(text("messageBox.call.title"), shown);
    hangUp();
}

// --- What is shown ------------------------------------------------------------------

QString DmCallController::nameOf(const QString& key) const {
    // Someone on a linked server: "name@alias" as their server told it (17g-4 shows them in calls too).
    if (peers::isRemote(key)) {
        const QString shown = network::PlexusPeersStore::instance().shownName(key);
        return shown.isEmpty() ? text("label.callSomeone") : shown;
    }
    const QString shown = members_->shownNameOf(key.toULongLong());
    return shown.isEmpty() ? text("label.callSomeone") : shown;
}

void DmCallController::picturesChanged() {
    if (!page_) return;

    // The card only when the ringing person's picture is another now: it lays itself out and comes to the front.
    if (!offer_.peer.isEmpty() && card_->isVisible()) {
        const VoiceFace face = faceOf(offer_.peer);
        if (face.avatar != cardAvatar_) {
            cardAvatar_ = face.avatar;
            card_->setCall(face, offer_.video, acceptNote());
            card_->setRingingFor(int(offer_.since.elapsed() / 1000));
        }
    }
    if (!call_.peer.isEmpty()) refreshPanel();
}

VoiceFace DmCallController::faceOf(const QString& key) const {
    const quint64 userId = peers::numericId(key);
    VoiceFace f;
    f.userId = userId;
    f.name = nameOf(key);
    if (!peers::isRemote(key)) {
        f.username = members_->usernameOf(userId);
        f.avatar = members_->avatarOf(userId);
    } else if (const QString hash = network::PlexusPeersStore::instance().profileOf(key).avatarHash; !hash.isEmpty()) {
        // A linked server's person: their picture as their server last gave it (17g-3a), drawn under name@alias once it
        // is held and decoded (AvatarCache::avatarReady draws it again); their initial until then.
        f.avatar = utils::AvatarStore::instance().get(hash);
    }
    f.you = key == ownKey();
    f.speaking = voice_->speaking(userId);
    return f;
}

quint64 DmCallController::peerNumber() const {
    return call_.peer.isEmpty() ? 0 : peers::numericId(call_.peer);
}

QString DmCallController::ownKey() const {
    return QString::number(quint64(session_->user().userId()));
}

QVector<StreamView> DmCallController::tiles() const {
    QVector<StreamView> out;
    if (call_.peer.isEmpty() || voice_->dmPeerKey() != call_.peer || voice_->phase() != VoiceController::Phase::In) return out;

    // Theirs first and large, one's own in the strip.
    auto add = [&](const QString& key, bool you, bool screen, bool camera) {
        if (!screen && !camera) return;
        const quint64 userId = peers::numericId(key);
        const VoiceFace f = faceOf(key);
        StreamView v;
        v.userId = userId;
        v.name = f.name;
        v.username = f.username;
        v.avatar = f.avatar;
        v.screen = screen;
        v.camera = camera;
        v.you = you;
        v.speaking = f.speaking;
        v.show = StreamShow(int(voice::settings::streamShowFor(userId)));
        v.quality = text("label.callQualityAuto");
        v.sound = !you && voice_->engine()->hasStreamSound(userId);
        v.soundMuted = voice::settings::streamMutedFor(userId);
        v.poppedOut = !you && window_ && window_->mode() == StreamWindow::Mode::PopOut;
        out.append(v);
    };
    voice::VoiceEngine* engine = voice_->engine();
    add(call_.peer, false, engine->sends(peerNumber(), voice::VideoKind::Screen), engine->sends(peerNumber(), voice::VideoKind::Camera));
    add(ownKey(), true, voice_->showing(voice::VideoKind::Screen), voice_->showing(voice::VideoKind::Camera));
    return out;
}

void DmCallController::refresh() {
    if (!page_) return;
    refreshBar();

    // The conversation's row in the list: ringing in, ringing out, or in a call.
    DmConversationsModel* list = conversations_->model();
    if (!offer_.peer.isEmpty()) list->setCallState(offer_.peer, text("label.callRowRinging"));
    else if (!call_.peer.isEmpty()) list->setCallState(call_.peer, call_.outgoing && !call_.answered ? text("label.callRowCalling")
                                                                                                     : text("label.callRowInCall"));
    else list->setCallState(QString(), QString());
    refreshPanel();
    refreshLeftPanel();
    updateWatched();

    // The other side's stream sound, as their tile has it.
    QHash<quint64, double> gains;
    const quint64 number = peerNumber();
    if (number && voice_->dmPeerKey() == call_.peer && !voice::settings::streamMutedFor(number))
        gains.insert(number, voice::settings::streamVolumeFor(number));
    if (voice_->dmPeer() != 0 || number) voice_->engine()->setStreamSound(gains);
}

void DmCallController::refreshBar() {
    // Call and Video call in a conversation; not while a call with them goes on or rings.
    const QString open = session_->currentDmPeerId();
    const bool conversation = session_->isInDmConversation() && peers::isKey(open) && !peers::isUnanswered(open);
    const bool busyWithThem = !call_.peer.isEmpty() && call_.peer == open;

    // With someone on a linked server only when one of the two servers can host it and the other relay (17g-4); else
    // shown off, saying why (17g-4b).
    const QString unavailable = conversation && peers::isRemote(open) && hostFor(open) == Host::None
                              ? text("label.callRemoteUnavailable").arg(serverOf(open)) : QString();
    page_->channelBar()->setCallButtons(conversation && voice_->available(), !busyWithThem, unavailable);
}

void DmCallController::refreshPanel() {
    DmCallPanel* panel = page_->dmCallPanel();
    const bool here = !call_.peer.isEmpty() && session_->isInDmConversation() && session_->currentDmPeerId() == call_.peer;
    panel->setVisible(here);
    if (!here) return;

    const bool ringing = call_.outgoing && !call_.answered;
    const bool joined = voice_->dmPeerKey() == call_.peer && voice_->phase() == VoiceController::Phase::In;
    const QString status = ringing ? text("label.callRingingFor").arg(clock(ringTimer_->interval() - ringTimer_->remainingTime()))
                         : joined ? text("label.callEncryptedFor").arg(clock(call_.since.isValid() ? call_.since.elapsed() : 0))
                                  : text("label.callConnecting");
    const QString peerNote = ringing ? text("label.callRinging") : voice_->speaking(peerNumber()) ? text("label.callTalking") : QString();
    panel->setPeople(faceOf(ownKey()), faceOf(call_.peer), ringing, peerNote, status);

    const QVector<StreamView> t = tiles();
    panel->setTiles(t, peerNumber());
    StreamPanel::Controls c;
    c.sharing = voice_->showing(voice::VideoKind::Screen);
    c.camera = voice_->showing(voice::VideoKind::Camera);
    c.muted = voice_->muted();
    c.deafened = voice_->deafened();
    c.theatre = page_->columns()->theatre();
    panel->setControls(c, !joined);

    // Comparing safety words: once both are in the call, and only with keys pinned for them (read once per call).
    if (call_.answered && compareWordsFor_ != call_.id) {
        compareWordsFor_ = call_.id;
        compareWords_ = safetyWords_ ? safetyWords_(call_.peer) : QStringList();
        compareKeys_ = pinnedKeys_ ? pinnedKeys_(call_.peer) : QByteArray();
    }
    panel->setCompareAvailable(call_.answered && !compareWords_.isEmpty());
    panel->showCompare(compareOpen_ && call_.answered && !compareWords_.isEmpty());

    if (window_) {
        for (const StreamView& v : t)
            if (v.userId == peerNumber()) {
                StreamView w = v;
                w.poppedOut = false;
                window_->setStream(w, nameOf(call_.peer));
            }
    }
}

void DmCallController::refreshLeftPanel() {
    if (call_.peer.isEmpty() || voice_->dmPeerKey() != call_.peer) return;
    VoiceConnectedPanel* panel = page_->voiceConnected();
    const bool ringing = call_.outgoing && !call_.answered;
    const auto status = voice_->reconnecting() ? VoiceConnectedPanel::Status::Reconnecting
                      : voice_->phase() == VoiceController::Phase::In ? VoiceConnectedPanel::Status::Connected
                                                                      : VoiceConnectedPanel::Status::Connecting;
    panel->setTitle(ringing ? text("label.callTitleCalling") : text("label.callTitleInCall"));
    panel->setCall(status, ringing ? text("label.callWhereRinging").arg(nameOf(call_.peer))
                                   : text("label.callWhere").arg(nameOf(call_.peer), clock(call_.since.isValid() ? call_.since.elapsed() : 0)),
                   voice_->roundTripMs());
}

void DmCallController::updateWatched() {
    if (call_.peer.isEmpty() || voice_->dmPeerKey() != call_.peer || voice_->phase() != VoiceController::Phase::In) return;

    // Theirs at the size it is shown: the large tile, or its own window.
    QList<voice::VideoWant> wants;
    voice::VoiceEngine* engine = voice_->engine();
    const quint64 peer = peerNumber();
    const bool screen = engine->sends(peer, voice::VideoKind::Screen);
    const bool camera = engine->sends(peer, voice::VideoKind::Camera);
    const auto show = screen && camera ? voice::settings::streamShowFor(peer) : voice::settings::StreamShow::Both;
    const bool wantScreen = screen && show != voice::settings::StreamShow::Camera;
    const bool wantCamera = camera && show != voice::settings::StreamShow::Screen;
    if (wantScreen) wants.append({ peer, voice::VideoKind::Screen, voice::VideoSize::Full });
    if (wantCamera) wants.append({ peer, voice::VideoKind::Camera, wantScreen ? voice::VideoSize::Small : voice::VideoSize::Full });
    engine->setWatched(wants);
}

// --- Pictures -------------------------------------------------------------------------

void DmCallController::openGoLive() {
    if (call_.peer.isEmpty() || voice_->phase() != VoiceController::Phase::In) return;
    auto* dialog = new GoLiveDialog(nameOf(call_.peer), 2, 0, 2, GoLiveDialog::Tab::Screens,
                                    voice_->showing(voice::VideoKind::Screen), lastLevel_);
    connect(dialog, &QDialog::finished, this, [this, dialog](int result) {
        if (result != QDialog::Accepted) return;
        lastLevel_ = dialog->level();
        voice_->showInDm(dialog->screenSource(), dialog->cameraSource(), dialog->level());
    });
    ui::OverlayOptions options;
    options.heading = false;
    ui::Overlay::open(dialog, page_->window(), options);
}

void DmCallController::openWindow(bool fullScreen) {
    if (call_.peer.isEmpty() || voice_->phase() != VoiceController::Phase::In) return;
    if (window_) window_->close();
    window_ = new StreamWindow(fullScreen ? StreamWindow::Mode::FullScreen : StreamWindow::Mode::PopOut, peerNumber(),
                               &voice_->engine()->frames(), page_->window());
    window_->grid()->setCallMode(true);
    connect(window_->grid(), &StreamGrid::optionsRequested, this, &DmCallController::showPeerMenu);
    connect(window_->grid(), &StreamGrid::resized, this, &DmCallController::updateWatched);
    connect(window_, &StreamWindow::closed, this, [this] { QMetaObject::invokeMethod(this, &DmCallController::refresh, Qt::QueuedConnection); });
    refresh();
    window_->present();
}

void DmCallController::showPeerMenu(quint64 userId, const QPoint& globalPos) {
    if (call_.peer.isEmpty() || userId != peerNumber()) return;
    using ui::Menu;
    Menu menu;
    Menu::addHeading(menu, text("label.callForYouOnly"));

    // Their stream's sound and their voice, each its own volume (board VCStreamFocus).
    auto addVolume = [&](const QString& what, double now, auto apply) {
        auto* box = new QWidget(&menu);
        box->setObjectName(QStringLiteral("voiceMenuVolume"));
        auto* column = new QVBoxLayout(box);
        column->setContentsMargins(10, 4, 10, 4);
        column->setSpacing(6);
        auto* row = new QHBoxLayout;
        auto* label = ui::plainLabel(new QLabel(box));
        label->setText(Menu::fitted(menu, what));
        auto* value = new QLabel(box);
        row->addWidget(label, 1);
        row->addWidget(value);
        column->addLayout(row);
        auto* slider = new QSlider(Qt::Horizontal, box);
        slider->setRange(0, int(voice::settings::kMaxPeerGain * 100));
        slider->setSingleStep(5);
        slider->setPageStep(25);
        slider->setValue(int(now * 100 + 0.5));
        slider->setAccessibleName(what);
        value->setText(QStringLiteral("%1 %").arg(slider->value()));
        connect(slider, &QSlider::valueChanged, this, [value, apply](int v) {
            value->setText(QStringLiteral("%1 %").arg(v));
            apply(v / 100.0);
        });
        column->addWidget(slider);
        auto* volume = new QWidgetAction(&menu);
        volume->setDefaultWidget(box);
        menu.addAction(volume);
    };
    const bool sound = voice_->engine()->hasStreamSound(userId);
    if (sound)
        addVolume(text("label.callStreamSound"), voice::settings::streamVolumeFor(userId), [this, userId](double gain) {
            voice::settings::setStreamVolumeFor(userId, gain);
            refresh();
        });
    addVolume(text("label.callVoiceOf").arg(nameOf(call_.peer)), voice::settings::volumeFor(userId),
              [this, userId](double gain) { voice_->setVolume(userId, gain); });
    if (sound) {
        QAction* mute = menu.addAction(ui::menuIcon(u"sound-off"), text("action.callMuteSound"));
        mute->setCheckable(true);
        mute->setChecked(voice::settings::streamMutedFor(userId));
        connect(mute, &QAction::toggled, this, [this, userId](bool on) {
            voice::settings::setStreamMutedFor(userId, on);
            refresh();
        });
    }
    menu.addAction(ui::menuIcon(u"pop-out"), text("action.callPopOut"), this, [this] { openWindow(false); });
    menu.addAction(ui::menuIcon(u"fullscreen"), ui::withHint(text("action.callFullScreen"), QStringLiteral("F11")), this,
                   [this] { openWindow(true); });
    menu.exec(globalPos);
}

}
