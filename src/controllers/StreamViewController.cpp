#include "StreamViewController.h"

#include "VoiceController.h"

#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/Menu.h"
#include "src/ui/components/dialogs/GoLiveDialog.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/Voice/StreamPanel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"

#include <QCoreApplication>
#include <QPushButton>

namespace synapsys::controller {

namespace {
    QString text(const char* key) {
        return QCoreApplication::translate("StreamViewController", key);
    }

    /** @brief Which buttons of the channel bar are this controller's, by their "owner" property. */
    constexpr const char* kOwner = "stream";

    /**
     * @return The picture size a tile of @p height needs. The small layer is a quarter of the
     *         pixels at a low bitrate, too soft for text: only tiles too small to read are given it.
     */
    voice::VideoSize sizeFor(int height) {
        return height < 180 ? voice::VideoSize::Small : voice::VideoSize::Full;
    }
}

StreamViewController::StreamViewController(VoiceController* voice, ChatPage* page, UsersTreeModel* members,
                                           session::ClientSession* session, QObject* parent)
    : QObject(parent), voice_(voice), page_(page), members_(members), session_(session) {}

void StreamViewController::connectSignals() {
    StreamPanel* panel = page_->streamPanel();
    panel->setFrames(&voice_->engine()->frames());

    connect(voice_, &VoiceController::callsChanged, this, &StreamViewController::refresh);
    connect(voice_, &VoiceController::stateChanged, this, &StreamViewController::refresh);
    connect(voice_, &VoiceController::liveChanged, this, &StreamViewController::refresh);
    connect(voice_, &VoiceController::roomsChanged, this, &StreamViewController::refresh);
    connect(voice_, &VoiceController::speakingChanged, this, [this] {
        if (!page_ || !streamingOpen()) return;
        QSet<quint64> talking;
        for (const CallMember& m : voice_->members(session_->currentChannelId()))
            if (voice_->speaking(m.userId)) talking.insert(m.userId);
        page_->streamPanel()->setSpeaking(talking);
    });
    connect(session_, &session::ClientSession::currentChannelChanged, this, [this] {
        placeChanged();
        refresh();
    });
    connect(members_, &UsersTreeModel::membersChanged, this, &StreamViewController::refresh);

    connect(panel, &StreamPanel::watchRequested, this, [this] { voice_->join(session_->currentChannelId(), false); });
    connect(panel, &StreamPanel::joinVoiceRequested, this, [this] { voice_->join(session_->currentChannelId(), true); });
    connect(panel, &StreamPanel::tilesResized, this, &StreamViewController::updateWatched);
    connect(panel, &StreamPanel::shareScreenClicked, this, [this] {
        if (voice_->showing(voice::VideoKind::Screen)) showLiveMenu(voice::VideoKind::Screen, page_->streamPanel()->shareButton());
        else openGoLive(false);
    });
    connect(panel, &StreamPanel::cameraClicked, this, [this] {
        if (voice_->showing(voice::VideoKind::Camera)) {
            showLiveMenu(voice::VideoKind::Camera, page_->streamPanel()->cameraButton());
            return;
        }
        voice::VideoSource camera;
        camera.kind = voice::VideoSource::Kind::Camera;
        voice_->goLive(session_->currentChannelId(), std::nullopt, camera, lastLevel_, QString());
    });
    connect(panel, &StreamPanel::microphoneClicked, this, [this] {
        if (!voice_->inVoice()) voice_->setVoiceJoined(true);
        else voice_->setMuted(!(voice_->muted() || voice_->deafened()));
    });
    connect(panel, &StreamPanel::deafenClicked, this, [this] { voice_->setDeafened(!voice_->deafened()); });
    connect(panel, &StreamPanel::leaveClicked, voice_, &VoiceController::leave);

    // The bar's buttons work only while they are this controller's.
    ChannelBar* bar = page_->channelBar();
    connect(bar->secondaryButton(), &QPushButton::clicked, this, [this, bar] {
        if (bar->secondaryButton()->property("owner").toString() != QLatin1String(kOwner)) return;
        voice_->join(session_->currentChannelId(), true);
    });
    connect(bar->actionButton(), &QPushButton::clicked, this, [this, bar] {
        if (bar->actionButton()->property("owner").toString() != QLatin1String(kOwner)) return;
        showStartMenu();
    });
}

bool StreamViewController::streamingOpen() const {
    const quint64 open = session_->currentChannelId();
    return open != 0 && session_->channelType(open) == model::ChannelType::Streaming;
}

bool StreamViewController::inThisCall() const {
    return voice_->channel() == session_->currentChannelId() && voice_->phase() == VoiceController::Phase::In;
}

void StreamViewController::refresh() {
    if (!page_) return;
    placeChanged();
    if (!streamingOpen()) {
        if (!voice_->channel() || voice_->channel() != session_->currentChannelId()) voice_->engine()->setWatched({});
        return;
    }

    const quint64 open = session_->currentChannelId();
    voice_->requestRooms(open);
    const quint64 me = quint64(session_->user().userId());
    const QVector<CallMember> members = voice_->members(open);

    // Who is live, as cards before joining and as tiles in the call.
    QVector<StreamView> live;
    QVector<VoiceFace> inVoice;
    for (const CallMember& m : members) {
        const QString shown = members_->shownNameOf(m.userId);
        if (m.voice) {
            VoiceFace f;
            f.userId = m.userId;
            f.username = members_->usernameOf(m.userId);
            f.name = shown;
            f.avatar = members_->avatarOf(m.userId);
            f.you = m.userId == me;
            f.speaking = voice_->speaking(m.userId);
            inVoice.append(f);
        }
        if (!m.live()) continue;
        StreamView s;
        s.userId = m.userId;
        s.name = shown.isEmpty() ? text("label.streamSomeone") : shown;
        s.username = members_->usernameOf(m.userId);
        s.avatar = members_->avatarOf(m.userId);
        s.title = m.title;
        s.liveSinceMs = m.liveSinceMs;
        s.screen = m.screen;
        s.camera = m.camera;
        s.you = m.userId == me;
        s.speaking = voice_->speaking(m.userId);
        s.watching = std::max(0, int(members.size()) - 1);
        live.append(s);
    }

    StreamPanel* panel = page_->streamPanel();
    if (!inThisCall()) {
        panel->showOutside(live, voice_->available() && session_->canIn(open, model::Connect), session_->canIn(open, model::Speak));
        updateWatched();
        return;
    }

    StreamPanel::Controls c;
    c.sharing = voice_->showing(voice::VideoKind::Screen);
    c.camera = voice_->showing(voice::VideoKind::Camera);
    c.canShare = session_->canIn(open, model::ShareScreen);
    c.canCamera = session_->canIn(open, model::Camera);
    c.inVoice = voice_->inVoice();
    c.canSpeak = session_->canIn(open, model::Speak);
    c.muted = voice_->muted();
    c.deafened = voice_->deafened();
    panel->showInside(live, inVoice, c);
    updateWatched();
}

void StreamViewController::placeChanged() {
    if (!page_) return;
    ChannelBar* bar = page_->channelBar();
    QPushButton* secondary = bar->secondaryButton();
    QPushButton* action = bar->actionButton();

    if (!streamingOpen()) {
        for (QPushButton* b : { secondary, action }) {
            if (b->property("owner").toString() != QLatin1String(kOwner)) continue;
            b->hide();
            b->setProperty("owner", QVariant());
        }
        return;
    }

    // Join voice while only watching or outside; Start streaming for whoever may show something.
    const quint64 open = session_->currentChannelId();
    const bool talking = inThisCall() && voice_->inVoice();
    secondary->setProperty("owner", QString::fromLatin1(kOwner));
    secondary->setText(text("button.streamJoinVoice"));
    secondary->setVisible(!talking && voice_->available() && session_->canIn(open, model::Speak));
    action->setProperty("owner", QString::fromLatin1(kOwner));
    action->setText(text("button.streamStart"));
    action->setVisible(voice_->available()
                       && (session_->canIn(open, model::ShareScreen) || session_->canIn(open, model::Camera)));
}

void StreamViewController::updateWatched() {
    if (!page_ || !streamingOpen() || !inThisCall()) {
        if (voice_->phase() == VoiceController::Phase::In && !streamingOpen()) voice_->engine()->setWatched({});
        return;
    }

    // Each tile's picture at its size; a camera in a screen's corner is small.
    QList<voice::VideoWant> wants;
    for (const StreamPanel::TileSize& tile : page_->streamPanel()->tileSizes()) {
        if (tile.screen) wants.append({ tile.userId, voice::VideoKind::Screen, sizeFor(tile.size.height()) });
        if (tile.camera)
            wants.append({ tile.userId, voice::VideoKind::Camera, tile.screen ? voice::VideoSize::Small : sizeFor(tile.size.height()) });
    }
    voice_->engine()->setWatched(wants);
}

void StreamViewController::showStartMenu() {
    using synapsys::ui::Menu;
    using synapsys::ui::menuIcon;
    const quint64 open = session_->currentChannelId();
    Menu menu;

    if (session_->canIn(open, model::ShareScreen)) {
        if (voice_->showing(voice::VideoKind::Screen)) {
            // Live already: something else goes out on the same stream, without stopping it first.
            menu.addAction(menuIcon(u"screen-share"), text("action.streamShareOther"), this, [this] { openGoLive(false); });
            menu.addAction(menuIcon(u"screen"), text("action.streamStopScreen"), this, [this] { voice_->stopLive(voice::VideoKind::Screen); });
        } else {
            menu.addAction(menuIcon(u"screen-share"), text("action.streamShareScreen"), this, [this] { openGoLive(false); });
        }
    }
    if (session_->canIn(open, model::Camera)) {
        if (voice_->showing(voice::VideoKind::Camera)) {
            menu.addAction(menuIcon(u"camera"), text("action.streamSwitchCamera"), this, [this] { openGoLive(true); });
            menu.addAction(menuIcon(u"camera-off"), text("action.streamStopCamera"), this, [this] { voice_->stopLive(voice::VideoKind::Camera); });
        } else {
            menu.addAction(menuIcon(u"camera"), text("action.streamTurnOnCamera"), this, [this] { openGoLive(true); });
        }
    }

    QPushButton* action = page_->channelBar()->actionButton();
    if (!menu.actions().isEmpty()) menu.exec(action->mapToGlobal(QPoint(0, action->height() + 4)));
}

void StreamViewController::showLiveMenu(voice::VideoKind kind, QWidget* anchor) {
    using synapsys::ui::Menu;
    using synapsys::ui::menuIcon;
    Menu menu;
    if (kind == voice::VideoKind::Camera) {
        menu.addAction(menuIcon(u"camera"), text("action.streamSwitchCamera"), this, [this] { openGoLive(true); });
        menu.addAction(menuIcon(u"camera-off"), text("action.streamStopCamera"), this, [this] { voice_->stopLive(voice::VideoKind::Camera); });
    } else {
        menu.addAction(menuIcon(u"screen-share"), text("action.streamShareOther"), this, [this] { openGoLive(false); });
        menu.addAction(menuIcon(u"screen"), text("action.streamStopScreen"), this, [this] { voice_->stopLive(voice::VideoKind::Screen); });
    }
    menu.exec(anchor->mapToGlobal(QPoint(0, -menu.sizeHint().height() - 4)));
}

void StreamViewController::openGoLive(bool camera) {
    const quint64 open = session_->currentChannelId();
    const VoiceChannelSetup setup = voice_->setup(open);
    // Others live: someone live already only changes what they show.
    const quint64 me = quint64(session_->user().userId());
    int liveNow = 0;
    for (const CallMember& m : voice_->members(open))
        if (m.live() && m.userId != me) ++liveNow;

    // A pop-up over the window, as the other forms are; it shows its own heading.
    auto* dialog = new GoLiveDialog(page_->channelBar()->name(), setup.videoCap, liveNow, setup.maxStreams,
                                    camera ? GoLiveDialog::Tab::Camera : GoLiveDialog::Tab::Screens,
                                    voice_->showing(camera ? voice::VideoKind::Camera : voice::VideoKind::Screen), lastLevel_);
    connect(dialog, &QDialog::finished, this, [this, dialog, open](int result) {
        if (result != QDialog::Accepted) return;
        lastLevel_ = dialog->level();
        voice_->goLive(open, dialog->screenSource(), dialog->cameraSource(), dialog->level(), dialog->title());
    });
    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, page_->window(), options);
}

}
