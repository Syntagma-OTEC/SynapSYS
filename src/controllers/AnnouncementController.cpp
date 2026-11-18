#include "AnnouncementController.h"

#include "src/network/BlockedUsers.h"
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
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/Announcements/PostAcksDialog.h"
#include "src/ui/components/elements/Announcements/PostDialog.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/ChannelViews/SidePanel.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/CardText.h"
#include "src/utils/ExpressionCatalog.h"
#include "src/utils/MessageMarkup.h"
#include "src/shared/NCCrypt.h"
#include "ui_chatPage.h"

#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QTimeZone>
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
        out_.reset();
        scheduled_ = QJsonArray();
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
    connect(messageController_, &MessageController::postScheduleFrame, this, &AnnouncementController::handleScheduleFrame);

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

    // Posts that ask: their counts asked for as they come, each once per opening, and again a moment after one changes.
    connect(model, &QAbstractItemModel::rowsInserted, this, [this](const QModelIndex&, int first, int last) { askAcksIn(first, last); });
    connect(model, &QAbstractItemModel::modelReset, this, [this, model] {
        acksAsked_.clear();
        askAcksIn(0, model->rowCount() - 1);
    });
    acksRefresh_ = new QTimer(this);
    acksRefresh_->setSingleShot(true);
    acksRefresh_->setInterval(1500);
    connect(acksRefresh_, &QTimer::timeout, this, [this] {
        const QSet<QString> again = std::exchange(acksAgain_, {});
        for (const QString& id : again)
            socketManager_->sendSecureRequest(MAGIC_POST_ACKS, QJsonDocument(QJsonObject{ {"messageId", id} }).toJson(QJsonDocument::Compact));
    });
    connect(delegate, &UiMessageDelegate::postAckClicked, this, [this](const QModelIndex& index) {
        socketManager_->sendSecureRequest(MAGIC_POST_ACK, QJsonDocument(QJsonObject{
            {"messageId", index.data(UiMessageModel::MessageIdRole).toString()} }).toJson(QJsonDocument::Compact));
    });
    connect(delegate, &UiMessageDelegate::postSeeWhoClicked, this, &AnnouncementController::showMissing);
    connect(delegate, &UiMessageDelegate::postRemindClicked, this, [this](const QModelIndex& index) {
        remind(index.data(UiMessageModel::MessageIdRole).toString(), index.data(UiMessageModel::PostTitleRole).toString());
    });

    // A copy's cover up: that copy goes, then the next channel's.
    connect(cover_, &ComposerAttachments::allUploaded, this, [this] {
        if (!pending_ || !out_) return;

        pending_ = false;
        buildCopy(out_->channels.value(out_->next));
        ++out_->next;
        sendNext();
    });
    connect(cover_, &ComposerAttachments::uploadFailed, this, [this](const QString& error) {
        pending_ = false;
        out_.reset();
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

    // Filled once the server says who may post and when the posts were; what waits to go out, for those it is for.
    panel_->clear();
    scheduled_ = QJsonArray();
    archiveRefresh_->stop();
    requestArchive();
    requestScheduled();
}

void AnnouncementController::requestArchive() {
    if (!announcementsOpen() || !socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(MAGIC_POST_ARCHIVE, QJsonDocument(QJsonObject{
        {"channelId", QString::number(session_->currentChannelId())} }).toJson(QJsonDocument::Compact));
}

void AnnouncementController::fillPanel(const QJsonArray& months, const QJsonArray& posters) {
    const quint64 channel = session_->currentChannelId();
    months_ = months;
    posters_ = posters;
    panel_->clear();
    panel_->setTitle(text("label.panelAnnouncementsTitle"));

    // Who may post, as the server reckons it: only those who manage permissions see the overwrites that decide it.
    // Who posts and how this device tells of it; the months there are posts in, a tab of their own.
    const int aboutTab = panel_->addTab(text("tab.announcementsAbout"));
    const int archiveTab = panel_->addTab(text("tab.announcementsArchive"));
    const bool posts = session_->canIn(channel, model::CreateAnnouncements);
    const bool manages = session_->canIn(channel, model::ManageAnnouncements);
    const int scheduledTab = posts || manages
        ? panel_->addTab(scheduled_.isEmpty() ? text("tab.announcementsScheduled")
                                              : text("tab.announcementsScheduledCount").arg(scheduled_.size()), QStringLiteral("scheduled"))
        : -1;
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

    // What waits to go out here, soonest first: its title and time, where else it goes, and what may be done with it.
    if (scheduledTab < 0) return;
    QVBoxLayout* waiting = panel_->addSection(QString(), scheduledTab);
    if (scheduled_.isEmpty()) waiting->addWidget(plainLabel(text("label.nothingScheduled"), "sidePanelMuted", panel_));
    const quint64 me = static_cast<quint64>(session_->user().userId());
    UiMessageModel* names = uiController_->getMessageModel();
    for (const QJsonValue& v : std::as_const(scheduled_)) {
        const posts::ScheduledPost post = posts::ScheduledPost::fromJson(v.toObject());
        QString title = text("label.postUnreadable");
        try {
            const std::string plain = NCCrypt(messageController_->getChannelKey(QString::number(channel))).msgDecrypt(post.content.toStdString());
            title = posts::PostText::fromJson(QJsonDocument::fromJson(QByteArray::fromStdString(plain)).object()).title.simplified();
        } catch (const std::exception&) {}

        auto* row = new QWidget(panel_);
        row->setObjectName(QStringLiteral("scheduledPost"));
        auto* column = new QVBoxLayout(row);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(2);
        column->addWidget(plainLabel(title, "sidePanelText", row));
        const QDateTime when = QDateTime::fromMSecsSinceEpoch(post.publishAtMs).toLocalTime();
        QString detail = QLocale().toString(when, QLocale::ShortFormat);
        QStringList elsewhere;
        for (const QJsonValue& c : v.toObject()["channels"].toArray())
            if (c.toString().toULongLong() != channel) elsewhere << QStringLiteral("#") + names->nameForChannelId(c.toString().toULongLong());
        if (!elsewhere.isEmpty()) detail += QStringLiteral(" · ") + text("label.alsoIn").arg(elsewhere.join(QStringLiteral(", ")));
        if (post.authorId != me) detail += QStringLiteral(" · ") + names->nameForUserId(post.authorId);
        column->addWidget(plainLabel(detail, "sidePanelMuted", row));

        auto* actions = new QHBoxLayout;
        actions->setSpacing(12);
        const QString group = QString::number(post.groupId);
        if (post.authorId == me) {
            auto* edit = new QPushButton(text("button.editScheduled"), row);
            edit->setProperty("class", QStringLiteral("link"));
            edit->setCursor(Qt::PointingHandCursor);
            connect(edit, &QPushButton::clicked, this, [this, group] { editScheduled(group); });
            actions->addWidget(edit);
        }
        if (post.authorId == me || manages) {
            auto* cancel = new QPushButton(text("button.cancelScheduled"), row);
            cancel->setProperty("class", QStringLiteral("link"));
            cancel->setCursor(Qt::PointingHandCursor);
            connect(cancel, &QPushButton::clicked, this, [this, group, title] {
                synapsys::ui::askToConfirm(page_->window(), text("label.cancelScheduledTitle"), text("label.cancelScheduledBody").arg(title),
                                           [this, group] {
                    socketManager_->sendSecureRequest(MAGIC_POST_SCHEDULE_CANCEL,
                        QJsonDocument(QJsonObject{ {"groupId", group} }).toJson(QJsonDocument::Compact));
                });
            });
            actions->addWidget(cancel);
        }
        actions->addStretch(1);
        column->addLayout(actions);
        waiting->addWidget(row);
    }
}

void AnnouncementController::newPost() {
    if (!announcementsOpen() || !session_->canIn(session_->currentChannelId(), model::CreateAnnouncements) || pending_ || out_) return;

    const QString channel = QString::number(session_->currentChannelId());
    PostDialog::Publishing publishing;
    publishing.offered = true;
    publishing.channels = otherPostChannels();
    auto* dialog = new PostDialog(QString(), QString(), false, false, posts::Layout::Banner, publishing);
    connect(dialog, &QDialog::accepted, this, [this, dialog, channel] {
        if (out_ || pending_) return;

        // This channel first, then the others it also goes to: one copy each, sealed under each one's key.
        Outgoing out;
        out.title = dialog->title();
        out.body = dialog->body();
        out.layout = dialog->layout();
        out.coverPath = dialog->coverPath();
        out.at = dialog->publishAt();
        out.confirm = dialog->asksToConfirm();
        out.channels << channel;
        for (quint64 id : dialog->alsoIn()) out.channels << QString::number(id);
        out_ = out;
        sendNext();
    });

    synapsys::ui::Overlay::open(dialog, page_->window());
}

void AnnouncementController::askAcksIn(int first, int last) {
    if (!announcementsOpen() || !socketManager_->isConnected()) return;
    UiMessageModel* model = uiController_->getMessageModel();
    for (int row = std::max(0, first); row <= last && row < model->rowCount(); ++row) {
        const QModelIndex at = model->index(row);
        const QString id = at.data(UiMessageModel::MessageIdRole).toString();
        if (!at.data(UiMessageModel::PostConfirmRole).toBool() || acksAsked_.contains(id)) continue;
        acksAsked_.insert(id);
        socketManager_->sendSecureRequest(MAGIC_POST_ACKS, QJsonDocument(QJsonObject{ {"messageId", id} }).toJson(QJsonDocument::Compact));
    }
}

void AnnouncementController::showMissing(const QModelIndex& index) {
    const QJsonObject acks = index.data(UiMessageModel::PostAcksRole).toJsonObject();
    UiMessageModel* names = uiController_->getMessageModel();
    QStringList missing;
    for (const QJsonValue& v : acks.value("missing").toArray()) missing << names->nameForUserId(v.toString().toULongLong());

    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    const QString title = index.data(UiMessageModel::PostTitleRole).toString();
    const auto* delegate = static_cast<UiMessageDelegate*>(page_->form()->listMessages->itemDelegate());
    const QString remindWords = delegate->remindText(index);
    auto* dialog = new PostAcksDialog(title, missing,
                                      QCoreApplication::translate("UiMessageDelegate", "label.gotItCount")
                                          .arg(acks.value("count").toInt()).arg(acks.value("total").toInt()),
                                      remindWords, remindWords == QCoreApplication::translate("UiMessageDelegate", "button.remindThem"));
    connect(dialog, &PostAcksDialog::remindRequested, this, [this, id, title] { remind(id, title); });
    synapsys::ui::Overlay::open(dialog, page_->window());
}

void AnnouncementController::remind(const QString& messageId, const QString& title) {
    synapsys::ui::askToConfirm(page_->window(), text("label.remindTitle"), text("label.remindBody").arg(title), [this, messageId] {
        socketManager_->sendSecureRequest(MAGIC_POST_REMIND, QJsonDocument(QJsonObject{ {"messageId", messageId} }).toJson(QJsonDocument::Compact));
    });
}

QVector<QPair<QString, quint64>> AnnouncementController::otherPostChannels() const {
    QVector<QPair<QString, quint64>> out;
    const quint64 open = session_->currentChannelId();
    UiMessageModel* names = uiController_->getMessageModel();
    for (quint64 id : session_->channelIds())
        if (id != open && session_->channelType(id) == model::ChannelType::Announcements && session_->threadParent(id) == 0
            && session_->canIn(id, model::ViewChannel) && session_->canIn(id, model::CreateAnnouncements)
            && messageController_->hasChannelKey(QString::number(id)))
            out.append({ names->nameForChannelId(id), id });
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first.localeAwareCompare(b.first) < 0; });
    return out;
}

void AnnouncementController::sendNext() {
    if (!out_) return;

    // Every copy made: those for later go to the server together, to wait.
    if (out_->next >= out_->channels.size()) {
        if (out_->at.isValid() && !out_->copies.isEmpty())
            socketManager_->sendSecureRequest(MAGIC_POST_SCHEDULE, QJsonDocument(QJsonObject{
                { "publishAt", out_->at.toMSecsSinceEpoch() }, { "posts", out_->copies } }).toJson(QJsonDocument::Compact));
        out_.reset();
        return;
    }

    // A cover: uploaded again for each copy, which holds its own; the copy goes once it is up.
    if (!out_->coverPath.isEmpty()) {
        pending_ = true;
        cover_->clear();
        cover_->addFiles({ out_->coverPath }, QString());
        if (cover_->isEmpty()) {   // not taken: it said why
            pending_ = false;
            out_.reset();
        }
        return;
    }

    buildCopy(out_->channels.value(out_->next));
    if (!out_) return;
    ++out_->next;
    sendNext();
}

void AnnouncementController::buildCopy(const QString& channelId) {
    if (!out_ || !socketManager_->isConnected() || !messageController_->hasChannelKey(channelId)) return;

    const QString encoded = composer_->encodeOutgoing(out_->body);
    const QString markup = MessageMarkup::withAttachments(out_->coverPath.isEmpty() ? QVector<MessageMarkup::Attachment>{}
                                                                                    : cover_->attachments(), encoded);
    posts::PostText words{ out_->title, markup, out_->layout };
    words.confirm = out_->confirm;
    const QString plain = QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact));
    const QString sealed = QString::fromStdString(NCCrypt(messageController_->getChannelKey(channelId)).msgEncrypt(plain.toStdString()));

    if (sealed.size() > kMaxSealedContent) {
        cover_->clear();
        out_.reset();
        prompts_->warn(text("messageBox.postFailed.title"), QCoreApplication::translate("MessageController", "messageBox.messageTooLong.error"));
        return;
    }

    QJsonObject request{ {"content", sealed}, {"channelId", channelId} };
    if (out_->confirm) request["confirm"] = true;
    QJsonArray roles;
    for (quint64 id : MessageMarkup::mentionedRoles(MessageMarkup::body(encoded))) roles.append(QString::number(id));
    if (!roles.isEmpty()) request["mentionRoles"] = roles;
    const QStringList ids = out_->coverPath.isEmpty() ? QStringList() : cover_->attachmentIds();
    if (!ids.isEmpty()) request["attachments"] = QJsonArray::fromStringList(ids);

    // Now, as any post; or kept, to wait with its copies.
    if (out_->at.isValid()) {
        out_->copies.append(request);
    } else {
        request["kind"] = posts::kPost;
        socketManager_->sendSecureRequest(MAGIC_CHAT_SEND, QJsonDocument(request).toJson(QJsonDocument::Compact));
    }
    if (!out_->coverPath.isEmpty()) cover_->commitSent(false, true);
}

void AnnouncementController::requestScheduled() {
    const quint64 channel = session_->currentChannelId();
    if (!announcementsOpen() || !socketManager_->isConnected()
        || !(session_->canIn(channel, model::CreateAnnouncements) || session_->canIn(channel, model::ManageAnnouncements)))
        return;
    socketManager_->sendSecureRequest(MAGIC_POST_SCHEDULED, QJsonDocument(QJsonObject{
        {"channelId", QString::number(channel)} }).toJson(QJsonDocument::Compact));
}

void AnnouncementController::handleScheduleFrame(quint32 magic, const QJsonObject& obj) {
    const bool ok = obj["status"].toString() == QLatin1String("success");
    const QString error = ok ? QString() : messageController_->getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED")));
    const QString open = QString::number(session_->currentChannelId());

    switch (magic) {
        case MAGIC_POST_SCHEDULE_RESPONSE:
            if (ok) prompts_->info(text("messageBox.postScheduled.title"), text("messageBox.postScheduled.body"));
            else prompts_->warn(text("messageBox.postFailed.title"), error);
            break;

        case MAGIC_POST_SCHEDULED_RESPONSE:
            if (!ok || obj["channelId"].toString() != open || !announcementsOpen()) break;
            if (obj.contains("groupId")) {
                if (obj["groupId"].toString() == editAsked_) showScheduledEdit(obj);
                break;
            }
            scheduled_ = obj["posts"].toArray();
            fillPanel(months_, posters_);
            break;

        case MAGIC_POST_SCHEDULE_CANCEL_RESPONSE:
            if (!ok) prompts_->warn(text("messageBox.postFailed.title"), error);
            break;

        case MAGIC_POST_ACKS_RESPONSE:
            if (ok && obj["channelId"].toString() == open)
                uiController_->getMessageModel()->setPostAcks(obj["messageId"].toString(), QJsonObject{
                    {"count", obj["count"]}, {"total", obj["total"]}, {"mine", obj["mine"]}, {"missing", obj["missing"]},
                    {"remindedAt", obj["remindedAt"]} });
            break;

        case MAGIC_POST_ACK_RESPONSE: {
            // Pressed: this account's own at once, the rest as the server counts it.
            if (!ok) {
                prompts_->warn(text("messageBox.postFailed.title"), error);
                break;
            }
            UiMessageModel* model = uiController_->getMessageModel();
            const QString id = obj["messageId"].toString();
            const int row = model->rowForMessageId(id);
            QJsonObject acks = row >= 0 ? model->index(row).data(UiMessageModel::PostAcksRole).toJsonObject() : QJsonObject();
            acks["mine"] = true;
            acks["count"] = obj["count"];
            model->setPostAcks(id, acks);
            break;
        }

        case MAGIC_POST_ACK_UPDATE: {
            // Somebody pressed it: the count now, and who has not, a moment later, for those who see that.
            if (obj["channelId"].toString() != open) break;
            UiMessageModel* model = uiController_->getMessageModel();
            const QString id = obj["messageId"].toString();
            const int row = model->rowForMessageId(id);
            if (row < 0) break;
            QJsonObject acks = model->index(row).data(UiMessageModel::PostAcksRole).toJsonObject();
            acks["count"] = obj["count"];
            model->setPostAcks(id, acks);
            if (acks.contains("missing")) {
                acksAgain_.insert(id);
                acksRefresh_->start();
            }
            break;
        }

        case MAGIC_POST_REMIND_RESPONSE:
            if (ok) {
                const int n = obj["reminded"].toInt();
                prompts_->info(text("messageBox.reminded.title"), n == 1 ? text("messageBox.remindedOne.body") : text("messageBox.reminded.body").arg(n));
                acksAgain_.insert(obj["messageId"].toString());
                acksRefresh_->start();
            } else if (obj["error"].toString() == QLatin1String("REMIND_TOO_SOON")) {
                prompts_->warn(text("messageBox.postFailed.title"),
                               text("label.remindLater").arg(std::max(1, static_cast<int>(obj["retryAfterSeconds"].toDouble() / 3600.0 + 0.5))));
            } else {
                prompts_->warn(text("messageBox.postFailed.title"), error);
            }
            break;

        case MAGIC_POST_REMINDER: {
            // A post this account has not pressed Got it on: its title opened, its author named, and said.
            const QString channel = obj["channelId"].toString();
            if (!messageController_->hasChannelKey(channel)) break;

            // Nothing from someone blocked, here as everywhere else.
            if (synapsys::network::BlockedUsers::instance().contains(obj["authorId"].toString())) break;
            QString title;
            try {
                const std::string plain = NCCrypt(messageController_->getChannelKey(channel)).msgDecrypt(obj["content"].toString().toStdString());
                title = posts::PostText::fromJson(QJsonDocument::fromJson(QByteArray::fromStdString(plain)).object()).title.simplified();
            } catch (const std::exception&) {}
            emit postReminded(channel, title, uiController_->getMessageModel()->nameForUserId(obj["authorId"].toString().toULongLong()));
            break;
        }

        case MAGIC_POST_SCHEDULED_UPDATE: {
            // One of this account's could not go out: said, with why.
            const QString channel = obj["channelId"].toString();
            if (obj["failed"].toBool())
                prompts_->warn(text("messageBox.postNotPublished.title"),
                               text("messageBox.postNotPublished.body").arg(uiController_->getMessageModel()->nameForChannelId(channel.toULongLong()),
                                    messageController_->getErrorMessage(obj["reason"].toString(QStringLiteral("ACTION_FAILED")))));
            if (channel == open) requestScheduled();
            break;
        }

        default:
            break;
    }
}

void AnnouncementController::editScheduled(const QString& groupId) {
    if (!announcementsOpen() || groupId.isEmpty()) return;
    editAsked_ = groupId;
    socketManager_->sendSecureRequest(MAGIC_POST_SCHEDULED, QJsonDocument(QJsonObject{
        {"channelId", QString::number(session_->currentChannelId())}, {"groupId", groupId} }).toJson(QJsonDocument::Compact));
}

void AnnouncementController::showScheduledEdit(const QJsonObject& answer) {
    editAsked_.clear();
    const QString open = QString::number(session_->currentChannelId());

    // Every copy, opened under its own channel's key: this channel's words to change, each copy's own cover to keep.
    struct Copy { QString channel; posts::PostText words; QVector<MessageMarkup::Attachment> pictures; };
    QVector<Copy> copies;
    qint64 at = 0;
    for (const QJsonValue& v : answer["posts"].toArray()) {
        const posts::ScheduledPost post = posts::ScheduledPost::fromJson(v.toObject());
        const QString channel = QString::number(post.channelId);
        if (!messageController_->hasChannelKey(channel)) return;
        try {
            const std::string plain = NCCrypt(messageController_->getChannelKey(channel)).msgDecrypt(post.content.toStdString());
            const posts::PostText words = posts::PostText::fromJson(QJsonDocument::fromJson(QByteArray::fromStdString(plain)).object());
            copies.append({ channel, words, MessageMarkup::attachments(words.body) });
        } catch (const std::exception&) {
            return;
        }
        at = post.publishAtMs;
    }
    const auto here = std::find_if(copies.begin(), copies.end(), [&open](const Copy& c) { return c.channel == open; });
    if (here == copies.end()) return;

    UiMessageModel* names = uiController_->getMessageModel();
    const QString typed = MessageMarkup::decodeMentions(synapsys::utils::ExpressionCatalog::withNames(MessageMarkup::body(here->words.body)),
        [names](quint64 id) { return names->usernameForUserId(id); },
        [names](quint64 id) { return names->nameForChannelId(id); },
        [names](quint64 id) { return names->nameForRoleId(id); });

    PostDialog::Publishing publishing;
    publishing.offered = true;
    publishing.at = QDateTime::fromMSecsSinceEpoch(at, QTimeZone::utc());
    publishing.channelsFixed = true;
    publishing.confirm = here->words.confirm;
    for (const Copy& c : std::as_const(copies))
        if (c.channel != open) {
            publishing.channels.append({ names->nameForChannelId(c.channel.toULongLong()), c.channel.toULongLong() });
            publishing.also.append(c.channel.toULongLong());
        }

    auto* dialog = new PostDialog(here->words.title, typed, !here->pictures.isEmpty(), true, here->words.layout, publishing);
    const QString group = answer["groupId"].toString();
    connect(dialog, &QDialog::accepted, this, [this, dialog, copies, group] {
        if (!socketManager_->isConnected()) return;

        // Each copy sealed again under its own key, its own cover kept unless it was taken off.
        const QString encoded = composer_->encodeOutgoing(dialog->body());
        QJsonArray roles;
        for (quint64 id : MessageMarkup::mentionedRoles(MessageMarkup::body(encoded))) roles.append(QString::number(id));
        QJsonArray posts;
        for (const Copy& c : copies) {
            if (!messageController_->hasChannelKey(c.channel)) return;
            const auto pictures = dialog->coverRemoved() ? QVector<MessageMarkup::Attachment>{} : c.pictures;
            const QString markup = MessageMarkup::withAttachments(pictures, encoded);
            posts::PostText words{ dialog->title(), markup, dialog->layout() };
            words.confirm = dialog->asksToConfirm();
            const QString plain = QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact));
            const QString sealed = QString::fromStdString(NCCrypt(messageController_->getChannelKey(c.channel)).msgEncrypt(plain.toStdString()));
            if (sealed.size() > kMaxSealedContent) {
                prompts_->warn(text("messageBox.postFailed.title"), QCoreApplication::translate("MessageController", "messageBox.messageTooLong.error"));
                return;
            }

            QJsonObject copy{ {"channelId", c.channel}, {"content", sealed}, {"confirm", words.confirm} };
            QJsonArray ids;
            for (const auto& p : pictures) ids.append(p.id);
            if (!ids.isEmpty()) copy["attachments"] = ids;
            if (!roles.isEmpty()) copy["mentionRoles"] = roles;
            posts.append(copy);
        }
        socketManager_->sendSecureRequest(MAGIC_POST_SCHEDULE, QJsonDocument(QJsonObject{
            {"groupId", group}, {"publishAt", dialog->publishAt().toMSecsSinceEpoch()}, {"posts", posts} }).toJson(QJsonDocument::Compact));
    });
    synapsys::ui::Overlay::open(dialog, page_->window());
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
