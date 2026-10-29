#include "StreamViewController.h"

#include "VoiceController.h"

#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/Menu.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/dialogs/GoLiveDialog.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/Voice/StreamPanel.h"
#include "src/ui/components/elements/Voice/StreamSide.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/voice/VoiceSettings.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <optional>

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
        page_->streamSide()->setSpeaking(talking);
    });
    // After the channel is open and its bar says so: the bar's tabs are cleared as it opens.
    connect(session_, &session::ClientSession::currentChannelChanged, this, [this] {
        QMetaObject::invokeMethod(this, &StreamViewController::refresh, Qt::QueuedConnection);
    });
    connect(members_, &UsersTreeModel::membersChanged, this, &StreamViewController::refresh);

    connect(panel, &StreamPanel::watchRequested, this, [this] { voice_->join(session_->currentChannelId(), false); });
    connect(panel, &StreamPanel::joinVoiceRequested, this, [this] { voice_->join(session_->currentChannelId(), true); });
    connect(panel, &StreamPanel::tilesResized, this, &StreamViewController::updateWatched);
    connect(panel, &StreamPanel::tileClicked, this, [this](quint64 userId) {
        focus_ = true;
        focused_ = userId;
        refresh();
    });
    connect(panel, &StreamPanel::optionsRequested, this, &StreamViewController::showStreamMenu);
    connect(page_->streamSide(), &StreamSide::personMenuRequested, this, &StreamViewController::showStreamMenu);
    connect(panel, &StreamPanel::resumeClicked, this, [this](quint64 userId) {
        paused_.remove(userId);
        refresh();
    });
    connect(panel, &StreamPanel::showPicked, this, [this](quint64 userId, StreamShow show) {
        voice::settings::setStreamShowFor(userId, voice::settings::StreamShow(int(show)));
        refresh();
    });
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
    connect(bar, &ChannelBar::tabClicked, this, [this](int index) {
        if (!streamingOpen() || !inThisCall()) return;
        focus_ = index == 1;
        refresh();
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

    // What this device picked for the call's tiles lasts for the call.
    if (voice_->channel() != call_) {
        call_ = voice_->channel();
        focus_ = false;
        focused_ = 0;
        paused_.clear();
        quality_.clear();
    }

    const quint64 open = session_->currentChannelId();
    voice_->requestRooms(open);
    const quint64 me = quint64(session_->user().userId());
    const QVector<CallMember> members = voice_->members(open);
    refreshSide(members, me);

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
        s.paused = paused_.contains(m.userId);
        s.show = StreamShow(int(voice::settings::streamShowFor(m.userId)));
        s.quality = qualityName(quality_.value(m.userId, Quality::Auto));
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
    panel->setLayout(focus_ ? StreamPanel::Layout::Focus : StreamPanel::Layout::Grid, focused_);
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

    // Grid or Focus, once there are tiles to lay out.
    if (inThisCall())
        bar->setTabs({ text("tab.streamGrid"), text("tab.streamFocus") }, focus_ ? 1 : 0,
                     { QStringLiteral("layout-grid"), QStringLiteral("layout-focus") });
    else
        bar->setTabs({}, -1);
}

void StreamViewController::updateWatched() {
    if (!page_ || !streamingOpen() || !inThisCall()) {
        if (voice_->phase() == VoiceController::Phase::In && !streamingOpen()) voice_->engine()->setWatched({});
        return;
    }

    // Each tile's picture at its size, or as fixed in its menu; a camera in a screen's corner is small.
    // A paused one is not received, nor the picture its tile does not show.
    QList<voice::VideoWant> wants;
    for (const StreamPanel::TileSize& tile : page_->streamPanel()->tileSizes()) {
        if (paused_.contains(tile.userId)) continue;
        const Quality fixed = quality_.value(tile.userId, Quality::Auto);
        const voice::VideoSize size = fixed == Quality::Full ? voice::VideoSize::Full
                                    : fixed == Quality::Low ? voice::VideoSize::Small : sizeFor(tile.size.height());
        const voice::settings::StreamShow show = tile.screen && tile.camera ? voice::settings::streamShowFor(tile.userId)
                                                                            : voice::settings::StreamShow::Both;
        const bool screen = tile.screen && show != voice::settings::StreamShow::Camera;
        const bool camera = tile.camera && show != voice::settings::StreamShow::Screen;
        if (screen) wants.append({ tile.userId, voice::VideoKind::Screen, size });
        if (camera) wants.append({ tile.userId, voice::VideoKind::Camera, screen ? voice::VideoSize::Small : size });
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

void StreamViewController::refreshSide(const QVector<CallMember>& members, quint64 me) {
    // LIVE with what each shows and how many watch, IN VOICE, then WATCHING (board VCStreamSide).
    QVector<StreamPerson> live, inVoice, watching;
    const int others = std::max(0, int(members.size()) - 1);
    for (const CallMember& m : members) {
        StreamPerson p;
        p.userId = m.userId;
        const QString shown = members_->shownNameOf(m.userId);
        p.name = shown.isEmpty() ? text("label.streamSomeone") : shown;
        p.username = members_->usernameOf(m.userId);
        p.avatar = members_->avatarOf(m.userId);
        p.you = m.userId == me;
        p.speaking = voice_->speaking(m.userId);
        p.muted = m.voice && (m.muted || m.serverMuted);
        if (m.live()) {
            p.screen = m.screen;
            p.camera = m.camera;
            const QString what = !m.title.isEmpty() ? m.title
                               : p.you ? (m.screen ? text("label.streamYourScreen") : text("label.streamYourCamera"))
                               : (m.screen ? text("label.streamScreen") : text("label.streamCamera"));
            p.detail = text("label.streamWatchingCount").arg(what).arg(others);
            live.append(p);
        } else if (m.voice) {
            inVoice.append(p);
        } else {
            p.watching = true;
            watching.append(p);
        }
    }
    page_->streamSide()->setPeople(live, inVoice, watching);
}

QString StreamViewController::qualityName(Quality quality, bool brief) {
    if (quality == Quality::Low) return text("label.streamQualityLow");
    if (brief) return quality == Quality::Full ? text("label.streamQualityFullBrief") : text("label.streamQualityAutoBrief");
    return quality == Quality::Full ? text("label.streamQualityFull") : text("label.streamQualityAuto");
}

void StreamViewController::showStreamMenu(quint64 userId, const QPoint& globalPos) {
    using synapsys::ui::Menu;
    using synapsys::ui::menuIcon;
    const quint64 open = session_->currentChannelId();
    const quint64 me = quint64(session_->user().userId());
    std::optional<CallMember> found;
    for (const CallMember& m : voice_->members(open))
        if (m.userId == userId) found = m;
    if (!found || userId == me) return;

    const CallMember who = *found;
    const QString shown = members_->shownNameOf(userId);
    const QString name = shown.isEmpty() ? text("label.streamSomeone") : shown;
    const bool watched = inThisCall() && who.live();
    const bool mayStop = who.live() && session_->canIn(open, model::MuteMembers);
    if (!who.voice && !watched && !mayStop) return;

    // For this device alone (board VCStreamFocus): their voice, their picture, how it comes.
    Menu menu;
    Menu::addHeading(menu, text("label.streamForYouOnly"));
    if (who.voice) {
        auto* box = new QWidget(&menu);
        box->setObjectName(QStringLiteral("voiceMenuVolume"));
        auto* column = new QVBoxLayout(box);
        column->setContentsMargins(10, 4, 10, 4);
        column->setSpacing(6);
        auto* row = new QHBoxLayout;
        auto* label = synapsys::ui::plainLabel(new QLabel(box));
        label->setText(Menu::fitted(menu, text("label.streamVoiceOf").arg(name)));
        auto* value = new QLabel(box);
        row->addWidget(label, 1);
        row->addWidget(value);
        column->addLayout(row);
        auto* slider = new QSlider(Qt::Horizontal, box);
        slider->setRange(0, int(voice::settings::kMaxPeerGain * 100));
        slider->setSingleStep(5);
        slider->setPageStep(25);
        slider->setValue(int(voice::settings::volumeFor(userId) * 100 + 0.5));
        slider->setAccessibleName(text("label.streamVoiceOf").arg(name));
        value->setText(QStringLiteral("%1 %").arg(slider->value()));
        connect(slider, &QSlider::valueChanged, this, [this, userId, value](int v) {
            value->setText(QStringLiteral("%1 %").arg(v));
            voice_->setVolume(userId, v / 100.0);
        });
        column->addWidget(slider);
        auto* volume = new QWidgetAction(&menu);
        volume->setDefaultWidget(box);
        menu.addAction(volume);
    }

    if (watched) {
        const bool paused = paused_.contains(userId);
        menu.addAction(menuIcon(paused ? u"play" : u"pause"), paused ? text("action.streamResumeVideo") : text("action.streamPauseVideo"),
                       this, [this, userId, paused] {
                           if (paused) paused_.remove(userId);
                           else paused_.insert(userId);
                           refresh();
                       });
    }
    if (who.voice) {
        QAction* mute = menu.addAction(menuIcon(u"mic-off"), Menu::fitted(menu, synapsys::ui::literalMnemonic(text("action.streamMuteVoice").arg(name))));
        mute->setCheckable(true);
        mute->setChecked(voice::settings::mutedForMe(userId));
        connect(mute, &QAction::toggled, this, [this, userId](bool on) { voice_->setMutedForMe(userId, on); });
    }
    if (watched) {
        // Auto takes the layer the tile's size needs; the others ask for one layer whatever the size.
        const Quality now = quality_.value(userId, Quality::Auto);
        auto* quality = new Menu(&menu);
        quality->setTitle(synapsys::ui::withHint(text("action.streamQuality"), qualityName(now, true)));
        quality->setIcon(menuIcon(u"quality"));
        for (const Quality q : { Quality::Auto, Quality::Full, Quality::Low }) {
            QAction* pick = quality->addAction(qualityName(q), this, [this, userId, q] {
                if (q == Quality::Auto) quality_.remove(userId);
                else quality_.insert(userId, q);
                refresh();
            });
            pick->setCheckable(true);
            pick->setChecked(q == now);
        }
        auto* note = new QLabel(text("label.streamQualityNote"), quality);
        note->setObjectName(QStringLiteral("menuNote"));
        note->setWordWrap(true);
        note->setFixedWidth(220);
        auto* noteAction = new QWidgetAction(quality);
        noteAction->setDefaultWidget(note);
        noteAction->setEnabled(false);
        quality->addAction(noteAction);
        menu.addMenu(quality);
    }

    // A moderator ends their stream for everyone; they may go live again.
    if (mayStop) {
        menu.addSeparator();
        QAction* stop = menu.addAction(Menu::fitted(menu, synapsys::ui::literalMnemonic(text("action.streamStopTheirs").arg(name))), this,
                                       [this, open, userId] { voice_->moderate(open, userId, QStringLiteral("stopstream")); });
        Menu::markDanger(stop, u"stop");
    }

    menu.exec(globalPos);
}

}
