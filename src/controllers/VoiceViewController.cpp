#include "VoiceViewController.h"
#include "src/theme/Typography.h"

#include "VoiceController.h"
#include "src/controllers/sources/CallSource.h"

#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/Menu.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/ui/components/dialogs/GoLiveDialog.h"
#include "src/ui/components/dialogs/VoiceRoomDialog.h"
#include "src/ui/components/elements/Sidebar/SelfPanel.h"
#include "src/ui/components/elements/Voice/VoiceConnectedPanel.h"
#include "src/ui/components/elements/Voice/RoomSharePanel.h"
#include "src/ui/components/elements/Voice/VoicePainting.h"
#include "src/ui/components/elements/Voice/VoiceRoomsPanel.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/voice/VoiceSettings.h"

#include <QCoreApplication>
#include <QDialog>
#include <QEvent>
#include <QKeySequence>
#include <QPainter>
#include <QSlider>
#include <QTreeView>
#include <QWidgetAction>

#include <algorithm>

namespace synapsys::controller {

namespace {
    QString text(const char* key) {
        return QCoreApplication::translate("VoiceViewController", key);
    }

    /** @brief A person's menu's first line: their face, their name, and where they are (board VCVoiceMenu). */
    class MenuHeader : public QWidget {
    public:
        MenuHeader(const CallFace& face, const QString& where, QWidget* parent) : QWidget(parent), face_(face), where_(where) {
            setObjectName(QStringLiteral("voiceMenuHeader"));
            setAccessibleName(face.name);
            setFixedHeight(44);
            setMinimumWidth(258);
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            const auto& theme = synapsys::theme::ThemeColors::instance();
            p.drawPixmap(QPointF(8, (height() - 28) / 2.0), voicepaint::face(face_, 28, devicePixelRatioF()));

            QFont name = font();
            name = synapsys::theme::textFont(synapsys::theme::Text::Body, name);
            name.setWeight(QFont::DemiBold);
            QFont line = font();
            line = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, line);
            const QFontMetrics nm(name), lm(line);
            const int x = 8 + 28 + 10;
            const int room = width() - x - 8;
            const int top = (height() - nm.height() - lm.height()) / 2;
            p.setFont(name);
            p.setPen(theme.color(QStringLiteral("text-bright")));
            p.drawText(QRect(x, top, room, nm.height()), Qt::AlignLeft | Qt::AlignVCenter, nm.elidedText(face_.name, Qt::ElideRight, room));
            p.setFont(line);
            p.setPen(theme.color(QStringLiteral("text-muted")));
            p.drawText(QRect(x, top + nm.height(), room, lm.height()), Qt::AlignLeft | Qt::AlignVCenter, lm.elidedText(where_, Qt::ElideRight, room));
        }

    private:
        CallFace face_;
        QString where_;
    };
}

VoiceViewController::VoiceViewController(VoiceController* voice, ChatPage* page, QTreeView* channelTree, session::ClientSession* session,
                                         const ChannelSources* sources, QObject* parent)
    : QObject(parent), voice_(voice), page_(page), channelTree_(channelTree), session_(session), sources_(sources) {
    Q_ASSERT(voice_ && page_ && channelTree_ && session_ && sources_);
}

void VoiceViewController::connectSignals() {
    // The faces under each voice channel in the list.
    if (auto* delegate = dynamic_cast<ChannelItemDelegate*>(channelTree_->itemDelegate()))
        delegate->setCallFaces([this](const QModelIndex& channel) {
            const model::Place place = model::Place::channel(channel.data(PersistentIdRole).toString().toULongLong());
            CallSource* calls = sources_->calls(place);
            QVector<CallFace> faces = calls ? calls->faces(place) : QVector<CallFace>();
            for (CallFace& f : faces) f.picture = voicepaint::face(f, 20, 1.0);
            return faces;
        });
    if (auto* delegate = dynamic_cast<ChannelItemDelegate*>(channelTree_->itemDelegate()))
        delegate->setCallCount([this](const QModelIndex& channel) {
            return int(voice_->members(channel.data(PersistentIdRole).toString().toULongLong()).size());
        });

    connect(voice_, &VoiceController::callsChanged, this, [this](quint64 channelId) {
        refreshRooms();
        refreshList(channelId);
        if (channelId == voice_->channel()) refreshSelf();  // Who watches one's screen, who else shares.
    });
    connect(voice_, &VoiceController::watchingChanged, this, &VoiceViewController::refreshRooms);
    connect(voice_, &VoiceController::liveChanged, this, [this] {
        refreshRooms();
        refreshSelf();
    });
    // Who talks changes often: only the rings are drawn again, so a drag in the rooms goes on.
    connect(voice_, &VoiceController::speakingChanged, this, [this] {
        const model::Place open = session_->currentPlace();
        CallSource* calls = sources_->calls(open);
        if (page_ && calls && !calls->streaming(open)) {
            QSet<quint64> talking;
            for (const CallMember& m : calls->members(open))
                if (voice_->speaking(m.userId)) talking.insert(m.userId);
            page_->voiceRooms()->setSpeaking(talking);
        }
        if (channelTree_) channelTree_->viewport()->update();
    });
    connect(voice_, &VoiceController::stateChanged, this, [this] {
        refreshRooms();
        refreshSelf();
    });
    // Once more after the page has laid out the channel: it shows the rooms, and the watched screen goes in their place.
    connect(session_, &session::ClientSession::placeChanged, this, [this] {
        refreshRooms();
        QMetaObject::invokeMethod(this, &VoiceViewController::refreshRooms, Qt::QueuedConnection);
    });
    connect(sources_, &ChannelSources::callsChanged, this, [this] {
        refreshRooms();
        refreshSelf();

        // Names and pictures change what is drawn, not how tall a row is.
        if (channelTree_) channelTree_->viewport()->update();
    });

    connect(voice_, &VoiceController::roomsChanged, this, &VoiceViewController::refreshRooms);
    connect(voice_, &VoiceController::routeChanged, this, &VoiceViewController::refreshRooms);

    VoiceRoomsPanel* rooms = page_->voiceRooms();
    connect(rooms, &VoiceRoomsPanel::roomActivated, this, [this](quint64 roomId) {
        const model::Place open = session_->currentPlace();
        if (CallSource* calls = sources_->calls(open)) calls->joinRoom(open, roomId);
    });
    connect(rooms, &VoiceRoomsPanel::personMenuRequested, this, &VoiceViewController::showPersonMenu);
    connect(rooms, &VoiceRoomsPanel::roomMenuRequested, this, &VoiceViewController::showRoomMenu);
    connect(rooms, &VoiceRoomsPanel::roomSettingsRequested, this, &VoiceViewController::editRoom);
    connect(rooms, &VoiceRoomsPanel::addRoomRequested, this, [this] { editRoom(0); });
    connect(rooms, &VoiceRoomsPanel::stageSelfRequested, voice_, &VoiceController::stageSelf);
    connect(rooms, &VoiceRoomsPanel::watchRequested, this, [this](quint64) {
        const model::Place open = session_->currentPlace();
        if (CallSource* calls = sources_->calls(open)) calls->watch(open, calls->sharer(open));
    });
    connect(page_->roomShare(), &RoomSharePanel::backClicked, this, [this] {
        const model::Place mine = sources_->myCall();
        if (CallSource* calls = sources_->calls(mine)) calls->watch(mine, 0);
    });
    connect(rooms, &VoiceRoomsPanel::personDropped, this, [this](quint64 userId, quint64 roomId) {
        const quint64 channel = session_->currentChannelId();
        if (channel != 0) voice_->moveTo(channel, roomId, userId == quint64(session_->user().userId()) ? 0 : userId);
    });
    if (rooms->parentWidget()) rooms->parentWidget()->installEventFilter(this);

    VoiceConnectedPanel* connected = page_->voiceConnected();
    connect(connected, &VoiceConnectedPanel::leaveRequested, voice_, &VoiceController::leave);
    connect(connected, &VoiceConnectedPanel::shareRequested, this, [this] {
        if (voice_->showing(voice::VideoKind::Screen)) voice_->stopLive(voice::VideoKind::Screen);
        else openRoomShare();
    });
    connect(connected, &VoiceConnectedPanel::openRequested, this, [this] {
        if (const model::Place mine = sources_->myCall(); mine.isValid()) emit openPlaceRequested(mine);
    });

    SelfPanel* self = page_->selfPanel();
    connect(self, &SelfPanel::muteToggled, this, [this] { voice_->setMuted(!(voice_->muted() || voice_->deafened())); });
    connect(self, &SelfPanel::deafenToggled, this, [this] { voice_->setDeafened(!voice_->deafened()); });

    refreshRooms();
    refreshSelf();
}

bool VoiceViewController::eventFilter(QObject* watched, QEvent* event) {
    // The rooms take at most about a third of what the chat page has, so the chat and its composer stay usable.
    if (event->type() == QEvent::Resize && page_ && watched == page_->voiceRooms()->parentWidget())
        page_->voiceRooms()->setMaxListHeight(static_cast<QWidget*>(watched)->height() * 33 / 100);
    return QObject::eventFilter(watched, event);
}

QString VoiceViewController::roomName(const model::Place& place, quint64 roomId) const {
    CallSource* calls = sources_->calls(place);
    const VoiceChannelSetup setup = calls ? calls->setup(place) : VoiceChannelSetup{};
    const VoiceRoomInfo* room = roomId != 0 ? setup.room(roomId) : nullptr;
    return room ? room->name : QCoreApplication::translate("VoiceRoomsPanel", "label.voiceLobby");
}

bool VoiceViewController::mayEdit(const model::Place& place, const VoiceRoomInfo& room) const {
    CallSource* calls = sources_->calls(place);
    return calls && (calls->may(place, ChannelAction::ManageChannel)
                     || (room.temporary && room.createdBy == calls->me(place)));
}

void VoiceViewController::refreshRooms() {
    const model::Place open = session_->currentPlace();
    CallSource* calls = sources_->calls(open);
    if (!page_ || !calls || calls->streaming(open)) return;
    calls->ask(open);

    const quint64 me = calls->me(open);
    const bool inCall = calls->here(open);
    const bool joinable = !inCall && voice_->available() && calls->may(open, ChannelAction::Join);
    const VoiceChannelSetup setup = calls->setup(open);

    // The lobby first, then the rooms in their order; everyone in the call under the room they are in.
    QVector<VoiceRoomView> rooms;
    rooms.append(VoiceRoomView{});
    for (const VoiceRoomInfo& r : setup.rooms) {
        VoiceRoomView view;
        view.id = r.id;
        view.name = r.name;
        view.limit = r.limit;
        view.editable = mayEdit(open, r);
        view.stage = r.stage;
        view.maxSpeakers = r.maxSpeakers;
        // A stage shows as one by its icon; its other tags say who may come in.
        if (r.temporary) {
            view.tag = text("label.voiceTagTemporary");
        } else if (r.roles.size() == 1) {
            const auto role = session_->role(r.roles.first());
            view.tag = role ? text("label.voiceTagOnly").arg(role->name).toUpper() : QString();
        } else if (r.roles.size() > 1) {
            view.tag = text("label.voiceTagRoles").arg(r.roles.size());
        }
        rooms.append(view);
    }

    quint64 hereRoom = 0;
    QString broadcaster;
    const QVector<CallMember> members = calls->members(open);
    const QVector<CallFace> faces = calls->faces(open);
    for (int i = 0; i < faces.size() && i < members.size(); ++i) {
        const CallMember& m = members[i];
        if (m.userId == me) hereRoom = m.roomId;
        if (m.broadcasting && broadcaster.isEmpty()) broadcaster = faces[i].name;

        auto room = std::find_if(rooms.begin(), rooms.end(), [&m](const VoiceRoomView& r) { return r.id == m.roomId; });
        if (room == rooms.end()) room = rooms.begin();
        room->people.append(faces[i]);
    }

    // Oneself in a stage room: listening, with one's place among the raised hands, or on stage.
    VoiceRoomsPanel::StagePlace place = VoiceRoomsPanel::StagePlace::None;
    int inLine = 0;
    bool hands = false;
    const VoiceRoomInfo* hereInfo = inCall ? setup.room(hereRoom) : nullptr;
    if (hereInfo && hereInfo->stage) {
        hands = hereInfo->hands;
        qint64 mine = 0;
        bool up = false;
        for (const CallMember& m : members)
            if (m.userId == me) { mine = m.handSinceMs; up = m.onStage; }
        place = up ? VoiceRoomsPanel::StagePlace::OnStage : VoiceRoomsPanel::StagePlace::Listening;
        if (mine > 0) {
            inLine = 1;
            for (const CallMember& m : members)
                if (m.roomId == hereRoom && !m.onStage && m.handSinceMs > 0 && m.handSinceMs < mine) ++inLine;
        }
    }

    // Whom a drag may move: oneself, and with Move members everyone.
    QSet<quint64> movable;
    if (inCall) movable.insert(me);
    if (calls->may(open, ChannelAction::MoveMembers))
        for (const CallMember& m : members) movable.insert(m.userId);

    const bool manages = calls->may(open, ChannelAction::ManageChannel);
    const bool ownTemporary = std::any_of(setup.rooms.cbegin(), setup.rooms.cend(),
                                          [me](const VoiceRoomInfo& r) { return r.temporary && r.createdBy == me; });
    const bool roomLeft = setup.known && setup.rooms.size() < std::min(setup.maxRooms, 25);
    const bool canAdd = voice_->available() && roomLeft
        && (manages || (setup.tempRooms && !ownTemporary && calls->may(open, ChannelAction::CreateRooms)));

    VoiceRoomsPanel* panel = page_->voiceRooms();
    // A screen shared in one's room: Watch it; sharing one's own, how many watch (boards VSShare, VSLive).
    const bool connected = inCall && voice_->phase() == VoiceController::Phase::In;
    const quint64 sharer = connected ? calls->sharer(open) : 0;
    const auto mine = std::find_if(rooms.begin(), rooms.end(), [hereRoom](const VoiceRoomView& r) { return r.id == hereRoom; });
    if (connected && mine != rooms.end()) {
        if (sharer != 0 && calls->watching(open) != sharer) {
            QString who;
            for (const CallFace& f : mine->people)
                if (f.userId == sharer) who = f.name;
            if (who.size() > 16) who = who.left(15) + QChar(0x2026);
            mine->watch = text("button.roomShareWatch").arg(who);
        } else if (voice_->showing(voice::VideoKind::Screen)) {
            mine->watching = text("label.roomShareWatching").arg(watchersOfMe());
        }
    }

    // While one watches, the picture takes the rooms' place (board VSWatch).
    const quint64 watched = connected ? calls->watching(open) : 0;
    page_->voiceRooms()->setVisible(watched == 0);
    page_->roomShare()->setVisible(watched != 0);
    if (watched != 0 && mine != rooms.end()) {
        int watchers = 0;
        for (const CallMember& m : members)
            if (m.watching == watched) ++watchers;
        const int people = int(mine->people.size());
        const QString count = mine->limit > 0 ? QStringLiteral("%1/%2").arg(people).arg(mine->limit) : QString::number(people);
        page_->roomShare()->setRoom(roomName(open, hereRoom), text("label.roomShareFacts").arg(count).arg(watchers), mine->people);
    }

    panel->setEncryptedBy(calls->encryptedBy(open));
    panel->setRooms(rooms, hereRoom, inCall, joinable, setup.bitrate, canAdd, movable);
    panel->setBroadcast(broadcaster, calls->name(open));
    panel->setStagePlace(place, inLine, hands);
}

void VoiceViewController::editRoom(quint64 roomId) {
    const quint64 channel = session_->currentChannelId();
    const model::Place place = model::Place::channel(channel);
    CallSource* calls = sources_->calls(place);
    if (channel == 0 || !page_ || !calls) return;
    const VoiceChannelSetup setup = calls->setup(place);

    VoiceRoomDialog::Values values;
    VoiceRoomInfo room;
    bool temporary = false;
    bool offerTemporary = false;
    if (roomId == 0) {
        values.limit = setup.defaultLimit;
        const bool manages = calls->may(place, ChannelAction::ManageChannel);
        temporary = !manages;

        // Managing the channel makes rooms permanent; a switch makes a temporary one, as the server allows it.
        const quint64 me = quint64(session_->user().userId());
        const bool ownTemporary = std::any_of(setup.rooms.cbegin(), setup.rooms.cend(),
                                              [me](const VoiceRoomInfo& r) { return r.temporary && r.createdBy == me; });
        offerTemporary = manages && setup.tempRooms && !ownTemporary
            && calls->may(place, ChannelAction::CreateRooms) && calls->may(place, ChannelAction::Join);
    } else {
        const VoiceRoomInfo* found = setup.room(roomId);
        if (!found || !mayEdit(place, *found)) return;
        room = *found;
        values.name = room.name;
        values.limit = room.limit;
        values.roles = room.roles;
        values.pttOnly = room.pttOnly;
        values.stage = room.stage;
        values.speakerRoles = room.speakerRoles;
        values.maxSpeakers = room.maxSpeakers;
        values.hands = room.hands;
        temporary = room.temporary;
    }

    // Over the window, as the other forms are; it shows its own heading (board VCVoiceRoom).
    auto* dialog = new VoiceRoomDialog(session_, calls->name(place), values, roomId == 0, temporary, true, offerTemporary);
    connect(dialog, &QDialog::finished, this, [this, dialog, channel, roomId, room, temporary](int result) mutable {
        if (result == VoiceRoomDialog::kDeleted) {
            voice_->deleteRoom(channel, roomId);
            return;
        }
        if (result != QDialog::Accepted) return;

        const VoiceRoomDialog::Values picked = dialog->values();
        room.name = picked.name;
        room.limit = picked.limit;
        room.roles = picked.roles;
        room.pttOnly = picked.pttOnly;
        room.stage = picked.stage;
        room.speakerRoles = picked.speakerRoles;
        room.maxSpeakers = picked.maxSpeakers;
        room.hands = picked.hands;
        voice_->saveRoom(channel, room, temporary || picked.temporary);
    });

    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, page_->window(), options);
}

void VoiceViewController::showRoomMenu(quint64 roomId, const QPoint& globalPos) {
    const model::Place open = session_->currentPlace();
    CallSource* calls = sources_->calls(open);
    if (!calls) return;
    const quint64 channel = session_->currentChannelId();
    const VoiceChannelSetup setup = calls->setup(open);
    const VoiceRoomInfo* room = setup.room(roomId);
    if (roomId != 0 && !room) return;

    using synapsys::ui::Menu;
    using synapsys::ui::menuIcon;
    auto* menu = new Menu(page_);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const bool inCall = calls->here(open) && voice_->phase() == VoiceController::Phase::In;
    const bool joinable = voice_->available() && calls->may(open, ChannelAction::Join);

    if (inCall || joinable)
        menu->addAction(menuIcon(u"join"), inCall ? text("action.voiceMoveHere") : text("action.voiceJoinRoom"), this,
                       [calls, open, roomId] { calls->joinRoom(open, roomId); });

    // A room whisper key reaches whichever room was picked for it here.
    if (room && inCall && calls->may(open, ChannelAction::Whisper)) {
        for (const voice::settings::WhisperKey& k : voice::settings::whisperKeys()) {
            if (!k.room) continue;
            QAction* pick = menu->addAction(menuIcon(u"whisper"),
                                           text("action.voiceWhisperRoomKey").arg(k.key.toString(QKeySequence::NativeText)), this,
                                           [this, channel, roomId, id = k.id] { voice_->pickWhisperTarget(id, channel, roomId); });
            pick->setCheckable(true);
            pick->setChecked(voice::settings::whisperTarget(k.id, channel) == roomId);
        }
    }

    if (room && mayEdit(open, *room)) {
        menu->addSeparator();
        menu->addAction(menuIcon(u"gear"), text("action.voiceRoomSettings"), this, [this, roomId] { editRoom(roomId); });
        QAction* remove = menu->addAction(text("action.voiceRoomDelete"), this, [this, channel, roomId] { voice_->deleteRoom(channel, roomId); });
        Menu::markDanger(remove, u"del");
    }

    if (menu->actions().isEmpty()) delete menu;
    else menu->popup(globalPos);
}

void VoiceViewController::refreshList(quint64 channelId) {
    if (!channelTree_) return;

    // A row is taller with anyone in its call and not otherwise: laid out again only when a channel crossed that line.
    bool relayout = channelId == 0;
    if (channelId == 0) {
        tall_.clear();
    } else {
        const bool anyone = !voice_->members(channelId).isEmpty();
        if (anyone != tall_.contains(channelId)) {
            relayout = true;
            if (anyone) tall_.insert(channelId);
            else tall_.remove(channelId);
        }
    }
    if (relayout) channelTree_->doItemsLayout();
    channelTree_->viewport()->update();
}

void VoiceViewController::refreshSelf() {
    if (!page_) return;
    const bool inCall = voice_->phase() != VoiceController::Phase::Out;
    page_->selfPanel()->setVoiceControls(inCall, voice_->muted(), voice_->deafened());

    VoiceConnectedPanel* panel = page_->voiceConnected();
    panel->setVisible(inCall);
    if (!inCall) return;

    // A DM call's panel says whom it is with and for how long: DmCallController's.
    const model::Place mine = sources_->myCall();
    CallSource* calls = sources_->calls(mine);
    if (!calls) return;
    const bool voiceRoom = !calls->streaming(mine);
    if (!voiceRoom) panel->setShare(false, false, false, QString());
    panel->setTitle(QString());

    const auto status = voice_->reconnecting() ? VoiceConnectedPanel::Status::Reconnecting
                      : voice_->phase() == VoiceController::Phase::In ? VoiceConnectedPanel::Status::Connected
                                                                      : VoiceConnectedPanel::Status::Connecting;
    panel->setCall(status, calls->where(mine), voice_->roundTripMs());
    if (!voiceRoom) return;

    // Share screen beside Leave: one screen per room, from someone the room hears (boards VSShare, VSLive).
    const bool sharing = voice_->showing(voice::VideoKind::Screen);
    const quint64 me = calls->me(mine);
    const VoiceChannelSetup setup = calls->setup(mine);
    quint64 here = 0;
    bool listening = false;
    for (const CallMember& m : calls->members(mine))
        if (m.userId == me) {
            here = m.roomId;
            const VoiceRoomInfo* room = setup.room(m.roomId);
            listening = room && room->stage && !m.onStage;
        }
    const quint64 sharer = calls->sharer(mine);
    QString tip;
    if (sharer != 0) {
        QString who;
        for (const CallFace& f : calls->faces(mine))
            if (f.userId == sharer) who = f.name;
        tip = text("tooltip.roomShareTaken").arg(who);
    } else if (listening) {
        tip = text("tooltip.roomShareStage");
    }
    const bool connected = voice_->phase() == VoiceController::Phase::In;
    panel->setShare(calls->may(mine, ChannelAction::ShareScreen), sharing, connected && (sharing || tip.isEmpty()), tip);
    if (sharing) {
        panel->setTitle(text("label.roomShareSharingTitle"));
        panel->setCall(status, text("label.roomShareSharingWhere").arg(roomName(mine, here), QString::number(watchersOfMe())), -1);
    }
}

int VoiceViewController::watchersOfMe() const {
    const model::Place mine = sources_->myCall();
    CallSource* calls = sources_->calls(mine);
    const quint64 me = calls ? calls->me(mine) : 0;
    int n = 0;
    for (const CallMember& m : calls ? calls->members(mine) : QVector<CallMember>())
        if (m.watching == me) ++n;
    return n;
}

void VoiceViewController::openRoomShare() {
    const model::Place mine = sources_->myCall();
    CallSource* calls = sources_->calls(mine);
    if (!page_ || !calls || calls->streaming(mine) || voice_->phase() != VoiceController::Phase::In) return;

    const quint64 me = calls->me(mine);
    quint64 here = 0;
    for (const CallMember& m : calls->members(mine))
        if (m.userId == me) here = m.roomId;
    const QString room = roomName(mine, here);
    const QString channel = calls->name(mine);

    // The streaming picker, for a screen or a window only (board VSPicker); a pop-up with its own heading.
    auto* dialog = new GoLiveDialog(channel, calls->setup(mine).videoCap, 0, 1, GoLiveDialog::Tab::Screens, false, lastShareLevel_);
    dialog->forRoom(text("label.roomShareWhere").arg(room, channel), text("label.roomShareNobody").arg(room));
    connect(dialog, &QDialog::finished, this, [this, dialog, mine](int result) {
        CallSource* calls = sources_->calls(mine);
        if (result != QDialog::Accepted || !calls || sources_->myCall() != mine) return;
        lastShareLevel_ = dialog->level();
        calls->goLive(mine, dialog->screenSource(), std::nullopt, dialog->level(), QString());
    });
    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, page_->window(), options);
}

void VoiceViewController::showPersonMenu(quint64 userId, const QPoint& globalPos) {
    const model::Place open = session_->currentPlace();
    CallSource* calls = sources_->calls(open);
    if (!calls) return;
    const quint64 channel = session_->currentChannelId();
    CallFace face;
    for (const CallFace& f : calls->faces(open))
        if (f.userId == userId) face = f;
    if (face.userId == 0) return;

    using synapsys::ui::Menu;
    using synapsys::ui::menuIcon;
    auto* menu = new Menu(page_);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    quint64 theirRoom = 0;
    CallMember them;
    for (const CallMember& m : calls->members(open))
        if (m.userId == userId) {
            theirRoom = m.roomId;
            them = m;
        }
    const VoiceChannelSetup stageSetup = calls->setup(open);
    const VoiceRoomInfo* stageRoom = theirRoom != 0 ? stageSetup.room(theirRoom) : nullptr;
    const bool onStageRoom = stageRoom && stageRoom->stage;

    auto* header = new QWidgetAction(menu);
    header->setDefaultWidget(new MenuHeader(face, text("label.voiceInRoom").arg(roomName(open, theirRoom)), menu));
    header->setEnabled(false);
    menu->addAction(header);

    // For this device alone: how loud they are, and Mute for me (board VCVoiceMenu).
    if (!face.you) {
        connect(Menu::addVolume(*menu, text("label.voiceVolumeForYou"), voice::settings::volumeFor(userId), voice::settings::kMaxPeerGain),
                &QSlider::valueChanged, this, [this, userId](int v) { voice_->setVolume(userId, v / 100.0); });

        QAction* mute = menu->addAction(menuIcon(u"mic-off"), text("action.voiceMuteForMe"));
        mute->setCheckable(true);
        mute->setChecked(voice::settings::mutedForMe(userId));
        connect(mute, &QAction::toggled, this, [this, userId](bool on) { voice_->setMutedForMe(userId, on); });

        // The first person whisper key now reaches them, in this channel.
        const bool inCall = calls->here(open) && voice_->phase() == VoiceController::Phase::In;
        if (inCall && calls->may(open, ChannelAction::Whisper)) {
            for (const voice::settings::WhisperKey& k : voice::settings::whisperKeys()) {
                if (k.room) continue;
                QAction* whisper = menu->addAction(menuIcon(u"whisper"), text("action.voiceWhisperTo").arg(face.name), this,
                                                  [this, channel, userId, id = k.id] { voice_->pickWhisperTarget(id, channel, userId); });
                whisper->setShortcut(k.key);
                whisper->setShortcutVisibleInContextMenu(true);
                whisper->setToolTip(text("label.voiceHoldKey").arg(k.key.toString(QKeySequence::NativeText)));
                break;
            }
        }
    }

    // Oneself in a stage room: a hand up or down, off the stage, or onto it as a moderator.
    const bool mayMute = calls->may(open, ChannelAction::MuteMembers, userId);
    if (face.you && onStageRoom) {
        Menu::addHeading(*menu, text("label.stageMenu"));
        if (them.onStage) {
            menu->addAction(menuIcon(u"chevron-down"), text("action.stageLeave"), this, [this] { voice_->stageSelf(QStringLiteral("leave")); });
        } else {
            if (them.handSinceMs > 0)
                menu->addAction(menuIcon(u"hand"), text("action.stageLowerHand"), this, [this] { voice_->stageSelf(QStringLiteral("lower")); });
            else if (stageRoom->hands)
                menu->addAction(menuIcon(u"hand"), text("action.stageRaiseHand"), this, [this] { voice_->stageSelf(QStringLiteral("raise")); });
            if (mayMute)
                menu->addAction(menuIcon(u"mic"), text("action.stageTake"), this,
                               [calls, open, userId] { calls->moderate(open, userId, QStringLiteral("stage_up")); });
        }
    }

    // A stage's moderators, Mute members: bring someone up, send them down, lower a hand. The server checks rank and seats.
    if (!face.you && mayMute && onStageRoom) {
        Menu::addHeading(*menu, text("label.stageMenu"));
        if (them.onStage) {
            menu->addAction(menuIcon(u"chevron-down"), text("action.stageDown"), this,
                           [calls, open, userId] { calls->moderate(open, userId, QStringLiteral("stage_down")); });
        } else {
            menu->addAction(menuIcon(u"hand"), text("action.stageUp"), this,
                           [calls, open, userId] { calls->moderate(open, userId, QStringLiteral("stage_up")); });
            if (them.handSinceMs > 0)
                menu->addAction(menuIcon(u"hand"), text("action.stageLowerTheirHand"), this,
                               [calls, open, userId] { calls->moderate(open, userId, QStringLiteral("lower_hand")); });
        }
    }

    // What a moderator may do, each with its own permission; the server checks rank.
    const bool mayDeafen = calls->may(open, ChannelAction::DeafenMembers, userId);
    const bool mayMove = calls->may(open, ChannelAction::MoveMembers, userId);
    const bool voiceRooms = !calls->streaming(open);
    if (!face.you && (mayMute || mayDeafen || mayMove)) {
        Menu::addHeading(*menu, text("label.voiceModeration"));
        if (mayMute)
            menu->addAction(menuIcon(u"mic-off"), face.serverMuted ? text("action.voiceUnmuteForEveryone") : text("action.voiceMuteForEveryone"),
                           this, [calls, open, userId, on = face.serverMuted] { calls->moderate(open, userId, on ? QStringLiteral("unmute") : QStringLiteral("mute")); });
        if (mayDeafen)
            menu->addAction(menuIcon(u"headphones-off"), face.serverDeafened ? text("action.voiceUndeafenForEveryone") : text("action.voiceDeafenForEveryone"),
                           this, [calls, open, userId, on = face.serverDeafened] { calls->moderate(open, userId, on ? QStringLiteral("undeafen") : QStringLiteral("deafen")); });
        if (mayMute && them.screen && voiceRooms) {
            QAction* stop = menu->addAction(Menu::fitted(*menu, synapsys::ui::literalMnemonic(text("action.roomShareStopTheirs").arg(face.name))),
                                           this, [calls, open, userId] { calls->moderate(open, userId, QStringLiteral("stopstream")); });
            stop->setIcon(menuIcon(u"screen-stop"));
        }
        if (mayMove && voiceRooms) {
            // Move to: a moderator's move ignores a full room, never the room's roles.
            Menu* moveTo = new Menu(menu);
            moveTo->setTitle(text("action.voiceMoveTo"));
            moveTo->setIcon(menuIcon(u"move"));
            const VoiceChannelSetup setup = voice_->setup(channel);
            QVector<QPair<quint64, QString>> places{ { 0, roomName(open, 0) } };
            for (const VoiceRoomInfo& r : setup.rooms) places.append({ r.id, r.name });
            for (const auto& [roomId, name] : places) {
                if (roomId == theirRoom) continue;
                moveTo->addAction(menuIcon(u"channel-types/voice"), name, this,
                                  [this, channel, userId, roomId = roomId] { voice_->moveTo(channel, roomId, userId); });
            }
            if (!moveTo->actions().isEmpty()) menu->addMenu(moveTo);
        }
        if (mayMove) {
            QAction* out = menu->addAction(text("action.voiceDisconnect"), this,
                                          [calls, open, userId] { calls->moderate(open, userId, QStringLiteral("disconnect")); });
            Menu::markDanger(out, u"hangup");
        }
    }

    if (calls->roster()) {
        menu->addSeparator();
        menu->addAction(menuIcon(u"user"), text("action.voiceProfile"), this,
                       [this, userId, globalPos] { emit profileRequested(userId, QRect(globalPos, QSize(1, 1))); });
    }
    if (calls->roster() && !face.you && !face.username.isEmpty())
        menu->addAction(menuIcon(u"dm"), text("action.voiceMessage"), this,
                       [this, userId, username = face.username] { emit messageRequested(QString::number(userId), username); });

    menu->popup(globalPos);
}

}
