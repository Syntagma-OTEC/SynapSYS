/**
 * @file HubUiController.cpp
 * @brief Implementation of HubUiController.h.
 * @author SashexSRB
 */

#include "HubUiController.h"

#include "src/controllers/hub/HubController.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/dialogs/HubJoinDialog.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/components/elements/Hub/HubSidePanel.h"
#include "src/ui/components/elements/Hub/HubView.h"
#include "src/ui/components/elements/Sidebar/HubList.h"
#include "src/ui/components/elements/Sidebar/SidebarSwitch.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/DateTimeFormat.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>
#include <QScrollBar>
#include <QTimer>

#include <sodium.h>

namespace synapsys::controller {

using namespace hubwire;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("HubUiController", key); }

    QString timeOf(qint64 ms) {
        return DateTimeFormat::instance().formatTime(QDateTime::fromMSecsSinceEpoch(ms).time());
    }

    /** @return An error word as words, for a pop-up or a tooltip. */
    QString errorText(const QString& word) {
        if (word == QLatin1String("JOINS_STOPPED")) return text("error.hubJoinsStopped");
        if (word == QLatin1String("HUB_FULL")) return text("error.hubFull");
        if (word == QLatin1String("NOT_FOUND") || word == QLatin1String("CLOSED")) return text("error.hubGone");
        if (word == QLatin1String("HOST_OFFLINE") || word == QLatin1String("PEER_UNREACHABLE")) return text("error.hubHostOffline");
        if (word == QLatin1String("RATE_LIMITED")) return text("error.hubRateLimited");
        if (word == QLatin1String("NOT_ALLOWED")) return text("error.hubNotAllowed");
        if (word == QLatin1String("TOO_LONG")) return text("error.hubTooLong");
        if (word == QLatin1String("EXPIRED")) return text("error.hubExpired");
        // One call: a word holding "%2" stays a word.
        return text("error.hubOther").arg(word.isEmpty() ? QStringLiteral("SERVER_ERROR") : word);
    }
}

HubUiController::HubUiController(HubController* hubs, ChatPage* page, session::ClientSession* session, ui::IUserPrompts* prompts,
                                 QObject* parent)
    : QObject(parent), hubs_(hubs), page_(page), session_(session), prompts_(prompts) {
    panel_ = new HubSidePanel(page_);
    page_->addSidePanel(panel_);
}

HubJoinDialog* HubUiController::joinDialog() const {
    return joinDialog_.data();
}

QString HubUiController::homeName() const {
    return homeName_ ? homeName_() : QString();
}

quint64 HubUiController::numberOf(const QString& fp, const QString& userId) {
    // 62 bits of BLAKE2b with bit 62 set: no server hands out such an id, and one member is one number everywhere.
    const QByteArray key = memberKey(fp, userId).toUtf8();
    unsigned char h[8];
    crypto_generichash(h, sizeof(h), reinterpret_cast<const unsigned char*>(key.constData()), static_cast<unsigned long long>(key.size()),
                       nullptr, 0);
    quint64 n = 0;
    for (unsigned char b : h) n = (n << 8) | b;
    return (n & 0x3FFFFFFFFFFFFFFFULL) | 0x4000000000000000ULL;
}

QString HubUiController::addressOf(const QString& hubKey, const QString& fp, const QString& userId) const {
    const Card* c = hubs_->card(hubKey, fp, userId);
    const QString name = c ? c->username : QLatin1Char('#') + userId;
    return name + QLatin1Char('@') + hubs_->serverName(hubKey, fp);
}

void HubUiController::connectSignals() {
    HubView* view = page_->hubView();
    UiMessageDelegate* delegate = view->delegate();

    connect(hubs_, &HubController::hubsChanged, this, [this] {
        refreshList();
        refreshTab();
        refreshOpen();
    });
    connect(hubs_, &HubController::unreadChanged, this, [this] {
        refreshList();
        refreshTab();
    });
    connect(hubs_, &HubController::postsChanged, this, &HubUiController::refreshPosts);
    connect(hubs_, &HubController::postChanged, this, &HubUiController::refreshPost);
    connect(hubs_, &HubController::waitingChanged, this, &HubUiController::refreshPosts);
    connect(hubs_, &HubController::membersChanged, this, [this](const QString& key) {
        if (key != hubs_->openHub()) return;
        refreshPosts();
        refreshSide();
    });
    connect(hubs_, &HubController::pictureStored, this, [this] {
        page_->hubView()->view()->viewport()->update();
        for (QWidget* w : panel_->findChildren<QWidget*>()) w->update();
    });
    connect(hubs_, &HubController::joinFailed, this, [this](const QString&, const QString& error) {
        if (prompts_) prompts_->warn(text("messageBox.hubJoinFailed.title"),
                                     error == QLatin1String("NOT_ALLOWED") ? text("error.hubNotAllowedJoin") : errorText(error));
    });
    connect(hubs_, &HubController::actFailed, this, [this](const QString&, const QString& error) {
        if (prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), errorText(error));
    });

    connect(page_->hubList(), &HubList::channelClicked, this, &HubUiController::openChannel);
    connect(page_->hubList(), &HubList::joinClicked, this, &HubUiController::openJoin);
    connect(page_->hubList(), &HubList::leaveRequested, this, &HubUiController::confirmLeave);
    connect(panel_, &HubSidePanel::leaveClicked, this, [this] { if (hubs_->isOpen()) confirmLeave(hubs_->openHub()); });
    connect(page_->channelBar(), &ChannelBar::hubInfoClicked, this, [this] { setSideShown(!sideShown_); });

    // Leaving the hub's page, for a channel, a conversation or anything else: nothing is open there any more.
    connect(page_, &ChatPage::hubShownChanged, this, [this](bool shown) {
        if (shown) return;
        hubs_->close();
        editing_.clear();
        page_->hubView()->composer()->setEditingIndicatorVisible(false);
        if (page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
        page_->hubList()->setChosen(QString(), QString());
    });

    // The list: the app's message rows, with what a hub allows.
    delegate->setHubContext(true);
    delegate->setCanManageMessages(false);
    delegate->setCanPinMessages(false);
    delegate->setCanStartThreads(false);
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
            line.text = text("label.hubWaitingFor").arg(hubs_->hostName(*h), timeOf(op->timeMs));
        } else {
            line.kind = UiMessageDelegate::SendLineKind::NotSent;
            line.text = op->state == WaitingOp::State::Expired ? text("label.hubNotSentWaited") : text("label.hubNotSent");
            line.error = op->state == WaitingOp::State::Expired ? errorText(QStringLiteral("EXPIRED")) : errorText(op->error);
        }
        return line;
    });
    connect(delegate, &UiMessageDelegate::retryRequested, this, [this](const QString& id) {
        if (id.startsWith(QLatin1String("hubwait-"))) hubs_->retry(id.mid(8));
    });
    connect(delegate, &UiMessageDelegate::quietWhyRequested, this, &HubUiController::showWhy);
    connect(delegate, &UiMessageDelegate::deleteRequested, this, [this](const QModelIndex& index, bool confirm) {
        const QString id = index.data(UiMessageModel::MessageIdRole).toString();
        if (id.startsWith(QLatin1String("hubwait-"))) {
            hubs_->unsend(id.mid(8));
            return;
        }
        const Hub* h = hubs_->hub(hubs_->openHub());
        if (!h) return;
        // One call: a name holding "%2" stays a name.
        if (confirm && prompts_ && !prompts_->confirm(text("messageBox.hubDeletePost.title"), text("messageBox.hubDeletePost.body").arg(hubs_->hostName(*h))))
            return;
        hubs_->remove(id);
    });
    connect(delegate, &UiMessageDelegate::editRequested, this, [this](const QModelIndex& index) {
        const QString id = index.data(UiMessageModel::MessageIdRole).toString();
        if (id.startsWith(QLatin1String("hubwait-")) || id.startsWith(QLatin1String("divider-"))) return;
        editing_ = id;
        DynQTextEdit* composer = page_->hubView()->composer();
        composer->setTextQuietly(index.data(UiMessageModel::BodyRole).toString());
        composer->setEditingIndicatorVisible(true);
        composer->setFocus();
    });
    connect(delegate, &UiMessageDelegate::reactionToggled, this, &HubUiController::reactFrom);
    connect(delegate, &UiMessageDelegate::reactionPickerRequested, this, [this](const QModelIndex& index, const QRect& anchor) {
        if (!pick_) return;
        const QPersistentModelIndex held(index);
        pick_(anchor, [this, held](const QString& key) {
            if (held.isValid()) reactFrom(held, key);
        });
    });
    connect(view, &HubView::sendRequested, this, &HubUiController::send);
    connect(view, &HubView::escapePressed, this, [this] {
        if (editing_.isEmpty()) return;
        editing_.clear();
        page_->hubView()->composer()->setEditingIndicatorVisible(false);
        page_->hubView()->composer()->clear();
    });

    // Older history near the top.
    connect(view->view()->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (value < 60 && hubs_->hasOlder() && !hubs_->historyLoading() && page_->isHubShown()) {
            loadingOlder_ = true;
            hubs_->loadOlder();
        }
    });

    refreshList();
    refreshTab();
}

void HubUiController::reactFrom(const QModelIndex& index, const QString& key) {
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    if (id.startsWith(QLatin1String("hubwait-")) || id.startsWith(QLatin1String("divider-"))) return;
    bool mine = false;
    for (const Post& p : hubs_->posts())
        if (p.postId == id)
            for (const Reaction& r : p.reactions)
                if (r.emoji == key) mine = r.mine;
    const auto result = hubs_->react(id, key, !mine);
    if (result == HubController::ActError::Full && prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), text("error.hubReactionsFull"));
}

void HubUiController::send(const QString& typed) {
    const auto result = editing_.isEmpty() ? hubs_->post(typed) : hubs_->edit(editing_, typed);
    if (result == HubController::ActError::None || result == HubController::ActError::Empty) {
        page_->hubView()->composer()->clear();
        if (!editing_.isEmpty()) {
            editing_.clear();
            page_->hubView()->composer()->setEditingIndicatorVisible(false);
        }
        return;
    }
    if (!prompts_) return;
    const QString why = result == HubController::ActError::TooLong ? text("error.hubTooLong")
                      : result == HubController::ActError::NotAllowed ? text("error.hubNotAllowed")
                      : result == HubController::ActError::NoKey ? text("error.hubNoKey")
                      : result == HubController::ActError::Full ? text("error.hubWaitingFull") : errorText(QString());
    prompts_->warn(text("messageBox.hubActFailed.title"), why);
}

// --- The list and the tab ------------------------------------------------------------------------------------

void HubUiController::refreshTab() {
    SidebarSwitch* tabs = page_->sidebarSwitch();
    tabs->setHubsShown(hubs_->anyHub());
    tabs->setHubsUnread(hubs_->anyUnread());
}

void HubUiController::refreshList() {
    QVector<HubList::Hub> joined, others;
    for (const Hub& h : hubs_->hubs()) {
        HubList::Hub row;
        row.key = h.key();
        row.name = h.name;
        row.host = hubs_->hostName(h);
        row.hostKey = hubs_->hostKey(h);
        row.hostIcon = hubs_->serverIconOf(h.key(), h.hostFp);
        row.offline = !h.up;
        row.servers = h.servers;
        row.members = h.members;
        row.joining = h.joining;
        row.mayJoin = h.mayJoin;
        if (h.joined) {
            for (const Channel& c : h.channels)
                row.channels.append({ c.id, c.name, c.announcement, hubs_->unread(h.key(), c.id) });
            joined.append(row);
        } else {
            others.append(row);
        }
    }
    // Only the unread counts changed: the rows' counts in place, nothing rebuilt (finding 7).
    QString shape = homeName();
    for (const auto* group : { &joined, &others })
        for (const HubList::Hub& r : *group) {
            shape += QLatin1Char('\n') + r.key + r.name + r.host + (r.offline ? QLatin1Char('o') : QLatin1Char('u'))
                   + QString::number(r.servers) + QLatin1Char('/') + QString::number(r.members) + (r.joining ? QLatin1Char('j') : QLatin1Char('-'))
                   + (r.mayJoin ? QLatin1Char('m') : QLatin1Char('-')) + QString::fromLatin1(r.hostKey.toHex()) + r.hostIcon;
            for (const HubList::Channel& c : r.channels) shape += QLatin1Char('|') + c.id + c.name + (c.announcement ? QLatin1Char('a') : QLatin1Char('t'));
        }
    if (shape == listShape_) {
        for (const HubList::Hub& r : std::as_const(joined))
            for (const HubList::Channel& c : r.channels) page_->hubList()->setUnread(r.key, c.id, c.unread);
        return;
    }
    listShape_ = shape;
    page_->hubList()->setHubs(homeName(), joined, others);
}

void HubUiController::confirmLeave(const QString& hubKey) {
    const Hub* h = hubs_->hub(hubKey);
    if (!h || !h->joined || !prompts_) return;
    // One call each: names holding "%2" stay names.
    if (!prompts_->confirm(text("messageBox.hubLeave.title").arg(h->name), text("messageBox.hubLeave.body").arg(hubs_->hostName(*h))))
        return;
    hubs_->leave(hubKey);
}

// --- Opening -------------------------------------------------------------------------------------------------

void HubUiController::openChannel(const QString& hubKey, const QString& channelId) {
    auto* form = page_->form();

    // Neither a channel nor a conversation is the open one: their lists show none chosen.
    {
        const QSignalBlocker hold(form->channelTree->selectionModel());
        form->channelTree->selectionModel()->clearCurrentIndex();
    }
    form->channelTree->clearSelection();
    form->channelTree->viewport()->update();
    {
        const QSignalBlocker hold(form->dmConversationsView->selectionModel());
        form->dmConversationsView->selectionModel()->clearCurrentIndex();
    }
    form->dmConversationsView->clearSelection();

    session_->setCurrentChannelId(0);
    session_->setCurrentDmPeerId(QString());
    session_->setCurrentNotebookId(QString());
    session_->setMyCalendarOpen(false);
    if (leavePlace_) leavePlace_();

    if (!hubs_->open(hubKey, channelId)) return;
    editing_.clear();
    page_->hubView()->composer()->setEditingIndicatorVisible(false);
    page_->hubView()->composer()->clear();
    page_->showHub();
    page_->sidebarSwitch()->setPage(SidebarSwitch::Page::Hubs);
    page_->hubList()->setChosen(hubKey, channelId);
    refreshOpen();
    refreshPosts();

    // After whatever the channel's leaving set in the header on its way out.
    QTimer::singleShot(0, this, [this] {
        if (page_->isHubShown()) applyBar();
    });
}

void HubUiController::openJoin(const QString& hubKey) {
    if (joinDialog_) return;
    const Hub* h = hubs_->hub(hubKey);
    if (!h || h->joined) return;

    HubJoinDialog::Facts f;
    f.hub = h->name;
    f.description = h->description;
    f.host = hubs_->hostName(*h);
    f.hostKey = hubs_->hostKey(*h);
    f.hostIcon = hubs_->serverIconOf(hubKey, h->hostFp);
    f.servers = h->servers;
    f.members = h->members;
    f.channels = h->channelCount >= 0 ? h->channelCount : h->channels.isEmpty() ? -1 : int(h->channels.size());
    f.home = homeName();
    f.address = session_->user().username() + QLatin1Char('@') + homeName();
    if (h->hostFp.isEmpty()) {
        f.chips.append({ f.home, text("label.hubChipHostYou").arg(f.home), f.hostKey, QString() });
    } else {
        f.chips.append({ f.host, text("label.hubChipHost").arg(f.host), f.hostKey, f.hostIcon });
        f.chips.append({ f.home, text("label.hubChipYou").arg(f.home), hubs_->serverKeyOf(hubKey, QString()), QString() });
    }

    auto* dialog = new HubJoinDialog(f);
    joinDialog_ = dialog;
    connect(dialog, &QDialog::accepted, this, [this, hubKey] { hubs_->join(hubKey); });
    ui::OverlayOptions options;
    options.heading = false;
    ui::Overlay::open(dialog, page_->window(), options);
}

void HubUiController::applyBar() {
    const Hub* h = hubs_->hub(hubs_->openHub());
    const Channel* c = hubs_->channel(hubs_->openHub(), hubs_->openChannel());
    if (!h || !c) return;
    page_->channelBar()->setHub(c->announcement, c->name, h->name, hubs_->hostName(*h), hubs_->hostKey(*h),
                                hubs_->serverIconOf(h->key(), h->hostFp));
    page_->channelBar()->hubInfoButton()->setChecked(sideShown_);
}

void HubUiController::refreshOpen() {
    if (!hubs_->isOpen() || !page_->isHubShown()) return;
    const Hub* h = hubs_->hub(hubs_->openHub());
    const Channel* c = hubs_->channel(hubs_->openHub(), hubs_->openChannel());
    if (!h || !c) return;
    HubView* view = page_->hubView();
    const QString host = hubs_->hostName(*h);

    applyBar();
    view->setOffline(!h->up, host, h->name, h->since);
    view->view()->setChannelName(QString());

    // One call each: names holding "%2" stay names.
    if (!hubs_->mayPost(h->key(), c->id))
        view->setComposer(text("placeholder.hubAdminsOnly").arg(c->name), text("label.hubStoredOn").arg(host), false, false);
    else if (!h->up)
        view->setComposer(text("placeholder.hubMessageOffline").arg(c->name, host), text("label.hubHostOfflineShort"), true, true);
    else
        view->setComposer(text("placeholder.hubMessage").arg(c->name, h->name), text("label.hubStoredOn").arg(host), false, true);
    refreshSide();
}

// --- The posts -----------------------------------------------------------------------------------------------

quint64 HubUiController::authorOf(const QString& key, const QString& fp, const QString& userId, bool* added) {
    const quint64 n = numberOf(fp, userId);
    if (authors_.contains(n)) return n;
    if (added) *added = true;

    // Only what a verified card says (finding 2); a post without one is a quiet row and never gets here.
    const Card* card = hubs_->card(key, fp, userId);
    const QString username = card ? card->username : QLatin1Char('#') + userId;
    UiMessageDelegate::RemoteAuthor a;
    a.hub = true;
    a.name = card && !card->displayName.isEmpty() ? card->displayName : username;
    a.pictureHash = card ? card->avatarHash : QString();
    if (!fp.isEmpty()) {
        a.server = hubs_->serverName(key, fp);
        a.address = username + QLatin1Char('@') + a.server;
        a.serverKey = hubs_->serverKeyOf(key, fp);
        a.iconHash = hubs_->serverIconOf(key, fp);
    }
    if (hubs_->isAdmin(key, fp, userId)) a.tag = text("label.hubAdmin");
    authors_.insert(n, a);
    // The model's username: one's own as it is (edit and delete are offered on it); another server's person's with
    // their server, so no name there passes for one here.
    names_.insert(n, fp.isEmpty() ? username : a.address);
    shown_.insert(n, a.name);
    if (card) hubs_->wantPicture(key, *card);
    return n;
}

model::Message HubUiController::messageFor(const QString& key, const Post& p, Check check) {
    const Hub* h = hubs_->hub(key);
    const QString host = h ? hubs_->hostName(*h) : QString();
    const QDateTime when = QDateTime::fromMSecsSinceEpoch(p.stored > 0 ? p.stored : p.time).toUTC();
    if (check != Check::Valid) {
        const QString who = addressOf(key, p.authorFp, p.authorId);
        model::Message quiet(QString(), text("label.hubQuietRow").arg(who), when);
        const QString id = QStringLiteral("divider-hubquiet-") + QString::number(p.seq);
        quiet.setId(id);
        const QString server = hubs_->serverName(key, p.authorFp);
        quietWhy_.insert(id, check == Check::NoCard ? text("label.hubWhyNoCard").arg(who, host)
                           : check == Check::NoKey ? text("label.hubWhyNoKey").arg(server, homeName())
                           : check == Check::BadCard ? text("label.hubWhyBadCard").arg(who, server)
                                                     : text("label.hubWhyBadSignature").arg(who, host));
        return quiet;
    }
    model::Message m(QString(), p.shownText(), when);
    m.setId(p.postId);
    m.setUserId(authorOf(key, p.authorFp, p.authorId));
    m.setUsername(names_.value(m.userId()));
    m.setEdited(p.edited);
    if (p.edited) m.setEditedAt(QDateTime::fromMSecsSinceEpoch(p.editTime).toUTC());

    // The host's counts as they are (D6, finding 1): this account named when it reacted, the number carried apart.
    const quint64 self = numberOf(QString(), QString::number(session_->user().userId()));
    QVector<model::Reaction> reactions;
    for (const Reaction& r : p.reactions) {
        model::Reaction shown;
        shown.key = r.emoji;
        shown.users.append(r.mine ? self : quint64(0x2000000000000001ULL));
        shown.count = r.count;
        reactions.append(shown);
    }
    m.setReactions(reactions);
    return m;
}

void HubUiController::refreshPosts() {
    HubView* view = page_->hubView();
    UiMessageModel* model = view->model();
    if (!hubs_->isOpen()) {
        authors_.clear();
        names_.clear();
        shown_.clear();
        model->clear();
        return;
    }
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h) return;
    const HubController::MembersState& members = hubs_->members(key);
    const QString ownId = QString::number(session_->user().userId());
    const quint64 self = numberOf(QString(), ownId);
    const QString host = hubs_->hostName(*h);

    // Where the reader is: kept when older posts come in above.
    UiMessageView* list = view->view();
    const bool following = list->followsNewest() || model->rowCount() == 0;
    QString anchorId;
    int anchorOffset = 0;
    if (!following) {
        const QModelIndex top = list->indexAt(QPoint(4, 4));
        if (top.isValid()) {
            anchorId = top.data(UiMessageModel::MessageIdRole).toString();
            anchorOffset = list->visualRect(top).top();
        }
    }

    QList<model::Message> rows;
    authors_.clear();
    names_.clear();
    shown_.clear();
    quietWhy_.clear();
    for (const Post& p : hubs_->posts()) {
        if (p.deleted) continue;
        const Check check = hubs_->checkOf(p.seq);
        // Not checked yet while no card came and the members are still coming: shown once they are in.
        if (check == Check::NoCard && !members.complete && !members.failed) continue;
        rows.append(messageFor(key, p, check));
    }

    // What waits to send, under the posts (D12): "Waiting to send · n", then each.
    const QVector<WaitingOp> waiting = hubs_->waitingPosts(key, hubs_->openChannel());
    waitingShown_ = !waiting.isEmpty();
    if (!waiting.isEmpty()) {
        const qint64 newest = waiting.last().timeMs;
        model::Message line(QString(), text("label.hubWaitingToSend").arg(waiting.size()), QDateTime::fromMSecsSinceEpoch(newest).toUTC());
        line.setId(QStringLiteral("divider-hubwaiting"));
        rows.append(line);
        const quint64 me = authorOf(key, QString(), ownId);
        for (const WaitingOp& w : waiting) {
            model::Message m(QString(), w.text, QDateTime::fromMSecsSinceEpoch(w.timeMs).toUTC());
            m.setId(QStringLiteral("hubwait-") + w.opId);
            m.setUserId(me);
            m.setUsername(names_.value(me));
            rows.append(m);
        }
    }
    if (!names_.contains(self)) authorOf(key, QString(), ownId);

    UiMessageDelegate* delegate = view->delegate();
    delegate->setCurrentUsername(names_.value(self));
    model->setOwnUserId(self);
    model->setUserNames(names_, shown_);
    model->setMessages(rows);
    for (const WaitingOp& w : waiting) model->setSendState(QStringLiteral("hubwait-") + w.opId, 1);

    // History missing while the host is away: "History is on <host>" over what waits.
    view->setHistoryMissing(hubs_->historyMissing() || (!h->up && hubs_->posts().isEmpty()), host, homeName());

    if (following) {
        list->scrollToBottom();
    } else if (!anchorId.isEmpty()) {
        const int row = model->rowForMessageId(anchorId);
        if (row >= 0) {
            list->scrollTo(model->index(row), QAbstractItemView::PositionAtTop);
            list->verticalScrollBar()->setValue(list->verticalScrollBar()->value() - anchorOffset);
        }
    }
    loadingOlder_ = false;
}

void HubUiController::refreshPost(qint64 seq, bool added) {
    // One post of an event (finding 7): its row alone, unless the shape of the list changes.
    HubView* view = page_->hubView();
    UiMessageModel* model = view->model();
    const QString key = hubs_->openHub();
    Post post;
    bool held = false;
    for (const Post& p : hubs_->posts())
        if (p.seq == seq) {
            post = p;
            held = true;
        }
    const Check check = hubs_->checkOf(seq);
    const QString quietId = QStringLiteral("divider-hubquiet-") + QString::number(seq);
    if (!held || post.deleted) {
        refreshPosts();
        return;
    }

    bool newAuthor = false;
    if (check == Check::Valid) authorOf(key, post.authorFp, post.authorId, &newAuthor);
    if (newAuthor) model->setUserNames(names_, shown_);
    const model::Message m = messageFor(key, post, check);
    const bool following = view->view()->followsNewest();
    if (added) {
        // New at the end: appended, unless waiting rows are below the posts.
        if (waitingShown_ || (check == Check::NoCard && !hubs_->members(key).complete)) {
            refreshPosts();
            return;
        }
        model->addMessage(m);
        if (following) view->view()->scrollToBottom();
        return;
    }
    // Changed in place (an edit or a reaction); a row that turned quiet or verified changes its id: all again.
    const bool quietNow = check != Check::Valid;
    if (model->rowForMessageId(quietNow ? quietId : post.postId) < 0 || !model->replaceMessage(m)) refreshPosts();
}

// --- The side panel ------------------------------------------------------------------------------------------

void HubUiController::setSideShown(bool shown) {
    sideShown_ = shown;
    if (page_->isHubShown()) page_->setSidePanel(shown ? panel_ : nullptr);
    page_->channelBar()->hubInfoButton()->setChecked(shown);
    if (shown) refreshSide();
}

void HubUiController::refreshSide() {
    if (!hubs_->isOpen() || !page_->isHubShown()) return;
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h) return;
    const QString host = hubs_->hostName(*h);
    page_->setSidePanel(sideShown_ ? panel_ : nullptr);

    // While the host is away: what still works (board HubOffline).
    if (!h->up) {
        QStringList others;
        for (const ServerEntry& s : hubs_->members(key).servers)
            if (!s.fp.isEmpty() && !s.host && others.size() < 2) others << hubs_->serverName(key, s.fp);
        QVector<HubSidePanel::Fact> facts;
        // One call each: names holding "%2" stay names.
        facts.append({ true, others.isEmpty() ? text("label.hubFactWorks").arg(homeName())
                                              : text("label.hubFactWorksWith").arg(homeName(), others.join(QStringLiteral(", "))) });
        facts.append({ true, text("label.hubFactWrite").arg(homeName(), host) });
        facts.append({ true, text("label.hubFactDelete") });
        facts.append({ false, text("label.hubFactWait").arg(host) });
        facts.append({ false, text("label.hubFactExpire") });
        panel_->setOffline(text("label.hubWhileOffline").arg(host), facts);
        return;
    }

    // The members by server: this one first, then the host, then the rest.
    const HubController::MembersState& m = hubs_->members(key);
    const QString ownId = QString::number(session_->user().userId());
    const QLocale locale;
    QVector<HubSidePanel::Group> groups;
    for (const ServerEntry& s : groupOrder(m.servers, QString())) {
        HubSidePanel::Group g;
        g.server = hubs_->serverName(key, s.fp);
        g.serverKey = hubs_->serverKeyOf(key, s.fp);
        g.serverIcon = hubs_->serverIconOf(key, s.fp);
        const QString name = g.server.toUpper();
        g.head = s.fp.isEmpty() ? text("label.hubGroupYours").arg(name, locale.toString(s.members))
               : s.host ? text("label.hubGroupHost").arg(name, locale.toString(s.members))
                        : text("label.hubGroupOther").arg(name, locale.toString(s.members));
        for (const QString& memberKeyText : m.order) {
            const int slash = memberKeyText.indexOf(QLatin1Char('/'));
            if (memberKeyText.left(slash) != s.fp) continue;
            // Only members whose card verifies are listed, by what it says (finding 2).
            const Card* verified = hubs_->card(key, s.fp, memberKeyText.mid(slash + 1));
            if (!verified) continue;
            const Card& c = *verified;
            HubSidePanel::Person p;
            p.name = c.displayName.isEmpty() ? c.username : c.displayName;
            p.letter = c.username;
            p.pictureHash = c.avatarHash;
            const bool you = c.fp.isEmpty() && c.userId == ownId;
            const QString address = c.username + QLatin1Char('@') + g.server;
            const bool admin = hubs_->isAdmin(key, c.fp, c.userId);
            p.sub = you ? (admin ? text("label.hubYouAdmin") : text("label.hubYou"))
                        : admin ? text("label.hubAddressAdmin").arg(address) : address;
            if (you) g.people.prepend(p);
            else g.people.append(p);
            hubs_->wantPicture(key, c);
        }
        groups.append(g);
    }
    // One call: numbers as the language writes them.
    panel_->setMembers(text("label.hubMembersCount").arg(locale.toString(m.total), locale.toString(m.servers.size())), groups,
                       text("label.hubStoresNote").arg(host));
}

// --- Why? ----------------------------------------------------------------------------------------------------

QString HubUiController::whyText(const QString& rowId) const {
    return quietWhy_.value(rowId);
}

void HubUiController::showWhy(const QString& rowId) {
    if (!prompts_ || !quietWhy_.contains(rowId)) return;
    prompts_->info(text("messageBox.hubWhy.title"), quietWhy_.value(rowId));
}

}
