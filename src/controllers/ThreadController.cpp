#include "ThreadController.h"
#include "src/ui/Menu.h"

#include "src/controllers/ChannelController.h"
#include "src/controllers/ComposerController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/sources/ChannelSource.h"
#include "src/model/ChannelType.h"
#include "src/model/ThreadFromServer.h"
#include "src/model/Forum.h"
#include "src/model/Role.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/elements/Threads/ThreadListPanel.h"
#include "src/ui/components/elements/Threads/ThreadPanel.h"
#include "src/ui/components/elements/Threads/ThreadToForumDialog.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/ChannelTreeView.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/shared/NCCrypt.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QDialog>
#include <QJsonDocument>
#include <QLocale>
#include <QMenu>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <utility>

namespace synapsys::controller {

using synapsys::model::Thread;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("ThreadController", key); }

    /** @brief How many pages back a jump looks for its message before giving up. */
    constexpr int kJumpPages = 20;

    /** @brief The most thread ids asked about in one request, as the server takes them. */
    constexpr int kLookupBatch = synapsys::model::kThreadPageSize;

    /** @return The thread a forum post's replies are in: as its message says, or its state. */
    QString threadOfPost(const synapsys::model::Message& post) {
        if (!post.threadId().isEmpty()) return post.threadId();
        const quint64 id = synapsys::model::forum::PostState::fromJson(post.card()).threadId;
        return id != 0 ? QString::number(id) : QString();
    }

    /** @return The permission that moderates @p thread: a private one's own. */
    synapsys::model::Permission managing(const synapsys::model::Thread& thread) {
        return thread.isPrivate ? synapsys::model::ManagePrivateThreads : synapsys::model::ManagePublicThreads;
    }

    /** @return A thread's name as it may be sent: one line, trimmed, no longer than a name may be. */
    QString cleanThreadName(QString name) {
        name.replace(QLatin1Char('\n'), QLatin1Char(' ')).replace(QLatin1Char('\r'), QLatin1Char(' '));
        return name.simplified().left(synapsys::model::kThreadNameMax);
    }
}

ThreadController::ThreadController(const ControllerContext& context, QObject* parent)
    : QObject(parent), context_(context) {
    Q_ASSERT(context_.page && context_.ui && context_.messages && context_.socket && context_.session && context_.channels && context_.prompts);

    panel_ = context_.page->threadPanel();
    list_ = context_.page->threadListPanel();
    model_ = new UiMessageModel(this);

    // Names, pictures and roles are the channel list's: the same people.
    model_->followContextOf(context_.ui->getMessageModel());

    // What may be done in it is what its channel allows.
    context_.ui->bindMessageList(panel_->view(), model_, panel_->input(), [this] { return openParentId(); }, false);
    delegate_ = static_cast<UiMessageDelegate*>(panel_->view()->itemDelegate());

    // A thread's messages are not pinned: its channel's pins are the channel's.
    delegate_->setCanPinMessages(false);
    panel_->input()->setEnabled(false);

    // Threads go quiet without anything said: now and then the tree is told.
    quietTimer_ = new QTimer(this);
    quietTimer_->setInterval(15 * 60 * 1000);
    connect(quietTimer_, &QTimer::timeout, this, [this] {
        for (const Thread& t : std::as_const(threads_)) syncTreeRow(t);
    });
    quietTimer_->start();
}

quint64 ThreadController::openParentId() const {
    return open_ == 0 ? 0 : threads_.value(open_).channelId;
}

void ThreadController::connectSignals() {
    Q_ASSERT(composer_);
    Ui::ChatPage* ui = context_.page->form();

    // --- What the server says ---------------------------------------------
    // Queued: after the tree is rebuilt, and after ChannelController has
    // moved off a channel that is gone.
    connect(context_.messages, &MessageController::channelsLoaded, this, &ThreadController::onTreeLoaded, Qt::QueuedConnection);
    connect(context_.messages, &MessageController::threadCreated, this, [this](const Thread& t) {
        if (!remember(t)) return;

        // Started here: opened, to write the first message.
        open(QString::number(t.id));
    });
    connect(context_.messages, &MessageController::threadChanged, this, [this](const Thread& changed, const QString& op) {
        // A private thread this account is not in, or no longer: only that it is there.
        if (changed.hidden) {
            hide(changed);
            return;
        }
        hidden_.remove(changed.id);

        // News of activity leaves the followers out, as the list grows with the thread: they stay as known.
        Thread t = changed;
        if (op == QLatin1String("activity")) t.followers = threads_.value(t.id).followers;
        if (!remember(t)) return;

        if (op == QLatin1String("created") && t.starterMessageId != 0)
            context_.ui->getMessageModel()->setThreadOf(QString::number(t.starterMessageId), QString::number(t.id));
        context_.ui->getMessageModel()->refreshThreadChips();
        if (t.id == open_) {
            refreshHeader();
            applyPermissions();
        }
        if (op == QLatin1String("created") && t.channelId == context_.session->currentChannelId()
            && context_.page->isShown(ChatPage::RightPanel::Threads)) showList();
    });
    // Mentions in a private thread of people not in it: nobody was told, so the sender is.
    connect(context_.messages, &MessageController::threadMentionsUnreached, this,
            [this](const QString& threadId, const QVector<quint64>& userIds) {
        const auto it = threads_.constFind(threadId.toULongLong());
        if (it == threads_.constEnd()) return;

        QStringList names;
        for (quint64 id : userIds)
            if (const auto person = roster_.constFind(id); person != roster_.constEnd()) names << person->name;
        if (names.isEmpty()) return;

        const QString body = mayChangePeople(*it) ? text("label.threadUnreachedAdd") : text("label.threadUnreachedAsk");
        context_.prompts->info(text("messageBox.threadUnreached.title"), body.arg(QLocale().createSeparatedList(names), it->name));
    });

    // Who is on the server, for putting in a private thread.
    connect(context_.messages, &MessageController::rosterReset, this, [this](const model::Roster& roster) {
        roster_.clear();
        for (const model::RosterMember& m : roster)
            if (m.active) roster_.insert(m.userId, { m.userId, m.shownName(), m.displayName.isEmpty() ? QString() : m.username });
    });
    connect(context_.messages, &MessageController::rosterChanged, this,
            [this](const QVector<model::RosterMember>& changed, const QVector<quint64>& removed) {
        for (const quint64 id : removed) roster_.remove(id);
        for (const model::RosterMember& m : changed) {
            if (m.active) roster_.insert(m.userId, { m.userId, m.shownName(), m.displayName.isEmpty() ? QString() : m.username });
            else roster_.remove(m.userId);
        }
    });

    connect(context_.messages, &MessageController::threadDeleted, this, [this](const QString& threadId, const QString&) {
        const quint64 id = threadId.toULongLong();
        if (id == 0) return;

        if (id == open_) close();
        removeTreeRow(id);
        threads_.remove(id);
        context_.session->forgetThread(id);

        // Its first message starts nothing any more.
        UiMessageModel* channel = context_.ui->getMessageModel();
        for (const synapsys::model::Message& m : channel->messages())
            if (m.threadId() == threadId) channel->setThreadOf(m.id(), QString());
    });
    // Asked too often for the moment: the chips ask again once they may (the list's source asks for its own page).
    connect(context_.messages, &MessageController::requestRefusedForNow, this,
            [this](quint32 responseMagic, const QString&, int retryAfterSeconds) {
        if (responseMagic != MAGIC_THREAD_LIST_RESPONSE) return;

        QTimer::singleShot(std::clamp(retryAfterSeconds, 1, 60) * 1000, this, [this] {
            // Ids asked about and never answered are asked about again; known ones stay known.
            askedById_.clear();
            lookUpUnknownThreads();
        });
    });

    // A page of the open thread refused: paging may ask again, and a first page is asked for again.
    connect(context_.messages, &MessageController::channelHistoryFailed, this,
            [this](const QString& channelId, const QString& error, int retryAfterSeconds) {
        if (open_ == 0 || channelId != QString::number(open_)) return;

        loadingOlder_ = false;
        if (error != QLatin1String("RATE_LIMITED") || !model_->messages().isEmpty()) return;

        const quint64 thread = open_;
        QTimer::singleShot(std::clamp(retryAfterSeconds, 1, 60) * 1000, this, [this, thread] {
            if (open_ == thread && model_->messages().isEmpty()) requestHistory(false);
        });
    });

    connect(context_.messages, &MessageController::threadsListed, this,
            [this](const QString& channelId, int offset, const QVector<Thread>& threads, bool) {
        for (const Thread& t : threads) {
            if (QString::number(t.channelId) != channelId) continue;
            if (t.hidden) {
                hide(t);
                continue;
            }
            remember(t);
        }
        if (offset >= 0) return;

        // Asked for by id: the chips can say what they are now, and one waiting opens.
        context_.ui->getMessageModel()->refreshThreadChips();
        if (pendingOpen_ != 0 && threads_.contains(pendingOpen_)) {
            const quint64 id = std::exchange(pendingOpen_, 0);
            open(QString::number(id));
        }
    });
    connect(context_.messages, &MessageController::threadMovedToForum, this,
            [this](const QString&, const QString& forumId, const QString& postId) { emit messageWanted(forumId, postId); });

    // A forum's tags, for the thread being turned into one of its posts.
    connect(context_.messages, &MessageController::forumSettingsReceived, this, [this](const QJsonObject& settings) {
        const QString forum = settings["channelId"].toString();
        if (!toForum_ || forum != toForum_->forumId() || !context_.messages->hasChannelKey(forum)) return;

        model::forum::SettingsText words;
        try {
            const QString sealed = settings["content"].toString();
            if (!sealed.isEmpty())
                words = model::forum::SettingsText::fromJson(QJsonDocument::fromJson(QByteArray::fromStdString(
                    NCCrypt(context_.messages->getChannelKey(forum)).msgDecrypt(sealed.toStdString()))).object());
        } catch (const std::exception&) {}
        const QJsonArray ids = settings["tagIds"].toArray();
        QVector<QPair<QString, QString>> tags;
        for (const auto& t : std::as_const(words.tags))
            if (ids.contains(t.id)) tags.append({ t.id, t.name });
        toForum_->setTags(forum, tags);
    });

    connect(context_.messages, &MessageController::threadRefused, this, [this](const QString& error) {
        pendingOpen_ = 0;
        context_.prompts->warn(text("messageBox.threadFailed.title"), error);
    });

    // --- The open thread's messages ---------------------------------------
    connect(context_.messages, &MessageController::channelHistoryReceived, this,
            [this](const QString& channelId, const QVector<synapsys::model::Message>& messages, bool hasMore) {
        if (open_ == 0 || channelId != QString::number(open_)) return;

        QList<synapsys::model::Message> page = forDisplay(messages);

        // What arrived live while the page was on its way stays, after it.
        QSet<QString> inPage;
        for (const auto& m : page) inPage.insert(m.id());
        for (const auto& live : model_->messages()) if (!inPage.contains(live.id())) page.append(live);

        model_->setMessages(page);
        hasOlder_ = hasMore;
        loadingOlder_ = false;
        startReached_ = !hasMore;
        showLead();

        // A forum post is read from its question down; a conversation from its newest.
        if (forum_) panel_->view()->scrollToTop();
        else panel_->view()->scrollToBottom();

        // A question's answers, all of them, before they are put in order.
        if (answering()) {
            ordered_ = false;
            continueAnswers();
        }
        continueJump();
    });
    connect(context_.messages, &MessageController::olderMessagesReceived, this,
            [this](const QString& channelId, const QVector<synapsys::model::Message>& messages, bool hasMore) {
        if (open_ == 0 || channelId != QString::number(open_)) return;

        loadingOlder_ = false;
        hasOlder_ = hasMore;
        model_->prependMessages(forDisplay(messages));
        startReached_ = !hasMore;
        showLead();
        if (answering() && !ordered_) continueAnswers();
        continueJump();
    });
    connect(context_.messages, &MessageController::channelMessageArrived, this, [this](const synapsys::model::Message& m) {
        if (open_ == 0 || m.channelId() != QString::number(open_)) return;
        if (m.content().isEmpty() && !m.deleted() && m.kind().isEmpty()) return;

        QScrollBar* bar = panel_->view()->verticalScrollBar();
        const bool atEnd = bar->value() >= bar->maximum() - 4;
        model_->addMessage(context_.messages->decryptForDisplay(m));

        // A new answer, newest first: at the top of them, where the reader is left.
        if (answering() && ordered_ && order_ == AnswerOrder::Newest) {
            orderAnswers(true);
            return;
        }

        // Written here, or read at its end: the newest stays in view.
        if (atEnd || m.userId() == static_cast<quint64>(context_.session->user().userId())) panel_->view()->scrollToBottom();
    });
    connect(context_.messages, &MessageController::messageEdited, this,
            [this](const QString& messageId, const QString& content, const QString& channelId) {
        // A forum post's own words, changed: at the top of its replies, and as known.
        if (forumOpen() && messageId == lead_.id() && channelId == lead_.channelId()) {
            lead_.setContent(content);
            lead_.setEdited(true);
            synapsys::model::Message sealed;
            sealed.setChannelId(channelId);
            sealed.setContent(content);
            model_->editMessage(messageId, context_.messages->decryptForDisplay(sealed).content());
            return;
        }

        if (open_ == 0 || channelId != QString::number(open_)) return;

        synapsys::model::Message sealed;
        sealed.setChannelId(channelId);
        sealed.setContent(content);
        model_->editMessage(messageId, context_.messages->decryptForDisplay(sealed).content());
    });
    connect(context_.messages, &MessageController::messageDeleted, this,
            [this](const QString& messageId, const QString& channelId, bool) {
        // A forum post deleted takes its replies with it.
        if (forumOpen() && messageId == lead_.id()) { close(); return; }
        if (open_ != 0 && channelId == QString::number(open_)) model_->deleteMessage(messageId);
    });
    connect(context_.messages, &MessageController::reactionChanged, this,
            [this](const QString& channelId, const QString& messageId, const QString& key, quint64 userId, bool on) {
        const bool lead = forumOpen() && messageId == lead_.id() && channelId == lead_.channelId();
        if (lead) lead_.setReaction(key, userId, on);
        if (lead || (open_ != 0 && channelId == QString::number(open_))) model_->setReaction(messageId, key, userId, on);
    });
    connect(context_.messages, &MessageController::reactionCleared, this,
            [this](const QString& channelId, const QString& messageId, const QString& key) {
        const bool lead = forumOpen() && messageId == lead_.id() && channelId == lead_.channelId();
        if (lead) {
            QVector<model::Reaction> reactions = lead_.reactions();
            reactions.erase(std::remove_if(reactions.begin(), reactions.end(), [&key](const auto& r) { return r.key == key; }),
                            reactions.end());
            lead_.setReactions(reactions);
        }
        if (lead || (open_ != 0 && channelId == QString::number(open_))) model_->clearReaction(messageId, key);
    });
    connect(panel_->view()->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (value != panel_->view()->verticalScrollBar()->minimum()) return;
        if (!openedShown_) requestHistory(true);
        else if (opened_) opened_->loadOlderReplies();
    });

    // --- Where a thread is opened and started from --------------------------
    connect(context_.channels, &ChannelController::threadRowActivated, this, &ThreadController::open);
    connect(context_.ui, &UiController::threadOpenRequested, this, &ThreadController::open);
    connect(context_.ui, &UiController::threadCreateRequested, this, &ThreadController::startFromMessage);

    auto* channelDelegate = ui->listMessages->ownDelegate();
    connect(channelDelegate, &UiMessageDelegate::threadChipClicked, this, &ThreadController::open);
    channelDelegate->setThreadInfoProvider([this](const QString& threadId) {
        UiMessageDelegate::ThreadInfo info;
        const auto it = threads_.constFind(threadId.toULongLong());
        info.hidden = it == threads_.constEnd() && hidden_.contains(threadId.toULongLong());
        if (it == threads_.constEnd()) return info;
        info.name = it->name;
        info.messages = it->messageCount;
        info.lastActivity = it->lastActivity;
        return info;
    });

    // The chips of threads not known yet: asked about once the messages are in.
    UiMessageModel* channelModel = context_.ui->getMessageModel();
    // Only the rows that came in are looked at: a busy channel does not pay for every row it holds per message.
    auto scheduleLookup = [this] {
        if (lookupScheduled_) return;
        lookupScheduled_ = true;
        QMetaObject::invokeMethod(this, [this] { lookupScheduled_ = false; sendUnknownThreads(); }, Qt::QueuedConnection);
    };
    connect(channelModel, &QAbstractItemModel::modelReset, this, [this, scheduleLookup] {
        collectUnknownThreads(0, -1);
        scheduleLookup();
    });
    connect(channelModel, &QAbstractItemModel::rowsInserted, this, [this, scheduleLookup](const QModelIndex&, int first, int last) {
        collectUnknownThreads(first, last);
        scheduleLookup();
    });

    connect(context_.page->button(ChatPage::RightPanel::Threads), &QToolButton::clicked, this, [this] {
        if (context_.page->isShown(ChatPage::RightPanel::Threads)) closeList();
        else showList();
    });
    connect(list_, &ThreadListPanel::closeRequested, this, &ThreadController::closeList);
    connect(list_, &ThreadListPanel::openRequested, this, [this](const QString& threadId) {
        QPointer<ThreadSource> source = listened_.get();
        closeList();
        if (!source || !source->openThread(threadId)) open(threadId);
    });
    connect(list_, &ThreadListPanel::startRequested, this, &ThreadController::startNew);
    connect(list_, &ThreadListPanel::moreWanted, this, [this] { if (listened_) listened_->loadMore(list_->shownCount()); });
    connect(panel_, &ThreadPanel::closeRequested, this, &ThreadController::close);
    connect(panel_, &ThreadPanel::menuRequested, this, &ThreadController::showMenu);

    // A reply's preview leads to what it answers, when the thread has it loaded.
    connect(delegate_, &UiMessageDelegate::replyPreviewClicked, this, [this](const QModelIndex& index) {
        const int row = model_->rowForMessageId(index.data(UiMessageModel::ReplyRefRole).toString());
        if (row < 0) return;
        panel_->view()->flash(model_->index(row));
    });

    // Replies to what is not loaded: their parents looked up, as the channel's are.
    auto scheduleRefs = [this] {
        if (refsScheduled_) return;
        refsScheduled_ = true;
        QMetaObject::invokeMethod(this, [this] { refsScheduled_ = false; sendReplyParents(); }, Qt::QueuedConnection);
    };
    connect(model_, &QAbstractItemModel::modelReset, this, [this, scheduleRefs] {
        collectReplyParents(0, -1);
        scheduleRefs();
    });
    connect(model_, &QAbstractItemModel::rowsInserted, this, [this, scheduleRefs](const QModelIndex&, int first, int last) {
        collectReplyParents(first, last);
        scheduleRefs();
    });

    connect(context_.messages, &MessageController::messagesLookedUp, this,
            [this](const QVector<synapsys::model::Message>& messages, const QStringList& missing) {
        if (open_ == 0) return;

        QList<synapsys::model::Message> plain;
        plain.reserve(messages.size());
        for (const auto& m : messages) plain.append(context_.messages->decryptForDisplay(m));
        model_->addReferencedMessages(plain);
        model_->markReferencesMissing(missing);
    });

    // --- Leaving -----------------------------------------------------------
    auto placeChanged = [this] {
        const quint64 channel = context_.session->currentChannelId();
        const bool inChannel = context_.session->currentDmPeerId().isEmpty() && channel != 0;

        context_.page->button(ChatPage::RightPanel::Threads)->setEnabled(threads() != nullptr);
        closeList();
        follow(threads());

        // A thread stays open only beside its own channel.
        if (open_ != 0 && (!inChannel || channel != openParentId())) close();
    };
    connect(context_.session, &session::ClientSession::currentChannelChanged, this, placeChanged);
    connect(context_.session, &session::ClientSession::currentDmPeerChanged, this, placeChanged);
    connect(context_.session, &session::ClientSession::placeChanged, this, placeChanged);
    connect(context_.session, &session::ClientSession::cleared, this, [this, placeChanged] {
        close();
        threads_.clear();
        hidden_.clear();
        askedById_.clear();
        unknownIds_.clear();
        pendingOpen_ = 0;
        placeChanged();
    });
    connect(context_.session, &session::ClientSession::permissionsChanged, this, [this, placeChanged] {
        placeChanged();
        applyPermissions();
    });
    connect(context_.session, &session::ClientSession::rulesChanged, this, &ThreadController::applyPermissions);
    connect(context_.session, &session::ClientSession::userChanged, this, [this](const synapsys::model::User& user) {
        delegate_->setCurrentUsername(user.username());
        panel_->view()->viewport()->update();
    });
}

// --- The threads known, and the tree ----------------------------------------

bool ThreadController::remember(const Thread& thread) {
    // Under a channel this account sees, never a channel itself, never a thread under a thread.
    if (thread.id == 0 || thread.channelId == 0 || thread.id == thread.channelId) return false;
    if (context_.session->channelPermissions(thread.channelId) == 0 && !channelItem(thread.channelId)) return false;
    if (context_.session->threadParent(thread.channelId) != 0) return false;

    const auto known = threads_.constFind(thread.id);
    if (known != threads_.constEnd() && known->channelId != thread.channelId) return false;

    threads_.insert(thread.id, thread);
    context_.session->noteThread(thread.id, thread.channelId);
    context_.messages->noteThreadParent(QString::number(thread.id), QString::number(thread.channelId));
    syncTreeRow(thread);
    return true;
}

void ThreadController::onTreeLoaded(const QJsonArray& tree) {
    // What the tree carries now; the open one is kept while its channel is.
    const Thread open = threads_.value(open_);
    const QHash<quint64, Thread> before = std::exchange(threads_, {});

    for (const QJsonValue& cat : tree) {
        for (const QJsonValue& ch : cat.toObject()["channels"].toArray()) {
            const quint64 channelId = ch.toObject()["id"].toString().toULongLong();
            for (const QJsonValue& v : ch.toObject()["threads"].toArray()) {
                Thread t = synapsys::model::threadFromServer(v.toObject());
                // Each under the channel that carries it, whatever it says of itself.
                if (t.channelId != channelId) continue;
                remember(t);
            }
        }
    }

    // The tree carries the followed and the lately active ones; older ones were learned by id and stay known,
    // or their chips would read "unknown thread" after every change of the channels.
    for (const Thread& t : before)
        if (!threads_.contains(t.id)) remember(t);

    if (open_ != 0 && !threads_.contains(open_)) {
        if (open.id != 0 && remember(open)) syncTreeRow(open);
        else close();
    }

    if (open_ != 0) {
        context_.page->form()->channelTree->setActiveThreadId(open_);
        refreshHeader();
        applyPermissions();
    }

    context_.ui->getMessageModel()->refreshThreadChips();
}

QStandardItem* ThreadController::channelItem(quint64 channelId) const {
    if (channelId == 0) return nullptr;

    const QString id = QString::number(channelId);
    QStandardItemModel* channels = context_.ui->getChannelModel();
    for (int cat = 0; cat < channels->rowCount(); ++cat) {
        QStandardItem* category = channels->item(cat);
        for (int r = 0; r < category->rowCount(); ++r)
            if (category->child(r)->data(PersistentIdRole).toString() == id) return category->child(r);
    }

    return nullptr;
}

bool ThreadController::selectChannel(quint64 channelId) {
    QStandardItem* item = channelItem(channelId);
    if (!item) return false;
    context_.page->form()->channelTree->setCurrentIndex(item->index());
    return true;
}

void ThreadController::syncTreeRow(const Thread& thread) {
    QStandardItem* channel = channelItem(thread.channelId);
    if (!channel) return;

    const QString id = QString::number(thread.id);
    const quint64 me = static_cast<quint64>(context_.session->user().userId());

    // A forum's posts, a list's items and a media channel's are found where they are: their threads
    // are never in the tree, as the server leaves them out of it too.
    const model::ChannelType type = context_.session->channelType(thread.channelId);
    const bool apart = type == model::ChannelType::Forum || type == model::ChannelType::List || type == model::ChannelType::Media;
    const bool shown = !apart && (thread.id == open_ || thread.shownTo(me, QDateTime::currentDateTimeUtc()));

    int at = -1;
    for (int r = 0; r < channel->rowCount(); ++r)
        if (channel->child(r)->data(PersistentIdRole).toString() == id) { at = r; break; }

    if (!shown) {
        if (at >= 0) removeTreeRow(thread.id);
        return;
    }

    if (at >= 0) {
        QStandardItem* row = channel->child(at);
        if (row->text() != thread.name) row->setText(thread.name);
        return;
    }

    auto* row = new QStandardItem(thread.name);
    row->setData(id, PersistentIdRole);
    row->setToolTip(synapsys::ui::plainToolTip(thread.name));
    row->setEditable(false);

    // The most recently active first.
    int before = channel->rowCount();
    for (int r = 0; r < channel->rowCount(); ++r) {
        const Thread other = threads_.value(channel->child(r)->data(PersistentIdRole).toString().toULongLong());
        if (other.lastActivity < thread.lastActivity) { before = r; break; }
    }

    channel->insertRow(before, row);
    context_.page->form()->channelTree->expand(channel->index());
}

void ThreadController::removeTreeRow(quint64 threadId) {
    const Thread t = threads_.value(threadId);
    QStandardItem* channel = channelItem(t.channelId);
    if (!channel) return;

    const QString id = QString::number(threadId);
    for (int r = 0; r < channel->rowCount(); ++r) {
        if (channel->child(r)->data(PersistentIdRole).toString() != id) continue;

        // Never the row in use when it goes: the tree would move to a neighbour and open it.
        ChannelTreeView* tree = context_.page->form()->channelTree;
        if (tree->currentIndex() == channel->child(r)->index()) {
            const QSignalBlocker hold(tree->selectionModel());
            tree->setCurrentIndex(channel->index());
        }

        const QSignalBlocker hold(tree->selectionModel());
        channel->removeRow(r);
        return;
    }
}

// --- Opening and closing ------------------------------------------------------

void ThreadController::open(const QString& threadId) {
    if (ThreadSource* source = threads(); source && source->openThread(threadId)) return;
    const quint64 id = threadId.toULongLong();
    if (id == 0) return;

    // A private thread this account is not in: nothing to open, only who to ask.
    if (hidden_.contains(id) && !threads_.contains(id)) {
        context_.prompts->info(text("messageBox.privateThread.title"), text("label.privateThreadNotIn"));
        return;
    }

    const auto it = threads_.constFind(id);
    if (it == threads_.constEnd()) {
        // Not known yet: asked about in the open channel, opened when the answer comes.
        const quint64 channel = context_.session->currentChannelId();
        if (channel == 0 || !context_.session->currentDmPeerId().isEmpty()) return;
        pendingOpen_ = id;
        askedById_.insert(id);
        send(MAGIC_THREAD_LIST, QJsonObject{ {"channelId", QString::number(channel)}, {"ids", QJsonArray{ threadId }} });
        return;
    }

    const Thread thread = *it;
    // Beside its channel: that one opens first, closing whatever thread was open.
    if (!context_.session->currentDmPeerId().isEmpty() || context_.session->currentChannelId() != thread.channelId) {
        if (!selectChannel(thread.channelId)) return;
        if (context_.session->currentChannelId() != thread.channelId) return;
    }

    if (open_ == id) {
        context_.page->show(ChatPage::RightPanel::Thread, true);
        panel_->input()->setFocus();
        return;
    }

    // A forum post's post, kept across the close of whatever was open before.
    const synapsys::model::Message lead = lead_;
    close();

    open_ = id;
    forum_ = context_.session->channelType(thread.channelId) == model::ChannelType::Forum;
    lead_ = forum_ && threadOfPost(lead) == threadId ? lead : synapsys::model::Message();
    startReached_ = false;
    jumpTo_.clear();
    requestedRefs_.clear();
    unknownRefs_.clear();
    syncTreeRow(thread);
    model_->clear();
    hasOlder_ = false;
    loadingOlder_ = false;

    context_.page->form()->channelTree->setActiveThreadId(forum_ ? 0 : id);
    context_.page->setThreadInMiddle(forum_);
    panel_->view()->setTopAligned(forum_);
    delegate_->setForumThread(forum_);
    ordered_ = false;
    model_->setAnswers(answering());
    delegate_->setForumAnswers(answering());
    showAnswerOrder();
    const quint64 solution = forum_ ? synapsys::model::forum::PostState::fromJson(lead_.card()).solutionId : 0;
    delegate_->setForumSolution(solution != 0 ? QString::number(solution) : QString());

    refreshHeader();
    applyPermissions();
    if (composer_) composer_->placeChanged();
    context_.page->show(ChatPage::RightPanel::Thread, true);
    requestHistory(false);
    panel_->input()->setFocus();
    emit openChanged();

    // Opened from elsewhere, as from a search: its post is asked for.
    if (forum_ && lead_.id().isEmpty() && thread.starterMessageId != 0) emit forumPostWanted(QString::number(thread.starterMessageId));
}

void ThreadController::openForumPost(const Thread& thread, const synapsys::model::Message& post) {
    if (threadOfPost(post) != QString::number(thread.id)) return;

    lead_ = post;
    if (!remember(thread)) return;

    if (open_ == thread.id) {
        updateForumPost(post);
        context_.page->show(ChatPage::RightPanel::Thread, true);
        return;
    }
    open(QString::number(thread.id));
}

void ThreadController::updateForumPost(const synapsys::model::Message& post) {
    if (!forumOpen() || threadOfPost(post) != QString::number(open_)) return;

    const bool first = lead_.id().isEmpty();
    const quint64 before = synapsys::model::forum::PostState::fromJson(lead_.card()).solutionId;
    lead_ = post;
    const auto state = synapsys::model::forum::PostState::fromJson(post.card());
    delegate_->setForumSolution(state.solutionId != 0 ? QString::number(state.solutionId) : QString());
    if (first) showLead();
    else model_->setForumState(post.id(), post.card());

    // Another answer accepted: it goes first.
    if (answering() && ordered_ && (first || before != state.solutionId)) orderAnswers(true);

    // Locked or unlocked: whether a reply may be written.
    applyPermissions();
    panel_->view()->viewport()->update();
}

void ThreadController::setForumAnswers(bool on) {
    if (on == answers_) return;
    answers_ = on;

    const bool here = forumOpen();
    model_->setAnswers(here && answers_);
    delegate_->setForumAnswers(here && answers_);
    showAnswerOrder();

    // The post open, again from its start, in the order it goes now.
    if (here) {
        ordered_ = false;
        hasOlder_ = false;
        requestHistory(false);
    }
}

void ThreadController::setAnswerOrder(AnswerOrder order) {
    if (order == order_) return;
    order_ = order;
    showAnswerOrder();
    if (answering() && ordered_) orderAnswers(false);
}

void ThreadController::setAnswerVotes(const QString& replyId, int votes, std::optional<bool> voted) {
    if (!answering()) return;
    model_->setAnswerVotes(replyId, votes, voted);
}

void ThreadController::showAnswerOrder() {
    delegate_->setAnswerOrderText(!answering() ? QString()
                                  : order_ == AnswerOrder::Votes ? text("label.answersByVotes") : text("label.answersNewest"));
    panel_->view()->viewport()->update();
}

void ThreadController::continueAnswers() {
    if (!answering() || ordered_) return;

    // Every page of them, up to as many as are put in order; the rest are not shown.
    if (hasOlder_ && model_->rowCount() < synapsys::model::forum::kMaxOrderedAnswers) {
        requestHistory(true);
        return;
    }
    orderAnswers(false);
}

void ThreadController::orderAnswers(bool keepScroll) {
    using synapsys::model::Message;
    const QString solution = [this] {
        const quint64 id = synapsys::model::forum::PostState::fromJson(lead_.card()).solutionId;
        return id != 0 ? QString::number(id) : QString();
    }();

    // The question, the accepted answer, then the rest.
    QList<Message> head, rest;
    for (const Message& m : model_->messages()) {
        if (m.id() == lead_.id()) head.prepend(m);
        else if (!solution.isEmpty() && m.id() == solution) head.append(m);
        else rest.append(m);
    }
    auto votes = [](const Message& m) { return m.kind().isEmpty() ? m.answer().value(QStringLiteral("votes")).toInt() : -1; };
    auto older = [](const Message& a, const Message& b) { return a.id().toULongLong() < b.id().toULongLong(); };
    if (order_ == AnswerOrder::Votes)
        std::stable_sort(rest.begin(), rest.end(), [&](const Message& a, const Message& b) {
            const int va = votes(a), vb = votes(b);
            return va != vb ? va > vb : older(a, b);
        });
    else
        std::stable_sort(rest.begin(), rest.end(), [&](const Message& a, const Message& b) { return older(b, a); });

    QScrollBar* bar = panel_->view()->verticalScrollBar();
    const int at = bar->value();
    model_->setMessages(head + rest);
    ordered_ = true;
    if (keepScroll) bar->setValue(at);
    else panel_->view()->scrollToTop();
}

void ThreadController::showLead() {
    if (!forumOpen() || lead_.id().isEmpty() || !startReached_) return;
    if (model_->rowForMessageId(lead_.id()) >= 0) return;
    model_->prependMessages({ context_.messages->decryptForDisplay(lead_) });
}

void ThreadController::openAt(const Thread& thread, const QString& messageId) {
    if (!remember(thread)) return;

    open(QString::number(thread.id));
    if (open_ != thread.id || messageId.isEmpty()) return;

    jumpTo_ = messageId;
    jumpPages_ = kJumpPages;
    continueJump();
}

void ThreadController::close() {
    if (openedShown_) {
        if (opened_) opened_->closeThread();
        hideOpened();
    }
    if (open_ == 0) return;

    const Thread was = threads_.value(open_);
    open_ = 0;
    forum_ = false;
    lead_ = synapsys::model::Message();
    startReached_ = false;
    delegate_->setForumThread(false);
    delegate_->setForumSolution(QString());
    jumpTo_.clear();
    model_->clear();
    hasOlder_ = false;
    loadingOlder_ = false;

    panel_->input()->setEnabled(false);
    context_.page->form()->channelTree->setActiveThreadId(0);
    if (composer_) composer_->placeChanged();
    context_.page->show(ChatPage::RightPanel::Thread, false);

    // Open, it was shown whatever its age: now as the tree shows it to everyone.
    if (was.id != 0) syncTreeRow(was);
    emit openChanged();
}

void ThreadController::follow(ThreadSource* source) {
    if (source == opened_.get()) return;
    hideOpened();
    opened_.set(source);
    if (source) connect(source, &ThreadSource::threadChanged, opened_.context(), [this] { showOpened(); });
    showOpened();
}

void ThreadController::showOpened() {
    const ThreadSource::Shown thread = opened_ ? opened_->shown() : ThreadSource::Shown{};
    if (!thread.replies) return hideOpened();
    panel_->setHubThread(thread.title, thread.line);
    if (std::exchange(openedShown_, true)) return;

    // Beside the channel as a thread of ours, its composer starting afresh for it.
    context_.page->setThreadInMiddle(false);
    context_.ui->showListModel(panel_->view(), thread.replies);
    if (composer_) composer_->placeChanged();
    context_.page->show(ChatPage::RightPanel::Thread, true);
    panel_->input()->setFocus();
}

void ThreadController::hideOpened() {
    if (!std::exchange(openedShown_, false)) return;
    context_.ui->showListModel(panel_->view(), nullptr);
    panel_->input()->clear();
    if (composer_) composer_->placeChanged();
    context_.page->show(ChatPage::RightPanel::Thread, false);
}

void ThreadController::refreshHeader() {
    const auto it = threads_.constFind(open_);
    if (it == threads_.constEnd()) return;

    const QString state = it->archived ? text("label.threadStateArchived") : it->locked ? text("label.threadStateLocked") : QString();
    panel_->setThread(it->name, context_.ui->getMessageModel()->nameForChannelId(it->channelId),
                      static_cast<int>(it->followers.size()), state.toUpper(), it->archived, it->isPrivate);
}

void ThreadController::applyPermissions() {
    const quint64 channel = openParentId();
    if (open_ == 0 || channel == 0) {
        // Another server's place (a hub) sets its thread's composer itself.
        if (context_.session->currentChannelId() != 0) panel_->input()->setEnabled(false);
        delegate_->setCanManageMessages(false);
        delegate_->setCanManageItems(false);
        return;
    }

    // A forum post locked, or closed as a duplicate: no new replies, but from whoever manages its posts.
    const bool locked = forum_ && synapsys::model::forum::PostState::fromJson(lead_.card()).locked
                     && !context_.session->canIn(channel, model::ManageForumPosts);

    // Any other thread archived: nobody writes. Locked: only whoever manages threads here.
    const Thread here = threads_.value(open_);
    const bool archived = !forum_ && here.archived;
    const bool threadLocked = !forum_ && here.locked && !context_.session->canIn(channel, managing(here));
    const bool write = context_.session->canIn(channel, model::SendMessages) && !locked && !archived && !threadLocked;
    panel_->input()->setEnabled(write);
    if (archived)
        panel_->input()->setPlaceholderText(text("placeholder.threadArchived"));
    else if (threadLocked && here.movedToPost != 0)
        panel_->input()->setPlaceholderText(text("placeholder.threadMoved"));
    else if (threadLocked)
        panel_->input()->setPlaceholderText(text("placeholder.threadLocked"));
    else if (locked)
        panel_->input()->setPlaceholderText(text("placeholder.postLocked"));
    else if (!write && context_.session->mustAgreeToRules())
        panel_->input()->setPlaceholderText(QCoreApplication::translate("AppController", "placeholder.rulesFirst.text")
            .arg(context_.ui->getMessageModel()->nameForChannelId(context_.session->rules().channel)));
    else
        panel_->input()->setPlaceholderText(forum_ && write ? text("placeholder.replyToPost")
            : QCoreApplication::translate("AppController", write ? "placeholder.threadInput.text" : "placeholder.messageInputReadOnly.text"));

    panel_->input()->setAttachmentsEnabled(write && context_.session->canIn(channel, model::AttachFiles));
    delegate_->setCanManageMessages(context_.session->canIn(channel, model::ManageMessages));

    // A forum post at the top of its replies is the forum's content to manage.
    const quint64 manageItems = model::managePermission(context_.session->channelType(channel));
    delegate_->setCanManageItems(manageItems != 0 && context_.session->canIn(channel, static_cast<model::Permission>(manageItems)));
    delegate_->setDmContext(false);
    panel_->view()->viewport()->update();
}

// --- History --------------------------------------------------------------------

void ThreadController::requestHistory(bool older) {
    if (open_ == 0 || !context_.socket->isConnected()) return;

    QJsonObject req{ {"channelId", QString::number(open_)} };
    if (older) {
        // Answers in order are all there are to show.
        if (!hasOlder_ || loadingOlder_ || (answering() && ordered_)) return;
        const QString oldest = model_->oldestMessageId();
        if (oldest.isEmpty()) return;
        loadingOlder_ = true;
        req["before"] = oldest;
        req["limit"] = answering() ? 100 : 50;
    }

    context_.socket->sendSecureRequest(MAGIC_CHANNEL_HISTORY, QJsonDocument(req).toJson(QJsonDocument::Compact));
}

QList<synapsys::model::Message> ThreadController::forDisplay(const QVector<synapsys::model::Message>& messages) const {
    QList<synapsys::model::Message> out;
    out.reserve(messages.size());
    for (const auto& m : messages) {
        // Only the thread's own; a page says where it is from, each message too.
        if (m.channelId() != QString::number(open_)) continue;
        if (m.content().isEmpty() && !m.deleted() && m.kind().isEmpty()) continue;
        out.append(context_.messages->decryptForDisplay(m));
    }

    return out;
}

void ThreadController::continueJump() {
    if (jumpTo_.isEmpty() || open_ == 0) return;

    const int row = model_->rowForMessageId(jumpTo_);
    if (row >= 0) {
        jumpTo_.clear();
        const QModelIndex at = model_->index(row);
        QMetaObject::invokeMethod(this, [this, id = at.data(UiMessageModel::MessageIdRole).toString()] {
            const int r = model_->rowForMessageId(id);
            if (r < 0) return;
            panel_->view()->flash(model_->index(r));
        }, Qt::QueuedConnection);
        return;
    }

    // Not loaded yet: further back, a page at a time, for so long.
    if (model_->rowCount() == 0) return;   // the first page is still on its way
    if (!hasOlder_ || --jumpPages_ < 0) { jumpTo_.clear(); return; }
    requestHistory(true);
}

// --- Starting, keeping and listing -------------------------------------------

void ThreadController::startFromMessage(const QModelIndex& index) {
    // A source that keeps its threads under their first post opens it at once (a hub's Reply in thread).
    if (ThreadSource* source = threads(); source && index.isValid() && source->openThread(index.data(UiMessageModel::MessageIdRole).toString())) {
        if (composer_) composer_->placeChanged();
        return;
    }
    if (!index.isValid() || index.model() != context_.ui->getMessageModel()) return;
    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    if (messageId.isEmpty() || !index.data(UiMessageModel::ThreadIdRole).toString().isEmpty()) return;

    // Its first words, as a name to start from.
    UiMessageModel* model = context_.ui->getMessageModel();
    const QString excerpt = MessageDocument::plainExcerpt(index.data(UiMessageModel::ContentRole).toString(),
        [model](quint64 id) { return model->nameForUserId(id); }, 60,
        [model](quint64 id) { return model->nameForChannelId(id); },
        [model](quint64 id) { return model->nameForRoleId(id); });
    askAndStart(messageId, cleanThreadName(excerpt));
}

void ThreadController::commentOn(const QModelIndex& index) {
    if (!index.isValid() || index.model() != context_.ui->getMessageModel()) return;
    commentOnMessage(index.data(UiMessageModel::MessageIdRole).toString(), index.data(UiMessageModel::ThreadIdRole).toString(),
                     index.data(UiMessageModel::PostTitleRole).toString());
}

void ThreadController::commentOnMessage(const QString& messageId, const QString& threadId, const QString& title) {
    if (!threadId.isEmpty()) { open(threadId); return; }

    const quint64 channel = context_.session->currentChannelId();
    if (messageId.isEmpty() || channel == 0 || !context_.sources->can(ChannelAction::Post)) return;

    // Started, it opens by itself once the server says so.
    const QString name = cleanThreadName(title);
    send(MAGIC_THREAD_CREATE, QJsonObject{ {"channelId", QString::number(channel)},
                                           {"name", name.isEmpty() ? text("label.commentsName") : name},
                                           {"messageId", messageId} });
}

void ThreadController::startNew() {
    askAndStart(QString(), QString());
}

void ThreadController::askAndStart(const QString& messageId, const QString& suggestion) {
    const quint64 channel = context_.session->currentChannelId();
    if (channel == 0 || !context_.session->currentDmPeerId().isEmpty() || !model::holdsMessages(context_.session->channelType(channel))
        || context_.session->threadParent(channel) != 0 || !context_.sources->can(ChannelAction::Post))
        return;

    // A chat channel's thread may be private; a post's or an item's comments are its readers'.
    const quint64 me = static_cast<quint64>(context_.session->user().userId());
    auto* dialog = new ThreadStartDialog(context_.session, people(), context_.ui->getMessageModel()->nameForChannelId(channel), suggestion,
                                         model::takesChat(context_.session->channelType(channel)), me);
    connect(dialog, &QDialog::accepted, this, [this, dialog, channel, messageId] {
        const QString name = cleanThreadName(dialog->name());

        // Still where it was asked for.
        if (name.isEmpty() || context_.session->currentChannelId() != channel) return;

        QJsonObject req{ {"channelId", QString::number(channel)}, {"name", name} };
        if (!messageId.isEmpty()) req["messageId"] = messageId;
        if (dialog->isPrivate()) {
            QJsonArray roles, members;
            for (quint64 id : dialog->roles()) roles.append(QString::number(id));
            for (quint64 id : dialog->members()) members.append(QString::number(id));
            req["private"] = true;
            req["roles"] = roles;
            req["members"] = members;
        }
        send(MAGIC_THREAD_CREATE, req);
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void ThreadController::showMenu() {
    const auto it = threads_.constFind(open_);
    if (it == threads_.constEnd()) return;

    const Thread thread = *it;
    const quint64 me = static_cast<quint64>(context_.session->user().userId());
    const bool following = thread.followers.contains(me);
    const bool manage = context_.session->canIn(thread.channelId, managing(thread));
    const bool forum = context_.session->channelType(thread.channelId) == model::ChannelType::Forum;

    synapsys::ui::Menu menu(panel_);
    menu.addAction(synapsys::ui::menuIcon(following ? u"mute" : u"bell"), following ? text("menu.unfollowThread") : text("menu.followThread"), this, [this, id = thread.id, following] {
        send(MAGIC_THREAD_FOLLOW, QJsonObject{ {"threadId", QString::number(id)}, {"on", !following} });
    });

    // A private thread's people: shown to everyone in it, changed by its starter or a moderator.
    if (thread.isPrivate)
        menu.addAction(synapsys::ui::menuIcon(u"members"), text("menu.threadPeople"), this, &ThreadController::showPeople);

    if (thread.createdBy == me || manage) {
        menu.addAction(synapsys::ui::menuIcon(u"edit"), text("menu.renameThread"), this, [this, id = thread.id, name = thread.name] {
            synapsys::ui::askForText(context_.page, text("label.renameThreadTitle"), text("label.threadNameLabel"), name,
                                     [this, id](const QString& typed) {
                const QString renamed = cleanThreadName(typed);
                if (renamed.isEmpty() || !threads_.contains(id)) return;
                send(MAGIC_THREAD_RENAME, QJsonObject{ {"threadId", QString::number(id)}, {"name", renamed} });
            });
        });
    }

    // Locked or archived, by its starter for their own unless a manager made it so, or by whoever manages threads.
    // A forum post's replies have the post's own lock.
    if (!forum && (thread.createdBy == me || manage)) {
        menu.addSeparator();
        if (manage || !(thread.locked && thread.lockedByManager)) {
            if (!thread.locked || thread.movedToPost == 0)
                menu.addAction(synapsys::ui::menuIcon(u"lock"), thread.locked ? text("menu.unlockThread") : text("menu.lockThread"), this,
                               [this, id = thread.id, on = !thread.locked] {
                    send(MAGIC_THREAD_LOCK, QJsonObject{ {"threadId", QString::number(id)}, {"on", on} });
                });
        }
        if (manage || !(thread.archived && thread.archivedByManager))
            menu.addAction(synapsys::ui::menuIcon(u"inbox"), thread.archived ? text("menu.unarchiveThread") : text("menu.archiveThread"), this,
                           [this, id = thread.id, on = !thread.archived] {
                send(MAGIC_THREAD_ARCHIVE, QJsonObject{ {"threadId", QString::number(id)}, {"on", on} });
            });
    }

    // Into a forum post, once; and to that post, after.
    if (!forum && thread.movedToPost != 0) {
        menu.addAction(synapsys::ui::menuIcon(u"open"), text("menu.openForumPost"), this,
                       [this, forumId = thread.movedToChannel, postId = thread.movedToPost] {
            emit messageWanted(QString::number(forumId), QString::number(postId));
        });
    } else if (!forum && manage && !thread.isPrivate) {
        menu.addAction(synapsys::ui::menuIcon(u"channel-types/forum"), text("menu.threadToForum"), this, &ThreadController::askToForum);
    }

    // Put in it by name: may go.
    if (thread.isPrivate && thread.members.contains(me)) {
        menu.addSeparator();
        menu.addAction(synapsys::ui::menuIcon(u"leave"), text("menu.leaveThread"), this, [this, id = thread.id, name = thread.name] {
            synapsys::ui::askToConfirm(context_.page, text("label.leaveThreadTitle"), text("label.leaveThreadBody").arg(name), [this, id] {
                if (threads_.contains(id)) send(MAGIC_THREAD_AUDIENCE, QJsonObject{ {"threadId", QString::number(id)}, {"leave", true} });
            });
        });
    }

    // A forum post's replies are deleted with the post, from the forum.
    if (manage && !forum) {
        menu.addSeparator();
        synapsys::ui::Menu::markDanger(menu.addAction(text("menu.deleteThread"), this, [this, id = thread.id, name = thread.name] {
            synapsys::ui::askToConfirm(context_.page, text("label.deleteThreadTitle"), text("label.deleteThreadBody").arg(name), [this, id] {
                if (threads_.contains(id)) send(MAGIC_THREAD_DELETE, QJsonObject{ {"threadId", QString::number(id)} });
            });
        }), u"del");
    }

    QWidget* anchor = panel_->menuButton();
    menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
}

void ThreadController::askToForum() {
    const auto it = threads_.constFind(open_);
    if (it == threads_.constEnd()) return;
    const Thread thread = *it;

    // The forums this account may post in, by name.
    QVector<QPair<QString, QString>> forums;
    UiMessageModel* names = context_.ui->getMessageModel();
    for (quint64 id : context_.session->channelIds())
        if (context_.session->channelType(id) == model::ChannelType::Forum && context_.session->threadParent(id) == 0
            && context_.session->canIn(id, model::ViewChannel) && context_.session->canIn(id, model::CreateForumPosts))
            forums.append({ QString::number(id), names->nameForChannelId(id) });
    std::sort(forums.begin(), forums.end(), [](const auto& a, const auto& b) { return a.second.localeAwareCompare(b.second) < 0; });
    if (forums.isEmpty()) {
        context_.prompts->info(text("messageBox.threadToForum.title"), text("label.threadToForumNoForum"));
        return;
    }

    // Its first message, and every one after it: the one it started from counts as its first.
    const int replies = std::max(0, thread.starterMessageId != 0 ? thread.messageCount : thread.messageCount - 1);
    auto* dialog = new ThreadToForumDialog(replies, forums);
    toForum_ = dialog;
    connect(dialog, &ThreadToForumDialog::forumChosen, this, [this](const QString& forumId) {
        send(MAGIC_FORUM_SETTINGS_GET, QJsonObject{ {"channelId", forumId} });
    });
    connect(dialog, &QDialog::accepted, this, [this, dialog, id = thread.id] {
        QJsonArray tags;
        for (const QString& t : dialog->tags()) tags.append(t);
        send(MAGIC_THREAD_TO_FORUM, QJsonObject{ {"threadId", QString::number(id)}, {"forumId", dialog->forumId()}, {"tags", tags} });
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
    send(MAGIC_FORUM_SETTINGS_GET, QJsonObject{ {"channelId", dialog->forumId()} });
}

void ThreadController::showPeople() {
    const auto it = threads_.constFind(open_);
    if (it == threads_.constEnd() || !it->isPrivate) return;
    const Thread thread = *it;

    const quint64 me = static_cast<quint64>(context_.session->user().userId());
    const auto starter = roster_.constFind(thread.createdBy);
    const QString starterName = starter != roster_.constEnd() ? starter->name : text("label.unknownMember");
    auto* dialog = new ThreadPeopleDialog(context_.session, people(), thread.name, context_.ui->getMessageModel()->nameForChannelId(thread.channelId),
                                          thread.createdBy, starterName, thread.roles, thread.members, mayChangePeople(thread),
                                          thread.members.contains(me));
    connect(dialog, &QDialog::finished, this, [this, dialog, id = thread.id](int result) {
        if (!threads_.contains(id)) return;
        if (result == ThreadPeopleDialog::kLeave) {
            send(MAGIC_THREAD_AUDIENCE, QJsonObject{ {"threadId", QString::number(id)}, {"leave", true} });
            return;
        }
        if (result != QDialog::Accepted) return;

        QJsonArray roles, members;
        for (quint64 role : dialog->roles()) roles.append(QString::number(role));
        for (quint64 member : dialog->members()) members.append(QString::number(member));
        send(MAGIC_THREAD_AUDIENCE, QJsonObject{ {"threadId", QString::number(id)}, {"roles", roles}, {"members", members} });
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

QVector<ThreadAudienceChips::Person> ThreadController::people() const {
    QVector<ThreadAudienceChips::Person> out(roster_.cbegin(), roster_.cend());
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return out;
}

bool ThreadController::mayChangePeople(const Thread& thread) const {
    return thread.isPrivate && (thread.createdBy == static_cast<quint64>(context_.session->user().userId())
                                || context_.session->canIn(thread.channelId, model::ManagePrivateThreads));
}

void ThreadController::hide(const Thread& thread) {
    const quint64 id = thread.id;
    if (id == 0) return;

    if (id == open_) close();
    if (threads_.contains(id)) {
        removeTreeRow(id);
        threads_.remove(id);
        context_.session->forgetThread(id);
    }
    hidden_.insert(id, thread.channelId);
    askedById_.insert(id);

    if (thread.starterMessageId != 0)
        context_.ui->getMessageModel()->setThreadOf(QString::number(thread.starterMessageId), QString::number(id));
    context_.ui->getMessageModel()->refreshThreadChips();
    if (thread.channelId == context_.session->currentChannelId() && context_.page->isShown(ChatPage::RightPanel::Threads)) showList();
}

void ThreadController::showList() {
    ThreadSource* source = threads();
    if (!source) return;
    listen(source);

    if (!context_.page->isShown(ChatPage::RightPanel::Threads)) {
        list_->setLoading();
        context_.page->show(ChatPage::RightPanel::Threads, true);
    }
    source->open();
}

void ThreadController::closeList() {
    context_.page->show(ChatPage::RightPanel::Threads, false);
    listen(nullptr);
}

ThreadSource* ThreadController::threads() const {
    if (!context_.session->currentDmPeerId().isEmpty()) return nullptr;
    const ChannelSource* source = context_.sources->current();
    return source ? source->threads() : nullptr;
}

void ThreadController::listen(ThreadSource* source) {
    if (source == listened_.get()) return;
    if (listened_) listened_->close();
    listened_.set(source);
    if (!source) return;

    list_->setEmptyHint(source->emptyHint());
    connect(source, &ThreadSource::loading, listened_.context(), [this] { list_->setLoading(); });
    connect(source, &ThreadSource::firstPage, listened_.context(), [this](const ThreadSource::Page& page) {
        if (context_.page->isShown(ChatPage::RightPanel::Threads)) list_->setThreads(page.threads, page.more, page.mayStart);
    });
    connect(source, &ThreadSource::nextPage, listened_.context(), [this](const ThreadSource::Page& page) {
        if (context_.page->isShown(ChatPage::RightPanel::Threads)) list_->appendThreads(page.threads, page.more);
    });
}

void ThreadController::collectUnknownThreads(int first, int last) {
    const QList<synapsys::model::Message>& all = context_.ui->getMessageModel()->messages();
    const int end = last < 0 ? static_cast<int>(all.size()) : std::min(last + 1, static_cast<int>(all.size()));

    for (int row = std::max(first, 0); row < end; ++row) {
        const quint64 id = all.at(row).threadId().toULongLong();
        if (id != 0 && !threads_.contains(id) && !askedById_.contains(id)) unknownIds_.insert(id);
    }
}

void ThreadController::sendUnknownThreads() {
    const quint64 channel = context_.session->currentChannelId();
    if (channel == 0 || !context_.session->currentDmPeerId().isEmpty()) {
        unknownIds_.clear();
        return;
    }

    QJsonArray ids;
    for (const quint64 id : std::exchange(unknownIds_, {})) {
        if (threads_.contains(id) || askedById_.contains(id)) continue;

        askedById_.insert(id);
        ids.append(QString::number(id));

        if (ids.size() == kLookupBatch) {
            send(MAGIC_THREAD_LIST, QJsonObject{ {"channelId", QString::number(channel)}, {"ids", ids} });
            ids = QJsonArray();
        }
    }

    if (!ids.isEmpty()) send(MAGIC_THREAD_LIST, QJsonObject{ {"channelId", QString::number(channel)}, {"ids", ids} });
}

void ThreadController::lookUpUnknownThreads() {
    collectUnknownThreads(0, -1);
    sendUnknownThreads();
}

void ThreadController::collectReplyParents(int first, int last) {
    for (const QString& ref : model_->unresolvedReplyRefs(first, last))
        if (!requestedRefs_.contains(ref)) unknownRefs_.insert(ref);
}

void ThreadController::sendReplyParents() {
    if (open_ == 0 || !context_.socket->isConnected()) {
        unknownRefs_.clear();
        return;
    }

    QJsonArray batch;
    auto flush = [&] {
        if (batch.isEmpty()) return;
        send(MAGIC_MSG_LOOKUP, QJsonObject{ {"ids", batch} });
        batch = QJsonArray();
    };

    for (const QString& ref : std::exchange(unknownRefs_, {})) {
        if (requestedRefs_.contains(ref)) continue;

        requestedRefs_.insert(ref);
        batch.append(ref);
        if (batch.size() == 50) flush();
    }

    flush();
}

void ThreadController::send(quint32 magic, const QJsonObject& request) {
    if (!context_.socket->isConnected()) return;
    context_.socket->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
