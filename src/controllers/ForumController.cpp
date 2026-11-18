#include "ForumController.h"
#include "src/network/BlockedUsers.h"
#include "src/ui/Menu.h"

#include "src/controllers/ComposerAttachments.h"
#include "src/controllers/ComposerController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/ThreadController.h"
#include "src/controllers/UiController.h"
#include "src/model/ChannelType.h"
#include "src/model/ThreadFromServer.h"
#include "src/model/Post.h"
#include "src/model/Role.h"
#include "src/model/Thread.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/ChannelViews/SidePanel.h"
#include "src/ui/components/elements/Forum/ForumDialogs.h"
#include "src/ui/components/elements/Forum/ForumView.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/elements/Threads/ThreadPanel.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/CardText.h"
#include "src/utils/ExpressionCatalog.h"
#include "src/utils/MessageMarkup.h"
#include "src/shared/NCCrypt.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <utility>

namespace synapsys::controller {

namespace MessageMarkup = synapsys::utils::MessageMarkup;
namespace forum = synapsys::model::forum;
namespace posts = synapsys::model::posts;
using synapsys::model::Message;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("ForumController", key); }

    /** @brief Whose the channel bar's action button is, while it is this controller's. */
    const char* kOwner = "forum";

    /** @brief The longest content the server takes, in UTF-16 units. */
    constexpr int kMaxSealedContent = 8192;

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    /** @return The thread a forum post's replies are in, as its message or its state says. */
    QString threadOf(const Message& post) {
        if (!post.threadId().isEmpty()) return post.threadId();
        const quint64 id = forum::PostState::fromJson(post.card()).threadId;
        return id != 0 ? QString::number(id) : QString();
    }
}

ForumController::ForumController(ChatPage* page, UiController* uiController, MessageController* messageController,
                                 network::SocketManager* socketManager, session::ClientSession* session,
                                 ThreadController* threadController, ComposerController* composer,
                                 network::AttachmentTransfer* transfer, ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), messageController_(messageController),
      socketManager_(socketManager), session_(session), threadController_(threadController), composer_(composer),
      prompts_(prompts) {
    Q_ASSERT(page_ && uiController_ && messageController_ && socketManager_ && session_ && threadController_ && composer_
             && transfer && prompts_);

    panel_ = new SidePanel(page_);
    page_->addSidePanel(panel_);

    // No tray: the files are listed in the post's dialog, and the post goes the moment they are up.
    files_ = new ComposerAttachments(nullptr, transfer, prompts_, this);

    // Changes come in bursts, a post and its thread together: the list asked for again once they settle.
    refresh_ = new QTimer(this);
    refresh_->setSingleShot(true);
    refresh_->setInterval(500);
    connect(refresh_, &QTimer::timeout, this, [this] { if (forumOpen()) requestList(); });
}

bool ForumController::forumOpen() const {
    const quint64 channel = session_->currentChannelId();
    return session_->currentDmPeerId().isEmpty() && channel != 0 && session_->threadParent(channel) == 0
        && session_->channelType(channel) == model::ChannelType::Forum;
}

void ForumController::connectSignals() {
    ForumView* view = page_->forumView();

    // After the channel is open and its bar says so.
    auto later = [this] { QMetaObject::invokeMethod(this, &ForumController::placeChanged, Qt::QueuedConnection); };
    connect(session_, &session::ClientSession::currentChannelChanged, this, later);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(session_, &session::ClientSession::permissionsChanged, this, later);
    connect(session_, &session::ClientSession::cleared, this, [this] {
        pending_ = false;
        files_->clear();
        channel_.clear();
        shown_.clear();
        openAsks_.clear();
        settingsKnown_ = false;
        if (page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
    });

    connect(page_->channelBar()->actionButton(), &QPushButton::clicked, this, [this] {
        if (page_->channelBar()->actionButton()->property("owner").toString() == QLatin1String(kOwner)) newPost();
    });
    connect(page_->channelBar(), &ChannelBar::backRequested, this, [this] {
        if (threadController_->forumOpen()) threadController_->close();
    });

    // The list, as the reader filters and scrolls it.
    connect(view, &ForumView::filtersChanged, this, [this] { requestList(); });
    connect(view, &ForumView::moreWanted, this, [this, view] { requestList(view->shownCount()); });
    connect(view, &ForumView::postActivated, this, &ForumController::openPost);
    connect(view, &ForumView::postMenuRequested, this, &ForumController::showPostMenu);

    // What the server says.
    connect(messageController_, &MessageController::forumListReceived, this, [this](const QJsonObject& page) {
        // The picker's pages come back marked as its own; the list never takes them.
        if (page["for"].toString() == QLatin1String("pick")) pickerPage(page);
        else showList(page);
    });
    connect(messageController_, &MessageController::forumListFailed, this, [this, view](const QString& channelId, const QString& error) {
        if (channelId == channel_) view->setProblem(error);
    });
    connect(messageController_, &MessageController::forumSettingsReceived, this, &ForumController::showSettings);
    connect(messageController_, &MessageController::forumSettingsChanged, this, [this](const QString& channelId) {
        if (channelId == channel_ && forumOpen()) requestSettings();
    });
    connect(messageController_, &MessageController::forumSettingsSaved, this, [this](bool ok, const QString& error) {
        if (!ok) prompts_->warn(text("messageBox.forumFailed.title"), error);
    });
    connect(messageController_, &MessageController::forumPostReceived, this, &ForumController::showPost);
    connect(messageController_, &MessageController::forumPostFailed, this, [this](const QString&, const QString& error) {
        if (forumOpen()) prompts_->warn(text("messageBox.forumFailed.title"), error);
    });
    connect(messageController_, &MessageController::forumSolveAnswered, this, [this](bool ok, const QString& error) {
        if (!ok) prompts_->warn(text("messageBox.forumFailed.title"), error);
    });
    connect(messageController_, &MessageController::forumTagsAnswered, this, [this](bool ok, const QString& error) {
        if (!ok) prompts_->warn(text("messageBox.forumFailed.title"), error);
    });
    connect(messageController_, &MessageController::forumPostChanged, this,
            [this](const QString& channelId, const QString& postId, const QJsonObject& state) {
        if (channelId != channel_) return;

        // Only its own row changes: the list stays where the reader scrolled it, and a reply does not cost every viewer a query.
        const auto listed = shown_.find(postId);
        if (listed != shown_.end()) {
            const bool wasSolved = forum::PostState::fromJson(listed->card()).solutionId != 0;
            listed->setCard(state);
            if (const bool solved = forum::PostState::fromJson(state).solutionId != 0; solved != wasSolved) solved_ += solved ? 1 : -1;
            page_->forumView()->updateRow(rowOf(*listed));
            if (!threadController_->forumOpen()) fillPanel();
        }

        // The post open, up to date: its tags and solution on top of its replies, its panel.
        const Message& open = threadController_->forumPost();
        if (threadController_->forumOpen() && open.id() == postId) {
            Message post = open;
            post.setCard(state);
            threadController_->updateForumPost(post);
            fillPanel();
        }

        // A post the list does not show may belong on its first page now; only a list still on its first page can use that.
        if (listed == shown_.end() && page_->forumView()->shownCount() <= forum::kPageSize) refresh_->start();
    });

    // A post made, or deleted, here: the list again.
    connect(messageController_, &MessageController::channelMessageArrived, this, [this](const Message& m) {
        if (m.channelId() == channel_ && m.kind() == forum::kForum) refresh_->start();
    });
    connect(messageController_, &MessageController::messageDeleted, this, [this](const QString& messageId, const QString& channelId, bool) {
        if (channelId == channel_ && shown_.contains(messageId)) refresh_->start();
    });

    // Followers and replies of the post open, for its panel.
    connect(messageController_, &MessageController::threadChanged, this, [this](const synapsys::model::Thread& t, const QString&) {
        if (threadController_->forumOpen() && t.id == threadController_->openThreadId()) {
            fillPanel();

            // Someone new may have written in it.
            const Message& open = threadController_->forumPost();
            if (!open.id().isEmpty()) send(MAGIC_FORUM_POST, QJsonObject{ {"postId", open.id()} });
        }
    });

    // A post open, or closed: the bar says where, the panel what.
    connect(threadController_, &ThreadController::openChanged, this, [this] {
        if (!forumOpen()) return;

        // "New post" over the list, not over a post.
        QPushButton* action = page_->channelBar()->actionButton();
        if (action->property("owner").toString() == QLatin1String(kOwner))
            action->setVisible(!threadController_->forumOpen() && session_->canIn(session_->currentChannelId(), model::CreateForumPosts));

        const Message& open = threadController_->forumPost();
        page_->channelBar()->setTrail(threadController_->forumOpen()
            ? (open.id().isEmpty() ? QString() : synapsys::utils::cards::postOf(messageController_->decryptForDisplay(open)).title)
            : QString());

        if (!threadController_->forumOpen()) participants_.clear();
        refreshPostMenu();
        fillPanel();
    });
    connect(threadController_, &ThreadController::forumPostWanted, this, [this](const QString& postId) {
        openAsks_.insert(postId);
        send(MAGIC_FORUM_POST, QJsonObject{ {"postId", postId} });
    });

    // In a post's replies: its tags by name, and marking the one that solved it.
    UiMessageView* replies = page_->threadPanel()->view();
    auto* rows = static_cast<UiMessageDelegate*>(replies->itemDelegate());
    rows->setForumTagNames([this](const QString& id) { return tagName(id); });

    // A question's answers: their votes, the post's menu, their order.
    connect(rows, &UiMessageDelegate::answerVoteClicked, this, &ForumController::vote);
    connect(rows, &UiMessageDelegate::forumMenuRequested, this, [this](const QRect& at) {
        if (threadController_->forumOpen()) postMenu(threadController_->forumPost(), at.bottomLeft() + QPoint(0, 4), false);
    });
    connect(rows, &UiMessageDelegate::answerOrderRequested, this, &ForumController::chooseAnswerOrder);
    connect(messageController_, &MessageController::forumVoteAnswered, this,
            [this](const QString& replyId, bool ok, int votes, bool voted, const QString& error) {
        if (!ok) {
            prompts_->warn(text("messageBox.forumFailed.title"), error);
            return;
        }
        threadController_->setAnswerVotes(replyId, votes, voted);
    });
    connect(messageController_, &MessageController::forumVotesChanged, this,
            [this](const QString& channelId, const QString& postId, const QString& replyId, int votes) {
        if (channelId != channel_ || !threadController_->forumOpen() || threadController_->forumPost().id() != postId) return;
        threadController_->setAnswerVotes(replyId, votes, std::nullopt);
    });
    connect(messageController_, &MessageController::forumModerationAnswered, this,
            [this](quint32 magic, const QString&, bool ok, const QString& error) {
        if (!ok) {
            mergeInto_.clear();
            prompts_->warn(text("messageBox.forumFailed.title"), error);
            return;
        }

        // Merged: its replies are in the other post now, which opens.
        if (magic == MAGIC_FORUM_MERGE_RESPONSE && !mergeInto_.isEmpty()) {
            const QString into = mergeInto_;
            mergeInto_.clear();
            openPost(into);
        }
    });
    connect(messageController_, &MessageController::forumSimilarReceived, this, &ForumController::showSimilar);
    uiController_->setMessageMenuExtension(replies, [this](QMenu& menu, const QModelIndex& index) { extendReplyMenu(menu, index); });
    connect(uiController_, &UiController::postEditRequested, this, &ForumController::editPost);

    connect(files_, &ComposerAttachments::allUploaded, this, [this] {
        if (!pending_) return;

        pending_ = false;
        send(pendingChannel_, pendingTitle_, pendingBody_, pendingTags_);
    });
    connect(files_, &ComposerAttachments::uploadFailed, this, [this](const QString& error) {
        pending_ = false;
        files_->clear();
        prompts_->warn(text("messageBox.forumFailed.title"), error);
    });
}

// --- Where the reader is ---------------------------------------------------------

void ForumController::placeChanged() {
    QPushButton* action = page_->channelBar()->actionButton();
    const bool mine = action->property("owner").toString() == QLatin1String(kOwner);

    if (!forumOpen()) {
        if (mine) {
            action->hide();
            action->setProperty("owner", QVariant());
        }
        if (page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
        channel_.clear();
        qa_ = false;
        threadController_->setForumAnswers(false);
        return;
    }

    action->setProperty("owner", QString::fromLatin1(kOwner));
    action->setText(qa_ ? text("button.newQuestion") : text("button.newForumPost"));
    action->setVisible(session_->canIn(session_->currentChannelId(), model::CreateForumPosts));
    page_->setSidePanel(panel_);

    const QString channel = QString::number(session_->currentChannelId());
    if (channel == channel_) {
        // Only what may be done here changed.
        refreshPostMenu();
        fillPanel();
        return;
    }

    // Another forum: its list from the start, every post, latest activity first.
    channel_ = channel;
    shown_.clear();
    openAsks_.clear();
    settings_ = forum::SettingsText{};
    settingsKnown_ = false;
    posts_ = solved_ = 0;
    participants_.clear();
    draft_ = Draft{};

    // Its mode once its settings say.
    qa_ = false;
    threadController_->setForumAnswers(false);
    action->setText(text("button.newForumPost"));

    ForumView* view = page_->forumView();
    view->setAnswers(false);
    view->resetFilters();
    view->setTags({});
    view->setRows({}, false);
    view->setLoading();

    fillPanel();
    requestSettings();
    requestList();

    // A post asked for on the way here.
    if (!wantedPost_.isEmpty()) {
        openAsks_.insert(wantedPost_);
        send(MAGIC_FORUM_POST, QJsonObject{ {"postId", std::exchange(wantedPost_, QString())} });
    }
}

void ForumController::requestList(int offset) {
    if (!forumOpen() || channel_.isEmpty()) return;

    ForumView* view = page_->forumView();
    QJsonObject request{ {"channelId", channel_}, {"sort", forum::sortKey(view->sort())}, {"offset", offset} };
    if (!view->tag().isEmpty()) request["tag"] = view->tag();
    if (!view->query().isEmpty()) request["query"] = view->query();
    if (offset == 0) view->setLoading();
    send(MAGIC_FORUM_LIST, request);
}

void ForumController::requestSettings() {
    if (!channel_.isEmpty()) send(MAGIC_FORUM_SETTINGS_GET, QJsonObject{ {"channelId", channel_} });
}

ForumView::Row ForumController::rowOf(const Message& sealed) const {
    UiMessageModel* names = uiController_->getMessageModel();

    const Message plain = messageController_->decryptForDisplay(sealed);
    const posts::PostText words = synapsys::utils::cards::postOf(plain);
    const forum::PostState state = forum::PostState::fromJson(sealed.card());

    ForumView::Row row;
    row.id = sealed.id();
    row.title = words.title;
    row.excerpt = MessageDocument::plainExcerpt(MessageMarkup::body(words.body),
        [names](quint64 id) { return names->nameForUserId(id); }, 160,
        [names](quint64 id) { return names->nameForChannelId(id); },
        [names](quint64 id) { return names->nameForRoleId(id); });
    for (const QString& tag : state.tags)
        if (const QString name = tagName(tag); !name.isEmpty()) row.tags << name;
    row.author = names->nameForUserId(sealed.userId());
    if (row.author.isEmpty()) row.author = sealed.username();
    row.replies = state.replies;
    row.lastActivity = state.lastActivityMs > 0 ? QDateTime::fromMSecsSinceEpoch(state.lastActivityMs, QTimeZone::UTC)
                                                : sealed.timestamp();
    row.solved = state.solutionId != 0;
    row.pinned = state.pinned;
    row.locked = state.locked;
    row.duplicate = state.duplicateOf != 0;

    return row;
}

void ForumController::showList(const QJsonObject& page) {
    ForumView* view = page_->forumView();

    // Only the answer to what is asked now: not another forum's, nor an older filter's.
    if (page["channelId"].toString() != channel_ || page["sort"].toString() != forum::sortKey(view->sort())
        || page["tag"].toString() != view->tag() || page["query"].toString() != view->query())
        return;

    posts_ = page["total"].toInteger();
    solved_ = page["solved"].toInteger();
    const int offset = page["offset"].toInt();
    if (offset == 0) shown_.clear();

    QVector<ForumView::Row> rows;

    for (const QJsonValue& v : page["posts"].toArray()) {
        const Message sealed = Message::fromJsonObject(v.toObject());
        if (sealed.kind() != forum::kForum || sealed.id().isEmpty()) continue;

        // A post by someone blocked is not listed; its replies stay where others wrote them.
        if (synapsys::network::BlockedUsers::instance().contains(QString::number(sealed.userId()))) continue;

        shown_.insert(sealed.id(), sealed);

        rows.append(rowOf(sealed));
    }

    if (offset == 0) view->setRows(rows, page["more"].toBool());
    else view->appendRows(rows, page["more"].toBool());
    if (!threadController_->forumOpen()) fillPanel();
}

void ForumController::showSettings(const QJsonObject& settings) {
    if (settings["channelId"].toString() != channel_) return;

    settings_ = forum::SettingsText{};
    const QString sealed = settings["content"].toString();
    if (!sealed.isEmpty() && messageController_->hasChannelKey(channel_)) {
        try {
            const QString plain = QString::fromStdString(NCCrypt(messageController_->getChannelKey(channel_)).msgDecrypt(sealed.toStdString()));
            settings_ = forum::SettingsText::fromJson(QJsonDocument::fromJson(plain.toUtf8()).object());
        } catch (const std::exception&) {
            settings_ = forum::SettingsText{};
        }
    }

    // Only the tags the server knows the forum by.
    const QJsonArray ids = settings["tagIds"].toArray();
    QVector<forum::SettingsText::Tag> kept;
    for (const auto& t : std::as_const(settings_.tags))
        if (ids.contains(t.id)) kept.append(t);
    settings_.tags = kept;
    settingsKnown_ = true;
    posts_ = settings["posts"].toInteger();
    solved_ = settings["solved"].toInteger();

    // Its mode: its list's rows, a post's answers, and what its button makes.
    qa_ = settings["qa"].toBool();
    page_->forumView()->setAnswers(qa_);
    threadController_->setForumAnswers(qa_);
    QPushButton* action = page_->channelBar()->actionButton();
    if (action->property("owner").toString() == QLatin1String(kOwner))
        action->setText(qa_ ? text("button.newQuestion") : text("button.newForumPost"));

    QVector<QPair<QString, QString>> tags;
    for (const auto& t : std::as_const(settings_.tags)) tags.append({ t.id, t.name });
    page_->forumView()->setTags(tags);
    fillPanel();

    // The rows say their tags by name: again, with these.
    if (!shown_.isEmpty()) requestList();
    page_->threadPanel()->view()->viewport()->update();
}

QString ForumController::tagName(const QString& id) const {
    return settings_.nameOf(id);
}

// --- The panel beside -----------------------------------------------------------

void ForumController::fillPanel() {
    if (!forumOpen()) return;

    panel_->clear();
    panel_->setTitle(threadController_->forumOpen() ? text("label.panelPostTitle") : text("label.panelForumTitle"));
    const quint64 channel = session_->currentChannelId();

    if (threadController_->forumOpen()) {
        // A post open: whether it is solved, who follows it, who wrote in it.
        const Message& post = threadController_->forumPost();
        const forum::PostState state = forum::PostState::fromJson(post.card());
        UiMessageModel* names = uiController_->getMessageModel();

        // Where it stands, and who is in it: a tab each.
        const int statusTab = panel_->addTab(text("tab.postStatus"));
        const int peopleTab = panel_->addTab(text("tab.postPeople"));
        QVBoxLayout* status = panel_->addSection(QString(), statusTab);

        // Closed as a duplicate, and the way to the original; or locked.
        if (state.duplicateOf != 0) {
            status->addWidget(plainLabel(text("label.closedAsDuplicate"), "sidePanelText", panel_));
            auto* original = new QPushButton(text("button.openOriginal"), panel_);
            original->setObjectName(QStringLiteral("sidePanelButton"));
            original->setCursor(Qt::PointingHandCursor);
            connect(original, &QPushButton::clicked, this, [this, id = QString::number(state.duplicateOf)] { openPost(id); });
            status->addWidget(original, 0, Qt::AlignLeft);
        } else if (state.locked) {
            status->addWidget(plainLabel(text("label.postLockedStatus"), "sidePanelText", panel_));
        }

        if (state.solutionId != 0) {
            status->addWidget(plainLabel((qa_ ? text("label.acceptedBy") : text("label.solvedBy")).arg(names->nameForUserId(state.solvedBy)),
                                         "sidePanelSolved", panel_));
            if (mayManagePost(post)) {
                auto* reopen = new QPushButton(qa_ ? text("button.unacceptAnswer") : text("button.reopen"), panel_);
                reopen->setObjectName(QStringLiteral("sidePanelButton"));
                reopen->setCursor(Qt::PointingHandCursor);
                connect(reopen, &QPushButton::clicked, this, [this, id = post.id()] {
                    send(MAGIC_FORUM_SOLVE, QJsonObject{ {"postId", id}, {"solutionId", "0"} });
                });
                status->addWidget(reopen, 0, Qt::AlignLeft);
            }
        } else {
            status->addWidget(plainLabel(qa_ ? text("label.questionOpen") : text("label.forumOpen"), "sidePanelText", panel_));
            if (mayManagePost(post))
                status->addWidget(plainLabel(qa_ ? text("label.acceptAnswerHint") : text("label.markSolutionHint"), "sidePanelMuted", panel_));
        }

        const synapsys::model::Thread thread = threadController_->knownThread(threadController_->openThreadId());
        const quint64 me = static_cast<quint64>(session_->user().userId());
        const bool following = thread.followers.contains(me);

        QVBoxLayout* follow = panel_->addSection(text("label.followingCount").arg(thread.followers.size()), peopleTab);
        auto* toggle = new QPushButton(following ? text("button.following") : text("button.follow"), panel_);
        toggle->setObjectName(QStringLiteral("sidePanelButton"));
        toggle->setProperty("on", following);
        toggle->setCursor(Qt::PointingHandCursor);
        connect(toggle, &QPushButton::clicked, this, [this, id = thread.id, following] {
            send(MAGIC_THREAD_FOLLOW, QJsonObject{ {"threadId", QString::number(id)}, {"on", !following} });
        });
        follow->addWidget(toggle, 0, Qt::AlignLeft);
        follow->addWidget(plainLabel(text("label.followersHint"), "sidePanelMuted", panel_));

        if (!participants_.isEmpty()) {
            QVBoxLayout* who = panel_->addSection(text("label.inThisPost"), peopleTab);
            QStringList named;
            for (const QString& id : std::as_const(participants_)) {
                const QString name = names->nameForUserId(id.toULongLong());
                if (!name.isEmpty()) named << name;
            }
            who->addWidget(plainLabel(named.join(QStringLiteral(", ")), "sidePanelText", panel_));
        }
        return;
    }

    // The forum: how to post, its tags, how much is in it.
    if (settingsKnown_) {
        QVBoxLayout* guidelines = panel_->addSection(text("label.guidelines"));
        guidelines->addWidget(plainLabel(settings_.guidelines.isEmpty() ? text("label.noGuidelines") : settings_.guidelines,
                                         settings_.guidelines.isEmpty() ? "sidePanelMuted" : "sidePanelText", panel_));

        QVBoxLayout* tags = panel_->addSection(text("label.tags"));
        QStringList names;
        for (const auto& t : std::as_const(settings_.tags)) names << t.name;
        tags->addWidget(plainLabel(names.isEmpty() ? text("label.noTags") : names.join(QStringLiteral(" · ")),
                                   names.isEmpty() ? "sidePanelMuted" : "sidePanelText", panel_));
        if (!names.isEmpty()) tags->addWidget(plainLabel(text("label.tagsHint"), "sidePanelMuted", panel_));

        // Beside the title, as the inbox has Mark all read.
        if (session_->canIn(channel, model::ManageChannels)) {
            QPushButton* edit = panel_->addAction(text("button.panelEdit"));
            edit->setToolTip(text("button.editForumSettings"));
            connect(edit, &QPushButton::clicked, this, [this] {
                const QString channel = channel_;
                auto* dialog = new ForumSettingsDialog(settings_, qa_);

                connect(dialog, &QDialog::accepted, this, [this, dialog, channel] {
                    if (channel != channel_ || !messageController_->hasChannelKey(channel)) return;

                    const forum::SettingsText next = dialog->settings();
                    const QString plain = QString::fromUtf8(QJsonDocument(next.toJson()).toJson(QJsonDocument::Compact));
                    const QString sealed = QString::fromStdString(NCCrypt(messageController_->getChannelKey(channel)).msgEncrypt(plain.toStdString()));
                    if (sealed.size() > forum::kMaxSettingsContentChars) {
                        prompts_->warn(text("messageBox.forumFailed.title"), text("messageBox.forumSettingsTooLong.body"));
                        return;
                    }

                    QJsonArray ids;
                    for (const auto& t : next.tags) ids.append(t.id);
                    send(MAGIC_FORUM_SETTINGS_SAVE, QJsonObject{ {"channelId", channel}, {"content", sealed}, {"tagIds", ids},
                                                                 {"qa", dialog->qa()} });
                });

                synapsys::ui::Overlay::open(dialog, page_->window());
            });
        }
    }

    QVBoxLayout* counts = panel_->addSection(text("label.thisForum"));
    counts->addWidget(plainLabel(text("label.forumCounts").arg(posts_).arg(solved_), "sidePanelText", panel_));
}

bool ForumController::mayManagePost(const Message& post) const {
    if (post.id().isEmpty()) return false;
    return post.userId() == static_cast<quint64>(session_->user().userId())
        || session_->canIn(session_->currentChannelId(), model::ManageForumPosts);
}

// --- Opening a post ---------------------------------------------------------------

void ForumController::openPost(const QString& postId) {
    if (postId.isEmpty()) return;

    // On the way to its forum: opened once it is.
    if (!forumOpen()) {
        wantedPost_ = postId;
        return;
    }
    // Its thread and who wrote in it are the server's to say; then it opens.
    openAsks_.insert(postId);
    send(MAGIC_FORUM_POST, QJsonObject{ {"postId", postId} });
}

void ForumController::showPost(const QJsonObject& answer) {
    const Message post = Message::fromJsonObject(answer["post"].toObject());
    const auto thread = synapsys::model::threadFromServer(answer["thread"].toObject());
    if (post.kind() != forum::kForum || thread.id == 0 || !forumOpen() || post.channelId() != channel_) return;

    const bool asked = openAsks_.remove(post.id());
    const bool open = threadController_->forumOpen() && threadController_->openThreadId() == thread.id;

    // An answer to a refresh only brings the open post up to date: one closed since is not opened again.
    if (!open && !asked) return;

    participants_.clear();
    for (const QJsonValue& v : answer["participants"].toArray()) participants_ << v.toString();

    if (open) {
        threadController_->updateForumPost(post);
        fillPanel();
        return;
    }

    threadController_->openForumPost(thread, post);
}

// --- Writing ------------------------------------------------------------------------

void ForumController::newPost() {
    if (!forumOpen() || !session_->canIn(session_->currentChannelId(), model::CreateForumPosts) || pending_) return;

    const QString channel = channel_;
    QVector<QPair<QString, QString>> tags;
    for (const auto& t : std::as_const(settings_.tags)) tags.append({ t.id, t.name });

    // What was typed before a similar post was opened, back where it was.
    const Draft draft = draft_.channel == channel ? draft_ : Draft{};
    draft_ = Draft{};
    auto* dialog = new ForumPostDialog(tags, draft.title, draft.body, draft.tags, false);
    writing_ = dialog;

    // Posts like it as the title is typed, looked for and forgotten by the server; one opened keeps the draft.
    dialog->offerSimilar(qa_);
    connect(dialog, &ForumPostDialog::similarWanted, this, [this, channel](const QString& title) {
        if (channel == channel_) send(MAGIC_FORUM_SIMILAR, QJsonObject{ {"channelId", channel}, {"title", title} });
    });
    connect(dialog, &ForumPostDialog::openRequested, this, [this, dialog, channel](const QString& postId) {
        draft_ = Draft{ channel, dialog->title(), dialog->body(), dialog->tags() };
        dialog->reject();
        openPost(postId);
    });

    connect(dialog, &QDialog::accepted, this, [this, dialog, channel] {
        if (channel != channel_) return;

        if (!dialog->files().isEmpty()) {
            // Once the files are up, the post goes, naming them.
            pending_ = true;
            pendingChannel_ = channel;
            pendingTitle_ = dialog->title();
            pendingBody_ = dialog->body();
            pendingTags_ = dialog->tags();
            files_->clear();
            files_->addFiles(dialog->files(), QString());
            if (files_->isEmpty()) pending_ = false;   // none taken: it said why
            return;
        }

        send(channel, dialog->title(), dialog->body(), dialog->tags());
    });

    synapsys::ui::Overlay::open(dialog, page_->window());
}

void ForumController::send(const QString& channelId, const QString& title, const QString& body, const QStringList& tags) {
    if (!socketManager_->isConnected() || !messageController_->hasChannelKey(channelId)) return;

    const QString encoded = composer_->encodeOutgoing(body);
    const QString markup = MessageMarkup::withAttachments(files_->attachments(), MessageMarkup::withFiles(files_->files(), encoded));
    const QString plain = QString::fromUtf8(QJsonDocument(posts::PostText{ title, markup }.toJson()).toJson(QJsonDocument::Compact));
    const QString sealed = QString::fromStdString(NCCrypt(messageController_->getChannelKey(channelId)).msgEncrypt(plain.toStdString()));

    if (sealed.size() > kMaxSealedContent) {
        files_->clear();
        prompts_->warn(text("messageBox.forumFailed.title"), QCoreApplication::translate("MessageController", "messageBox.messageTooLong.error"));
        return;
    }

    QJsonObject request{ {"content", sealed}, {"channelId", channelId}, {"kind", forum::kForum},
                         {"tags", QJsonArray::fromStringList(tags)},
                         {"threadName", title.simplified().left(synapsys::model::kThreadNameMax)} };

    QJsonArray roles;
    for (quint64 id : MessageMarkup::mentionedRoles(MessageMarkup::body(encoded))) roles.append(QString::number(id));
    if (!roles.isEmpty()) request["mentionRoles"] = roles;

    const QStringList ids = files_->attachmentIds();
    if (!ids.isEmpty()) request["attachments"] = QJsonArray::fromStringList(ids);

    send(MAGIC_CHAT_SEND, request);
    files_->commitSent(false, true);
}

void ForumController::editPost(const QModelIndex& index) {
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());
    if (!model || !index.data(UiMessageModel::ForumStateRole).isValid()) return;
    const int row = model->rowForMessageId(index.data(UiMessageModel::MessageIdRole).toString());
    if (row < 0) return;
    const Message message = model->messages().at(row);
    if (message.kind() != forum::kForum || message.userId() != static_cast<quint64>(session_->user().userId())) return;

    const posts::PostText words = synapsys::utils::cards::postOf(message);
    const forum::PostState state = forum::PostState::fromJson(message.card());
    UiMessageModel* names = uiController_->getMessageModel();

    // As it would have been typed: names for the tokens.
    const QString typed = MessageMarkup::decodeMentions(synapsys::utils::ExpressionCatalog::withNames(MessageMarkup::body(words.body)),
        [names](quint64 id) { return names->usernameForUserId(id); },
        [names](quint64 id) { return names->nameForChannelId(id); },
        [names](quint64 id) { return names->nameForRoleId(id); });

    QVector<QPair<QString, QString>> tags;
    for (const auto& t : std::as_const(settings_.tags)) tags.append({ t.id, t.name });
    auto* dialog = new ForumPostDialog(tags, words.title, typed, state.tags, true);

    const QString messageId = message.id(), channelId = message.channelId(), thread = threadOf(message);
    const auto pictures = MessageMarkup::attachments(words.body);
    const auto files = MessageMarkup::files(words.body);
    const QString oldTitle = words.title;
    const QStringList oldTags = state.tags;

    connect(dialog, &QDialog::accepted, this, [this, dialog, messageId, channelId, thread, pictures, files, oldTitle, oldTags] {
        if (!socketManager_->isConnected() || !messageController_->hasChannelKey(channelId)) return;

        // What it carries stays: its words and title change.
        const QString markup = MessageMarkup::withAttachments(pictures, MessageMarkup::withFiles(files, composer_->encodeOutgoing(dialog->body())));
        const QString plain = QString::fromUtf8(QJsonDocument(posts::PostText{ dialog->title(), markup }.toJson()).toJson(QJsonDocument::Compact));
        const QString sealed = QString::fromStdString(NCCrypt(messageController_->getChannelKey(channelId)).msgEncrypt(plain.toStdString()));
        if (sealed.size() > kMaxSealedContent) {
            prompts_->warn(text("messageBox.forumFailed.title"), QCoreApplication::translate("MessageController", "messageBox.messageTooLong.error"));
            return;
        }

        send(MAGIC_MSG_EDIT, QJsonObject{ {"messageId", messageId}, {"channelId", channelId}, {"content", sealed} });
        if (dialog->tags() != oldTags)
            send(MAGIC_FORUM_TAGS, QJsonObject{ {"postId", messageId}, {"tags", QJsonArray::fromStringList(dialog->tags())} });

        // Its thread is named after it.
        if (dialog->title() != oldTitle && !thread.isEmpty()) {
            send(MAGIC_THREAD_RENAME, QJsonObject{ {"threadId", thread}, {"name", dialog->title().simplified().left(synapsys::model::kThreadNameMax)} });
            if (threadController_->forumOpen() && QString::number(threadController_->openThreadId()) == thread)
                page_->channelBar()->setTrail(dialog->title());
        }
    });

    synapsys::ui::Overlay::open(dialog, page_->window());
}

// --- Menus ------------------------------------------------------------------------

void ForumController::showPostMenu(const QString& postId, const QPoint& globalPos) {
    const auto it = shown_.constFind(postId);
    if (it == shown_.constEnd() || !forumOpen()) return;
    postMenu(*it, globalPos, true);
}

void ForumController::refreshPostMenu() {
    auto* rows = static_cast<UiMessageDelegate*>(page_->threadPanel()->view()->itemDelegate());
    const Message& post = threadController_->forumPost();
    const quint64 channel = session_->currentChannelId();
    const bool shown = forumOpen() && threadController_->forumOpen() && !post.id().isEmpty()
        && (post.userId() == static_cast<quint64>(session_->user().userId()) || session_->canIn(channel, model::PinMessages)
            || session_->canIn(channel, model::ManageForumPosts));

    // The post's head is as tall as its row of chips, the button in it.
    rows->setForumMenu(shown);
    page_->threadPanel()->view()->doItemsLayout();
}

void ForumController::postMenu(const Message& post, const QPoint& globalPos, bool open) {
    if (!forumOpen() || post.id().isEmpty()) return;

    const QString postId = post.id();
    const quint64 channel = session_->currentChannelId();
    const bool own = post.userId() == static_cast<quint64>(session_->user().userId());
    const forum::PostState state = forum::PostState::fromJson(post.card());
    const bool pinned = state.pinned;
    const bool moderates = session_->canIn(channel, model::ManageForumPosts);

    synapsys::ui::Menu menu(page_);
    if (open) menu.addAction(synapsys::ui::menuIcon(u"open"), text("menu.openPost"), this, [this, postId] { openPost(postId); });
    if (session_->canIn(channel, model::PinMessages))
        menu.addAction(synapsys::ui::menuIcon(u"pin"), pinned ? text("menu.unpinPost") : text("menu.pinPost"), this, [this, postId, pinned] {
            send(MAGIC_PIN_SET, QJsonObject{ {"messageId", postId}, {"pinned", !pinned} });
        });

    // Moderation: locked against new replies, closed as a duplicate of another, merged into another.
    if (moderates) {
        if (!menu.actions().isEmpty()) menu.addSeparator();
        if (state.duplicateOf != 0) {
            menu.addAction(synapsys::ui::menuIcon(u"link"), text("menu.reopenDuplicate"), this, [this, postId] {
                send(MAGIC_FORUM_DUPLICATE, QJsonObject{ {"postId", postId}, {"originalId", "0"} });
            });
        } else {
            menu.addAction(synapsys::ui::menuIcon(u"lock"), state.locked ? text("menu.unlockPost") : text("menu.lockPost"), this,
                           [this, postId, locked = state.locked] {
                send(MAGIC_FORUM_LOCK, QJsonObject{ {"postId", postId}, {"locked", !locked} });
            });
            menu.addAction(synapsys::ui::menuIcon(u"link"), text("menu.closeDuplicate"), this, [this, post] { pickPost(post, MAGIC_FORUM_DUPLICATE); });
        }
        menu.addAction(synapsys::ui::menuIcon(u"move"), text("menu.mergePost"), this, [this, post] { pickPost(post, MAGIC_FORUM_MERGE); });
    }

    if (own || moderates) {
        menu.addSeparator();
        synapsys::ui::Menu::markDanger(menu.addAction(text("menu.deletePost"), this, [this, postId, title = synapsys::utils::cards::postOf(
                                                              messageController_->decryptForDisplay(post)).title] {
            synapsys::ui::askToConfirm(page_, text("label.deletePostTitle"), text("label.deletePostBody").arg(title), [this, postId] {
                send(MAGIC_MSG_DELETE, QJsonObject{ {"messageId", postId}, {"channelId", channel_} });
            });
        }), u"del");
    }

    if (menu.actions().isEmpty()) return;
    menu.exec(globalPos);
}

void ForumController::pickPost(const Message& post, quint32 magic) {
    if (!forumOpen() || post.id().isEmpty()) return;
    if (picker_) picker_->reject();

    const QString title = synapsys::utils::cards::postOf(messageController_->decryptForDisplay(post)).title;
    const int replies = forum::PostState::fromJson(post.card()).replies;
    const bool duplicate = magic == MAGIC_FORUM_DUPLICATE;
    auto* dialog = duplicate
        ? new ForumPostPickDialog(text("dialog.closeDuplicate.title"), text("label.closeDuplicateNote").arg(title),
                                  text("button.closeDuplicate"), qa_)
        : new ForumPostPickDialog(text("dialog.mergePost.title"), text("label.mergePostNote").arg(title),
                                  replies == 1 ? text("button.mergeOneReply") : text("button.mergeReplies").arg(replies), qa_);
    picker_ = dialog;
    pickerPost_ = post.id();
    pickerMagic_ = magic;

    auto ask = [this](const QString& query) {
        QJsonObject request{ {"channelId", channel_}, {"sort", forum::sortKey(forum::Sort::Activity)}, {"offset", 0} };
        request["query"] = query;
        request["for"] = QStringLiteral("pick");
        send(MAGIC_FORUM_LIST, request);
    };
    connect(dialog, &ForumPostPickDialog::queryChanged, this, ask);
    connect(dialog, &QDialog::accepted, this, [this, dialog, magic, postId = post.id(), channel = channel_] {
        if (channel != channel_ || dialog->picked().isEmpty()) return;
        if (magic == MAGIC_FORUM_DUPLICATE) {
            send(MAGIC_FORUM_DUPLICATE, QJsonObject{ {"postId", postId}, {"originalId", dialog->picked()} });
        } else {
            mergeInto_ = dialog->picked();
            send(MAGIC_FORUM_MERGE, QJsonObject{ {"postId", postId}, {"intoId", dialog->picked()} });
        }
    });

    synapsys::ui::Overlay::open(dialog, page_->window());
    ask(QString());
}

void ForumController::pickerPage(const QJsonObject& page) {
    if (!picker_ || page["channelId"].toString() != channel_ || page["offset"].toInt() != 0 || !page["tag"].toString().isEmpty()
        || page["query"].toString() != picker_->query())
        return;

    QVector<ForumPostPickDialog::Choice> choices;
    for (const QJsonValue& v : page["posts"].toArray()) {
        const Message sealed = Message::fromJsonObject(v.toObject());
        if (sealed.kind() != forum::kForum || sealed.id().isEmpty() || sealed.id() == pickerPost_) continue;
        const forum::PostState state = forum::PostState::fromJson(sealed.card());

        // A duplicate's original is a post that is not one itself.
        if (pickerMagic_ == MAGIC_FORUM_DUPLICATE && state.duplicateOf != 0) continue;

        ForumPostPickDialog::Choice c;
        c.id = sealed.id();
        c.title = synapsys::utils::cards::postOf(messageController_->decryptForDisplay(sealed)).title;
        c.solved = state.solutionId != 0;
        c.replies = state.replies;
        choices.append(c);
        if (choices.size() >= 20) break;
    }
    picker_->setChoices(picker_->query(), choices);
}

void ForumController::showSimilar(const QJsonObject& answer) {
    if (!writing_ || answer["channelId"].toString() != channel_) return;

    QVector<ForumPostDialog::Similar> posts;
    for (const QJsonValue& v : answer["posts"].toArray()) {
        const Message sealed = Message::fromJsonObject(v.toObject());
        if (sealed.kind() != forum::kForum || sealed.id().isEmpty()) continue;
        if (synapsys::network::BlockedUsers::instance().contains(QString::number(sealed.userId()))) continue;

        const forum::PostState state = forum::PostState::fromJson(sealed.card());
        ForumPostDialog::Similar p;
        p.id = sealed.id();
        p.title = synapsys::utils::cards::postOf(messageController_->decryptForDisplay(sealed)).title;
        p.solved = state.solutionId != 0;
        p.replies = state.replies;
        if (!p.title.isEmpty()) posts.append(p);
    }
    writing_->setSimilar(answer["title"].toString(), posts);
}

void ForumController::vote(const QModelIndex& index) {
    if (!threadController_->forumOpen() || !index.isValid()) return;
    const QString reply = index.data(UiMessageModel::MessageIdRole).toString();
    if (reply.isEmpty()) return;
    send(MAGIC_FORUM_VOTE, QJsonObject{ {"replyId", reply}, {"on", !index.data(UiMessageModel::AnswerVotedRole).toBool()} });
}

void ForumController::chooseAnswerOrder(const QRect& globalRect) {
    if (!threadController_->forumOpen()) return;

    synapsys::ui::Menu menu(page_);
    QAction* votes = menu.addAction(text("menu.answersByVotes"), this, [this] {
        threadController_->setAnswerOrder(ThreadController::AnswerOrder::Votes);
    });
    QAction* newest = menu.addAction(text("menu.answersNewest"), this, [this] {
        threadController_->setAnswerOrder(ThreadController::AnswerOrder::Newest);
    });
    votes->setCheckable(true);
    newest->setCheckable(true);
    const bool byVotes = threadController_->answerOrder() == ThreadController::AnswerOrder::Votes;
    votes->setChecked(byVotes);
    newest->setChecked(!byVotes);
    menu.exec(globalRect.bottomLeft() + QPoint(0, 4));
}

void ForumController::extendReplyMenu(QMenu& menu, const QModelIndex& index) {
    if (!threadController_->forumOpen()) return;
    const Message& post = threadController_->forumPost();
    if (!mayManagePost(post) || index.data(UiMessageModel::ForumStateRole).isValid()) return;

    // A reply, not a notice.
    if (index.data(UiMessageModel::DividerRole).toBool() || index.data(UiMessageModel::DeletedRole).toBool()) return;

    const QString reply = index.data(UiMessageModel::MessageIdRole).toString();
    const quint64 solution = forum::PostState::fromJson(post.card()).solutionId;

    if (solution != 0 && QString::number(solution) == reply)
        menu.addAction(synapsys::ui::menuIcon(u"close"), qa_ ? text("menu.unacceptAnswer") : text("menu.unmarkSolution"), this, [this, id = post.id()] {
            send(MAGIC_FORUM_SOLVE, QJsonObject{ {"postId", id}, {"solutionId", "0"} });
        });
    else
        menu.addAction(synapsys::ui::menuIcon(u"check"), qa_ ? text("menu.acceptAnswer") : text("menu.markSolution"), this, [this, id = post.id(), reply] {
            send(MAGIC_FORUM_SOLVE, QJsonObject{ {"postId", id}, {"solutionId", reply} });
        });
}

void ForumController::send(quint32 magic, const QJsonObject& request) {
    if (!socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
