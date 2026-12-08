/**
 * @file HubMessageSource.cpp
 * @brief A hub channel's posts as a MessageSource.
 * @author SashexSRB
 */
#include "HubMessageSource.h"

#include "src/network/ComposerAttachments.h"
#include "src/controllers/chat/SendWaitGate.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/plexus/PlexusPeople.h"
#include "src/controllers/sources/HubThreadSource.h"
#include "src/controllers/sources/MessageMenuRules.h"
#include "src/network/AttachmentTransfer.h"
#include "src/store/BlockedUsers.h"
#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"
#include "src/ui/base/Avatars.h"
#include "src/ui/base/Style.h"
#include "src/ui/base/rows/PersonRowDelegate.h"
#include "src/ui/sidebar/ChannelItemDelegate.h"
#include "src/ui/base/rows/PersonPicture.h"
#include "src/ui/people/friends/FriendMenu.h"
#include "src/ui/chat/markdown/MessageDocument.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/store/AvatarStore.h"
#include "src/prefs/DateTimeFormat.h"
#include "src/content/MessageMarkup.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QTimer>

#include <algorithm>
#include <utility>

namespace synapsys::controller {

using namespace hubwire;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("HubUiController", key); }

    /** @brief The least pause before the open channel's rows are drawn again. */
    constexpr int kPostsPauseMs = 30;

    bool waiting(const QModelIndex& index) {
        return index.data(UiMessageModel::MessageIdRole).toString().startsWith(QLatin1String("hubwait-"));
    }
}

/** A hub's offers for its rows' menu: react, its thread, pin, edit, copy, the author's card and Add friend, delete or a moderator's Remove. */
class HubMenuRules : public MessageMenuRules {
public:
    explicit HubMenuRules(HubMessageSource* source) : s_(source) {}

    bool hasMenu(const QModelIndex& index) const override {
        if (!index.isValid() || !s_->hubs_->isOpen()) return false;
        const QString id = index.data(UiMessageModel::MessageIdRole).toString();
        if (id.isEmpty() || id.startsWith(QLatin1String("divider-"))) return false;
        if (waiting(index)) return true;
        const auto post = s_->hubs_->findPost(id);
        return post && !post->deleted && !post->removed;
    }

    Offers offers(const QModelIndex& index) const override {
        Offers o;
        const bool wait = waiting(index);
        const auto post = wait ? std::nullopt : s_->hubs_->findPost(index.data(UiMessageModel::MessageIdRole).toString());
        const UiMessageDelegate::HubRules rules = post ? s_->rulesFor(index, index.model() == s_->threadRows_) : UiMessageDelegate::HubRules{};
        const bool own = wait || (post && s_->hubs_->isSelf(post->authorFp, post->authorId));
        if (post) {
            o.react = true;
            if (rules.thread) o.thread = post->replies > 0 ? Thread::Open : Thread::Reply;
            o.pin = rules.pin;
            o.pinned = post->pinned;
            o.edit = own;
        }

        // Its words as they read (mentions by name), and its author: their card and Add friend.
        const QString words = s_->typed(index.data(UiMessageModel::BodyRole).toString());
        const bool author = !own && s_->persons_.contains(index.data(UiMessageModel::UserIdRole).toULongLong());
        if (!words.trimmed().isEmpty()) o.copyText = words;
        o.profile = author;
        o.lineBeforeCopy = !o.copyText.isEmpty() || author;

        // One's own (or a waiting send) is deleted; another's taken down by a moderator.
        o.removal = own ? Removal::Delete : rules.remove ? Removal::Remove : Removal::None;
        return o;
    }

    void profile(const QModelIndex& index, const QPoint& at) override {
        const auto who = s_->persons_.constFind(index.data(UiMessageModel::UserIdRole).toULongLong());
        if (who != s_->persons_.constEnd()) emit s_->cardWanted(who->fp, who->userId, QRect(at, QSize(1, 1)));
    }

    void addFriendEntry(QMenu& menu, const QModelIndex& index) const override {
        if (waiting(index)) return;
        const auto post = s_->hubs_->findPost(index.data(UiMessageModel::MessageIdRole).toString());
        if (!post || s_->hubs_->isSelf(post->authorFp, post->authorId)) return;
        const auto who = s_->persons_.constFind(index.data(UiMessageModel::UserIdRole).toULongLong());
        if (who == s_->persons_.constEnd()) return;
        const Card* c = s_->hubs_->card(s_->hubs_->openHub(), who->fp, who->userId);
        if (!c) return;
        const bool here = who->fp.isEmpty() || who->fp == s_->hubs_->ownFingerprint();
        const auto server = here ? std::nullopt : network::PlexusPeersStore::instance().byFingerprint(who->fp);
        if (here || server) synapsys::ui::friends::addEntry(menu, here ? QString() : who->fp, who->userId, c->username, here ? QString() : server->alias);
    }

private:
    HubMessageSource* s_;
};

HubMessageSource::HubMessageSource(HubController* hubs, ui::IUserPrompts* prompts, QObject* parent)
    : MessageSource(parent), hubs_(hubs), prompts_(prompts), rows_(new UiMessageModel(this)), threadRows_(new UiMessageModel(this)),
      rules_(std::make_shared<HubMenuRules>(this)), soon_(new QTimer(this)), waitGate_(new SendWaitGate(this)) {
    for (UiMessageModel* model : { rows_, threadRows_ })
        model->setBlockedTest([this](quint64 number) {
            const auto it = blockKeys_.constFind(number);
            return it != blockKeys_.constEnd() && network::BlockedUsers::instance().isBlocked(*it);
        });

    soon_->setSingleShot(true);
    soon_->setInterval(kPostsPauseMs);
    connect(soon_, &QTimer::timeout, this, &HubMessageSource::refresh);
    connect(waitGate_, &SendWaitGate::due, this, [this] {
        refresh();
        refreshThread();
    });

    connect(hubs_, &HubController::postsChanged, this, &HubMessageSource::refreshSoon);
    connect(hubs_, &HubController::postChanged, this, &HubMessageSource::refreshPost);
    connect(hubs_, &HubController::waitingChanged, this, [this] {
        refresh();
        refreshThread();
    });
    connect(hubs_, &HubController::membersChanged, this, [this](const QString& key) {
        if (key != hubs_->openHub()) return;
        mentionsStale_ = true;
        refreshSoon();
    });
    connect(hubs_, &HubController::hubsChanged, this, [this] {
        mentionsStale_ = true;
        refreshThread();
    });
    connect(hubs_, &HubController::threadChanged, this, &HubMessageSource::refreshThread);
    connect(hubs_, &HubController::replyChanged, this, &HubMessageSource::refreshThread);

    // The composers' words follow the host, a move, the ranks and the open thread.
    connect(hubs_, &HubController::hubsChanged, this, &MessageSource::promptChanged);
    connect(hubs_, &HubController::membersChanged, this, &MessageSource::promptChanged);
    connect(hubs_, &HubController::threadChanged, this, &MessageSource::promptChanged);
}

HubMessageSource::~HubMessageSource() = default;

quint64 HubMessageSource::self() const {
    return standInNumber(QString(), hubs_->identity().userId ? hubs_->identity().userId() : QString());
}

// --- Rows -------------------------------------------------------------------------------------------------------

void HubMessageSource::bindRows(UiMessageDelegate* delegate, bool inThread) {
    (inThread ? threadDelegate_ : rowsDelegate_) = delegate;
    delegate->setHubContext(true);
    delegate->setCanManageMessages(false);
    delegate->setCanPinMessages(false);
    delegate->setCanStartThreads(false);
    delegate->setHubRules([this, inThread](const QModelIndex& index) { return rulesFor(index, inThread); });
    delegate->setRemoteAuthor([this](quint64 id) -> std::optional<UiMessageDelegate::RemoteAuthor> {
        const auto it = authors_.constFind(id);
        if (it == authors_.constEnd()) return std::nullopt;
        return *it;
    });
    delegate->setSendLine([this](const QModelIndex& index) {
        UiMessageDelegate::SendLineView line;
        const QString id = index.data(UiMessageModel::MessageIdRole).toString();
        if (!id.startsWith(QLatin1String("hubwait-"))) return line;
        const WaitingOp* op = hubs_->waitingOp(id.mid(8));
        const Hub* h = hubs_->hub(hubs_->openHub());
        if (!op || !h) return line;
        if (op->state == WaitingOp::State::Sending || op->state == WaitingOp::State::Queued) {
            line.kind = UiMessageDelegate::SendLineKind::Waiting;
            // One call: a name holding "%2" stays a name.
            line.text = text("label.hubWaitingFor").arg(hubs_->hostName(*h),
                                                        DateTimeFormat::instance().formatTime(QDateTime::fromMSecsSinceEpoch(op->timeMs).time()));
        } else {
            line.kind = UiMessageDelegate::SendLineKind::NotSent;
            line.text = op->state == WaitingOp::State::Expired ? text("label.hubNotSentWaited") : text("label.hubNotSent");
            line.error = errorText(op->state == WaitingOp::State::Expired ? QStringLiteral("EXPIRED") : op->error);
        }
        return line;
    });
    connect(delegate, &UiMessageDelegate::retryRequested, this, [this](const QString& id) {
        if (id.startsWith(QLatin1String("hubwait-"))) hubs_->retry(id.mid(8));
    });
    connect(delegate, &UiMessageDelegate::quietWhyRequested, this, [this](const QString& id) {
        if (prompts_ && quietWhy_.contains(id)) prompts_->info(text("messageBox.hubWhy.title"), quietWhy_.value(id));
    });

    // A name, a picture or a mention opens the person's card; a channel's mention opens it, a link as a channel's do.
    connect(delegate, &UiMessageDelegate::authorClicked, this, [this](const QModelIndex& index, const QRect& anchor) {
        const auto it = persons_.constFind(index.data(UiMessageModel::UserIdRole).toULongLong());
        if (it != persons_.constEnd()) emit cardWanted(it->fp, it->userId, anchor);
    });
    connect(delegate, &UiMessageDelegate::userMentionClicked, this, [this](quint64 number, const QRect& anchor) {
        const auto it = persons_.constFind(number);
        if (it != persons_.constEnd()) emit cardWanted(it->fp, it->userId, anchor);
    });
    connect(delegate, &UiMessageDelegate::linkActivated, this, [this](const QString& href, const QString& words) {
        const QLatin1String channelScheme(MessageDocument::kChannelLinkScheme);
        if (href.startsWith(channelScheme)) {
            const QString channel = channelOf_.value(href.mid(channelScheme.size()).toULongLong());
            if (!channel.isEmpty()) emit channelWanted(channel);
        } else if (!href.startsWith(QLatin1String(MessageDocument::kUserLinkScheme))) {
            emit linkWanted(href, words);
        }
    });

    // The channel's posts: their "n replies" line.
    if (inThread) return;
    delegate->setThreadInfoProvider([this](const QString& postId) {
        UiMessageDelegate::ThreadInfo info;
        const auto p = hubs_->findPost(postId);
        if (!p || p->replies <= 0) return info;
        info.messages = p->replies;
        info.name = HubThreadSource::repliesText(p->replies);
        info.lastActivity = QDateTime::fromMSecsSinceEpoch(p->repliesLast);
        info.note = p->repliesLast > 0 ? DateTimeFormat::instance().messageTimestamp(info.lastActivity.toLocalTime()) : QString();
        return info;
    });
}

UiMessageDelegate::HubRules HubMessageSource::rulesFor(const QModelIndex& index, bool inThread) const {
    UiMessageDelegate::HubRules rules;
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    if (!hubs_->isOpen() || id.isEmpty() || id.startsWith(QLatin1String("hubwait-")) || id.startsWith(QLatin1String("divider-"))) return rules;
    const auto post = hubs_->findPost(id);
    if (!post || post->deleted || post->removed) return rules;
    const QString key = hubs_->openHub();
    const Rank me = hubs_->myRank(key);

    // Main posts start threads and take pins; in the open thread its root and replies do neither.
    rules.thread = !inThread && !post->isReply();
    rules.pin = !inThread && !post->isReply() && mayPin(me);
    rules.remove = !hubs_->isSelf(post->authorFp, post->authorId) && mayRemovePost(me, hubs_->rankOf(key, post->authorFp, post->authorId));
    return rules;
}

void HubMessageSource::clear() {
    authors_.clear();
    names_.clear();
    shown_.clear();
    servers_.clear();
    blockKeys_.clear();
    quietWhy_.clear();
    persons_.clear();
    typed_.clear();
    channelOf_.clear();
}

void HubMessageSource::showNames() {
    for (UiMessageModel* model : { rows_, threadRows_ }) {
        model->context()->setOwnUserId(self());
        model->context()->setUserNames(names_, shown_, servers_);
        model->context()->setChannelNames(channelNames_);
    }
    // A file waiting for the host says whom it waits for.
    const Hub* h = hubs_->hub(hubs_->openHub());
    for (UiMessageDelegate* delegate : { rowsDelegate_, threadDelegate_ })
        if (delegate) {
            delegate->setCurrentUsername(names_.value(self()));
            delegate->setHubHost(h ? hubs_->hostName(*h) : QString());
        }
    namesGrew_ = false;
}

void HubMessageSource::refreshSoon() {
    if (!soon_->isActive()) soon_->start();
}

void HubMessageSource::refresh() {
    clear();
    if (!hubs_->isOpen()) {
        rows_->clear();
        threadRows_->clear();
        return;
    }
    const QString key = hubs_->openHub();
    const HubController::MembersState& members = hubs_->members(key);

    QList<model::Message> rows;
    for (const Post& p : hubs_->posts()) {
        if (p.deleted) continue;
        const Check check = hubs_->checkOf(p.seq);
        // Not checked yet while no card came and the members are still coming: shown once they are in.
        if (check == Check::NoCard && !members.complete && !members.failed) continue;
        rows.append(messageFor(key, p, check));
    }

    // What waits to send, under the posts.
    const QVector<WaitingOp> waiting = hubs_->waitingPosts(key, hubs_->openChannel());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    waitingShown_ = !waiting.isEmpty();
    rows.append(waitingRows(key, waiting, now));
    if (!names_.contains(self())) authorOf(key, QString(), hubs_->identity().userId());

    showNames();
    rows_->setMessages(rows);
    for (const WaitingOp& w : waiting) rows_->setSendState(QStringLiteral("hubwait-") + w.opId, waitShown(w, now) ? 1 : 0);

    // The open thread's authors were dropped with the rest: its rows again.
    refreshThread();
    emit rowsShown();
}

void HubMessageSource::refreshPost(qint64 seq, bool added) {
    // All of them are drawn again in a moment: that draws this one too.
    if (soon_->isActive()) return;
    const QString key = hubs_->openHub();
    Post post;
    bool held = false;
    for (const Post& p : hubs_->posts())
        if (p.seq == seq) {
            post = p;
            held = true;
        }
    if (!held || post.deleted) {
        refresh();
        return;
    }

    const Check check = hubs_->checkOf(seq);
    bool newAuthor = false;
    if (check == Check::Valid) authorOf(key, post.authorFp, post.authorId, &newAuthor);
    const model::Message m = messageFor(key, post, check);
    // Someone (or a channel) its words mention named for the first time: the names before the row.
    if (namesGrew_ || newAuthor) showNames();
    if (added) {
        // New at the end: appended, unless waiting rows are below the posts.
        if (waitingShown_ || (check == Check::NoCard && !hubs_->members(key).complete)) refresh();
        else rows_->addMessage(m);
        return;
    }
    // Changed in place (an edit or a reaction); a row that turned quiet or verified changes its id: all again.
    const QString quietId = QStringLiteral("divider-hubquiet-") + QString::number(seq);
    if (rows_->rowForMessageId(check != Check::Valid ? quietId : post.postId) < 0 || !rows_->replaceMessage(m)) refresh();
}

void HubMessageSource::refreshThread() {
    const auto root = hubs_->threadRootPost();
    if (!hubs_->isOpen() || !root) {
        threadRows_->clear();
        return;
    }
    const QString key = hubs_->openHub();

    // The root on top, a line, the replies, then what waits to send.
    QList<model::Message> rows;
    Post shownRoot = *root;
    shownRoot.replies = 0;   // no "n replies" line under it here: the thread is what is open
    rows.append(messageFor(key, shownRoot, hubs_->threadRootCheck()));
    model::Message line(QString(), HubThreadSource::repliesText(root->replies), QDateTime::fromMSecsSinceEpoch(root->stored > 0 ? root->stored : root->time).toUTC());
    line.setId(QStringLiteral("divider-hubreplies"));
    rows.append(line);
    for (const Post& p : hubs_->replies()) {
        if (p.deleted) continue;
        const Check check = hubs_->replyCheckOf(p.seq);
        if (check == Check::NoCard && !hubs_->members(key).complete && !hubs_->members(key).failed) continue;
        rows.append(messageFor(key, p, check));
    }
    const QVector<WaitingOp> waiting = hubs_->waitingReplies();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    rows.append(waitingRows(key, waiting, now));
    if (!names_.contains(self())) authorOf(key, QString(), hubs_->identity().userId());
    showNames();
    threadRows_->setMessages(rows);
    for (const WaitingOp& w : waiting) threadRows_->setSendState(QStringLiteral("hubwait-") + w.opId, waitShown(w, now) ? 1 : 0);
}

quint64 HubMessageSource::authorOf(const QString& key, const QString& fp, const QString& userId, bool* added) {
    const quint64 n = standInNumber(fp, userId);
    if (authors_.contains(n)) return n;
    if (added) *added = true;
    persons_.insert(n, { fp, userId });

    // Only what a verified card says; a post without one is a quiet row and never gets here.
    const Card* card = hubs_->card(key, fp, userId);
    const QString username = card ? card->username : QLatin1Char('#') + userId;
    UiMessageDelegate::RemoteAuthor a;
    a.name = hubs_->nameOf(key, fp, userId);
    a.pictureHash = card ? card->avatarHash : QString();
    a.hub = true;
    if (!fp.isEmpty()) a.server = hubs_->serverFace(key, fp);
    const Rank rank = hubs_->rankOf(key, fp, userId);
    if (rank >= Rank::Admin) a.crown = UiMessageDelegate::RemoteAuthor::Crown::Gold;
    else if (rank == Rank::Moderator) a.crown = UiMessageDelegate::RemoteAuthor::Crown::Silver;
    authors_.insert(n, a);

    // Whom this account blocked: this server's people by id, others by their server's remote key.
    blockKeys_.insert(n, fp.isEmpty() ? userId : network::peer::remoteKey(network::peer::tagOfServerKey(hubs_->serverKeyOf(key, fp)), userId));
    // One's own username as it is (edit and delete are offered on it); another server's person's with their server.
    names_.insert(n, fp.isEmpty() ? username : username + QLatin1Char('@') + a.server.name);
    shown_.insert(n, a.name);
    if (card) hubs_->wantPicture(key, *card);
    return n;
}

model::Message HubMessageSource::messageFor(const QString& key, const Post& p, Check check) {
    const Hub* h = hubs_->hub(key);
    const QString host = h ? hubs_->hostName(*h) : QString();
    const QDateTime when = QDateTime::fromMSecsSinceEpoch(p.stored > 0 ? p.stored : p.time).toUTC();
    if (check != Check::Valid) {
        const QString who = hubs_->trust().addressOf(key, p.authorFp, p.authorId);
        model::Message quiet(QString(), hubs_->trust().quietLine(key, p.authorFp, p.authorId), when);
        // A reply's seq is its thread's own: its quiet row is told apart from a post's.
        const QString id = QStringLiteral("divider-hubquiet-") + (p.isReply() ? QStringLiteral("r") : QString()) + QString::number(p.seq);
        quiet.setId(id);
        const QString server = hubs_->serverName(key, p.authorFp);
        quietWhy_.insert(id, check == Check::NoCard ? text("label.hubWhyNoCard").arg(who, host)
                           : check == Check::NoKey ? text("label.hubWhyNoKey").arg(server, hubs_->homeName())
                           : check == Check::BadCard ? text("label.hubWhyBadCard").arg(who, server)
                                                     : text("label.hubWhyBadSignature").arg(who, host));
        return quiet;
    }
    // Its files by the ids this client keeps them under. Nothing else in it resolves against this server: a sticker, an
    // emoji, a mention, a channel or a forward's source name become words, for any author.
    registerFiles(key, p.shownFiles());
    const QString words = showMentions(key, plexuspeople::neutralizeRemote(p.shownText(), DmMessageController::neutralWords()));
    model::Message m(QString(), viewText(key, words, p.shownFiles()), when);
    m.setId(p.postId);
    m.setUserId(authorOf(key, p.authorFp, p.authorId));
    m.setUsername(names_.value(m.userId()));
    m.setEdited(p.edited);
    if (p.edited) m.setEditedAt(QDateTime::fromMSecsSinceEpoch(p.editTime).toUTC());

    // Pinned, and a root's "n replies" line under it that opens its thread.
    if (p.pinned) m.setPinned(when, 0);
    if (!p.isReply() && p.replies > 0) m.setThreadId(p.postId);

    // The host's counts as they are: this account named when it reacted, the number carried apart.
    QVector<model::Reaction> reactions;
    for (const Reaction& r : p.reactions) {
        model::Reaction shown;
        shown.key = r.emoji;
        shown.users.append(r.mine ? self() : quint64(0x2000000000000001ULL));
        shown.count = r.count;
        reactions.append(shown);
    }
    m.setReactions(reactions);
    return m;
}

QList<model::Message> HubMessageSource::waitingRows(const QString& key, const QVector<WaitingOp>& waiting, qint64 nowMs) {
    // "Waiting to send · n" once any send is old enough to show as waiting, then each send where its post will be.
    QList<model::Message> rows;
    if (waiting.isEmpty()) return rows;
    const qsizetype due = std::count_if(waiting.cbegin(), waiting.cend(), [nowMs](const WaitingOp& w) { return waitShown(w, nowMs); });
    if (due > 0) {
        model::Message line(QString(), text("label.hubWaitingToSend").arg(due), QDateTime::fromMSecsSinceEpoch(waiting.last().timeMs).toUTC());
        line.setId(QStringLiteral("divider-hubwaiting"));
        rows.append(line);
    }

    const quint64 me = authorOf(key, QString(), hubs_->identity().userId());
    for (const WaitingOp& w : waiting) {
        registerFiles(key, w.files);
        model::Message m(QString(), viewText(key, showMentions(key, w.text), w.files), QDateTime::fromMSecsSinceEpoch(w.timeMs).toUTC());
        m.setId(QStringLiteral("hubwait-") + w.opId);
        m.setUserId(me);
        m.setUsername(names_.value(me));
        rows.append(m);
        // The rows again once the youngest send turns old enough (a confirmation sooner takes it away).
        if (!waitShown(w, nowMs)) waitGate_->wakeFor(w.timeMs, nowMs);
    }
    return rows;
}

bool HubMessageSource::waitShown(const WaitingOp& op, qint64 nowMs) {
    if (op.state == WaitingOp::State::Expired || op.state == WaitingOp::State::Refused) return true;
    return SendWaitGate::shown(op.timeMs, nowMs);
}

void HubMessageSource::registerFiles(const QString& key, const QVector<FileRef>& files) {
    const Hub* h = hubs_->hub(key);
    if (!transfer_ || !h) return;
    for (const FileRef& f : files)
        transfer_->setHubFile(localFileId(key, f.id, f.hash),
                              network::AttachmentTransfer::HubFile{ h->hostFp, h->hub, f.id, QByteArray::fromHex(f.hash.toLatin1()), f.size });
}

// --- Mentions ---------------------------------------------------------------------------------------------------

void HubMessageSource::buildMentionNames() const {
    if (!mentionsStale_) return;
    mentionsStale_ = false;
    mentionNames_.clear();
    mentionLabels_.clear();
    mentionPictures_.clear();
    mentionTokens_.clear();
    channelTokens_.clear();
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!hubs_->isOpen() || !h) return;

    // The members whose card verifies, by their username: this server's alone, another server's as name@alias.
    const HubController::MembersState& m = hubs_->members(key);
    QSet<QString> seen;
    for (const QString& member : m.order) {
        const int slash = member.indexOf(QLatin1Char('/'));
        const QString fp = member.left(slash), userId = member.mid(slash + 1);
        const Card* c = hubs_->card(key, fp, userId);
        if (!c || c->username.isEmpty() || hubs_->isSelf(fp, userId)) continue;
        const QString token = personToken(hubs_->wireFingerprint(fp), userId);
        const QString name = fp.isEmpty() ? c->username : c->username + QLatin1Char('@') + hubs_->serverName(key, fp);
        if (token.isEmpty() || seen.contains(name.toLower())) continue;
        seen.insert(name.toLower());
        mentionNames_ << name;
        if (!c->displayName.isEmpty()) mentionLabels_.insert(name, c->displayName);
        if (!c->avatarHash.isEmpty()) mentionPictures_.insert(name, c->avatarHash);
        mentionTokens_.append({ name, token });
    }
    for (const Channel& c : h->channels) {
        const QString token = channelToken(c.id);
        if (!token.isEmpty() && !c.name.isEmpty()) channelTokens_.append({ c.name, token });
    }
}

QStringList HubMessageSource::candidates() const {
    buildMentionNames();
    return mentionNames_;
}

QString HubMessageSource::label(const QString& name) const {
    buildMentionNames();
    return mentionLabels_.value(name);
}

QPixmap HubMessageSource::picture(const QString& name) const {
    if (name.startsWith(QLatin1Char('#'))) {
        const Hub* h = hubs_->hub(hubs_->openHub());
        for (const Channel& c : h ? h->channels : QVector<Channel>())
            if (c.name == name.mid(1))
                return ChannelItemDelegate::typeGlyph(c.kind, ChannelItemDelegate::kChannelGlyphSize, ui::token("text-muted"), qApp->devicePixelRatio());
        return {};
    }
    buildMentionNames();
    const QString hash = mentionPictures_.value(name);
    const QString picture = hash.isEmpty() ? QString() : utils::AvatarStore::instance().get(hash);
    const int at = name.indexOf(QLatin1Char('@'));
    return ui::avatar::of(at > 0 ? name.left(at) : name, picture, ui::PersonRowDelegate::kPicture, false, picture.isEmpty() ? QString() : ui::personpicture::linkedKey(hash));
}

QStringList HubMessageSource::channels() const {
    buildMentionNames();
    QStringList names;
    for (const auto& [name, token] : std::as_const(channelTokens_)) names << name;
    return names;
}

QString HubMessageSource::encode(const QString& typed) const {
    if (!typed.contains(QLatin1Char('@')) && !typed.contains(QLatin1Char('#'))) return typed;
    buildMentionNames();
    return encodeMentions(typed, mentionTokens_, channelTokens_);
}

QString HubMessageSource::typed(const QString& body) const {
    static const QRegularExpression token(QStringLiteral("<([@#])([0-9]{1,20})>"));
    QString out;
    int last = 0;
    for (auto it = token.globalMatch(body); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        const auto typed = typed_.constFind(m.captured(2).toULongLong());
        if (typed == typed_.constEnd() || typed->at(0) != m.captured(1).at(0)) continue;
        out += body.mid(last, m.capturedStart(0) - last) + *typed;
        last = m.capturedEnd(0);
    }
    return out + body.mid(last);
}

QString HubMessageSource::showMentions(const QString& key, const QString& words) {
    const QString own = hubs_->ownFingerprint();
    const auto neutral = DmMessageController::neutralWords();
    return mapMentions(words, [&](const QString& wireFp, const QString& userId) -> QString {
        const QString fp = wireFp == own ? QString() : wireFp;
        // Only someone whose card verifies is named; anyone else is "@someone", as a linked server's token is.
        const Card* c = hubs_->card(key, fp, userId);
        if (!c || c->username.isEmpty()) return neutral.someone;
        quint64 n = 0;
        if (fp.isEmpty()) {
            // This server's people as its own mentions are: their shown name, their username behind it.
            bool added = false;
            n = authorOf(key, fp, userId, &added);
            namesGrew_ = namesGrew_ || added;
            typed_.insert(n, QLatin1Char('@') + c->username);
        } else {
            // Another server's person by name with their server's badge in the pill: a number of its own, not their author entry's.
            n = standInNumber(fp, userId, "mention");
            const QString address = c->username + QLatin1Char('@') + hubs_->serverName(key, fp);
            const QString name = hubs_->nameOf(key, fp, userId);
            if (names_.value(n) != address || shown_.value(n) != name) {
                names_.insert(n, address);
                shown_.insert(n, name);
                servers_.insert(n, hubs_->serverFace(key, fp));
                namesGrew_ = true;
            }
            typed_.insert(n, QLatin1Char('@') + address);
        }
        persons_.insert(n, { fp, userId });
        return QStringLiteral("<@") + QString::number(n) + QLatin1Char('>');
    }, [&](const QString& channelId) -> QString {
        const Channel* ch = hubs_->channel(key, channelId);
        if (!ch) return neutral.channel;
        const quint64 n = standInNumber(QString(), channelId, "channel");
        const QString number = QString::number(n);
        channelOf_.insert(n, channelId);
        typed_.insert(n, QLatin1Char('#') + ch->name);
        if (channelNames_.value(number) != ch->name) {
            channelNames_.insert(number, ch->name);
            namesGrew_ = true;
        }
        return QStringLiteral("<#") + number + QLatin1Char('>');
    });
}

// --- Acts -------------------------------------------------------------------------------------------------------

MessageSource::Outcome HubMessageSource::outcomeOf(HubController::ActError result) {
    using Act = HubController::ActError;
    if (result == Act::None || result == Act::Empty) return {};
    const QString why = result == Act::TooLong ? text("error.hubTooLong")
                      : result == Act::Moving ? text("error.hubMoving")
                      : result == Act::NotAllowed ? text("error.hubNotAllowed")
                      : result == Act::NoKey ? text("error.hubNoKey")
                      : result == Act::Full ? text("error.hubWaitingFull")
                      : text("error.hubOther").arg(QStringLiteral("SERVER_ERROR"));
    return Outcome::failed(text("messageBox.hubActFailed.title"), why);
}

QString HubMessageSource::errorText(const QString& word) {
    if (word == QLatin1String("JOINS_STOPPED")) return text("error.hubJoinsStopped");
    if (word == QLatin1String("HUB_FULL")) return text("error.hubFull");
    if (word == QLatin1String("NOT_FOUND") || word == QLatin1String("CLOSED")) return text("error.hubGone");
    if (word == QLatin1String("HOST_OFFLINE") || word == QLatin1String("PEER_UNREACHABLE")) return text("error.hubHostOffline");
    if (word == QLatin1String("RATE_LIMITED")) return text("error.hubRateLimited");
    if (word == QLatin1String("NOT_ALLOWED")) return text("error.hubNotAllowed");
    if (word == QLatin1String("TOO_LONG")) return text("error.hubTooLong");
    if (word == QLatin1String("EXPIRED")) return text("error.hubExpired");
    if (word == QLatin1String("BANNED")) return text("error.hubBanned");
    if (word == QLatin1String("NOT_MEMBER")) return text("error.hubNotMember");
    if (word == QLatin1String("FILE_TOO_LARGE")) return text("error.hubFileTooLarge");
    if (word == QLatin1String("HUB_STORAGE_FULL")) return text("error.hubStorageFull");
    if (word == QLatin1String("MOVING")) return text("error.hubMoving");
    if (word == QLatin1String("MOVED")) return text("error.hubMoved");
    if (word == QLatin1String("MOVE_PENDING")) return text("error.hubMovePending");
    if (word == QLatin1String("TOO_LARGE") || word == QLatin1String("MOVE_FAILED_LIMITS")) return text("error.hubMoveTooLarge");
    if (word == QLatin1String("MOVE_FAILED_REFUSED")) return text("error.hubMoveRefused");
    if (word == QLatin1String("MOVE_FAILED_CANCELLED")) return text("error.hubMoveCancelled");
    if (word == QLatin1String("MOVE_FAILED_STALLED")) return text("error.hubMoveStalled");
    if (word == QLatin1String("MOVE_FAILED_INVALID")) return text("error.hubMoveInvalid");
    if (word == QLatin1String("MOVE_FAILED_COLLISION")) return text("error.hubMoveCollision");
    if (word.startsWith(QLatin1String("MOVE_FAILED"))) return text("error.hubMoveFailed");
    // One call: a word holding "%2" stays a word.
    return text("error.hubOther").arg(word.isEmpty() ? QStringLiteral("SERVER_ERROR") : word);
}

QString HubMessageSource::keepTokens(const QString& oldText, const QString& body) {
    namespace markup = utils::MessageMarkup;
    return markup::withAttachments(markup::attachments(oldText),
                                   markup::withFiles(markup::files(oldText), markup::withLinkPreview(markup::linkPreview(oldText), body)));
}

MessageSource::Outcome HubMessageSource::send(const QString& where, const QString& content, const QList<ComposerAttachments*>& trays) {
    const bool reply = !where.isEmpty() && where == hubs_->openThreadRoot();
    const Hub* h = hubs_->hub(hubs_->openHub());
    if (!h || (!reply && where != hubs_->openChannel())) return outcomeOf(HubController::ActError::NotAllowed);

    // Each file by the id the host keeps it under (the derived one for a host elsewhere) and its blob's hash.
    QVector<FileRef> files;
    QHash<QString, QString> hostIds, keepAs;
    for (const ComposerAttachments* tray : trays) {
        const QHash<QString, QString> hashes = tray->blobHashes();
        for (const QString& raw : tray->attachmentIds()) {
            const QString id = hostFileId(h->hostFp, hubs_->ownFingerprint(), raw);
            const QString hash = hashes.value(raw);
            if (id.isEmpty() || !isBlobHash(hash)) return outcomeOf(HubController::ActError::NoKey);
            hostIds.insert(raw, id);
            keepAs.insert(raw, localFileId(h->key(), id, hash));
            files.append({ id, hash, 0 });
        }
    }
    const QString words = utils::MessageMarkup::rewriteAttachmentIds(content, [&](const QString& raw) { return hostIds.value(raw, raw); });
    const Outcome outcome = outcomeOf(reply ? hubs_->reply(words, files) : hubs_->post(words, files));
    if (!outcome.done) return outcome;

    // This client's copies kept under the ids its view names, so they show without being fetched back.
    for (ComposerAttachments* tray : trays) tray->commitSent(false, true, [&](const QString& raw) { return keepAs.value(raw); });
    return outcome;
}

MessageSource::Outcome HubMessageSource::edit(const QString& messageId, const QString& where, const QString& content) {
    if (where != hubs_->openChannel() && where != hubs_->openThreadRoot()) return outcomeOf(HubController::ActError::NotAllowed);

    // The list's copy, else any held; its files stay, its words change.
    auto held = hubs_->heldPost(messageId);
    if (!held) held = hubs_->findPost(messageId);
    if (!held) return outcomeOf(HubController::ActError::NotAllowed);
    const QString body = utils::MessageMarkup::body(content).trimmed();
    return outcomeOf(hubs_->edit(messageId, keepTokens(held->shownText(), body), held->shownFiles()));
}

MessageSource::Outcome HubMessageSource::remove(const QString& messageId, const QString&) {
    if (messageId.startsWith(QLatin1String("hubwait-"))) {
        hubs_->unsend(messageId.mid(8));
        return {};
    }

    // Another's post: a moderator takes it down for everyone; one's own is deleted.
    const auto post = hubs_->findPost(messageId);
    if (!post) return outcomeOf(HubController::ActError::NotFound);
    if (!hubs_->isSelf(post->authorFp, post->authorId)) return outcomeOf(hubs_->removeOther(messageId));
    return outcomeOf(hubs_->remove(messageId));
}

MessageSource::Outcome HubMessageSource::react(const QString& messageId, const QString& key, bool on) {
    if (messageId.startsWith(QLatin1String("hubwait-")) || messageId.startsWith(QLatin1String("divider-"))) return {};
    if (hubs_->react(messageId, key, on) == HubController::ActError::Full)
        return Outcome::failed(text("messageBox.hubActFailed.title"), text("error.hubReactionsFull"));
    return {};
}

void HubMessageSource::loadOlder() {
    if (hubs_->hasOlder() && !hubs_->historyLoading()) hubs_->loadOlder();
}

MessageSource::Question HubMessageSource::removeQuestion(const QModelIndex& row) const {
    const QString id = row.data(UiMessageModel::MessageIdRole).toString();
    const Hub* h = hubs_->hub(hubs_->openHub());
    const auto post = waiting(row) ? std::nullopt : hubs_->findPost(id);
    if (!h || !post) return {};
    // One call: names holding "%2" stay names.
    if (!hubs_->isSelf(post->authorFp, post->authorId))
        return { text("messageBox.hubRemovePost.title"),
                 text("messageBox.hubRemovePost.body").arg(hubs_->trust().addressOf(h->key(), post->authorFp, post->authorId), h->name), true };
    return { text("messageBox.hubDeletePost.title"), text("messageBox.hubDeletePost.body").arg(hubs_->hostName(*h)) };
}

QString HubMessageSource::uploadTarget() const {
    const Hub* h = hubs_->hub(hubs_->openHub());
    return h ? network::AttachmentTransfer::hubTarget(h->hostFp, h->hub) : QString();
}

std::optional<MessageSource::Prompt> HubMessageSource::prompt(bool thread, qint64 home) const {
    const Hub* h = hubs_->hub(hubs_->openHub());
    const Channel* c = hubs_->channel(hubs_->openHub(), hubs_->openChannel());
    if (!h || !c || (thread && hubs_->openThreadRoot().isEmpty())) return std::nullopt;

    // Only a host that is down is said under the box: who stores the hub is said once, in the members column.
    const bool mayPost = hubs_->mayPost(h->key(), c->id);
    const qint64 cap = thread || mayPost ? maxFileBytes(home) : 0;
    const QString offline = h->up ? QString() : text("label.hubHostOfflineShort");

    // One call each: names holding "%2" stay names. Replies pause too while the hub moves.
    if (thread)
        return Prompt{ h->moving ? text("placeholder.hubMoving").arg(h->name) : text("placeholder.hubReplyInThread"), offline, !h->up, !h->moving, cap };
    if (h->moving) return Prompt{ text("placeholder.hubMoving").arg(h->name), {}, false, false, cap };
    if (!mayPost) return Prompt{ text("placeholder.hubAdminsOnly").arg(c->name), {}, false, false, cap };
    if (!h->up) return Prompt{ text("placeholder.hubMessageOffline").arg(c->name, hubs_->hostName(*h)), offline, true, true, cap };
    return Prompt{ text("placeholder.hubMessage").arg(c->name, h->name), {}, false, true, cap };
}

qint64 HubMessageSource::maxFileBytes(qint64 home) const {
    const Hub* h = hubs_->hub(hubs_->openHub());
    if (!h || h->moving) return 0;
    constexpr qint64 kMiB = 1024LL * 1024;
    // The hub list's word on this member's posts there (min of both servers' and the link's caps), else this server's,
    // held to the host's cap as PEERS says it.
    if (h->maxFileMb == 0) return 0;
    if (h->maxFileMb > 0) return std::min<qint64>(home, qint64(h->maxFileMb) * kMiB);
    if (h->hostFp.isEmpty()) return home;
    const auto peer = network::PlexusPeersStore::instance().byFingerprint(h->hostFp);
    if (peer && peer->maxFileMb > 0) return std::min<qint64>(home, qint64(peer->maxFileMb) * kMiB);
    return home;
}

bool HubMessageSource::editable(const QModelIndex& row) const {
    const QString id = row.data(UiMessageModel::MessageIdRole).toString();
    return !id.startsWith(QLatin1String("hubwait-")) && !id.startsWith(QLatin1String("divider-"));
}

}
