/**
 * @file HubUiController.cpp
 * @brief Implementation of HubUiController.h.
 * @author SashexSRB
 */

#include "HubUiController.h"

#include "src/controllers/sources/ChannelSource.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/dm/PlexusPeople.h"
#include "src/controllers/sources/HubCallSource.h"
#include "src/controllers/hub/HubController.h"
#include "src/model/Role.h"
#include "src/network/AttachmentTransfer.h"
#include "src/network/BlockedUsers.h"
#include "src/network/GifFavorites.h"
#include "src/network/GifService.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/shared/SecureProtocol.h"
#include "src/session/ClientSession.h"
#include "src/theme/DisplayPrefs.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"
#include "src/controllers/sources/MemberSource.h"
#include "src/controllers/sources/SearchSource.h"
#include "src/model/SearchText.h"
#include "src/utils/MessageMarkup.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/models/UsersTreeModel.h"

#include <QStandardItemModel>
#include "src/utils/ExpressionCatalog.h"
#include "src/ui/components/dialogs/HubJoinDialog.h"
#include "src/ui/components/dialogs/ImageViewerDialog.h"
#include "src/ui/components/elements/Attachments/SaveAttachment.h"
#include "src/ui/components/elements/Search/SearchPanel.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/components/elements/Friends/FriendMenu.h"
#include "src/ui/components/elements/Hub/HubBanners.h"
#include "src/controllers/UiController.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/elements/MemberCard/MemberCard.h"
#include "src/ui/components/elements/Pins/PinsPanel.h"
#include "src/ui/components/elements/Hub/HubsPage.h"
#include "src/ui/components/elements/Sidebar/SidebarSwitch.h"
#include "src/controllers/sources/HubThreadSource.h"
#include "src/ui/components/elements/Threads/ThreadPanel.h"
#include "src/ui/components/elements/Voice/StreamSide.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/Avatars.h"
#include "src/ui/Menu.h"
#include "src/ui/PopupArea.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"
#include "src/ui/pages/server/HubDialogs.h"
#include "src/ui/pages/server/PlexusFormat.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/AttachmentFiles.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/DateTimeFormat.h"
#include "src/utils/MessageMarkup.h"
#include "src/utils/RevealInFolder.h"
#include "ui_chatPage.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QSettings>
#include <QStandardPaths>
#include <QLocale>
#include <QRegularExpression>
#include <QScrollBar>
#include <QToolButton>
#include <QTimer>


#include <algorithm>
#include <utility>

namespace synapsys::controller {

using namespace hubwire;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("HubUiController", key); }

    /** @brief The least pause before the open hub's header and side panel are drawn again. */
    constexpr int kPostsPauseMs = 30;

    /** @brief Opens a menu at @p at, inside the window it belongs to: above the point when there is no room under it. */
    void popUpInWindow(QMenu* menu, const QPoint& at) {
        const QRect area = synapsys::ui::popupArea(menu, at);
        const QSize size = menu->sizeHint();
        QPoint pos = at;
        if (pos.y() + size.height() > area.bottom()) pos.setY(std::max(area.top(), at.y() - size.height()));
        if (pos.x() + size.width() > area.right()) pos.setX(std::max(area.left(), area.right() - size.width()));
        menu->popup(pos);
    }

}

// --- The members, in the members column --------------------------------------------------------------------------

/** @brief One member as the hub's members column lists them. */
struct HubMemberRow {
    QString name;          ///< Shown name.
    QString letter;        ///< Whose initial while no picture is held.
    QString pictureHash;
    QString detail;        ///< "you", "name@alias", "name@alias · hub admin", "name@alias · hub moderator".
    QString fp;            ///< Their server; empty for this one.
    QString userId;
    bool menu = false;     ///< Theirs has a menu: everyone but oneself.
};

/** @brief One server's members. */
struct HubMemberGroup {
    QString head;          ///< "SYNTAGMA · YOUR SERVER · 62".
    QString server;        ///< Its shown name, on its badge.
    QByteArray serverKey;
    QString serverIcon;
    QVector<HubMemberRow> people;
};

/** A hub's members by server in the members list's roles. */
class HubMembersModel : public QStandardItemModel {
public:
    enum Role { PictureRole = UsersTreeModel::PeerUserRole + 1, MenuRole };

    explicit HubMembersModel(QObject* parent) : QStandardItemModel(parent) {}

    void setRoster(const UsersTreeModel* roster) { roster_ = roster; }

    /** @brief The groups shown: the same people in the same places are changed in place, so the list keeps its scroll. */
    void show(const QVector<HubMemberGroup>& groups) {
        if (sameShape(groups)) {
            for (int g = 0; g < groups.size(); ++g) {
                fillGroup(item(g), groups[g]);
                for (int r = 0; r < groups[g].people.size(); ++r) fillRow(item(g)->child(r), groups[g].people[r]);
            }
            return;
        }

        clear();
        for (const HubMemberGroup& group : groups) {
            auto* head = new QStandardItem;
            head->setFlags(Qt::ItemIsEnabled);
            fillGroup(head, group);
            for (const HubMemberRow& person : group.people) {
                auto* row = new QStandardItem;
                row->setFlags(Qt::ItemIsEnabled);
                fillRow(row, person);
                head->appendRow(row);
            }
            appendRow(head);
        }
    }

    /** @brief The roster or the pictures held changed: every member's row is drawn again. */
    void touchRows() {
        for (int g = 0; g < rowCount(); ++g) {
            const QModelIndex group = index(g, 0);
            if (const int n = rowCount(group)) emit dataChanged(index(0, 0, group), index(n - 1, 0, group));
        }
    }

    QVariant data(const QModelIndex& at, int role) const override {
        if (!at.parent().isValid()) return QStandardItemModel::data(at, role);
        switch (role) {
            // The picture's hash only once it is held: their initial until then, as before it came.
            case UsersTreeModel::AvatarHashRole: {
                const QString hash = QStandardItemModel::data(at, PictureRole).toString();
                return hash.isEmpty() || utils::AvatarStore::instance().get(hash).isEmpty() ? QString() : hash;
            }
            case UsersTreeModel::AvatarBase64Role: {
                const QString hash = QStandardItemModel::data(at, PictureRole).toString();
                return hash.isEmpty() ? QString() : utils::AvatarStore::instance().get(hash);
            }
            case UsersTreeModel::StatusRole:
            case UsersTreeModel::CustomStatusRole:
            case UsersTreeModel::RoleColorRole:
                return local(at).data(role);
            // Their own status line in the detail's place: the detail on hover.
            case Qt::ToolTipRole: {
                const QString detail = QStandardItemModel::data(at, UsersTreeModel::DetailRole).toString();
                if (detail.isEmpty() || local(at).data(UsersTreeModel::CustomStatusRole).toString().isEmpty()) return {};
                return ui::plainToolTip(detail);
            }
            default:
                return QStandardItemModel::data(at, role);
        }
    }

private:
    bool sameShape(const QVector<HubMemberGroup>& groups) const {
        if (rowCount() != groups.size()) return false;
        for (int g = 0; g < groups.size(); ++g) {
            const QStandardItem* head = item(g);
            if (head->rowCount() != groups[g].people.size()) return false;
            for (int r = 0; r < groups[g].people.size(); ++r) {
                const QStandardItem* row = head->child(r);
                if (row->data(UsersTreeModel::PeerServerRole).toString() != groups[g].people[r].fp
                    || row->data(UsersTreeModel::PeerUserRole).toString() != groups[g].people[r].userId)
                    return false;
            }
        }
        return true;
    }

    static void fillGroup(QStandardItem* head, const HubMemberGroup& group) {
        head->setData(group.head, Qt::DisplayRole);
        head->setData(group.server, UsersTreeModel::ServerNameRole);
        head->setData(group.serverKey, UsersTreeModel::ServerKeyRole);
        head->setData(group.serverIcon, UsersTreeModel::ServerIconRole);
    }

    static void fillRow(QStandardItem* row, const HubMemberRow& person) {
        row->setData(person.name, Qt::DisplayRole);
        row->setData(person.name, UsersTreeModel::ShownNameRole);
        row->setData(person.letter, UsersTreeModel::UsernameRole);
        row->setData(person.detail, UsersTreeModel::DetailRole);
        row->setData(person.fp, UsersTreeModel::PeerServerRole);
        row->setData(person.userId, UsersTreeModel::PeerUserRole);
        row->setData(person.pictureHash, PictureRole);
        row->setData(person.menu, MenuRole);
    }

    /** @return This server's member's row in its roster; invalid for another server's. */
    QModelIndex local(const QModelIndex& at) const {
        if (!roster_ || !QStandardItemModel::data(at, UsersTreeModel::PeerServerRole).toString().isEmpty()) return {};
        return roster_->indexOfUser(QStandardItemModel::data(at, UsersTreeModel::PeerUserRole).toString().toULongLong());
    }

    QPointer<const UsersTreeModel> roster_;
};

/** The open hub's members for the members column: by server, with how many, where the hub is stored and Leave hub; while the host is offline, what still works. */
class HubMemberSource : public MemberSource {
public:
    explicit HubMemberSource(HubUiController* hub) : MemberSource(hub), hub_(hub), rows_(new HubMembersModel(this)) {}

    QAbstractItemModel* model() const override { return rows_; }

    HubMembersModel* rows() const { return rows_; }

    MembersPanel::Frame frame() const override { return frame_; }

    void setFrame(const MembersPanel::Frame& frame) {
        if (frame == frame_) return;
        frame_ = frame;
        emit frameChanged();
    }

    // Copies: a slot may list the members again, and the row with them.
    void openCard(const QModelIndex& row, const QRect& globalRow) override {
        const QString fp = row.data(UsersTreeModel::PeerServerRole).toString();
        const QString userId = row.data(UsersTreeModel::PeerUserRole).toString();
        hub_->showCard(fp, userId, globalRow, true);
    }

    void openMenu(const QModelIndex& row, const QPoint& globalPos) override {
        if (!row.data(HubMembersModel::MenuRole).toBool()) return;
        const QString fp = row.data(UsersTreeModel::PeerServerRole).toString();
        const QString userId = row.data(UsersTreeModel::PeerUserRole).toString();
        hub_->openMemberMenu(fp, userId, globalPos);
    }

    void act() override {
        if (hub_->hubs_->isOpen()) hub_->confirmLeave(hub_->hubs_->openHub());
    }

private:
    HubUiController* hub_;
    HubMembersModel* rows_;
    MembersPanel::Frame frame_;
};

// --- The search, in the channel page's Search panel -------------------------------------------------------------

/** The open hub's search for SearchController: the host runs it over the hub's posts and replies; every result is checked here as a post is, in the channel it is in, and results by people this account blocked are left out (E5). */
class HubSearchSource : public SearchSource {
public:
    explicit HubSearchSource(HubUiController* hub) : SearchSource(hub), hub_(hub), hubs_(hub->hubs_) {
        connect(hubs_, &HubController::searchChanged, this, [this] { refresh(); });
        // The host back: a search it could not answer goes again.
        connect(hubs_, &HubController::hostBack, this, [this](const QString& key) {
            if (active_ && waitingForHost_ && key == hubs_->openHub()) emit runAgain();
        });
    }

    QString placeholder() const override {
        const Hub* h = hubs_->hub(hubs_->openHub());
        // One call: a name holding "%2" stays a name.
        return h ? text("placeholder.hubSearch").arg(h->name) : searchText("placeholder.searchServer");
    }

    QString placeKey() const override { return QStringLiteral("hub:") + hubs_->openHub(); }

    utils::SearchNames names() const override {
        utils::SearchNames n;
        memberByNumber_.clear();
        const QString key = hubs_->openHub();
        const Hub* h = hubs_->hub(key);
        if (!h) return n;

        // The members whose card verifies, by the name this client shows (others with their server).
        quint64 number = 0;
        for (const QString& mk : hubs_->members(key).order) {
            const int slash = mk.indexOf(QLatin1Char('/'));
            const QString fp = mk.left(slash), id = mk.mid(slash + 1);
            const Card* c = hubs_->card(key, fp, id);
            if (!c) continue;
            ++number;
            memberByNumber_.insert(number, qMakePair(fp, id));
            n.members.append({ number, fp.isEmpty() ? c->username : c->username + QLatin1Char('@') + hubs_->serverName(key, fp) });
        }
        for (const Channel& c : h->channels) n.channels.append({ c.id, c.name });
        return n;
    }

    Offer offer() const override {
        Offer o;
        o.keys = { QStringLiteral("from"), QStringLiteral("in"), QStringLiteral("has"), QStringLiteral("before"), QStringLiteral("after") };
        o.kinds = { QStringLiteral("link"), QStringLiteral("image"), QStringLiteral("file") };
        o.openChannel = hubs_->openChannel();
        o.openChannelDetail = text("hint.hubThisChannel");
        return o;
    }

    QString refusal(const utils::SearchQuery& query) const override {
        // What a hub's host takes: one author, one channel, one kind; no mentions or pins (F6).
        const quint8 kinds = query.has;
        const int kindCount = ((kinds & model::search::HasLink) ? 1 : 0) + ((kinds & model::search::HasImage) ? 1 : 0)
                            + ((kinds & (model::search::HasFile | model::search::HasVideo)) ? 1 : 0);
        if (query.authorIds.size() > 1 || query.channelIds.size() > 1 || kindCount > 1 || !query.mentionIds.isEmpty() || query.pinned)
            return text("label.hubSearchOneEach");
        return requestFor(query).valid() ? QString() : text("label.hubSearchNeedsMore");
    }

    void run(const utils::SearchQuery& query) override {
        const Hub* h = hubs_->hub(hubs_->openHub());
        if (!h) return;
        active_ = true;
        listed_.clear();
        roots_.clear();
        consumed_ = 0;
        // The host away: said at once, asked again when it is back.
        waitingForHost_ = !h->up;
        if (waitingForHost_) {
            hubs_->clearSearch();
            emit message(text("label.hubSearchOffline").arg(hubs_->hostName(*h)));
            return;
        }
        emit searching();
        hubs_->search(requestFor(query));
    }

    void loadMore() override { if (active_) hubs_->loadMoreSearch(); }

    void activate(const SearchPanel::Result& result) override {
        hub_->openFound(result.channelId, result.messageId, roots_.value(result.messageId));
    }

    void stop() override {
        if (!active_) return;
        active_ = false;
        waitingForHost_ = false;
        listed_.clear();
        roots_.clear();
        consumed_ = 0;
        hubs_->clearSearch();
    }

private:
    hubwire::SearchRequest requestFor(const utils::SearchQuery& query) const {
        hubwire::SearchRequest request;
        request.text = query.text;
        request.channel = query.channelIds.value(0);
        if (!query.authorIds.isEmpty()) {
            const auto member = memberByNumber_.value(query.authorIds.first());
            request.authorFp = hubs_->wireFingerprint(member.first);
            request.authorId = member.second;
        }
        const quint8 kinds = query.has;
        request.has = (kinds & model::search::HasLink) ? QStringLiteral("link") : (kinds & model::search::HasImage) ? QStringLiteral("image")
                    : (kinds & (model::search::HasFile | model::search::HasVideo)) ? QStringLiteral("file") : QString();
        request.after = query.afterMs.value_or(0);
        request.before = query.beforeMs.value_or(0);
        return request;
    }

    void refresh() {
        if (!active_) return;
        const HubController::SearchState& state = hubs_->searchState();
        const QString key = hubs_->openHub();
        const Hub* h = hubs_->hub(key);
        if (!h || !state.loaded) return;

        const auto words = [&](const QString& e) {
            return e == QLatin1String("HOST_OFFLINE") || e == QLatin1String("PEER_UNREACHABLE") ? text("label.hubSearchOffline").arg(hubs_->hostName(*h))
                 : e == QLatin1String("RATE_LIMITED") ? text("label.hubSearchTooFast")
                 : e == QLatin1String("DISCONNECTED") ? searchText("label.searchOffline")
                                                      : searchText("label.searchFailed");
        };
        // The host away: asked again by itself once it is back (review 8).
        if (state.error == QLatin1String("HOST_OFFLINE") || state.moreError == QLatin1String("HOST_OFFLINE")) waitingForHost_ = true;
        if (!state.error.isEmpty()) {
            emit message(words(state.error));
            return;
        }

        // Another page added to the ones listed, or the list anew.
        const bool append = consumed_ > 0 && state.found.size() >= consumed_ && state.found.first().post.postId == firstId_;
        if (!append) {
            listed_.clear();
            roots_.clear();
            consumed_ = 0;
            leftOut_ = 0;
        }
        QVector<SearchPanel::Result> results;
        for (int i = consumed_; i < state.found.size(); ++i) {
            const hubwire::Found& f = state.found[i];
            // Nothing someone blocked wrote (E5); the count says as much.
            if (hubs_->trust().blocked(key, f.post.authorFp, f.post.authorId)) {
                ++leftOut_;
                continue;
            }
            const Channel* c = hubs_->channel(key, f.channel);
            // The panel puts the channel's "#" before it; a reply: its channel and the thread it is in.
            const QString channel = c ? c->name : QString();
            const QString where = f.post.isReply() ? searchText("label.searchInThread").arg(channel, text("label.hubThread")) : channel;
            const Check check = hubs_->searchCheckOf(f.post.postId);
            const QString address = hubs_->trust().addressOf(key, f.post.authorFp, f.post.authorId);
            const Card* card = check == Check::Valid ? hubs_->card(key, f.post.authorFp, f.post.authorId) : nullptr;
            const QString author = card ? (card->displayName.isEmpty() ? card->username : card->displayName) : address;
            // Only verified words, mentions as names; one that fails says so, as its row does.
            const QString found = check == Check::Valid ? utils::MessageMarkup::body(hubs_->plainMentions(key, f.post.shownText())).left(kSearchExcerpt)
                                                        : hubs_->trust().quietLine(key, f.post.authorFp, f.post.authorId);
            results.append({ f.post.postId, f.channel, where, author,
                             QDateTime::fromMSecsSinceEpoch(f.post.stored > 0 ? f.post.stored : f.post.time).toUTC(), found });
            listed_.append(f.post.postId);
            if (!f.post.thread.isEmpty()) roots_.insert(f.post.postId, f.post.thread);
        }
        consumed_ = int(state.found.size());
        firstId_ = state.found.isEmpty() ? QString() : state.found.first().post.postId;
        emit found(results, std::max(0, state.total - leftOut_), state.more, append);
        // A later page that did not come: what was found stays, the reason beside its count (review 7).
        if (!state.moreError.isEmpty()) emit note(words(state.moreError));
    }

    static QString searchText(const char* key) { return QCoreApplication::translate("SearchController", key); }

    /** @brief A result's words, at most. */
    static constexpr int kSearchExcerpt = 400;

    HubUiController* hub_;
    HubController* hubs_;
    mutable QHash<quint64, QPair<QString, QString>> memberByNumber_;   ///< names()' numbers -> (fp, userId).
    QStringList listed_;                 ///< The results taken in, in order.
    QHash<QString, QString> roots_;      ///< A reply's thread root, by its postId.
    int consumed_ = 0;                   ///< Results of HubController's list taken in (listed or left out).
    int leftOut_ = 0;                    ///< Of those, left out (blocked authors).
    QString firstId_;                    ///< The first result's postId, to tell a further page from a new list.
    bool active_ = false;                ///< run() until stop().
    bool waitingForHost_ = false;        ///< The search shown waits for the hub's host: run again when it is back.
};

// --- The pins, in the channel page's Pinned list ------------------------------------------------------------------

/** A hub channel's pins for PinController: asked from the host while the list is open, newest first, those of blocked people left out, Unpin for moderators and up; a hub's pins have no search. */
class HubPinSource : public PinSource {
public:
    explicit HubPinSource(HubUiController* hub) : PinSource(hub), hub_(hub) {
        connect(hub_->hubs_, &HubController::pinsChanged, this, [this] { if (open_) give(); });
        // Blocks changed (E5): the list hides or shows again.
        connect(&network::BlockedUsers::instance(), &network::BlockedUsers::changed, this, [this] { if (open_) give(); });
    }

    void open(const QString&) override {
        // Asked afresh each time the list opens; dropped when it closes.
        if (!open_) hub_->hubs_->setPinsShown(true);
        open_ = true;
        give();
    }

    void close() override {
        if (!std::exchange(open_, false)) return;
        hub_->hubs_->setPinsShown(false);
    }

    void loadMore() override { hub_->hubs_->loadMorePins(); }

    MessageSource::Outcome setPinned(const QString& messageId, bool pin) override {
        return HubMessageSource::outcomeOf(hub_->hubs_->setPinned(messageId, pin));
    }

    void jump(const QString& messageId) override { hub_->jumpTo(messageId, QString()); }

private:
    /** @brief The list as the host gave it, or that it is on its way. */
    void give() {
        HubController* hubs = hub_->hubs_;
        if (!hubs->isOpen()) return;
        const HubController::ListState& pins = hubs->pins();
        if (!pins.loaded) {
            emit loading();
            return;
        }
        const QString key = hubs->openHub();
        Page page;
        for (const Post& p : pins.posts) {
            // What someone blocked wrote is not listed here either (as the channel's pins).
            if (hubs->trust().blocked(key, p.authorFp, p.authorId)) continue;
            const Check check = pins.checks.value(p.postId, Check::NoCard);
            const Card* card = check == Check::Valid ? hubs->card(key, p.authorFp, p.authorId) : nullptr;
            PinsPanel::Entry e;
            e.messageId = p.postId;
            e.author = card ? (card->displayName.isEmpty() ? card->username : card->displayName) : hubs->trust().addressOf(key, p.authorFp, p.authorId);
            e.sent = QDateTime::fromMSecsSinceEpoch(p.stored > 0 ? p.stored : p.time).toUTC();
            e.excerpt = hubs->trust().excerpt(key, p, check);
            page.pins.append(e);
        }
        page.more = pins.more;
        page.mayUnpin = mayPin(hubs->myRank(key));
        emit firstPage(page);
    }

    HubUiController* hub_;
    bool open_ = false;
};

HubUiController::HubUiController(HubController* hubs, ChatPage* page, session::ClientSession* session, ui::IUserPrompts* prompts,
                                 QObject* parent)
    : QObject(parent), hubs_(hubs), page_(page), session_(session), prompts_(prompts) {
    // The page and its widgets go before the connection and the controllers when the window closes (quit while connected).
    connect(page, &QObject::destroyed, this, &HubUiController::pageGone);

    // The header and side panel drawn again once for a burst of member changes.
    postsTimer_ = new QTimer(this);
    postsTimer_->setSingleShot(true);
    postsTimer_->setInterval(kPostsPauseMs);
    connect(postsTimer_, &QTimer::timeout, this, [this] {
        if (!page_) return;
        refreshOpen();
        refreshSide();
    });

    // The members in the members column (MemberListController), by server.
    members_ = new HubMemberSource(this);

    // the Pinned and Threads pages and the open thread, the local panels' look in the same column.
    // The pins in the channel page's own Pinned list (PinController), from the hub.
    pinSource_ = new HubPinSource(this);
    // The open thread in the channel page's own thread panel: its replies as a model of that list's.
    threadPanel_ = page_->threadPanel();

    // the hub's Search page, the local search panel's look in the same column.
    // The search in the channel page's own Search panel (SearchController), asked of the host.
    searchSource_ = new HubSearchSource(this);
}

void HubUiController::setTransfer(network::AttachmentTransfer* transfer) {
    if (transfer_ || !transfer) return;
    transfer_ = transfer;
    // A failed post's files going up again (Retry): the new ids into its words, then sent again (review 10: an entry is
    // taken out of reuploads_ before anything that may call back into here).
    connect(transfer_, &network::AttachmentTransfer::uploadHashed, this, [this](const QString& ref, const QString& hash) {
        for (Reupload& r : reuploads_)
            if (r.oldByRef.contains(ref)) r.hashByRef.insert(ref, hash);
    });
    connect(transfer_, &network::AttachmentTransfer::uploadFinished, this, [this](const QString& ref, const QString& attachmentId) {
        QString opId;
        for (auto it = reuploads_.cbegin(); it != reuploads_.cend() && opId.isEmpty(); ++it)
            if (it->oldByRef.contains(ref)) opId = it.key();
        if (opId.isEmpty()) return;
        Reupload r = reuploads_.take(opId);
        const FileRef old = r.oldByRef.take(ref);
        r.done << attachmentId;
        const Hub* h = hubs_->hub(r.hubKey);
        const WaitingOp* op = hubs_->waitingOp(opId);
        const QString fresh = h ? hostFileId(h->hostFp, hubs_->ownFingerprint(), attachmentId) : QString();
        // The same blob, so the same hash; anything else is not the post's file. A post deleted meanwhile: quietly undone.
        if (!h || !op || fresh.isEmpty() || r.hashByRef.value(ref) != old.hash) {
            abandon(r);
            if (h && op && prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), text("error.hubReuploadFailed"));
            return;
        }
        r.newIds.insert(old.id, fresh);
        if (!r.oldByRef.isEmpty()) {
            reuploads_.insert(opId, r);
            return;
        }
        QVector<FileRef> files;
        for (FileRef f : op->files) {
            f.id = r.newIds.value(f.id);
            f.size = 0;
            files.append(f);
        }
        const QString words = utils::MessageMarkup::rewriteAttachmentIds(op->text, [&](const QString& id) { return r.newIds.value(id); });
        hubs_->retryWith(opId, words, files);
    });
    connect(transfer_, &network::AttachmentTransfer::uploadFailed, this, [this](const QString& ref, const QString& error) {
        QString opId;
        for (auto it = reuploads_.cbegin(); it != reuploads_.cend() && opId.isEmpty(); ++it)
            if (it->oldByRef.contains(ref)) opId = it.key();
        if (opId.isEmpty()) return;
        Reupload r = reuploads_.take(opId);
        r.oldByRef.remove(ref);
        abandon(r);
        // Lost with the connection, or the post gone: nothing to say; Retry again does it all again.
        if (error != QLatin1String("DISCONNECTED") && hubs_->waitingOp(opId) && prompts_)
            prompts_->warn(text("messageBox.hubActFailed.title"), HubMessageSource::errorText(error));
    });
}

void HubUiController::abandon(const Reupload& r) {
    // What is still going up stops; what went up is let go on the server.
    for (const QString& other : r.oldByRef.keys()) transfer_->cancelUpload(other);
    for (const QString& id : r.done) transfer_->release(id);
}

HubJoinDialog* HubUiController::joinDialog() const {
    return joinDialog_.data();
}

QString HubUiController::homeName() const {
    return homeName_ ? homeName_() : QString();
}

UiMessageView* HubUiController::list() const {
    return page_->form()->listMessages;
}

DynQTextEdit* HubUiController::composer() const {
    return page_->form()->inputMessage;
}

HubBanners* HubUiController::banners() const {
    return page_->hubBanners();
}

void HubUiController::setMessageLists(UiController* lists, HubMessageSource* messages) {
    if (lists_ || !lists) return;
    lists_ = lists;
    messages_ = messages;
    // Drawn as the channel's lists, with the hub's look and menu; a card or a channel it names opens here.
    messages_->bindRows(lists_->addListModel(list(), messages_->rows(), messages_->menuRules()), false);
    messages_->bindRows(lists_->addListModel(threadPanel_->view(), messages_->threadRows(), messages_->menuRules()), true);
    connect(messages_, &HubMessageSource::cardWanted, this, [this](const QString& fp, const QString& userId, const QRect& anchor) {
        showCard(fp, userId, anchor);
    });
    connect(messages_, &HubMessageSource::channelWanted, this, [this](const QString& channelId) {
        if (hubs_->isOpen()) openChannel(hubs_->openHub(), channelId);
    });
    connect(messages_, &HubMessageSource::linkWanted, this, [this](const QString& href, const QString& words) {
        if (people_.openLink) people_.openLink(href, words);
    });
    connect(messages_, &HubMessageSource::rowsShown, this, &HubUiController::onRowsShown);
}

void HubUiController::showRows(bool hub) {
    if (!lists_ || !page_) return;
    lists_->showListModel(list(), hub ? messages_->rows() : lists_->getMessageModel());
}

void HubUiController::setComposer(const QString& placeholder, const QString& right, bool warn, bool enabled) {
    DynQTextEdit* edit = composer();
    edit->setPlaceholderText(placeholder);
    edit->setCapLine(right, warn);
    edit->setEnabled(enabled);
}

void HubUiController::connectSignals() {
    connect(hubs_, &HubController::hubsChanged, this, [this] {
        refreshList();
        refreshTab();
        refreshOpen();
        refreshThread();
        if (channelsDialog_)
            if (const Hub* h = hubs_->hub(channelsHub_)) channelsDialog_->setChannels(h->channels);
    });
    connect(hubs_, &HubController::unreadChanged, this, [this] {
        refreshList();
        refreshTab();
    });
    connect(hubs_, &HubController::membersChanged, this, [this](const QString& key) {
        // Ranks of any hub may change who keeps its channels (the Hubs list's Edit channels…).
        refreshList();
        // The hub's servers came: the Move pop-up's list.
        if (moveDialog_ && key == moveHub_) moveDialog_->setTargets(moveTargets(key));
        if (key == hubs_->openHub() && !postsTimer_->isActive()) postsTimer_->start();
    });
    connect(hubs_, &HubController::threadChanged, this, [this] {
        const QString root = hubs_->openThreadRoot();
        if (root.isEmpty()) { if (side_ == Side::Thread) setSide(Side::Members); }
        else if (side_ != Side::Thread) openThread(root);  // opened from the Threads list
        else refreshThread();
    });
    connect(hubs_, &HubController::pictureStored, this, [this] {
        if (page_->isHubShown()) list()->viewport()->update();
        threadPanel_->view()->viewport()->update();
        members_->rows()->touchRows();
    });
    connect(hubs_, &HubController::joinFailed, this, [this](const QString&, const QString& error) {
        if (prompts_) prompts_->warn(text("messageBox.hubJoinFailed.title"),
                                     error == QLatin1String("NOT_ALLOWED") ? text("error.hubNotAllowedJoin") : HubMessageSource::errorText(error));
    });
    connect(hubs_, &HubController::actFailed, this, [this](const QString& op, const QString& error) {
        // A channel act the Channels pop-up sent: said there, where it was asked.
        if (op == QLatin1String("channel") && channelsDialog_) {
            channelsDialog_->showError(HubMessageSource::errorText(error));
            return;
        }
        // The owner's move: what the target's or the switch's refusals mean, not a join's or a post's.
        QString why = HubMessageSource::errorText(error);
        if (op == QLatin1String("move") && error == QLatin1String("NOT_LINKED")) why = text("error.hubMoveNotLinked");
        else if (op == QLatin1String("move") && error == QLatin1String("PEER_UNREACHABLE")) why = text("error.hubMoveUnreachable");
        else if (op == QLatin1String("move") && error == QLatin1String("NOT_SUPPORTED")) why = text("error.hubMoveNotSupported");
        else if (op == QLatin1String("movecancel") && error == QLatin1String("NOT_ALLOWED")) why = text("error.hubMoveSwitching");
        else if (op == QLatin1String("movecancel") && error == QLatin1String("NOT_FOUND")) why = text("error.hubMoveNone");
        if (prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), why);
    });
    connect(hubs_, &HubController::channelAnswered, this, [this](const QString& error) {
        if (channelsDialog_) channelsDialog_->showError(error.isEmpty() ? QString() : HubMessageSource::errorText(error));
    });
    // Taken out of a hub (E4): said in an in-app notice; the list follows on its own.
    connect(hubs_, &HubController::outOfHub, this, [this](const QString& hubName, const QString& reason) {
        if (!prompts_) return;
        // One call: a name holding "%2" stays a name.
        prompts_->info(text("messageBox.hubOut.title"),
                       (reason == QLatin1String("banned") ? text("label.hubBannedFrom")
                        : reason == QLatin1String("moved") ? text("label.hubMovedOut") : text("label.hubRemovedFrom")).arg(hubName));
    });

    connect(page_->hubsPage(), &HubsPage::channelClicked, this, [this](const QString& key, const QString& channelId) {
        openChannel(key, channelId);
    });
    // Hub calls: who is in each, under its row.
    if (calls_) {
        connect(calls_, &HubCallSource::peopleChanged, page_->hubsPage(), [this, list = QPointer<HubsPage>(page_->hubsPage())](const QString& key,
                                                                                                                         const QString& channelId) {
            if (list) list->setCallPeople(key, channelId, calls_->peopleOf(key, channelId));
        });
    }
    connect(page_->hubsPage(), &HubsPage::joinClicked, this, &HubUiController::openJoin);
    connect(page_->hubsPage(), &HubsPage::leaveRequested, this, &HubUiController::confirmLeave);
    connect(page_->hubsPage(), &HubsPage::editChannelsRequested, this, &HubUiController::openChannels);
    // Its owner's move: the pop-up, or the cancel's yes; the move's end re-keys everything held for the hub.
    connect(page_->hubsPage(), &HubsPage::moveRequested, this, &HubUiController::openMove);
    connect(page_->hubsPage(), &HubsPage::cancelMoveRequested, this, &HubUiController::confirmCancelMove);
    connect(hubs_, &HubController::hubMoved, this, &HubUiController::onHubMoved);
    connect(hubs_, &HubController::moveStarted, this, &HubUiController::onMoveStarted);
    connect(banners(), &HubBanners::movedNoticeClosed, this, [this] { movedNotices_.remove(hubs_->openHub()); });
    // A hub's ranks asked for when its menu opens and they are not known yet (it was never opened here).
    connect(page_->hubsPage(), &HubsPage::headerMenuOpened, hubs_, &HubController::fetchRanks);

    // The Search page: a result opens its channel, its thread, the post.

    // Retry of a post with files uploads them again; a host back lets what failed meanwhile load again.
    connect(hubs_, &HubController::reuploadWanted, this, &HubUiController::reupload);
    connect(hubs_, &HubController::hostBack, this, [] {
        utils::AttachmentImages::instance().retryTransient();
        utils::AttachmentFiles::instance().retryTransient();
    });
    // Save As while the host is away: said as that, in-app; the file can be saved once it is back.
    connect(&utils::AttachmentFiles::instance(), &utils::AttachmentFiles::saveWaitsForHost, this, [this] {
        const Hub* h = hubs_->hub(hubs_->openHub());
        if (!prompts_) return;
        // One call: a name holding "%2" stays a name.
        prompts_->warn(text("messageBox.hubSaveWaits.title"), text("label.hubSaveWaits").arg(h ? hubs_->hostName(*h) : QString()));
    });

    // The open thread.
    connect(threadPanel_, &ThreadPanel::closeRequested, this, [this] {
        if (side_ != Side::Thread) return;
        hubs_->closeThread();
        setSide(Side::Members);
    });
    connect(threadPanel_->view()->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (value < 60 && hubs_->hasOlderReplies() && !hubs_->repliesLoading() && side_ == Side::Thread) hubs_->loadOlderReplies();
    });

    // Leaving the hub's page, for a channel, a conversation or anything else: nothing is open there any more.
    // Another place opened over the same list: the hub channel is left.
    connect(session_, &session::ClientSession::placeChanged, this, [this](const model::Place& place) {
        if (page_ && place.isValid() && place.kind != model::PlaceKind::HubChannel) page_->leaveHub();
    });
    connect(page_, &ChatPage::hubShownChanged, this, [this](bool shown) {
        showRows(shown);
        if (shown) return;
        hubs_->close();
        session_->setCurrentHubChannel(QString(), QString());
        if (side_ == Side::Thread) releaseThreadPanel();
        if (side_ == Side::Thread) side_ = Side::Members;
        if (card_) card_->hide();
        jumpPost_.clear();
        jumpRoot_.clear();
        for (QWidget* w : { static_cast<QWidget*>(threadPanel_),
                            static_cast<QWidget*>(page_->streamSide()) })
            if (page_->sidePanel() == w) page_->setSidePanel(nullptr);
        page_->hubsPage()->setChosen(QString(), QString());
    });

    refreshList();
    refreshTab();
}

void HubUiController::warnAct(HubController::ActError result) {
    warn(HubMessageSource::outcomeOf(result));
}

void HubUiController::warn(const MessageSource::Outcome& outcome) {
    if (!outcome.done && !outcome.title.isEmpty() && prompts_) prompts_->warn(outcome.title, outcome.text);
}

void HubUiController::reupload(const QString& opId) {
    const WaitingOp* op = hubs_->waitingOp(opId);
    const Hub* h = op ? hubs_->hub(op->hubKey()) : nullptr;
    if (!op || !h || !transfer_ || reuploads_.contains(opId)) return;

    // From this device's copies, sealed as they went: the same blobs, so the same hashes.
    Reupload r;
    r.hubKey = op->hubKey();
    QVector<QPair<QString, FileRef>> paths;
    for (const FileRef& f : op->files) {
        const QString local = localFileId(r.hubKey, f.id, f.hash);
        QString path = utils::AttachmentImages::instance().cachedPath(local);
        if (path.isEmpty()) path = utils::AttachmentFiles::instance().cachedPath(local);
        if (path.isEmpty()) {
            if (prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), text("error.hubFilesGone"));
            return;
        }
        paths.append({ path, f });
    }
    for (const auto& [path, f] : std::as_const(paths)) {
        const QString ref = transfer_->uploadFile(path, network::AttachmentTransfer::hubTarget(h->hostFp, h->hub));
        if (ref.isEmpty()) {
            for (const QString& other : r.oldByRef.keys()) transfer_->cancelUpload(other);
            if (prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), text("error.hubFilesGone"));
            return;
        }
        r.oldByRef.insert(ref, f);
    }
    reuploads_.insert(opId, r);
}

void HubUiController::pageGone() {
    // Every longer-lived sender into this controller. The session is the window's and may be gone already: its
    // connections went with it.
    const QList<const QObject*> senders{ hubs_, transfer_, calls_, messages_, gifs_,
                                         &utils::AttachmentFiles::instance(), &utils::AttachmentImages::instance(),
                                         &network::BlockedUsers::instance(), &theme::DisplayPrefs::instance(), &AvatarCache::instance() };
    for (const QObject* sender : senders)
        if (sender) QObject::disconnect(sender, nullptr, this, nullptr);
}

void HubUiController::setVoice(VoiceController* voice) {
    if (calls_ || !voice) return;
    calls_ = new HubCallSource(hubs_, voice, session_, prompts_, this);
    calls_->setHomeName([this] { return homeName(); });
}

// --- Moves -----------------------------------------------------------------------------------------

QVector<HubMoveDialog::Target> HubUiController::moveTargets(const QString& key) const {
    // The hub's taking-part servers as the host reports them (M1): never the host, this server by its own name.
    QVector<HubMoveDialog::Target> out;
    const Hub* h = hubs_->hub(key);
    if (!h) return out;
    for (const ServerEntry& s : hubs_->members(key).servers) {
        if (s.host || s.fp == h->hostFp) continue;
        out.append({ hubs_->wireFingerprint(s.fp), s.fp.isEmpty() ? homeName() : hubs_->serverName(key, s.fp) });
    }
    return out;
}

HubMoveDialog* HubUiController::moveDialog() const {
    return moveDialog_.data();
}

void HubUiController::openMove(const QString& key) {
    const Hub* h = hubs_->hub(key);
    if (moveDialog_ || !h || !h->joined || h->moving || !hubs_->isOwner(key)) return;

    // The hub's servers come with its members' first page: asked for when not held, the list fills in then.
    if (hubs_->members(key).servers.isEmpty()) hubs_->fetchRanks(key);
    auto* dialog = new HubMoveDialog(h->name, moveTargets(key));
    moveDialog_ = dialog;
    moveHub_ = key;
    connect(dialog, &HubMoveDialog::moveRequested, this, [this, dialog](const QString& target) {
        const auto result = hubs_->move(moveHub_, target);
        if (result == HubController::ActError::None) {
            dialog->accept();
            return;
        }
        dialog->showError(result == HubController::ActError::Moving ? text("error.hubMoving")
                          : result == HubController::ActError::NoKey ? text("error.hubNoKey")
                          : result == HubController::ActError::Full ? text("error.hubWaitingFull") : text("error.hubNotAllowed"));
    });
    ui::OverlayOptions options;
    options.heading = false;
    ui::Overlay::open(dialog, page_->window(), options);
}

void HubUiController::confirmCancelMove(const QString& hubKey) {
    // A copy: the question waits in its own loop, and the menu that named the hub may go meanwhile.
    const QString key = hubKey;
    const Hub* h = hubs_->hub(key);
    if (!h || !h->moving || !prompts_) return;
    // One call each: names holding "%2" stay names.
    if (!prompts_->confirm(text("messageBox.hubCancelMove.title").arg(h->name),
                           text("messageBox.hubCancelMove.body").arg(hubs_->moveTargetName(*h), hubs_->hostName(*h))))
        return;
    // Moved, failed or canceled while the question was open: nothing left to cancel here.
    const Hub* now = hubs_->hub(key);
    if (!now || !now->moving) return;
    warnAct(hubs_->cancelMove(key));
}

void HubUiController::onMoveStarted(const QString& key, const QString& targetFp, const QStringList& unlinked) {
    // Said once to the owner: the move runs, and which servers cannot follow it (they leave the hub at the switch).
    const Hub* h = hubs_->hub(key);
    if (!h) return;
    QStringList names;
    for (const QString& fp : unlinked) names << hubs_->serverName(key, fp);
    if (names.isEmpty()) moveLeaving_.remove(key);
    else if (moveLeaving_.size() < kHubsMax || moveLeaving_.contains(key)) moveLeaving_.insert(key, names);
    const QString to = hubs_->serverName(key, targetFp);
    refreshOpen();
    if (!prompts_) return;
    // One call each: names holding "%2" stay names.
    prompts_->info(text("messageBox.hubMoveStarted.title"),
                   names.isEmpty() ? text("label.hubMoveStarted").arg(h->name, to)
                                   : text("label.hubMoveStartedLeaving").arg(h->name, to, names.join(QStringLiteral(", "))));
}

void HubUiController::onHubMoved(const QString& oldKey, const QString& newKey) {
    // The notice under the hub's new key until it is closed; a pop-up of the old pair has nothing to act on.
    movedNotices_.remove(oldKey);
    moveLeaving_.remove(oldKey);
    movingSeen_.remove(oldKey);
    if (movedNotices_.size() < kHubsMax) movedNotices_.insert(newKey);
    if (moveDialog_ && moveHub_ == oldKey) moveDialog_->reject();
    if (!page_) return;  // the window closing (pageGone())

    // The open hub followed (HubController re-keyed it): the list's choice and the page under the new key.
    if (hubs_->openHub() == newKey && page_->isHubShown()) {
        session_->setCurrentHubChannel(newKey, hubs_->openChannel());
        page_->hubsPage()->setChosen(newKey, hubs_->openChannel());
        refreshOpen();
    }
}

// --- The list and the tab ------------------------------------------------------------------------------------

void HubUiController::refreshTab() {
    if (!page_) return;  // the window closing (pageGone())
    SidebarSwitch* tabs = page_->sidebarSwitch();
    tabs->setHubsShown(hubs_->anyHub());
    tabs->setHubsUnread(hubs_->anyUnread());
}

void HubUiController::refreshList() {
    if (!page_) return;  // the window closing (pageGone())
    QVector<HubsPage::Hub> joined, others;
    for (const Hub& h : hubs_->hubs()) {
        HubsPage::Hub row;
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
        row.mayEditChannels = h.joined && !h.moving && (hubs_->mayEditChannels(h.key()) || isHostOperator(h.key()));
        // Its owner moves it, or cancels the move until the switch.
        row.mayMove = h.joined && !h.moving && hubs_->isOwner(h.key());
        row.mayCancelMove = h.joined && h.moving && h.moving->state != QLatin1String("switching") && hubs_->isOwner(h.key());
        if (h.joined) {
            const QString blocked = calls_ ? calls_->blockedWhy(h.key()) : QString();
            for (const Channel& c : h.channels) {
                HubsPage::Channel item;
                item.id = c.id;
                item.name = c.name;
                item.announcement = c.announcement;
                item.unread = hubs_->unread(h.key(), c.id);
                item.kind = c.kind;
                if (c.isCall() && calls_) {
                    item.people = calls_->peopleOf(h.key(), c.id);
                    item.callBlocked = !blocked.isEmpty();
                    item.callTip = blocked;
                }
                row.channels.append(item);
            }
            joined.append(row);
        } else {
            others.append(row);
        }
    }
    // Only the unread counts changed: the rows' counts in place, nothing rebuilt (finding 7).
    QString shape = homeName();
    for (const auto* group : { &joined, &others })
        for (const HubsPage::Hub& r : *group) {
            shape += QLatin1Char('\n') + r.key + r.name + r.host + (r.offline ? QLatin1Char('o') : QLatin1Char('u'))
                   + QString::number(r.servers) + QLatin1Char('/') + QString::number(r.members) + (r.joining ? QLatin1Char('j') : QLatin1Char('-'))
                   + (r.mayJoin ? QLatin1Char('m') : QLatin1Char('-')) + (r.mayEditChannels ? QLatin1Char('e') : QLatin1Char('-'))
                   + (r.mayMove ? QLatin1Char('v') : QLatin1Char('-')) + (r.mayCancelMove ? QLatin1Char('c') : QLatin1Char('-'))
                   + QString::fromLatin1(r.hostKey.toHex()) + r.hostIcon;
            for (const HubsPage::Channel& c : r.channels)
                shape += QLatin1Char('|') + c.id + c.name + QString::number(int(c.kind)) + (c.callBlocked ? QLatin1Char('b') : QLatin1Char('-')) + c.callTip;
        }
    if (shape == listShape_) {
        for (const HubsPage::Hub& r : std::as_const(joined))
            for (const HubsPage::Channel& c : r.channels) {
                page_->hubsPage()->setUnread(r.key, c.id, c.unread);
                if (c.isCall()) page_->hubsPage()->setCallPeople(r.key, c.id, c.people);
            }
        return;
    }
    listShape_ = shape;
    page_->hubsPage()->setHubs(homeName(), joined, others);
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
    // Neither a channel nor a conversation is the open one: their lists show none chosen.
    page_->clearChosenRows();
    session_->clearPlace();
    if (leavePlace_) leavePlace_();

    if (!hubs_->open(hubKey, channelId)) return;
    session_->setCurrentHubChannel(hubKey, channelId);
    page_->showHub();
    showRows(true);
    page_->sidebarSwitch()->setPage(SidebarSwitch::Page::Hubs);
    page_->hubsPage()->setChosen(hubKey, channelId);
    // A call channel's panels as a channel's, its call asked for.
    if (const Channel* c = hubs_->channel(hubKey, channelId); c && c->isCall()) page_->showChannelView(c->kind);
    if (calls_) calls_->listCalls(hubKey);
    refreshOpen();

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
    if (!page_) return;  // the window closing (pageGone())
    const Hub* h = hubs_->hub(hubs_->openHub());
    const Channel* c = hubs_->channel(hubs_->openHub(), hubs_->openChannel());
    if (!h || !c) return;
    page_->channelBar()->setHub(c->announcement, c->name, h->name, hubs_->hostName(*h), hubs_->hostKey(*h),
                                hubs_->serverIconOf(h->key(), h->hostFp));
    if (c->isCall())
        page_->channelBar()->setHubCall(c->kind == model::ChannelType::Voice ? model::ChannelType::Voice : model::ChannelType::Streaming);
    // A streaming channel's buttons and tabs after the bar was set (setHub() clears its tabs).
    emit barApplied();
}

void HubUiController::refreshOpen() {
    if (!page_) return;  // the window closing (pageGone())
    if (!hubs_->isOpen() || !page_->isHubShown()) return;
    const Hub* h = hubs_->hub(hubs_->openHub());
    const Channel* c = hubs_->channel(hubs_->openHub(), hubs_->openChannel());
    if (!h || !c) return;
    HubBanners* bar = banners();
    const QString host = hubs_->hostName(*h);

    applyBar();
    bar->setOffline(!h->up, host, h->name, h->since);
    bar->setCallNote(c->isCall() && calls_ ? calls_->blockedWhy(h->key()) : QString());

    // A move: its banner while it runs, posting paused; once it moved, the notice until it is closed.
    const bool moving = h->moving.has_value();
    if (moving) {
        const QString to = hubs_->moveTargetName(*h);
        const QLocale locale;
        // One call each: names holding "%2" stay names.
        const QString line = h->moving->state == QLatin1String("asked") ? text("label.hubMovingAsked").arg(to)
                           : h->moving->state == QLatin1String("switching") ? text("label.hubMovingSwitching").arg(to)
                           : h->moving->total > 0 ? text("label.hubMovingCopyingOf").arg(locale.toString(h->moving->done),
                                                                                           locale.toString(h->moving->total))
                                                  : text("label.hubMovingCopying");
        // The owner was told which servers cannot follow when the move started: the banner keeps saying it. A member whose
        // own server cannot follow is told so too.
        QStringList leaving = moveLeaving_.value(h->key());
        if (leaving.isEmpty() && h->moving->leaving) leaving << hubs_->homeName();
        bar->setMoving(text("label.hubMovingBanner").arg(h->name, to),
                        leaving.isEmpty() ? line : line + QLatin1Char('\n') + text("label.hubMovingLeaving").arg(leaving.join(QStringLiteral(", "))),
                        h->moving->done, h->moving->total);
    } else if (movedNotices_.contains(h->key())) {
        bar->setMovedNotice(text("label.hubMovedNotice").arg(h->name, host));
    } else {
        bar->hideMoveBanner();
    }
    // The servers that leave are forgotten once a move seen running ends (moved, failed or cancelled).
    if (moving) movingSeen_.insert(h->key());
    else if (movingSeen_.remove(h->key())) moveLeaving_.remove(h->key());
    list()->setChannelName(QString());

    // Files while the hub's cap allows them (F7): "Files up to N MB" with the host's name, as a remote DM says its cap.
    const qint64 cap = hubs_->mayPost(h->key(), c->id) ? messages_->maxFileBytes(homeMaxBytes_) : 0;
    const int mb = cap > 0 ? int(std::max<qint64>(1, cap / (1024 * 1024))) : 0;
    composer()->setAttachmentsEnabled(cap > 0 && transfer_);
    // GIFs as a channel's composer has them: uploaded to the hub, so only while it takes files.
    composer()->setGifEnabled(cap > 0 && transfer_ && gifs_);

    // One call each: names holding "%2" stay names.
    if (moving)
        setComposer(text("placeholder.hubMoving").arg(h->name), text("label.hubStoredOn").arg(host), false, false);
    else if (!hubs_->mayPost(h->key(), c->id))
        setComposer(text("placeholder.hubAdminsOnly").arg(c->name), text("label.hubStoredOn").arg(host), false, false);
    else if (!h->up)
        setComposer(text("placeholder.hubMessageOffline").arg(c->name, host),
                          mb > 0 ? text("label.hubFilesHostOffline").arg(mb) : text("label.hubHostOfflineShort"), true, true);
    else
        setComposer(text("placeholder.hubMessage").arg(c->name, h->name),
                          mb > 0 ? text("label.hubFilesStoredOn").arg(QString::number(mb), host) : text("label.hubStoredOn").arg(host), false, true);
    refreshSide();
}

// --- The posts -----------------------------------------------------------------------------------------------

void HubUiController::onRowsShown() {
    if (!page_) return;  // the window closing (pageGone())
    const Hub* h = hubs_->hub(hubs_->openHub());
    if (!h) return;

    // History missing while the host is away: "History is on <host>" over what waits.
    banners()->setHistoryMissing(hubs_->historyMissing() || (!h->up && hubs_->posts().isEmpty()), hubs_->hostName(*h), homeName());

    // A post the Search page asked for, once its channel's newest page is in (older ones are not looked for).
    if (!jumpPost_.isEmpty() && !hubs_->historyLoading()) {
        const QString post = jumpPost_, root = jumpRoot_;
        jumpPost_.clear();
        jumpRoot_.clear();
        QTimer::singleShot(0, this, [this, post, root] { jumpTo(post, root); });
    }
}

void HubUiController::openFound(const QString& channelId, const QString& postId, const QString& threadRoot) {
    const QString key = hubs_->openHub();
    if (!hubs_->channel(key, channelId)) return;
    if (channelId != hubs_->openChannel() || !page_->isHubShown()) {
        // Its channel first (the search is the hub's, it stays); the post once the channel's posts are in.
        jumpPost_ = postId;
        jumpRoot_ = threadRoot;
        openChannel(key, channelId);
        return;
    }
    if (!jumpTo(postId, threadRoot)) {
        jumpPost_ = postId;
        jumpRoot_ = threadRoot;
    }
}

bool HubUiController::jumpTo(const QString& postId, const QString& threadRoot) {
    // A reply: its thread, from the root held (the list's, a pin, a root listed, or found).
    if (!threadRoot.isEmpty()) {
        if (!hubs_->findPost(threadRoot)) return false;
        openThread(threadRoot);
        return true;
    }
    const int row = messages_->rows()->rowForMessageId(postId);
    if (row < 0 || !page_->isHubShown()) return false;
    list()->scrollTo(messages_->rows()->index(row), QAbstractItemView::PositionAtCenter);
    auto* rows = static_cast<UiMessageDelegate*>(list()->itemDelegate());
    rows->setFlashedMessageId(postId);
    list()->viewport()->update();
    QTimer::singleShot(1600, rows, [this, rows] {
        rows->setFlashedMessageId(QString());
        if (page_ && page_->isHubShown()) list()->viewport()->update();
    });
    return true;
}

// --- The side panel ------------------------------------------------------------------------------------------

void HubUiController::setSideShown(bool shown) {
    setSide(shown ? Side::Members : Side::None);
}

void HubUiController::setSide(Side side) {
    if (side == Side::Thread && hubs_->openThreadRoot().isEmpty()) side = Side::Members;
    const Side before = side_;
    side_ = side;

    hubs_->setMembersShown(side == Side::Members);
    if (side != Side::Thread && !hubs_->openThreadRoot().isEmpty() && before == Side::Thread) hubs_->closeThread();
    if (side == Side::Thread && before != Side::Thread) {
        page_->setThreadInMiddle(false);
        lists_->showListModel(threadPanel_->view(), messages_->threadRows());
    } else if (side != Side::Thread && before == Side::Thread) {
        releaseThreadPanel();
    }
    refreshSide();
    if (side == Side::Thread) refreshThread();
}

SearchSource* HubUiController::searchSource() const {
    return searchSource_;
}

MemberSource* HubUiController::memberSource() const {
    return members_;
}

void HubUiController::setRoster(const UsersTreeModel* roster) {
    members_->rows()->setRoster(roster);
    if (!roster) return;
    connect(roster, &UsersTreeModel::membersChanged, members_, [this] { members_->rows()->touchRows(); });
    connect(roster, &UsersTreeModel::treeRebuilt, members_, [this] { members_->rows()->touchRows(); });
}

void HubUiController::refreshSide() {
    if (!page_) return;  // the window closing (pageGone())
    if (!hubs_->isOpen() || !page_->isHubShown()) return;
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h) return;
    const QString host = hubs_->hostName(*h);

    // Which page: the members (or, the host away, what still works), or the open thread.
    QWidget* shown = nullptr;
    switch (side_) {
        case Side::None:    shown = nullptr; break;
        // A streaming channel's People and Chat, as a channel's; the members column otherwise.
        case Side::Members: {
            const Channel* open = hubs_->channel(key, hubs_->openChannel());
            shown = open && open->kind == model::ChannelType::Streaming ? static_cast<QWidget*>(page_->streamSide()) : nullptr;
            break;
        }
        case Side::Thread:  shown = threadPanel_; break;
    }
    // The open thread over the Pinned and Threads lists, which go (they come back from their buttons).
    if (side_ == Side::Thread) {
        page_->show(ChatPage::RightPanel::Pins, false);
        page_->show(ChatPage::RightPanel::Threads, false);
    }
    page_->setSidePanel(shown);

    // While the host is away: what still works (board HubOffline).
    if (!h->up) {
        QStringList others;
        for (const ServerEntry& s : hubs_->members(key).servers)
            if (!s.fp.isEmpty() && !s.host && others.size() < 2) others << hubs_->serverName(key, s.fp);
        QVector<MembersPanel::Fact> facts;
        // One call each: names holding "%2" stay names.
        facts.append({ true, others.isEmpty() ? text("label.hubFactWorks").arg(homeName())
                                              : text("label.hubFactWorksWith").arg(homeName(), others.join(QStringLiteral(", "))) });
        facts.append({ true, text("label.hubFactWrite").arg(homeName(), host) });
        facts.append({ true, text("label.hubFactDelete") });
        facts.append({ false, text("label.hubFactWait").arg(host) });
        facts.append({ false, text("label.hubFactExpire") });
        members_->setFrame({ text("label.hubWhileOffline").arg(host), {}, {}, {}, facts });
        return;
    }

    // The members by server: this one first, then the host, then the rest.
    const HubController::MembersState& m = hubs_->members(key);
    const QString ownId = QString::number(session_->user().userId());
    const QLocale locale;
    QVector<HubMemberGroup> groups;
    for (const ServerEntry& s : groupOrder(m.servers, QString())) {
        HubMemberGroup g;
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
            HubMemberRow p;
            p.name = c.displayName.isEmpty() ? c.username : c.displayName;
            p.letter = c.username;
            p.pictureHash = c.avatarHash;
            const bool you = c.fp.isEmpty() && c.userId == ownId;
            const QString address = c.username + QLatin1Char('@') + g.server;
            const Rank rank = hubs_->rankOf(key, c.fp, c.userId);
            // The owner and admins show as "hub admin" (as the board shows the creator), moderators as "hub moderator".
            p.detail = you ? (rank >= Rank::Admin ? text("label.hubYouAdmin") : rank == Rank::Moderator ? text("label.hubYouModerator") : text("label.hubYou"))
                        : rank >= Rank::Admin ? text("label.hubAddressAdmin").arg(address)
                        : rank == Rank::Moderator ? text("label.hubAddressModerator").arg(address) : address;
            p.fp = c.fp;
            p.userId = c.userId;
            // Everyone else's menu has their card at least; what the viewer's rank allows after it.
            p.menu = !you;
            if (you) g.people.prepend(p);
            else g.people.append(p);
            hubs_->wantPicture(key, c);
        }
        groups.append(g);
    }
    // One call: numbers as the language writes them; the servers taking part, one or n.
    members_->rows()->show(groups);
    members_->setFrame({ text("label.hubMembers"),
                         m.servers.size() == 1 ? text("label.hubMembersCountOneServer").arg(locale.toString(m.total))
                                               : text("label.hubMembersCount").arg(locale.toString(m.total), locale.toString(m.servers.size())),
                         text("label.hubStoresNote").arg(host), text("button.hubLeave"), {} });
}

// --- Pins, threads and the open thread --------------------------------------------------------------

void HubUiController::releaseThreadPanel() {
    // The channel's own thread rows again, and its composer as a channel's thread has it.
    lists_->showListModel(threadPanel_->view(), nullptr);
    DynQTextEdit* input = threadPanel_->input();
    input->clear();
    input->setCapLine(QString());
    input->setGifEnabled(true);
}

void HubUiController::openThread(const QString& rootPostId) {
    if (!hubs_->openThread(rootPostId)) return;
    setSide(Side::Thread);
    // Once the panel is laid out beside the channel: a hidden widget takes no focus.
    QTimer::singleShot(0, this, [this] { if (page_ && side_ == Side::Thread) threadPanel_->input()->setFocus(); });
}

void HubUiController::refreshThread() {
    if (!page_) return;  // the window closing (pageGone())
    const auto root = hubs_->threadRootPost();
    if (!hubs_->isOpen() || !root) return;
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    const Channel* c = hubs_->channel(key, hubs_->openChannel());
    if (!h || !c) return;

    // The header: "Thread" over "#lobby · 3 replies".
    const QString replies = HubThreadSource::repliesText(root->replies);
    // One call: a name holding "%2" stays a name.
    threadPanel_->setHubThread(text("label.hubThread"), text("label.hubThreadLine").arg(c->name, replies));
    // Replies pause too while the hub moves.
    threadPanel_->input()->setPlaceholderText(h->moving ? text("placeholder.hubMoving").arg(h->name) : text("placeholder.hubReplyInThread"));
    threadPanel_->input()->setEnabled(!h->moving);
    // Files in replies too (review 13), with the channel's cap line.
    const qint64 cap = messages_->maxFileBytes(homeMaxBytes_);
    const int mb = cap > 0 ? int(std::max<qint64>(1, cap / (1024 * 1024))) : 0;
    threadPanel_->input()->setAttachmentsEnabled(cap > 0 && transfer_);
    threadPanel_->input()->setGifEnabled(cap > 0 && transfer_ && gifs_);
    threadPanel_->input()->setCapLine(h->up ? (mb > 0 ? text("label.hubFilesStoredOn").arg(QString::number(mb), hubs_->hostName(*h)) : QString())
                                            : (mb > 0 ? text("label.hubFilesHostOffline").arg(mb) : text("label.hubHostOfflineShort")));
}

// --- The members' menu, bans and channels -----------------------------------------------------------

QMenu* HubUiController::openMemberMenu(const QString& fp, const QString& userId, const QPoint& globalPos) {
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h || hubs_->isSelf(fp, userId)) return nullptr;
    const Rank me = hubs_->myRank(key);
    const Rank them = hubs_->rankOf(key, fp, userId);

    using synapsys::ui::menuIcon;
    auto* menu = new synapsys::ui::Menu(page_);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    // Their card and a conversation first, as the members list's menu has them.
    const auto home = [](const char* key) { return QCoreApplication::translate("UiController", key); };
    connect(menu->addAction(menuIcon(u"user"), home("contextAction.profile.text")), &QAction::triggered, this,
            [this, fp, userId, globalPos] { showCard(fp, userId, QRect(globalPos, QSize(1, 1)), true); });
    if (const Card* c = hubs_->card(key, fp, userId); c && people_.startDm) {
        const bool here = fp.isEmpty() || fp == hubs_->ownFingerprint();
        const auto server = here ? std::nullopt : synapsys::network::PlexusPeersStore::instance().byFingerprint(fp);
        const QString peer = here ? userId : server && server->linked ? network::peer::remoteKey(server->tag, userId) : QString();
        const QString username = c->username;
        if (!peer.isEmpty())
            connect(menu->addAction(menuIcon(u"dm"), home("contextAction.sendMessage.text")), &QAction::triggered, this,
                    [this, peer, username] { if (people_.startDm) people_.startDm(peer, username); });
    }
    menu->addSeparator();

    // Ranks: the owner makes admins; admins and up make moderators and take a role back (E2).
    if (maySetRank(me, them, Rank::Admin))
        connect(menu->addAction(menuIcon(u"shield-check"), text("action.hubMakeAdmin")), &QAction::triggered, this,
                [this, key, fp, userId] { warnAct(hubs_->setRank(key, fp, userId, Rank::Admin)); });
    if (maySetRank(me, them, Rank::Moderator))
        connect(menu->addAction(menuIcon(u"shield"), text("action.hubMakeModerator")), &QAction::triggered, this,
                [this, key, fp, userId] { warnAct(hubs_->setRank(key, fp, userId, Rank::Moderator)); });
    if (them != Rank::Member && maySetRank(me, them, Rank::Member))
        connect(menu->addAction(menuIcon(u"roles"), text("action.hubRemoveRole")), &QAction::triggered, this,
                [this, key, fp, userId] { warnAct(hubs_->setRank(key, fp, userId, Rank::Member)); });

    // Add friend: a member here, or one of a server linked here; hidden for friends and servers without friend requests.
    if (const Card* c = hubs_->card(key, fp, userId)) {
        const bool here = fp.isEmpty() || fp == hubs_->ownFingerprint();
        const auto server = here ? std::nullopt : synapsys::network::PlexusPeersStore::instance().byFingerprint(fp);
        if (here || server)
            synapsys::ui::friends::addEntry(*menu, here ? QString() : fp, userId, c->username, here ? QString() : server->alias);
    }

    // Taking them out goes last, after a line, in red.
    QList<QAction*> dangerous;
    if (mayKick(me, them)) {
        QAction* kick = synapsys::ui::Menu::markDanger(menu->addAction(text("action.hubKick")), u"leave");
        connect(kick, &QAction::triggered, this, [this, key, fp, userId] { warnAct(hubs_->kick(key, fp, userId)); });
        dangerous << kick;
    }
    if (mayBan(me, them)) {
        QAction* ban = synapsys::ui::Menu::markDanger(menu->addAction(text("action.hubBan")), u"block");
        connect(ban, &QAction::triggered, this, [this, fp, userId] { confirmBan(fp, userId); });
        dangerous << ban;
    }
    // This server's operator blocks a person of another server, linked or not (17g-6a E2E): Settings lists linked ones only.
    if (!fp.isEmpty() && isOperator_ && isOperator_() && plexusSend_) {
        // One call: a name holding "%2" stays a name.
        QAction* block = synapsys::ui::Menu::markDanger(menu->addAction(text("action.hubBlockOn").arg(homeName())), u"block");
        connect(block, &QAction::triggered, this, [this, fp, userId] { confirmBlock(fp, userId); });
        dangerous << block;
    }
    if (!dangerous.isEmpty()) {
        for (QAction* action : std::as_const(dangerous)) menu->removeAction(action);
        if (!menu->isEmpty()) menu->addSeparator();
        menu->addActions(dangerous);
    }
    if (menu->isEmpty()) {
        menu->deleteLater();
        return nullptr;
    }
    popUpInWindow(menu, globalPos);
    return menu;
}

void HubUiController::confirmBan(const QString& fp, const QString& userId) {
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h) return;
    auto* dialog = new HubBanDialog(hubs_->trust().addressOf(key, fp, userId), h->name);
    connect(dialog, &QDialog::accepted, this, [this, dialog, key, fp, userId] {
        warnAct(hubs_->ban(key, fp, userId, dialog->removePosts()));
    });
    ui::OverlayOptions options;
    options.heading = false;
    ui::Overlay::open(dialog, page_->window(), options);
}

void HubUiController::confirmBlock(const QString& fp, const QString& userId) {
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h || fp.isEmpty() || !plexusSend_ || !isOperator_ || !isOperator_()) return;
    auto* dialog = new HubBlockDialog(hubs_->trust().addressOf(key, fp, userId), homeName(), h->name, h->hostFp.isEmpty());
    connect(dialog, &QDialog::accepted, this, [this, fp, userId] {
        // The fingerprint as the wire writes it; this server's own people are never offered.
        const QString wire = hubs_->wireFingerprint(fp);
        if (wire.isEmpty() || !plexusSend_) return;
        blockPending_ = fp + QLatin1Char('/') + userId;
        plexusSend_(MAGIC_PLEXUS_USER_BLOCK, QJsonObject{ { "fingerprint", synapsys::ui::plexus::fingerprintWire(wire) }, { "userId", userId },
                                                         { "blocked", true } });
    });
    ui::OverlayOptions options;
    options.heading = false;
    ui::Overlay::open(dialog, page_->window(), options);
}

void HubUiController::onUserBlockAnswered(const QJsonObject& obj) {
    if (blockPending_.isEmpty() || !obj.value(QLatin1String("blocked")).toBool(true)) return;
    blockPending_.clear();
    const bool success = obj.value(QLatin1String("status")).toString().toLower() == QLatin1String("success");
    if (success) {
        // This server now keeps their posts out of what it passes on: what is shown is fetched again without them.
        hubs_->reloadOpen();
        return;
    }
    if (prompts_)
        prompts_->warn(text("messageBox.hubBlockFailed.title"),
                       text("error.hubBlockFailed").arg(errorWord(obj.value(QLatin1String("error"))).isEmpty()
                                                            ? QStringLiteral("SERVER_ERROR") : errorWord(obj.value(QLatin1String("error")))));
}

bool HubUiController::isHostOperator(const QString& key) const {
    const Hub* h = hubs_->hub(key);
    if (!h || !h->hostFp.isEmpty()) return false;
    return isOperator_ ? isOperator_() : false;
}

HubChannelsDialog* HubUiController::channelsDialog() const {
    return channelsDialog_.data();
}

void HubUiController::openChannels(const QString& key) {
    const Hub* h = hubs_->hub(key);
    if (channelsDialog_ || !h || !h->joined) return;
    const bool operatorPath = isHostOperator(key);
    if (!operatorPath && !hubs_->mayEditChannels(key)) return;

    auto* dialog = new HubChannelsDialog(h->hub, h->name);
    channelsDialog_ = dialog;
    channelsHub_ = key;
    dialog->setOperator(operatorPath);
    dialog->setChannels(h->channels);
    // The host's operator keeps it as Settings does; a hub admin from any server with signed acts (C6).
    connect(dialog, &HubChannelsDialog::channelRequested, this, [this, key, operatorPath](const QJsonObject& body) {
        if (operatorPath) {
            hubs_->operatorChannel(body);
            return;
        }
        if (body.value(QLatin1String("op")).toString() == QLatin1String("settings")) return;  // the operator's alone
        const auto result = hubs_->channelAct(key, body.value(QLatin1String("op")).toString(), body.value(QLatin1String("channel")).toString(),
                                              body.value(QLatin1String("name")).toString(), body.value(QLatin1String("type")).toString(),
                                              body.contains(QLatin1String("position")) ? body.value(QLatin1String("position")).toInt(-1) : -1);
        if (channelsDialog_) {
            channelsDialog_->showError(result == HubController::ActError::None ? QString()
                                       : result == HubController::ActError::NotAllowed ? text("error.hubNotAllowed")
                                       : result == HubController::ActError::NoKey ? text("error.hubNoKey")
                                       : result == HubController::ActError::Full ? text("error.hubWaitingFull") : HubMessageSource::errorText(QString()));
        }
    });
    ui::OverlayOptions options;
    options.heading = false;
    ui::Overlay::open(dialog, page_->window(), options);
}

// --- A member's card and a post's menu -----------------------------------------------------------------

MemberCard* HubUiController::remoteCard() const {
    return card_.data();
}

void HubUiController::showCard(const QString& fp, const QString& userId, const QRect& anchor, bool leftOf) {
    const QString key = hubs_->openHub();
    const Card* c = hubs_->card(key, fp, userId);
    if (!c || !page_) return;

    // This server's people: the card this server shows them with, its own actions and all.
    const bool here = fp.isEmpty() || fp == hubs_->ownFingerprint();
    if (here && people_.localCard && people_.localCard(userId.toULongLong(), anchor, leftOf)) return;

    // Another server's person (or one who left here): the same card with name@alias; Message when their server is linked
    // here, Block by their remote key, Add friend in its menu.
    if (!card_) {
        card_ = new MemberCard(session_, page_->window());
        card_->setObjectName(QStringLiteral("hubMemberCard"));
        connect(card_, &MemberCard::sendMessageRequested, this, [this](const QString&, const QString&) {
            const auto server = network::PlexusPeersStore::instance().byFingerprint(cardOf_.fp);
            const Card* shown = hubs_->card(hubs_->openHub(), cardOf_.fp, cardOf_.userId);
            if (!server || !server->linked || !shown || !people_.startDm) return;
            card_->hide();
            people_.startDm(network::peer::remoteKey(server->tag, cardOf_.userId), shown->username);
        });
        connect(card_, &MemberCard::blockRequested, this, [this](quint64, bool block) {
            const QString blockKey = cardOf_.fp.isEmpty() ? cardOf_.userId
                : network::peer::remoteKey(network::peer::tagOfServerKey(hubs_->serverKeyOf(hubs_->openHub(), cardOf_.fp)), cardOf_.userId);
            card_->hide();
            if (people_.block && !cardOf_.userId.isEmpty()) people_.block(blockKey, block);
        });
    }
    cardOf_ = { here ? QString() : fp, userId };
    const QString server = here ? homeName() : hubs_->serverName(key, fp);
    const auto linked = here ? std::nullopt : network::PlexusPeersStore::instance().byFingerprint(fp);
    MemberCard::Info info;
    info.userId = standInNumber(cardOf_.fp, userId);
    info.username = c->username + QLatin1Char('@') + server;
    info.displayName = c->displayName;
    info.avatarBase64 = c->avatarHash.isEmpty() ? QString() : utils::AvatarStore::instance().get(c->avatarHash);
    MemberCardView::Remote remote;
    remote.blockKey = here ? userId
                           : network::peer::remoteKey(network::peer::tagOfServerKey(hubs_->serverKeyOf(key, fp)), userId);
    remote.fp = cardOf_.fp;
    remote.userId = userId;
    remote.username = c->username;
    remote.alias = linked ? linked->alias : QString();
    remote.message = linked && linked->linked;
    info.remote = remote;
    if (!c->avatarHash.isEmpty() && info.avatarBase64.isEmpty()) hubs_->wantPicture(key, *c);
    card_->showFor(info, anchor, leftOf ? MemberCard::Placement::LeftOf : MemberCard::Placement::RightOf);
}

}
