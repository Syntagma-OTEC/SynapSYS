#include "StreamViewController.h"

#include "VoiceController.h"
#include "src/controllers/sources/CallSource.h"

#include "src/session/ClientSession.h"
#include "src/ui/Menu.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/dialogs/GoLiveDialog.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/Voice/RoomSharePanel.h"
#include "src/ui/components/elements/Voice/StreamPanel.h"
#include "src/ui/components/elements/Voice/StreamGrid.h"
#include "src/ui/components/elements/Voice/StreamSide.h"
#include "src/ui/components/elements/Voice/StreamWindow.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/ChatColumns.h"
#include "src/ui/pages/Overlay.h"
#include "src/voice/VoiceSettings.h"

#include <QCoreApplication>
#include <QCursor>
#include <QToolTip>
#include <QLabel>
#include <QPushButton>
#include <QShortcut>
#include <QSlider>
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

StreamViewController::StreamViewController(VoiceController* voice, ChatPage* page, session::ClientSession* session,
                                           const ChannelSources* sources, QObject* parent)
    : QObject(parent), voice_(voice), page_(page), session_(session), sources_(sources) {}

void StreamViewController::connectSignals() {
    StreamPanel* panel = page_->streamPanel();
    panel->setFrames(&voice_->engine()->frames());

    connect(voice_, &VoiceController::callsChanged, this, &StreamViewController::refresh);
    connect(voice_, &VoiceController::stateChanged, this, &StreamViewController::refresh);
    connect(voice_, &VoiceController::liveChanged, this, &StreamViewController::refresh);
    connect(voice_, &VoiceController::roomsChanged, this, &StreamViewController::refresh);
    connect(voice_, &VoiceController::watchingChanged, this, &StreamViewController::refresh);
    connect(sources_, &ChannelSources::callsChanged, this, &StreamViewController::refresh);
    connect(voice_, &VoiceController::speakingChanged, this, [this] {
        if (!page_) return;
        const model::Place open = session_->currentPlace();
        if (CallSource* calls = streamingOpen()) {
            QSet<quint64> talking;
            for (const CallMember& m : calls->members(open))
                if (voice_->speaking(m.userId)) talking.insert(m.userId);
            page_->streamPanel()->setSpeaking(talking);
            page_->streamSide()->setSpeaking(talking);
        }
        const model::Place mine = sources_->myCall();
        CallSource* calls = sources_->calls(mine);
        QSet<quint64> talking;
        for (const CallMember& m : calls ? calls->members(mine) : QVector<CallMember>())
            if (voice_->speaking(m.userId)) talking.insert(m.userId);
        for (StreamWindow* w : popped_) if (w) w->grid()->setSpeaking(talking);
        if (fullScreen_) fullScreen_->grid()->setSpeaking(talking);
        page_->roomShare()->setSpeaking(talking);
    });

    // A screen shared in one's voice room, as one large tile in the rooms' place (board VSWatch).
    RoomSharePanel* roomShare = page_->roomShare();
    roomShare->setFrames(&voice_->engine()->frames());
    StreamGrid* roomGrid = roomShare->grid();
    connect(roomGrid, &StreamGrid::resized, this, &StreamViewController::updateWatched);
    connect(roomGrid, &StreamGrid::optionsRequested, this, &StreamViewController::showStreamMenu);
    connect(roomGrid, &StreamGrid::tileDoubleClicked, this, [this](quint64 userId) { openWindow(true, userId); });
    connect(roomGrid, &StreamGrid::resumeClicked, this, &StreamViewController::resume);
    connect(roomGrid, &StreamGrid::soundClicked, this, &StreamViewController::toggleSound);
    connect(roomGrid, &StreamGrid::bringBackClicked, this, [this](quint64 userId) {
        if (StreamWindow* w = popped_.value(userId)) w->close();
    });
    // Who sends sound with their stream, as LiveKit announces it.
    connect(voice_->engine(), &voice::VoiceEngine::videosChanged, this, &StreamViewController::refresh);
    // After the place is open and its bar says so: the bar's tabs are cleared as it opens.
    connect(session_, &session::ClientSession::placeChanged, this, [this] {
        QMetaObject::invokeMethod(this, &StreamViewController::refresh, Qt::QueuedConnection);
    });

    const auto join = [this](bool talk) {
        const model::Place open = session_->currentPlace();
        CallSource* calls = sources_->calls(open);
        if (!calls) return;
        if (calls->here(open)) voice_->setVoiceJoined(talk);
        else calls->join(open, talk);
    };
    connect(panel, &StreamPanel::watchRequested, this, [join] { join(false); });
    connect(panel, &StreamPanel::joinVoiceRequested, this, [join] { join(true); });
    connect(panel, &StreamPanel::tilesResized, this, &StreamViewController::updateWatched);
    connect(panel, &StreamPanel::tileClicked, this, [this](quint64 userId) {
        focus_ = true;
        focused_ = userId;
        refresh();
    });
    connect(panel, &StreamPanel::optionsRequested, this, &StreamViewController::showStreamMenu);
    connect(page_->streamSide(), &StreamSide::personMenuRequested, this, &StreamViewController::showStreamMenu);
    connect(panel, &StreamPanel::resumeClicked, this, &StreamViewController::resume);
    connect(panel, &StreamPanel::showPicked, this, &StreamViewController::pickShow);
    connect(panel, &StreamPanel::soundClicked, this, &StreamViewController::toggleSound);
    connect(panel, &StreamPanel::tileDoubleClicked, this, [this](quint64 userId) { openWindow(true, userId); });
    connect(panel, &StreamPanel::bringBackClicked, this, [this](quint64 userId) {
        if (StreamWindow* w = popped_.value(userId)) w->close();
    });
    connect(panel->controls(), &CallControlBar::popOutClicked, this, [this] { openFromBar(false, page_->streamPanel()); });
    connect(panel->controls(), &CallControlBar::fullScreenClicked, this, [this] { openFromBar(true, page_->streamPanel()); });
    connect(panel->controls(), &CallControlBar::theatreClicked, this, [this] { setTheatre(!theatre_); });
    connect(panel->controls(), &CallControlBar::settingsClicked, this, &StreamViewController::voiceSettingsRequested);

    // T for theatre, F11 for the focused stream full screen; only while a streaming call is open, and
    // not while typing (a text field takes its letters first).
    theatreKey_ = new QShortcut(QKeySequence(Qt::Key_T), page_->window());
    theatreKey_->setEnabled(false);
    connect(theatreKey_, &QShortcut::activated, this, [this] { setTheatre(!theatre_); });
    fullScreenKey_ = new QShortcut(QKeySequence(Qt::Key_F11), page_->window());
    fullScreenKey_->setEnabled(false);
    connect(fullScreenKey_, &QShortcut::activated, this, [this] { openFromBar(true, nullptr); });

    connect(panel->controls(), &CallControlBar::shareClicked, this, [this] {
        if (voice_->showing(voice::VideoKind::Screen)) showLiveMenu(voice::VideoKind::Screen, page_->streamPanel()->controls()->shareButton());
        else openGoLive(false);
    });
    connect(panel->controls(), &CallControlBar::cameraClicked, this, [this] {
        if (voice_->showing(voice::VideoKind::Camera)) {
            showLiveMenu(voice::VideoKind::Camera, page_->streamPanel()->controls()->cameraButton());
            return;
        }
        const model::Place open = session_->currentPlace();
        voice::VideoSource camera;
        camera.kind = voice::VideoSource::Kind::Camera;
        if (CallSource* calls = sources_->calls(open)) calls->goLive(open, std::nullopt, camera, lastLevel_, QString());
    });
    connect(panel->controls(), &CallControlBar::microphoneClicked, this, [this] {
        if (!voice_->inVoice()) voice_->setVoiceJoined(true);
        else voice_->setMuted(!(voice_->muted() || voice_->deafened()));
    });
    connect(panel->controls(), &CallControlBar::deafenClicked, this, [this] { voice_->setDeafened(!voice_->deafened()); });
    connect(panel->controls(), &CallControlBar::leaveClicked, voice_, &VoiceController::leave);

    // The bar's buttons work only while they are this controller's.
    ChannelBar* bar = page_->channelBar();
    connect(bar->secondaryButton(), &QPushButton::clicked, this, [bar, join] {
        if (bar->secondaryButton()->property("owner").toString() == QLatin1String(kOwner)) join(true);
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

QString StreamViewController::liveDetail(const QString& title, bool you, bool screen, int others) {
    const QString what = !title.isEmpty() ? title
                       : you ? (screen ? text("label.streamYourScreen") : text("label.streamYourCamera"))
                       : (screen ? text("label.streamScreen") : text("label.streamCamera"));
    // One call: a title holding "%2" stays a title.
    return text("label.streamWatchingCount").arg(what, QString::number(others));
}

QVector<StreamPanel::TileSize> StreamViewController::windowTiles() const {
    QVector<StreamPanel::TileSize> out;
    QList<StreamWindow*> windows;
    for (StreamWindow* w : popped_) if (w) windows.append(w);
    if (fullScreen_) windows.append(fullScreen_);
    for (StreamWindow* w : windows)
        for (const StreamGrid::TileSlot& place : w->grid()->layoutTiles()) {
            const CallFace& v = w->grid()->tiles()[place.index];
            out.append({ v.userId, v.screen, v.camera, place.rect.size() });
        }
    return out;
}

CallSource* StreamViewController::streamingOpen() const {
    const model::Place open = session_->currentPlace();
    CallSource* calls = sources_->calls(open);
    return calls && calls->streaming(open) ? calls : nullptr;
}

bool StreamViewController::inThisCall() const {
    const model::Place open = session_->currentPlace();
    CallSource* calls = sources_->calls(open);
    return calls && calls->here(open) && voice_->phase() == VoiceController::Phase::In;
}

void StreamViewController::refresh() {
    if (!page_) return;

    // What this device picked for the call's tiles lasts for the call; its windows close with it.
    if (const model::Place mine = sources_->myCall(); mine != call_) {
        call_ = mine;
        focus_ = false;
        focused_ = 0;
        paused_.clear();
        quality_.clear();
        closeWindows();
        setTheatre(false);
    }
    if (CallSource* mine = sources_->calls(call_)) callName_ = mine->name(call_);
    refreshWindows();
    applyStreamSound();
    refreshRoomShare();

    placeChanged();
    CallSource* calls = streamingOpen();
    if (!calls) {
        updateWatched();
        return;
    }

    const model::Place open = session_->currentPlace();
    calls->ask(open);
    refreshSide(open);

    // Who talks along, under the tiles; who is live, as cards before joining and as tiles in the call.
    QVector<CallFace> inVoice;
    const QVector<CallMember> members = calls->members(open);
    const QVector<CallFace> faces = calls->faces(open);
    for (int i = 0; i < members.size() && i < faces.size(); ++i)
        if (members[i].voice) inVoice.append(faces[i]);
    const QVector<CallFace> live = liveIn(open);

    StreamPanel* panel = page_->streamPanel();
    if (!inThisCall()) {
        panel->showOutside(live, voice_->available() && calls->may(open, ChannelAction::Join),
                           calls->may(open, ChannelAction::Speak) && calls->blockedWhy(open).isEmpty());
        updateWatched();
        return;
    }

    CallControlBar::State c;
    c.sharing = voice_->showing(voice::VideoKind::Screen);
    c.camera = voice_->showing(voice::VideoKind::Camera);
    c.canShare = calls->may(open, ChannelAction::ShareScreen);
    c.canCamera = calls->may(open, ChannelAction::Camera);
    c.inVoice = voice_->inVoice();
    c.canSpeak = calls->may(open, ChannelAction::Speak);
    c.muted = voice_->muted();
    c.deafened = voice_->deafened();
    c.theatre = theatre_;
    c.canPopOut = std::any_of(live.cbegin(), live.cend(), [](const CallFace& v) { return !v.you; });
    panel->setLayout(focus_ ? StreamPanel::Layout::Focus : StreamPanel::Layout::Grid, focused_);
    panel->showInside(live, inVoice, c);
    updateWatched();
}

void StreamViewController::placeChanged() {
    if (!page_) return;
    ChannelBar* bar = page_->channelBar();
    QPushButton* secondary = bar->secondaryButton();
    QPushButton* action = bar->actionButton();

    CallSource* calls = streamingOpen();
    const bool here = calls && inThisCall();
    if (theatreKey_) theatreKey_->setEnabled(here);
    if (fullScreenKey_) fullScreenKey_->setEnabled(here);
    if (!here) setTheatre(false);

    if (!calls) {
        for (QPushButton* b : { secondary, action }) {
            if (b->property("owner").toString() != QLatin1String(kOwner)) continue;
            b->hide();
            b->setProperty("owner", QVariant());
        }
        return;
    }

    // Join voice while only watching or outside; Start streaming for whoever may show something.
    const model::Place open = session_->currentPlace();
    const bool reachable = voice_->available() && calls->blockedWhy(open).isEmpty();
    const bool talking = here && voice_->inVoice();
    secondary->setProperty("owner", QString::fromLatin1(kOwner));
    secondary->setText(text("button.streamJoinVoice"));
    secondary->setVisible(!talking && reachable && calls->may(open, ChannelAction::Speak));
    action->setProperty("owner", QString::fromLatin1(kOwner));
    action->setText(text("button.streamStart"));
    action->setVisible(reachable && (calls->may(open, ChannelAction::ShareScreen) || calls->may(open, ChannelAction::Camera)));

    // Grid or Focus, once there are tiles to lay out.
    if (here)
        bar->setTabs({ text("tab.streamGrid"), text("tab.streamFocus") }, focus_ ? 1 : 0,
                     { QStringLiteral("layout-grid"), QStringLiteral("layout-focus") });
    else
        bar->setTabs({}, -1);
}

void StreamViewController::updateWatched() {
    if (voice_->phase() != VoiceController::Phase::In || voice_->dmPeer() != 0) return;

    // Each tile's picture at its size, or as fixed in its menu; a camera in a screen's corner is small.
    // A paused one is not received, nor the picture its tile does not show. A stream in its own window
    // is received for it whichever channel is open; one on two tiles at once, at the larger size.
    QHash<QPair<quint64, int>, voice::VideoSize> sizes;
    auto add = [&](quint64 userId, voice::VideoKind kind, voice::VideoSize size) {
        const QPair<quint64, int> key{ userId, int(kind) };
        if (!sizes.contains(key) || int(size) > int(sizes.value(key))) sizes.insert(key, size);
    };
    auto take = [&](const StreamPanel::TileSize& tile) {
        if (paused_.contains(tile.userId)) return;
        const Quality fixed = quality_.value(tile.userId, Quality::Auto);
        const voice::VideoSize size = fixed == Quality::Full ? voice::VideoSize::Full
                                    : fixed == Quality::Low ? voice::VideoSize::Small : sizeFor(tile.size.height());
        const voice::settings::StreamShow show = tile.screen && tile.camera ? voice::settings::streamShowFor(tile.userId)
                                                                            : voice::settings::StreamShow::Both;
        const bool screen = tile.screen && show != voice::settings::StreamShow::Camera;
        const bool camera = tile.camera && show != voice::settings::StreamShow::Screen;
        if (screen) add(tile.userId, voice::VideoKind::Screen, size);
        if (camera) add(tile.userId, voice::VideoKind::Camera, screen ? voice::VideoSize::Small : size);
    };

    if (page_ && streamingOpen() && inThisCall())
        for (const StreamPanel::TileSize& tile : page_->streamPanel()->tileSizes()) take(tile);
    if (page_ && page_->roomShare()->isVisible())
        for (const StreamGrid::TileSlot& place : page_->roomShare()->grid()->layoutTiles()) {
            const CallFace& v = page_->roomShare()->grid()->tiles()[place.index];
            take({ v.userId, v.screen, v.camera, place.rect.size() });
        }
    for (const StreamPanel::TileSize& tile : windowTiles()) take(tile);

    QList<voice::VideoWant> wants;
    for (auto it = sizes.cbegin(); it != sizes.cend(); ++it)
        wants.append({ it.key().first, voice::VideoKind(it.key().second), it.value() });
    voice_->engine()->setWatched(wants);
}

void StreamViewController::showStartMenu() {
    using synapsys::ui::Menu;
    using synapsys::ui::menuIcon;
    const model::Place open = session_->currentPlace();
    CallSource* calls = streamingOpen();
    if (!calls) return;
    const bool here = inThisCall();
    const auto goLive = [this](bool camera) { openGoLive(camera); };
    Menu menu;

    if (calls->may(open, ChannelAction::ShareScreen)) {
        if (here && voice_->showing(voice::VideoKind::Screen)) {
            // Live already: something else goes out on the same stream, without stopping it first.
            menu.addAction(menuIcon(u"screen-share"), text("action.streamShareOther"), this, [goLive] { goLive(false); });
            menu.addAction(menuIcon(u"screen"), text("action.streamStopScreen"), this, [this] { voice_->stopLive(voice::VideoKind::Screen); });
        } else {
            menu.addAction(menuIcon(u"screen-share"), text("action.streamShareScreen"), this, [goLive] { goLive(false); });
        }
    }
    if (calls->may(open, ChannelAction::Camera)) {
        if (here && voice_->showing(voice::VideoKind::Camera)) {
            menu.addAction(menuIcon(u"camera"), text("action.streamSwitchCamera"), this, [goLive] { goLive(true); });
            menu.addAction(menuIcon(u"camera-off"), text("action.streamStopCamera"), this, [this] { voice_->stopLive(voice::VideoKind::Camera); });
        } else {
            menu.addAction(menuIcon(u"camera"), text("action.streamTurnOnCamera"), this, [goLive] { goLive(true); });
        }
    }

    // A video of this server's media channel, played here for everyone in the call; from outside it, picking one joins it.
    if (open.kind == model::PlaceKind::Channel && calls->may(open, ChannelAction::ShareScreen)
        && (here || calls->may(open, ChannelAction::Join))) {
        if (!menu.actions().isEmpty()) menu.addSeparator();
        menu.addAction(menuIcon(u"play"), text("action.streamWatchTogether"), this, &StreamViewController::watchTogetherRequested);
    }

    QPushButton* action = page_->channelBar()->actionButton();
    if (!menu.actions().isEmpty()) menu.exec(action->mapToGlobal(QPoint(0, action->height() + 4)));
}

void StreamViewController::toggleSound(quint64 userId) {
    voice::settings::setStreamMutedFor(userId, !voice::settings::streamMutedFor(userId));
    refresh();
}

void StreamViewController::pickShow(quint64 userId, StreamShow show) {
    voice::settings::setStreamShowFor(userId, show);
    refresh();
}

void StreamViewController::resume(quint64 userId) {
    paused_.remove(userId);
    refresh();
}

void StreamViewController::setWatchNotes(const QHash<quint64, QString>& notes) {
    if (notes == watchNotes_) return;
    watchNotes_ = notes;
    refresh();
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
    const model::Place open = session_->currentPlace();
    CallSource* calls = streamingOpen();
    if (!calls) return;
    const VoiceChannelSetup setup = calls->setup(open);
    // Others live: someone live already only changes what they show.
    const quint64 me = calls->me(open);
    int liveNow = 0;
    for (const CallMember& m : calls->members(open))
        if (m.live() && m.userId != me) ++liveNow;

    // A pop-up over the window, as the other forms are; it shows its own heading.
    auto* dialog = new GoLiveDialog(calls->name(open), setup.videoCap, liveNow, setup.maxStreams,
                                    camera ? GoLiveDialog::Tab::Camera : GoLiveDialog::Tab::Screens,
                                    voice_->showing(camera ? voice::VideoKind::Camera : voice::VideoKind::Screen), lastLevel_);
    connect(dialog, &QDialog::finished, this, [this, dialog, open](int result) {
        CallSource* calls = sources_->calls(open);
        if (result != QDialog::Accepted || !calls) return;
        lastLevel_ = dialog->level();
        calls->goLive(open, dialog->screenSource(), dialog->cameraSource(), dialog->level(), dialog->title());
    });
    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, page_->window(), options);
}

void StreamViewController::refreshSide(const model::Place& place) {
    // LIVE with what each shows and how many watch, IN VOICE, then WATCHING (board VCStreamSide).
    CallSource* calls = sources_->calls(place);
    const QVector<CallMember> members = calls->members(place);
    QVector<CallFace> faces = calls->faces(place);
    QVector<CallFace> live, inVoice, watching;
    const int others = std::max(0, int(members.size()) - 1);
    for (int i = 0; i < members.size() && i < faces.size(); ++i) {
        const CallMember& m = members[i];
        CallFace& p = faces[i];
        p.muted = m.voice && (m.muted || m.serverMuted);
        if (m.live()) {
            p.screen = m.screen;
            p.camera = m.camera;
            p.detail = liveDetail(m.title, p.you, m.screen, others);
            live.append(p);
        } else if (m.voice) {
            p.detail = watchNotes_.value(m.userId);
            inVoice.append(p);
        } else {
            p.onlyWatching = true;
            p.detail = watchNotes_.value(m.userId);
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
    // From a tile or row of the open place, or from a stream's own window while another one is open.
    const bool inCall = voice_->phase() == VoiceController::Phase::In;
    std::optional<CallMember> found;
    QString name;
    model::Place place;
    CallSource* calls = nullptr;
    for (const model::Place& at : { inCall ? sources_->myCall() : model::Place{}, session_->currentPlace() }) {
        calls = sources_->calls(at);
        const QVector<CallMember> members = calls ? calls->members(at) : QVector<CallMember>();
        const QVector<CallFace> faces = calls ? calls->faces(at) : QVector<CallFace>();
        for (int i = 0; i < members.size() && i < faces.size(); ++i)
            if (members[i].userId == userId && !faces[i].you) {
                found = members[i];
                name = faces[i].name;
            }
        if (found) {
            place = at;
            break;
        }
    }
    if (!found) return;

    const CallMember who = *found;
    const bool watched = inCall && place == sources_->myCall() && who.live();
    const bool sound = watched && voice_->engine()->hasStreamSound(userId);
    const bool mayStop = who.live() && calls->may(place, ChannelAction::MuteMembers, userId);
    if (!who.voice && !watched && !mayStop) return;

    // For this device alone (board VCStreamFocus): their voice, their picture, how it comes.
    Menu menu;
    Menu::addHeading(menu, text("label.streamForYouOnly"));
    // A volume as a row of the menu: what it is, how loud, the slider.
    auto addVolume = [&](const QString& what, double now, auto apply) {
        connect(Menu::addVolume(menu, what, now, voice::settings::kMaxPeerGain), &QSlider::valueChanged, this,
                [apply](int v) { apply(v / 100.0); });
    };
    if (sound)
        addVolume(text("label.streamSoundVolume"), voice::settings::streamVolumeFor(userId), [this, userId](double gain) {
            voice::settings::setStreamVolumeFor(userId, gain);
            applyStreamSound();
        });
    if (who.voice)
        addVolume(text("label.streamVoiceOf").arg(name), voice::settings::volumeFor(userId),
                  [this, userId](double gain) { voice_->setVolume(userId, gain); });

    if (watched) {
        const bool paused = paused_.contains(userId);
        menu.addAction(menuIcon(paused ? u"play" : u"pause"), paused ? text("action.streamResumeVideo") : text("action.streamPauseVideo"),
                       this, [this, userId, paused] {
                           if (paused) paused_.remove(userId);
                           else paused_.insert(userId);
                           refresh();
                       });
    }
    if (sound) {
        QAction* muteSound = menu.addAction(menuIcon(u"sound-off"), text("action.streamMuteSound"));
        muteSound->setCheckable(true);
        muteSound->setChecked(voice::settings::streamMutedFor(userId));
        connect(muteSound, &QAction::toggled, this, [this, userId](bool on) {
            voice::settings::setStreamMutedFor(userId, on);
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

        // Where it is watched: in its own window, the app's columns folded away, or the whole screen.
        menu.addAction(menuIcon(u"pop-out"), text("action.streamPopOut"), this, [this, userId] { openWindow(false, userId); });
        if (streamingOpen() && inThisCall()) {
            QAction* theatre = menu.addAction(menuIcon(u"theatre"), synapsys::ui::withHint(theatre_ ? text("action.streamTheatreOff")
                                                                                                 : text("action.streamTheatre"), QStringLiteral("T")),
                                              this, [this] { setTheatre(!theatre_); });
            theatre->setCheckable(false);
        }
        menu.addAction(menuIcon(u"fullscreen"), synapsys::ui::withHint(text("action.streamFullScreen"), QStringLiteral("F11")), this,
                       [this, userId] { openWindow(true, userId); });
    }

    // A moderator ends their stream for everyone; they may go live again.
    if (mayStop) {
        menu.addSeparator();
        QAction* stop = menu.addAction(Menu::fitted(menu, synapsys::ui::literalMnemonic(text("action.streamStopTheirs").arg(name))), this,
                                       [calls, place, userId] { calls->moderate(place, userId, QStringLiteral("stopstream")); });
        Menu::markDanger(stop, u"stop");
    }

    menu.exec(globalPos);
}

QVector<CallFace> StreamViewController::liveIn(const model::Place& place) const {
    QVector<CallFace> live;
    CallSource* calls = sources_->calls(place);
    if (!calls) return live;
    const QVector<CallMember> members = calls->members(place);
    QVector<CallFace> faces = calls->faces(place);

    // A voice channel's screens are for their rooms: only the one this device watches is received.
    const bool voiceRooms = !calls->streaming(place);
    const quint64 watched = calls->watching(place);
    for (int i = 0; i < members.size() && i < faces.size(); ++i) {
        const CallMember& m = members[i];
        if (!m.live() || (voiceRooms && m.userId != watched)) continue;
        CallFace& s = faces[i];
        s.title = m.title;
        s.liveSinceMs = m.liveSinceMs;
        s.screen = m.screen;
        s.camera = m.camera;
        s.othersInCall = std::max(0, int(members.size()) - 1);
        s.paused = paused_.contains(m.userId);
        s.show = voice::settings::streamShowFor(m.userId);
        s.quality = qualityName(quality_.value(m.userId, Quality::Auto));
        s.sound = !s.you && voice_->engine()->hasStreamSound(m.userId);
        s.soundMuted = voice::settings::streamMutedFor(m.userId);
        s.poppedOut = popped_.value(m.userId) != nullptr;
        live.append(s);
    }
    return live;
}

void StreamViewController::refreshRoomShare() {
    // The watched screen as a tile; the panel's room, faces and visibility are VoiceViewController's.
    const model::Place mine = sources_->myCall();
    CallSource* calls = sources_->calls(mine);
    const bool voiceCall = calls && !calls->streaming(mine) && voice_->phase() == VoiceController::Phase::In;
    const QVector<CallFace> watched = voiceCall && calls->watching(mine) != 0 ? liveIn(mine) : QVector<CallFace>();
    page_->roomShare()->setTile(watched.isEmpty() ? CallFace{} : watched.first());
}

void StreamViewController::refreshWindows() {
    if (popped_.isEmpty() && !fullScreen_) return;

    // Each window shows its stream as a tile would; a stream that ended takes its window with it.
    const bool in = voice_->phase() == VoiceController::Phase::In;
    const QVector<CallFace> live = in ? liveIn(call_) : QVector<CallFace>();
    QList<StreamWindow*> windows;
    for (StreamWindow* w : popped_) if (w) windows.append(w);
    if (fullScreen_) windows.append(fullScreen_);
    for (StreamWindow* w : windows) {
        const auto it = std::find_if(live.cbegin(), live.cend(), [w](const CallFace& v) { return v.userId == w->userId(); });
        if (it == live.cend()) {
            w->close();
            continue;
        }
        CallFace view = *it;
        view.poppedOut = false;
        w->setStream(view, callName_);
    }
}

void StreamViewController::applyStreamSound() {
    // A DM call's stream sound is DmCallController's.
    if (voice_->dmPeer() != 0) return;

    // Wherever this device looks: the call's sound goes on while another place is open, as its voices do.
    QHash<quint64, double> gains;
    const model::Place mine = sources_->myCall();
    CallSource* calls = sources_->calls(mine);
    if (calls && voice_->phase() == VoiceController::Phase::In) {
        const quint64 me = calls->me(mine);
        const bool voiceRooms = !calls->streaming(mine);
        const quint64 watched = calls->watching(mine);
        for (const CallMember& m : calls->members(mine)) {
            if (!m.live() || m.userId == me || voice::settings::streamMutedFor(m.userId)) continue;
            if (voiceRooms && m.userId != watched) continue;  // Only the room screen one watches.
            gains.insert(m.userId, voice::settings::streamVolumeFor(m.userId));
        }
    }
    voice_->engine()->setStreamSound(gains);
}

void StreamViewController::openWindow(bool fullScreen, quint64 userId) {
    // One's own stream is not received back, only its preview is shown.
    CallSource* calls = sources_->calls(call_);
    if (userId == 0 || !calls || userId == calls->me(call_) || voice_->phase() != VoiceController::Phase::In) return;

    // Full screen takes the place of any other full screen; a popped-out stream is only brought forward.
    if (!fullScreen) {
        if (StreamWindow* w = popped_.value(userId)) {
            w->raise();
            w->activateWindow();
            return;
        }
    } else if (fullScreen_) {
        fullScreen_->close();
    }

    auto* window = new StreamWindow(fullScreen ? StreamWindow::Mode::FullScreen : StreamWindow::Mode::PopOut, userId,
                                    &voice_->engine()->frames(), page_->window());
    connectWindow(window);
    if (fullScreen) fullScreen_ = window;
    else popped_.insert(userId, window);
    refresh();
    window->present();
}

void StreamViewController::connectWindow(StreamWindow* window) {
    StreamGrid* grid = window->grid();
    connect(grid, &StreamGrid::resized, this, &StreamViewController::updateWatched);
    connect(grid, &StreamGrid::optionsRequested, this, &StreamViewController::showStreamMenu);
    connect(grid, &StreamGrid::resumeClicked, this, &StreamViewController::resume);
    connect(grid, &StreamGrid::soundClicked, this, &StreamViewController::toggleSound);
    connect(grid, &StreamGrid::showPicked, this, &StreamViewController::pickShow);
    connect(window, &StreamWindow::closed, this, [this, window](quint64 userId) {
        if (fullScreen_ == window) fullScreen_ = nullptr;
        if (popped_.value(userId) == window) popped_.remove(userId);
        // Back in its tile once this one is gone.
        QMetaObject::invokeMethod(this, &StreamViewController::refresh, Qt::QueuedConnection);
    });
}

void StreamViewController::closeWindows() {
    const QList<QPointer<StreamWindow>> windows = popped_.values();
    popped_.clear();
    for (const QPointer<StreamWindow>& w : windows)
        if (w) w->close();
    if (fullScreen_) fullScreen_->close();
    fullScreen_ = nullptr;
}

void StreamViewController::setTheatre(bool on) {
    if (on == theatre_ || !page_) return;
    theatre_ = on;
    page_->columns()->setTheatre(on);
    if (streamingOpen() && inThisCall()) refresh();
}

void StreamViewController::openFromBar(bool fullScreen, QWidget* anchor) {
    // Under Watch together, its picture.
    if (page_->streamPanel()->watchShown()) {
        emit watchWindowRequested(fullScreen);
        return;
    }

    // The focused stream, or the only other one there is; with several, a menu to pick from.
    QVector<CallFace> others;
    for (const CallFace& v : liveIn(session_->currentPlace()))
        if (!v.you) others.append(v);
    const quint64 focused = focus_ ? page_->streamPanel()->grid()->focusedUser() : 0;
    if (focused != 0 && std::any_of(others.cbegin(), others.cend(), [focused](const CallFace& v) { return v.userId == focused; })) {
        openWindow(fullScreen, focused);
        return;
    }
    if (others.size() == 1) {
        openWindow(fullScreen, others.first().userId);
        return;
    }
    // Nobody else's to open: one's own is not received back, only its preview is shown.
    if (others.isEmpty()) {
        QToolTip::showText(QCursor::pos(), text("label.streamNothingToOpen"), anchor);
        return;
    }
    if (!anchor) return;

    using synapsys::ui::Menu;
    Menu menu;
    Menu::addHeading(menu, fullScreen ? text("label.streamFullScreenWhose") : text("label.streamPopOutWhose"));
    for (const CallFace& v : others)
        menu.addAction(Menu::fitted(menu, synapsys::ui::literalMnemonic(v.title.isEmpty() ? v.name : text("label.streamNameTitle").arg(v.name, v.title))),
                       this, [this, fullScreen, userId = v.userId] { openWindow(fullScreen, userId); });
    menu.exec(QCursor::pos());
}

}
