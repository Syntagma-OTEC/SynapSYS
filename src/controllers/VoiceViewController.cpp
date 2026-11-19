#include "VoiceViewController.h"
#include "src/theme/Typography.h"

#include "VoiceController.h"

#include "src/model/ChannelType.h"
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
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/voice/VoiceSettings.h"

#include <QCoreApplication>
#include <QDialog>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QPainter>
#include <QSlider>
#include <QStandardItemModel>
#include <QTreeView>
#include <QVBoxLayout>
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
        MenuHeader(const VoiceFace& face, const QString& where, QWidget* parent) : QWidget(parent), face_(face), where_(where) {
            setObjectName(QStringLiteral("voiceMenuHeader"));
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
        VoiceFace face_;
        QString where_;
    };
}

VoiceViewController::VoiceViewController(VoiceController* voice, ChatPage* page, QTreeView* channelTree, QStandardItemModel* channels,
                                         UsersTreeModel* members, session::ClientSession* session, const ChannelSources* sources, QObject* parent)
    : QObject(parent), voice_(voice), page_(page), channelTree_(channelTree), channels_(channels), members_(members),
      session_(session), sources_(sources) {
    Q_ASSERT(voice_ && page_ && channelTree_ && channels_ && members_ && session_);
}

void VoiceViewController::connectSignals() {
    // The faces under each voice channel in the list.
    if (auto* delegate = dynamic_cast<ChannelItemDelegate*>(channelTree_->itemDelegate()))
        delegate->setCallFaces([this](const QModelIndex& channel) {
            QVector<VoiceFace> faces = facesOf(channel.data(PersistentIdRole).toString().toULongLong());
            for (VoiceFace& f : faces) f.picture = voicepaint::face(f, 20, 1.0);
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
        const quint64 open = session_->currentChannelId();
        if (page_ && open != 0 && session_->channelType(open) == model::ChannelType::Voice) {
            QSet<quint64> talking;
            for (const CallMember& m : voice_->members(open))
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
    connect(session_, &session::ClientSession::currentChannelChanged, this, [this] {
        refreshRooms();
        QMetaObject::invokeMethod(this, &VoiceViewController::refreshRooms, Qt::QueuedConnection);
    });
    connect(members_, &UsersTreeModel::membersChanged, this, [this] {
        refreshRooms();

        // Names and pictures change what is drawn, not how tall a row is.
        if (channelTree_) channelTree_->viewport()->update();
    });

    connect(voice_, &VoiceController::roomsChanged, this, [this](quint64 channelId) {
        if (channelId == session_->currentChannelId()) refreshRooms();
    });
    connect(voice_, &VoiceController::routeChanged, this, &VoiceViewController::refreshRooms);

    // The page's call panels serve a Plexus Hub's call channel too (17h-fix, HubCallUi): their clicks are not this
    // controller's while a hub channel is the page.
    const auto hubPage = [this] { return page_ && page_->isHubShown(); };
    VoiceRoomsPanel* rooms = page_->voiceRooms();
    connect(rooms, &VoiceRoomsPanel::roomActivated, this, [this, hubPage](quint64 roomId) {
        if (!hubPage()) voice_->moveTo(session_->currentChannelId(), roomId);
    });
    connect(rooms, &VoiceRoomsPanel::personMenuRequested, this, [this, hubPage](quint64 userId, const QPoint& at) {
        if (!hubPage()) showPersonMenu(userId, at);
    });
    connect(rooms, &VoiceRoomsPanel::roomMenuRequested, this, [this, hubPage](quint64 roomId, const QPoint& at) {
        if (!hubPage()) showRoomMenu(roomId, at);
    });
    connect(rooms, &VoiceRoomsPanel::roomSettingsRequested, this, [this, hubPage](quint64 roomId) { if (!hubPage()) editRoom(roomId); });
    connect(rooms, &VoiceRoomsPanel::addRoomRequested, this, [this, hubPage] { if (!hubPage()) editRoom(0); });
    connect(rooms, &VoiceRoomsPanel::stageSelfRequested, this, [this, hubPage](const QString& action) { if (!hubPage()) voice_->stageSelf(action); });
    connect(rooms, &VoiceRoomsPanel::watchRequested, this, [this, hubPage](quint64) { if (!hubPage()) voice_->watchScreen(voice_->roomSharer()); });
    connect(page_->roomShare(), &RoomSharePanel::backClicked, this, [this, hubPage] { if (!hubPage()) voice_->watchScreen(0); });
    connect(rooms, &VoiceRoomsPanel::personDropped, this, [this, hubPage](quint64 userId, quint64 roomId) {
        if (hubPage()) return;
        const quint64 me = quint64(session_->user().userId());
        voice_->moveTo(session_->currentChannelId(), roomId, userId == me ? 0 : userId);
    });
    if (rooms->parentWidget()) rooms->parentWidget()->installEventFilter(this);

    VoiceConnectedPanel* connected = page_->voiceConnected();
    connect(connected, &VoiceConnectedPanel::leaveRequested, voice_, &VoiceController::leave);
    connect(connected, &VoiceConnectedPanel::shareRequested, this, [this] {
        if (voice_->inHubCall()) return;  // A hub call's panel is HubCallUi's (17g-6c).
        if (voice_->showing(voice::VideoKind::Screen)) voice_->stopLive(voice::VideoKind::Screen);
        else openRoomShare();
    });
    connect(connected, &VoiceConnectedPanel::openRequested, this, [this] {
        if (voice_->channel() != 0) emit openChannelRequested(QString::number(voice_->channel()));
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

QVector<VoiceFace> VoiceViewController::facesOf(quint64 channelId) const {
    QVector<VoiceFace> out;
    const quint64 me = quint64(session_->user().userId());
    for (const CallMember& m : voice_->members(channelId)) {
        VoiceFace f;
        f.userId = m.userId;
        f.username = members_->usernameOf(m.userId);
        f.name = members_->shownNameOf(m.userId);
        if (f.name.isEmpty()) f.name = text("label.voiceSomeone");
        f.avatar = members_->avatarOf(m.userId);
        f.you = m.userId == me;
        f.speaking = voice_->speaking(m.userId);
        f.muted = m.muted;
        f.deafened = m.deafened;
        f.serverMuted = m.serverMuted;
        f.serverDeafened = m.serverDeafened;
        f.whispering = channelId == voice_->channel() && voice_->whisperingToMe(m.userId);
        f.live = m.live();
        f.onStage = m.onStage;
        f.handSinceMs = m.handSinceMs;
        out.append(f);
    }
    return out;
}

QString VoiceViewController::channelName(quint64 channelId) const {
    for (int cat = 0; cat < channels_->rowCount(); ++cat) {
        const QStandardItem* category = channels_->item(cat);
        for (int row = 0; category && row < category->rowCount(); ++row) {
            const QStandardItem* item = category->child(row);
            if (item && item->data(PersistentIdRole).toString().toULongLong() == channelId) return item->text();
        }
    }
    return {};
}

QString VoiceViewController::roomName(quint64 channelId, quint64 roomId) const {
    if (roomId == 0) return QCoreApplication::translate("VoiceRoomsPanel", "label.voiceLobby");
    const VoiceChannelSetup setup = voice_->setup(channelId);
    const VoiceRoomInfo* room = setup.room(roomId);
    return room ? room->name : QCoreApplication::translate("VoiceRoomsPanel", "label.voiceLobby");
}

bool VoiceViewController::mayEdit(quint64 channelId, const VoiceRoomInfo& room) const {
    return session_->canIn(channelId, model::ManageChannels)
        || (room.temporary && room.createdBy == quint64(session_->user().userId()));
}

void VoiceViewController::refreshRooms() {
    if (!page_) return;
    const quint64 open = session_->currentChannelId();
    if (open == 0 || session_->channelType(open) != model::ChannelType::Voice) return;
    voice_->requestRooms(open);

    const quint64 me = quint64(session_->user().userId());
    const bool inCall = voice_->channel() == open && voice_->phase() != VoiceController::Phase::Out;
    const bool joinable = !inCall && voice_->available() && sources_->can(ChannelAction::Join);
    const VoiceChannelSetup setup = voice_->setup(open);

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
    const QVector<CallMember> members = voice_->members(open);
    const QVector<VoiceFace> faces = facesOf(open);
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
    if (sources_->can(ChannelAction::MoveMembers))
        for (const CallMember& m : members) movable.insert(m.userId);

    const bool manages = sources_->can(ChannelAction::ManageChannel);
    const bool ownTemporary = std::any_of(setup.rooms.cbegin(), setup.rooms.cend(),
                                          [me](const VoiceRoomInfo& r) { return r.temporary && r.createdBy == me; });
    const bool roomLeft = setup.known && setup.rooms.size() < std::min(setup.maxRooms, 25);
    const bool canAdd = voice_->available() && roomLeft
        && (manages || (setup.tempRooms && !ownTemporary && sources_->can(ChannelAction::CreateRooms)));

    VoiceRoomsPanel* panel = page_->voiceRooms();
    // A screen shared in one's room: Watch it; sharing one's own, how many watch (boards VSShare, VSLive).
    const bool connected = inCall && voice_->phase() == VoiceController::Phase::In;
    const quint64 sharer = connected ? voice_->roomSharer() : 0;
    const auto mine = std::find_if(rooms.begin(), rooms.end(), [hereRoom](const VoiceRoomView& r) { return r.id == hereRoom; });
    if (connected && mine != rooms.end()) {
        if (sharer != 0 && voice_->watchingScreen() != sharer) {
            QString who;
            for (const VoiceFace& f : mine->people)
                if (f.userId == sharer) who = f.name;
            if (who.size() > 16) who = who.left(15) + QChar(0x2026);
            mine->watch = text("button.roomShareWatch").arg(who);
        } else if (voice_->showing(voice::VideoKind::Screen)) {
            mine->watching = text("label.roomShareWatching").arg(watchersOfMe());
        }
    }

    // While one watches, the picture takes the rooms' place (board VSWatch).
    const bool watching = connected && voice_->watchingScreen() != 0;
    page_->voiceRooms()->setVisible(!watching);
    page_->roomShare()->setVisible(watching);
    if (watching && mine != rooms.end()) {
        int watchers = 0;
        for (const CallMember& m : members)
            if (m.watching == voice_->watchingScreen()) ++watchers;
        const int people = int(mine->people.size());
        const QString count = mine->limit > 0 ? QStringLiteral("%1/%2").arg(people).arg(mine->limit) : QString::number(people);
        page_->roomShare()->setRoom(roomName(open, hereRoom), text("label.roomShareFacts").arg(count).arg(watchers), mine->people);
    }

    panel->setRooms(rooms, hereRoom, inCall, joinable, setup.bitrate, canAdd, movable);
    panel->setBroadcast(broadcaster, channelName(open));
    panel->setStagePlace(place, inLine, hands);
}

void VoiceViewController::editRoom(quint64 roomId) {
    const quint64 channel = session_->currentChannelId();
    const VoiceChannelSetup setup = voice_->setup(channel);
    if (channel == 0 || !page_) return;

    VoiceRoomDialog::Values values;
    VoiceRoomInfo room;
    bool temporary = false;
    bool offerTemporary = false;
    if (roomId == 0) {
        values.limit = setup.defaultLimit;
        const bool manages = sources_->can(ChannelAction::ManageChannel);
        temporary = !manages;

        // Managing the channel makes rooms permanent; a switch makes a temporary one, as the server allows it.
        const quint64 me = quint64(session_->user().userId());
        const bool ownTemporary = std::any_of(setup.rooms.cbegin(), setup.rooms.cend(),
                                              [me](const VoiceRoomInfo& r) { return r.temporary && r.createdBy == me; });
        offerTemporary = manages && setup.tempRooms && !ownTemporary
            && sources_->can(ChannelAction::CreateRooms) && sources_->can(ChannelAction::Join);
    } else {
        const VoiceRoomInfo* found = setup.room(roomId);
        if (!found || !mayEdit(channel, *found)) return;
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
    auto* dialog = new VoiceRoomDialog(session_, channelName(channel), values, roomId == 0, temporary, true, offerTemporary);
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
    const quint64 channel = session_->currentChannelId();
    const VoiceChannelSetup setup = voice_->setup(channel);
    const VoiceRoomInfo* room = setup.room(roomId);
    if (roomId != 0 && !room) return;

    using synapsys::ui::Menu;
    using synapsys::ui::menuIcon;
    Menu menu;
    const bool inCall = voice_->channel() == channel && voice_->phase() == VoiceController::Phase::In;
    const bool joinable = voice_->available() && sources_->can(ChannelAction::Join);

    if (inCall || joinable)
        menu.addAction(menuIcon(u"join"), inCall ? text("action.voiceMoveHere") : text("action.voiceJoinRoom"), this,
                       [this, channel, roomId] { voice_->moveTo(channel, roomId); });

    // A room whisper key reaches whichever room was picked for it here.
    if (room && inCall && sources_->can(ChannelAction::Whisper)) {
        for (const voice::settings::WhisperKey& k : voice::settings::whisperKeys()) {
            if (!k.room) continue;
            QAction* pick = menu.addAction(menuIcon(u"whisper"),
                                           text("action.voiceWhisperRoomKey").arg(k.key.toString(QKeySequence::NativeText)), this,
                                           [this, channel, roomId, id = k.id] { voice_->pickWhisperTarget(id, channel, roomId); });
            pick->setCheckable(true);
            pick->setChecked(voice::settings::whisperTarget(k.id, channel) == roomId);
        }
    }

    if (room && mayEdit(channel, *room)) {
        menu.addSeparator();
        menu.addAction(menuIcon(u"gear"), text("action.voiceRoomSettings"), this, [this, roomId] { editRoom(roomId); });
        QAction* remove = menu.addAction(text("action.voiceRoomDelete"), this, [this, channel, roomId] { voice_->deleteRoom(channel, roomId); });
        Menu::markDanger(remove, u"del");
    }

    if (!menu.actions().isEmpty()) menu.exec(globalPos);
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

    // A DM call's panel says whom it is with and for how long: DmCallController's; a hub call's is HubCallUi's.
    if (voice_->inHubCall()) return;
    const quint64 channel = voice_->channel();
    const bool voiceRoom = voice_->dmPeer() == 0 && session_->channelType(channel) == model::ChannelType::Voice;
    if (!voiceRoom) panel->setShare(false, false, false, QString());
    if (voice_->dmPeer() != 0) return;
    panel->setTitle(QString());

    const auto status = voice_->reconnecting() ? VoiceConnectedPanel::Status::Reconnecting
                      : voice_->phase() == VoiceController::Phase::In ? VoiceConnectedPanel::Status::Connected
                                                                      : VoiceConnectedPanel::Status::Connecting;
    panel->setCall(status, channelName(channel), voice_->roundTripMs());
    if (!voiceRoom) return;

    // Share screen beside Leave: one screen per room, from someone the room hears (boards VSShare, VSLive).
    const bool sharing = voice_->showing(voice::VideoKind::Screen);
    const quint64 me = quint64(session_->user().userId());
    quint64 here = 0;
    bool listening = false;
    for (const CallMember& m : voice_->members(channel))
        if (m.userId == me) {
            here = m.roomId;
            const VoiceChannelSetup setup = voice_->setup(channel);
            const VoiceRoomInfo* room = setup.room(m.roomId);
            listening = room && room->stage && !m.onStage;
        }
    const quint64 sharer = voice_->roomSharer();
    QString tip;
    if (sharer != 0) {
        QString who;
        for (const VoiceFace& f : facesOf(channel))
            if (f.userId == sharer) who = f.name;
        tip = text("tooltip.roomShareTaken").arg(who);
    } else if (listening) {
        tip = text("tooltip.roomShareStage");
    }
    const bool connected = voice_->phase() == VoiceController::Phase::In;
    panel->setShare(session_->canIn(channel, model::ShareScreen), sharing, connected && (sharing || tip.isEmpty()), tip);
    if (sharing) {
        panel->setTitle(text("label.roomShareSharingTitle"));
        panel->setCall(status, text("label.roomShareSharingWhere").arg(roomName(channel, here), QString::number(watchersOfMe())), -1);
    }
}

int VoiceViewController::watchersOfMe() const {
    const quint64 me = quint64(session_->user().userId());
    int n = 0;
    for (const CallMember& m : voice_->members(voice_->channel()))
        if (m.watching == me) ++n;
    return n;
}

void VoiceViewController::openRoomShare() {
    const quint64 channel = voice_->channel();
    if (!page_ || channel == 0 || voice_->phase() != VoiceController::Phase::In
        || session_->channelType(channel) != model::ChannelType::Voice)
        return;

    const quint64 me = quint64(session_->user().userId());
    quint64 here = 0;
    for (const CallMember& m : voice_->members(channel))
        if (m.userId == me) here = m.roomId;
    const QString room = roomName(channel, here);

    // The streaming picker, for a screen or a window only (board VSPicker); a pop-up with its own heading.
    const VoiceChannelSetup setup = voice_->setup(channel);
    auto* dialog = new GoLiveDialog(channelName(channel), setup.videoCap, 0, 1, GoLiveDialog::Tab::Screens, false, lastShareLevel_);
    dialog->forRoom(text("label.roomShareWhere").arg(room, channelName(channel)), text("label.roomShareNobody").arg(room));
    connect(dialog, &QDialog::finished, this, [this, dialog, channel](int result) {
        if (result != QDialog::Accepted || voice_->channel() != channel) return;
        lastShareLevel_ = dialog->level();
        voice_->goLive(channel, dialog->screenSource(), std::nullopt, dialog->level(), QString());
    });
    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, page_->window(), options);
}

void VoiceViewController::showPersonMenu(quint64 userId, const QPoint& globalPos) {
    const quint64 channel = session_->currentChannelId();
    VoiceFace face;
    for (const VoiceFace& f : facesOf(channel))
        if (f.userId == userId) face = f;
    if (face.userId == 0) return;

    using synapsys::ui::Menu;
    using synapsys::ui::menuIcon;
    Menu menu;

    quint64 theirRoom = 0;
    CallMember them;
    for (const CallMember& m : voice_->members(channel))
        if (m.userId == userId) {
            theirRoom = m.roomId;
            them = m;
        }
    const VoiceChannelSetup stageSetup = voice_->setup(channel);
    const VoiceRoomInfo* stageRoom = theirRoom != 0 ? stageSetup.room(theirRoom) : nullptr;
    const bool onStageRoom = stageRoom && stageRoom->stage;

    auto* header = new QWidgetAction(&menu);
    header->setDefaultWidget(new MenuHeader(face, text("label.voiceInRoom").arg(roomName(channel, theirRoom)), &menu));
    header->setEnabled(false);
    menu.addAction(header);

    // For this device alone: how loud they are, and Mute for me (board VCVoiceMenu).
    if (!face.you) {
        auto* box = new QWidget(&menu);
        box->setObjectName(QStringLiteral("voiceMenuVolume"));
        auto* column = new QVBoxLayout(box);
        column->setContentsMargins(10, 4, 10, 4);
        column->setSpacing(6);
        auto* row = new QHBoxLayout;
        auto* label = new QLabel(text("label.voiceVolumeForYou"), box);
        label->setObjectName(QStringLiteral("menuHeading"));
        auto* value = new QLabel(box);
        row->addWidget(label, 1);
        row->addWidget(value);
        column->addLayout(row);
        auto* slider = new QSlider(Qt::Horizontal, box);
        slider->setRange(0, int(voice::settings::kMaxPeerGain * 100));
        slider->setSingleStep(5);
        slider->setPageStep(25);
        slider->setValue(int(voice::settings::volumeFor(userId) * 100 + 0.5));
        slider->setAccessibleName(text("label.voiceVolumeForYou"));
        value->setText(QStringLiteral("%1 %").arg(slider->value()));
        connect(slider, &QSlider::valueChanged, this, [this, userId, value](int v) {
            value->setText(QStringLiteral("%1 %").arg(v));
            voice_->setVolume(userId, v / 100.0);
        });
        column->addWidget(slider);
        auto* volume = new QWidgetAction(&menu);
        volume->setDefaultWidget(box);
        menu.addAction(volume);

        QAction* mute = menu.addAction(menuIcon(u"mic-off"), text("action.voiceMuteForMe"));
        mute->setCheckable(true);
        mute->setChecked(voice::settings::mutedForMe(userId));
        connect(mute, &QAction::toggled, this, [this, userId](bool on) { voice_->setMutedForMe(userId, on); });

        // The first person whisper key now reaches them, in this channel.
        const bool inCall = voice_->channel() == channel && voice_->phase() == VoiceController::Phase::In;
        if (inCall && sources_->can(ChannelAction::Whisper)) {
            for (const voice::settings::WhisperKey& k : voice::settings::whisperKeys()) {
                if (k.room) continue;
                QAction* whisper = menu.addAction(menuIcon(u"whisper"), text("action.voiceWhisperTo").arg(face.name), this,
                                                  [this, channel, userId, id = k.id] { voice_->pickWhisperTarget(id, channel, userId); });
                whisper->setShortcut(k.key);
                whisper->setShortcutVisibleInContextMenu(true);
                whisper->setToolTip(text("label.voiceHoldKey").arg(k.key.toString(QKeySequence::NativeText)));
                break;
            }
        }
    }

    // Oneself in a stage room: a hand up or down, off the stage, or onto it as a moderator.
    const bool mayMute = sources_->can(ChannelAction::MuteMembers);
    if (face.you && onStageRoom) {
        Menu::addHeading(menu, text("label.stageMenu"));
        if (them.onStage) {
            menu.addAction(menuIcon(u"chevron-down"), text("action.stageLeave"), this, [this] { voice_->stageSelf(QStringLiteral("leave")); });
        } else {
            if (them.handSinceMs > 0)
                menu.addAction(menuIcon(u"hand"), text("action.stageLowerHand"), this, [this] { voice_->stageSelf(QStringLiteral("lower")); });
            else if (stageRoom->hands)
                menu.addAction(menuIcon(u"hand"), text("action.stageRaiseHand"), this, [this] { voice_->stageSelf(QStringLiteral("raise")); });
            if (mayMute)
                menu.addAction(menuIcon(u"mic"), text("action.stageTake"), this,
                               [this, channel, userId] { voice_->moderate(channel, userId, QStringLiteral("stage_up")); });
        }
    }

    // A stage's moderators, Mute members: bring someone up, send them down, lower a hand. The server checks rank and seats.
    if (!face.you && mayMute && onStageRoom) {
        Menu::addHeading(menu, text("label.stageMenu"));
        if (them.onStage) {
            menu.addAction(menuIcon(u"chevron-down"), text("action.stageDown"), this,
                           [this, channel, userId] { voice_->moderate(channel, userId, QStringLiteral("stage_down")); });
        } else {
            menu.addAction(menuIcon(u"hand"), text("action.stageUp"), this,
                           [this, channel, userId] { voice_->moderate(channel, userId, QStringLiteral("stage_up")); });
            if (them.handSinceMs > 0)
                menu.addAction(menuIcon(u"hand"), text("action.stageLowerTheirHand"), this,
                               [this, channel, userId] { voice_->moderate(channel, userId, QStringLiteral("lower_hand")); });
        }
    }

    // What a moderator may do, each with its own permission; the server checks rank.
    const bool mayDeafen = sources_->can(ChannelAction::DeafenMembers);
    const bool mayMove = sources_->can(ChannelAction::MoveMembers);
    if (!face.you && (mayMute || mayDeafen || mayMove)) {
        Menu::addHeading(menu, text("label.voiceModeration"));
        if (mayMute)
            menu.addAction(menuIcon(u"mic-off"), face.serverMuted ? text("action.voiceUnmuteForEveryone") : text("action.voiceMuteForEveryone"),
                           this, [this, channel, userId, on = face.serverMuted] { voice_->moderate(channel, userId, on ? QStringLiteral("unmute") : QStringLiteral("mute")); });
        if (mayDeafen)
            menu.addAction(menuIcon(u"headphones-off"), face.serverDeafened ? text("action.voiceUndeafenForEveryone") : text("action.voiceDeafenForEveryone"),
                           this, [this, channel, userId, on = face.serverDeafened] { voice_->moderate(channel, userId, on ? QStringLiteral("undeafen") : QStringLiteral("deafen")); });
        if (mayMute && them.screen && session_->channelType(channel) == model::ChannelType::Voice) {
            QAction* stop = menu.addAction(Menu::fitted(menu, synapsys::ui::literalMnemonic(text("action.roomShareStopTheirs").arg(face.name))),
                                           this, [this, channel, userId] { voice_->moderate(channel, userId, QStringLiteral("stopstream")); });
            stop->setIcon(menuIcon(u"screen-stop"));
        }
        if (mayMove && session_->channelType(channel) == model::ChannelType::Voice) {
            // Move to: a moderator's move ignores a full room, never the room's roles.
            Menu* moveTo = new Menu(&menu);
            moveTo->setTitle(text("action.voiceMoveTo"));
            moveTo->setIcon(menuIcon(u"move"));
            const VoiceChannelSetup setup = voice_->setup(channel);
            QVector<QPair<quint64, QString>> places{ { 0, roomName(channel, 0) } };
            for (const VoiceRoomInfo& r : setup.rooms) places.append({ r.id, r.name });
            for (const auto& [roomId, name] : places) {
                if (roomId == theirRoom) continue;
                moveTo->addAction(menuIcon(u"channel-types/voice"), name, this,
                                  [this, channel, userId, roomId = roomId] { voice_->moveTo(channel, roomId, userId); });
            }
            if (!moveTo->actions().isEmpty()) menu.addMenu(moveTo);
        }
        if (mayMove) {
            QAction* out = menu.addAction(text("action.voiceDisconnect"), this,
                                          [this, channel, userId] { voice_->moderate(channel, userId, QStringLiteral("disconnect")); });
            Menu::markDanger(out, u"hangup");
        }
    }

    menu.addSeparator();
    menu.addAction(menuIcon(u"user"), text("action.voiceProfile"), this,
                   [this, userId, globalPos] { emit profileRequested(userId, QRect(globalPos, QSize(1, 1))); });
    if (!face.you && !face.username.isEmpty())
        menu.addAction(menuIcon(u"dm"), text("action.voiceMessage"), this,
                       [this, userId, username = face.username] { emit messageRequested(QString::number(userId), username); });

    menu.exec(globalPos);
}

}
