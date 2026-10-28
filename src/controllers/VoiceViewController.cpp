#include "VoiceViewController.h"

#include "VoiceController.h"

#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/Menu.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/ui/components/elements/Sidebar/SelfPanel.h"
#include "src/ui/components/elements/Voice/VoiceConnectedPanel.h"
#include "src/ui/components/elements/Voice/VoicePainting.h"
#include "src/ui/components/elements/Voice/VoiceRoomsPanel.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/voice/VoiceSettings.h"

#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QSlider>
#include <QStandardItemModel>
#include <QTreeView>
#include <QVBoxLayout>
#include <QWidgetAction>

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
            name.setPixelSize(synapsys::theme::DisplayPrefs::textPx(14));
            name.setWeight(QFont::DemiBold);
            QFont line = font();
            line.setPixelSize(synapsys::theme::DisplayPrefs::textPx(12));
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
                                         UsersTreeModel* members, session::ClientSession* session, QObject* parent)
    : QObject(parent), voice_(voice), page_(page), channelTree_(channelTree), channels_(channels), members_(members),
      session_(session) {
    Q_ASSERT(voice_ && page_ && channelTree_ && channels_ && members_ && session_);
}

void VoiceViewController::connectSignals() {
    // The faces under each voice channel in the list.
    if (auto* delegate = dynamic_cast<ChannelItemDelegate*>(channelTree_->itemDelegate()))
        delegate->setCallFaces([this](quint64 channelId) {
            QVector<VoiceFace> faces = facesOf(channelId);
            for (VoiceFace& f : faces) f.picture = voicepaint::face(f, 20, 1.0);
            return faces;
        });

    connect(voice_, &VoiceController::callsChanged, this, [this] {
        refreshRooms();
        refreshList();
    });
    connect(voice_, &VoiceController::speakingChanged, this, [this] {
        refreshRooms();
        if (channelTree_) channelTree_->viewport()->update();
    });
    connect(voice_, &VoiceController::stateChanged, this, [this] {
        refreshRooms();
        refreshSelf();
    });
    connect(session_, &session::ClientSession::currentChannelChanged, this, &VoiceViewController::refreshRooms);
    connect(members_, &UsersTreeModel::membersChanged, this, [this] {
        refreshRooms();
        refreshList();
    });

    VoiceRoomsPanel* rooms = page_->voiceRooms();
    connect(rooms, &VoiceRoomsPanel::joinRequested, this, [this] { voice_->join(session_->currentChannelId()); });
    connect(rooms, &VoiceRoomsPanel::personMenuRequested, this, &VoiceViewController::showPersonMenu);
    if (rooms->parentWidget()) rooms->parentWidget()->installEventFilter(this);

    VoiceConnectedPanel* connected = page_->voiceConnected();
    connect(connected, &VoiceConnectedPanel::leaveRequested, voice_, &VoiceController::leave);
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

void VoiceViewController::refreshRooms() {
    if (!page_) return;
    const quint64 open = session_->currentChannelId();
    if (open == 0 || session_->channelType(open) != model::ChannelType::Voice) return;

    const bool here = voice_->channel() == open && voice_->phase() != VoiceController::Phase::Out;
    const bool joinable = !here && voice_->available() && session_->canIn(open, model::Connect);
    page_->voiceRooms()->setCall(facesOf(open), here, joinable, 96);
}

void VoiceViewController::refreshList() {
    if (!channelTree_) return;
    // Taller or shorter rows: laid out again, not only painted.
    channelTree_->doItemsLayout();
    channelTree_->viewport()->update();
}

void VoiceViewController::refreshSelf() {
    if (!page_) return;
    const bool inCall = voice_->phase() != VoiceController::Phase::Out;
    page_->selfPanel()->setVoiceControls(inCall, voice_->muted(), voice_->deafened());

    VoiceConnectedPanel* panel = page_->voiceConnected();
    panel->setVisible(inCall);
    if (!inCall) return;

    const auto status = voice_->reconnecting() ? VoiceConnectedPanel::Status::Reconnecting
                      : voice_->phase() == VoiceController::Phase::In ? VoiceConnectedPanel::Status::Connected
                                                                      : VoiceConnectedPanel::Status::Connecting;
    panel->setCall(status, channelName(voice_->channel()), voice_->roundTripMs());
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

    auto* header = new QWidgetAction(&menu);
    header->setDefaultWidget(new MenuHeader(face, text("label.voiceInRoom").arg(QCoreApplication::translate("VoiceRoomsPanel", "label.voiceLobby")), &menu));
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
    }

    // What a moderator may do, each with its own permission; the server checks rank.
    const bool mayMute = session_->canIn(channel, model::MuteMembers);
    const bool mayDeafen = session_->canIn(channel, model::DeafenMembers);
    const bool mayMove = session_->canIn(channel, model::MoveMembers);
    if (!face.you && (mayMute || mayDeafen || mayMove)) {
        Menu::addHeading(menu, text("label.voiceModeration"));
        if (mayMute)
            menu.addAction(menuIcon(u"mic-off"), face.serverMuted ? text("action.voiceUnmuteForEveryone") : text("action.voiceMuteForEveryone"),
                           this, [this, channel, userId, on = face.serverMuted] { voice_->moderate(channel, userId, on ? QStringLiteral("unmute") : QStringLiteral("mute")); });
        if (mayDeafen)
            menu.addAction(menuIcon(u"headphones-off"), face.serverDeafened ? text("action.voiceUndeafenForEveryone") : text("action.voiceDeafenForEveryone"),
                           this, [this, channel, userId, on = face.serverDeafened] { voice_->moderate(channel, userId, on ? QStringLiteral("undeafen") : QStringLiteral("deafen")); });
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
