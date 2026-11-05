#include "AnnouncementController.h"

#include "src/network/NotifySettings.h"

#include "src/controllers/ChannelController.h"
#include "src/controllers/ComposerAttachments.h"
#include "src/controllers/ComposerController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/ThreadController.h"
#include "src/controllers/UiController.h"
#include "src/model/ChannelType.h"
#include "src/model/Post.h"
#include "src/model/Role.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/Announcements/PostDialog.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/ChannelViews/SidePanel.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/CardText.h"
#include "src/utils/ExpressionCatalog.h"
#include "src/utils/MessageMarkup.h"
#include "src/utils/NCCrypt.h"
#include "ui_chatPage.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSet>
#include <QTimer>
#include <QVBoxLayout>

namespace synapsys::controller {

namespace MessageMarkup = synapsys::utils::MessageMarkup;
namespace posts = synapsys::model::posts;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("AnnouncementController", key); }

    /** @brief Whose the channel bar's action button is, while it is this controller's. */
    const char* kOwner = "announcements";

    /** @brief The longest content the server takes, in UTF-16 units. */
    constexpr int kMaxSealedContent = 8192;

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }
}

AnnouncementController::AnnouncementController(ChatPage* page, UiController* uiController, MessageController* messageController,
                                               network::SocketManager* socketManager, session::ClientSession* session,
                                               ChannelController* channelController, ThreadController* threadController,
                                               ComposerController* composer, network::AttachmentTransfer* transfer,
                                               ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), messageController_(messageController),
      socketManager_(socketManager), session_(session), channelController_(channelController),
      threadController_(threadController), composer_(composer), prompts_(prompts) {
    Q_ASSERT(page_ && uiController_ && messageController_ && socketManager_ && session_ && channelController_
             && threadController_ && composer_ && transfer && prompts_);

    panel_ = new SidePanel(page_);
    page_->addSidePanel(panel_);

    // No tray: the cover is shown in the post's dialog, and sent the moment it is up.
    cover_ = new ComposerAttachments(nullptr, transfer, prompts_, this);
}

bool AnnouncementController::announcementsOpen() const {
    return session_->currentDmPeerId().isEmpty() && session_->currentChannelId() != 0
        && session_->threadParent(session_->currentChannelId()) == 0
        && session_->channelType(session_->currentChannelId()) == model::ChannelType::Announcements;
}

void AnnouncementController::connectSignals() {
    auto later = [this] { QMetaObject::invokeMethod(this, &AnnouncementController::placeChanged, Qt::QueuedConnection); };
    connect(session_, &session::ClientSession::currentChannelChanged, this, later);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(session_, &session::ClientSession::permissionsChanged, this, later);
    // Every login, a reconnect too, asks afresh: nothing said while away arrived.
    connect(messageController_, &MessageController::loginSuccessful, this, [this] { archiveFor_ = 0; });
    connect(session_, &session::ClientSession::cleared, this, [this] {
        pending_ = false;
        cover_->clear();
        if (page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
    });

    connect(page_->channelBar()->actionButton(), &QPushButton::clicked, this, [this] {
        if (page_->channelBar()->actionButton()->property("owner").toString() == QLatin1String(kOwner)) newPost();
    });

    connect(uiController_, &UiController::postEditRequested, this, &AnnouncementController::editPost);
    connect(messageController_, &MessageController::postArchiveReceived, this,
            [this](const QString& channelId, const QJsonArray& months, const QJsonArray& posters) {
        if (announcementsOpen() && channelId == QString::number(session_->currentChannelId())) fillPanel(months, posters);
    });

    // The archive counts posts as they come and go, once the burst is over.
    archiveRefresh_ = new QTimer(this);
    archiveRefresh_->setSingleShot(true);
    archiveRefresh_->setInterval(600);
    connect(archiveRefresh_, &QTimer::timeout, this, &AnnouncementController::requestArchive);

    UiMessageModel* model = uiController_->getMessageModel();
    auto postsIn = [model](int first, int last) {
        for (int r = first; r <= last; ++r)
            if (model->index(r).data(UiMessageModel::PostTitleRole).isValid()) return true;
        return false;
    };

    connect(model, &QAbstractItemModel::rowsInserted, this, [this, model, postsIn](const QModelIndex&, int first, int last) {
        // One message at the foot is a new one; a page of history changes nothing the archive counts.
        if (announcementsOpen() && first == last && last == model->rowCount() - 1 && postsIn(first, last)) archiveRefresh_->start();
    });
    connect(model, &QAbstractItemModel::rowsAboutToBeRemoved, this, [this, postsIn](const QModelIndex&, int first, int last) {
        if (announcementsOpen() && last - first < 50 && postsIn(first, last)) archiveRefresh_->start();
    });

    // A post's comments: its thread, started on the first.
    auto* delegate = static_cast<UiMessageDelegate*>(page_->form()->listMessages->itemDelegate());
    connect(delegate, &UiMessageDelegate::postCommentClicked, threadController_, &ThreadController::commentOn);

    connect(cover_, &ComposerAttachments::allUploaded, this, [this] {
        if (!pending_) return;

        pending_ = false;
        send(pendingChannel_, pendingTitle_, pendingBody_, pendingLayout_);
    });
    connect(cover_, &ComposerAttachments::uploadFailed, this, [this](const QString& error) {
        pending_ = false;
        cover_->clear();
        prompts_->warn(text("messageBox.postFailed.title"), error);
    });
}

void AnnouncementController::placeChanged() {
    QPushButton* action = page_->channelBar()->actionButton();
    const bool mine = action->property("owner").toString() == QLatin1String(kOwner);

    if (!announcementsOpen()) {
        archiveFor_ = 0;
        if (mine) {
            action->hide();
            action->setProperty("owner", QVariant());
        }
        if (page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
        return;
    }

    action->setProperty("owner", QString::fromLatin1(kOwner));
    action->setText(text("button.newPost"));
    action->setVisible(session_->canIn(session_->currentChannelId(), model::CreateAnnouncements));
    page_->setSidePanel(panel_);

    // Asked once per opening; new posts ask again on their own.
    if (archiveFor_ == session_->currentChannelId()) return;
    archiveFor_ = session_->currentChannelId();

    // Filled once the server says who may post and when the posts were.
    panel_->clear();
    archiveRefresh_->stop();
    requestArchive();
}

void AnnouncementController::requestArchive() {
    if (!announcementsOpen() || !socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(MAGIC_POST_ARCHIVE, QJsonDocument(QJsonObject{
        {"channelId", QString::number(session_->currentChannelId())} }).toJson(QJsonDocument::Compact));
}

void AnnouncementController::fillPanel(const QJsonArray& months, const QJsonArray& posters) {
    const quint64 channel = session_->currentChannelId();
    panel_->clear();
    panel_->setTitle(text("label.panelAnnouncementsTitle"));

    // Who may post, as the server reckons it: only those who manage permissions see the overwrites that decide it.
    // Who posts and how this device tells of it; the months there are posts in, a tab of their own.
    const int aboutTab = panel_->addTab(text("tab.announcementsAbout"));
    const int archiveTab = panel_->addTab(text("tab.announcementsArchive"));
    QVBoxLayout* section = panel_->addSection(text("label.whoCanPost"), aboutTab);
    QSet<quint64> ids;
    for (const QJsonValue& id : posters) ids.insert(id.toString().toULongLong());

    QStringList allowed;
    for (const model::RoleDef& role : session_->roles())
        if (ids.contains(role.id) && role.id != model::kEveryoneRoleId) allowed << role.name;

    if (ids.contains(model::kEveryoneRoleId)) {
        section->addWidget(plainLabel(text("label.everyoneCanPost"), "sidePanelText", panel_));
    } else {
        section->addWidget(allowed.isEmpty() ? plainLabel(text("label.nobodyCanPost"), "sidePanelMuted", panel_)
                                             : plainLabel(allowed.join(QStringLiteral(", ")), "sidePanelText", panel_));
        section->addWidget(plainLabel(text("label.othersReadAndComment"), "sidePanelMuted", panel_));
    }

    // How this device tells of new posts here.
    QVBoxLayout* notify = panel_->addSection(text("label.postNotifications"), aboutTab);
    // The channel's own level, as its Notifications dialog sets it; the same as the category's leaves it following.
    using Settings = network::NotifySettings;
    const QString id = QString::number(channel);
    const QString category = QString::number(session_->categoryOfChannel(channel));
    auto* choice = new QComboBox(panel_);
    choice->addItem(text("label.notifyAll"), static_cast<int>(Settings::Level::All));
    choice->addItem(text("label.notifyMentions"), static_cast<int>(Settings::Level::Mentions));
    choice->addItem(text("label.notifyOff"), static_cast<int>(Settings::Level::Nothing));
    choice->setCurrentIndex(choice->findData(static_cast<int>(Settings::instance().levelFor(id, category, true))));
    choice->setEnabled(Settings::instance().isOpen());
    connect(choice, &QComboBox::currentIndexChanged, panel_, [choice, id, category] {
        auto& settings = Settings::instance();
        Settings::Place place = settings.place(Settings::Kind::Channel, id);
        const auto picked = static_cast<Settings::Level>(choice->currentData().toInt());
        place.level = settings.levelFor(QString(), category, true) == picked ? Settings::Level::Follow : picked;
        settings.setPlace(Settings::Kind::Channel, id, place);
    });

    notify->addWidget(choice);
    notify->addWidget(plainLabel(text("label.notifyHint"), "sidePanelMuted", panel_));

    // The months there are posts in, the newest first; each opens at its first post.
    QVBoxLayout* archive = panel_->addSection(QString(), archiveTab);
    if (months.isEmpty()) archive->addWidget(plainLabel(text("label.noPostsYet"), "sidePanelMuted", panel_));

    // A button per month, so no more than fifty years of them, and each month once.
    static constexpr int kMaxArchiveMonths = 600;
    QSet<QDate> shown;
    for (const QJsonValue& v : months) {
        if (shown.size() >= kMaxArchiveMonths) break;
        const QJsonObject m = v.toObject();
        const QDate first = QDate::fromString(m["month"].toString() + QStringLiteral("-01"), Qt::ISODate);
        if (!first.isValid() || shown.contains(first)) continue;
        shown.insert(first);

        auto* button = new QPushButton(text("label.archiveMonth")
                                           .arg(QLocale().standaloneMonthName(first.month()) + QLatin1Char(' ') + QString::number(first.year()),
                                                QString::number(std::max(0, m["count"].toInt()))), panel_);
        button->setObjectName(QStringLiteral("sidePanelLink"));
        button->setProperty("class", QStringLiteral("link"));
        button->setCursor(Qt::PointingHandCursor);

        const QString firstId = m["firstId"].toString();
        connect(button, &QPushButton::clicked, channelController_, [this, firstId] { channelController_->jumpToMessage(firstId); });
        archive->addWidget(button, 0, Qt::AlignLeft);
    }
}

void AnnouncementController::newPost() {
    if (!announcementsOpen() || !session_->canIn(session_->currentChannelId(), model::CreateAnnouncements) || pending_) return;

    const QString channel = QString::number(session_->currentChannelId());
    auto* dialog = new PostDialog(QString(), QString(), false, false);
    connect(dialog, &QDialog::accepted, this, [this, dialog, channel] {
        if (!dialog->coverPath().isEmpty()) {
            // Once the picture is up, the post goes, naming it.
            pending_ = true;
            pendingChannel_ = channel;
            pendingTitle_ = dialog->title();
            pendingBody_ = dialog->body();
            pendingLayout_ = dialog->layout();
            cover_->clear();
            cover_->addFiles({ dialog->coverPath() }, QString());
            if (cover_->isEmpty()) pending_ = false;   // not taken: it said why
            return;
        }

        send(channel, dialog->title(), dialog->body(), dialog->layout());
    });

    synapsys::ui::Overlay::open(dialog, page_->window());
}

void AnnouncementController::send(const QString& channelId, const QString& title, const QString& body,
                                  posts::Layout layout) {
    if (!socketManager_->isConnected() || !messageController_->hasChannelKey(channelId)) return;

    const QString encoded = composer_->encodeOutgoing(body);
    const QString markup = MessageMarkup::withAttachments(cover_->attachments(), encoded);
    const QString plain = QString::fromUtf8(QJsonDocument(posts::PostText{ title, markup, layout }.toJson()).toJson(QJsonDocument::Compact));
    const QString sealed = QString::fromStdString(NCCrypt(messageController_->getChannelKey(channelId)).msgEncrypt(plain.toStdString()));

    if (sealed.size() > kMaxSealedContent) {
        cover_->clear();
        prompts_->warn(text("messageBox.postFailed.title"), QCoreApplication::translate("MessageController", "messageBox.messageTooLong.error"));
        return;
    }

    QJsonObject request{ {"content", sealed}, {"channelId", channelId}, {"kind", posts::kPost} };

    QJsonArray roles;
    for (quint64 id : MessageMarkup::mentionedRoles(MessageMarkup::body(encoded))) roles.append(QString::number(id));
    if (!roles.isEmpty()) request["mentionRoles"] = roles;

    const QStringList ids = cover_->attachmentIds();
    if (!ids.isEmpty()) request["attachments"] = QJsonArray::fromStringList(ids);

    socketManager_->sendSecureRequest(MAGIC_CHAT_SEND, QJsonDocument(request).toJson(QJsonDocument::Compact));
    cover_->commitSent(false, true);
}

void AnnouncementController::editPost(const QModelIndex& index) {
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());
    if (!model || !index.data(UiMessageModel::PostTitleRole).isValid()) return;
    const int row = model->rowForMessageId(index.data(UiMessageModel::MessageIdRole).toString());
    if (row < 0) return;
    const model::Message message = model->messages().at(row);

    // An announcement; a forum post is changed in its own dialog.
    if (message.kind() != posts::kPost || message.userId() != static_cast<quint64>(session_->user().userId())) return;

    const posts::PostText words = synapsys::utils::cards::postOf(message);
    const auto pictures = MessageMarkup::attachments(words.body);

    UiMessageModel* names = uiController_->getMessageModel();
    // As it would have been typed: names for the tokens.
    const QString typed = MessageMarkup::decodeMentions(synapsys::utils::ExpressionCatalog::withNames(MessageMarkup::body(words.body)),
        [names](quint64 id) { return names->usernameForUserId(id); },
        [names](quint64 id) { return names->nameForChannelId(id); },
        [names](quint64 id) { return names->nameForRoleId(id); });

    auto* dialog = new PostDialog(words.title, typed, !pictures.isEmpty(), true, words.layout);
    const QString messageId = message.id(), channelId = message.channelId();

    connect(dialog, &QDialog::accepted, this, [this, dialog, messageId, channelId, pictures] {
        if (!socketManager_->isConnected() || !messageController_->hasChannelKey(channelId)) return;

        // The cover it had stays, unless it was taken off.
        const QString markup = MessageMarkup::withAttachments(dialog->coverRemoved() ? QVector<MessageMarkup::Attachment>{} : pictures,
                                                              composer_->encodeOutgoing(dialog->body()));
        const QString plain = QString::fromUtf8(QJsonDocument(posts::PostText{ dialog->title(), markup, dialog->layout() }
                                                                  .toJson()).toJson(QJsonDocument::Compact));
        const QString sealed = QString::fromStdString(NCCrypt(messageController_->getChannelKey(channelId)).msgEncrypt(plain.toStdString()));

        if (sealed.size() > kMaxSealedContent) {
            prompts_->warn(text("messageBox.postFailed.title"), QCoreApplication::translate("MessageController", "messageBox.messageTooLong.error"));
            return;
        }

        socketManager_->sendSecureRequest(MAGIC_MSG_EDIT, QJsonDocument(QJsonObject{
            {"messageId", messageId}, {"channelId", channelId}, {"content", sealed} }).toJson(QJsonDocument::Compact));
    });

    synapsys::ui::Overlay::open(dialog, page_->window());
}

}
