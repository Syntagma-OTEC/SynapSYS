/**
 * @file HubUiController.cpp
 * @brief Implementation of HubUiController.h.
 * @author SashexSRB
 */

#include "HubUiController.h"

#include "src/controllers/sources/ChannelSource.h"
#include "src/controllers/ComposerAttachments.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/dm/PlexusPeople.h"
#include "src/controllers/hub/HubCallUi.h"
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
#include "src/ui/components/elements/GifPicker/GifPicker.h"
#include "src/ui/components/elements/Hub/HubBanners.h"
#include "src/controllers/UiController.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/elements/MemberCard/MemberCard.h"
#include "src/ui/components/elements/Pins/PinsPanel.h"
#include "src/ui/components/elements/Hub/HubsPage.h"
#include "src/ui/components/elements/Sidebar/SidebarSwitch.h"
#include "src/ui/components/elements/Threads/ThreadListPanel.h"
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
#include <QElapsedTimer>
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

#include <sodium.h>

#include <algorithm>
#include <utility>

namespace synapsys::controller {

using namespace hubwire;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("HubUiController", key); }

    /** @brief The least pause before the open channel's rows are drawn again (refreshPostsSoon()). */
    constexpr int kPostsPauseMs = 30;

    QString timeOf(qint64 ms) {
        return DateTimeFormat::instance().formatTime(QDateTime::fromMSecsSinceEpoch(ms).time());
    }

    /** @brief Opens a menu at @p at, inside the window it belongs to: above the point when there is no room under it (17h-fix). */
    void popUpInWindow(QMenu* menu, const QPoint& at) {
        const QRect area = synapsys::ui::popupArea(menu, at);
        const QSize size = menu->sizeHint();
        QPoint pos = at;
        if (pos.y() + size.height() > area.bottom()) pos.setY(std::max(area.top(), at.y() - size.height()));
        if (pos.x() + size.width() > area.right()) pos.setX(std::max(area.left(), area.right() - size.width()));
        menu->popup(pos);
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
        if (word == QLatin1String("BANNED")) return text("error.hubBanned");
        if (word == QLatin1String("NOT_MEMBER")) return text("error.hubNotMember");
        // Files (protocol 66).
        if (word == QLatin1String("FILE_TOO_LARGE")) return text("error.hubFileTooLarge");
        if (word == QLatin1String("HUB_STORAGE_FULL")) return text("error.hubStorageFull");
        // Moves (protocol 68).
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
}

// --- A post's and a reply's right-click menu ----------------------------------------------------------------------

/**
 * @class HubMenuRules
 * @brief A hub's rules for its rows' menu (UiController lays it out): react, its thread, pin, edit, copy, the author's card
 *        and Add friend, delete one's own or a moderator's Remove, as the hub's ranks allow.
 */
class HubMenuRules : public MessageMenuRules {
public:
    explicit HubMenuRules(HubUiController* hub) : hub_(hub) {}

    bool hasMenu(const QModelIndex& index) const override {
        if (!index.isValid() || !hub_->hubs_->isOpen() || !hub_->page_) return false;
        const QString id = index.data(UiMessageModel::MessageIdRole).toString();
        if (id.isEmpty() || id.startsWith(QLatin1String("divider-"))) return false;
        if (waiting(index)) return true;
        const auto post = hub_->hubs_->findPost(id);
        return post && !post->deleted && !post->removed;
    }

    Offers offers(const QModelIndex& index) const override {
        Offers o;
        const bool wait = waiting(index);
        const auto post = wait ? std::nullopt : hub_->hubs_->findPost(index.data(UiMessageModel::MessageIdRole).toString());
        const UiMessageDelegate::HubRules rules = post ? hub_->rulesFor(index, inThread(index)) : UiMessageDelegate::HubRules{};
        const bool own = wait || (post && hub_->hubs_->isSelf(post->authorFp, post->authorId));
        if (post) {
            o.react = true;
            if (rules.thread) o.thread = post->replies > 0 ? Thread::Open : Thread::Reply;
            o.pin = rules.pin;
            o.pinned = post->pinned;
            o.edit = own;
        }

        // Its words as they read (mentions by name), and its author: their card and Add friend.
        const QString words = hub_->typedAgain(index.data(UiMessageModel::BodyRole).toString());
        const bool author = !own && hub_->persons_.contains(index.data(UiMessageModel::UserIdRole).toULongLong());
        if (!words.trimmed().isEmpty()) o.copyText = words;
        o.profile = author;
        o.lineBeforeCopy = !o.copyText.isEmpty() || author;

        // One's own (or a waiting send) is deleted; another's taken down by a moderator.
        o.removal = own ? Removal::Delete : rules.remove ? Removal::Remove : Removal::None;
        return o;
    }

    void react(const QModelIndex& index, const QPoint& at) override {
        if (!hub_->pick_) return;
        const QPersistentModelIndex held(index);
        hub_->pick_(QRect(at, QSize(1, 1)), [hub = hub_, held](const QString& key) { if (held.isValid()) hub->reactFrom(held, key); });
    }

    void openThread(const QModelIndex& index) override {
        hub_->openThread(index.data(UiMessageModel::MessageIdRole).toString());
    }

    void pin(const QModelIndex& index, bool pin) override {
        hub_->warnAct(hub_->hubs_->setPinned(index.data(UiMessageModel::MessageIdRole).toString(), pin));
    }

    void edit(const QModelIndex& index) override { hub_->beginEdit(index, inThread(index)); }

    void remove(const QModelIndex& index) override { hub_->deleteRow(index, true); }

    void profile(const QModelIndex& index, const QPoint& at) override {
        const auto who = hub_->persons_.constFind(index.data(UiMessageModel::UserIdRole).toULongLong());
        if (who != hub_->persons_.constEnd()) hub_->showCard(who->fp, who->userId, QRect(at, QSize(1, 1)));
    }

    void addFriendEntry(QMenu& menu, const QModelIndex& index) const override {
        if (waiting(index)) return;
        const auto post = hub_->hubs_->findPost(index.data(UiMessageModel::MessageIdRole).toString());
        if (!post || hub_->hubs_->isSelf(post->authorFp, post->authorId)) return;
        const auto who = hub_->persons_.constFind(index.data(UiMessageModel::UserIdRole).toULongLong());
        if (who == hub_->persons_.constEnd()) return;
        const Card* c = hub_->hubs_->card(hub_->hubs_->openHub(), who->fp, who->userId);
        if (!c) return;
        const bool here = who->fp.isEmpty() || who->fp == hub_->hubs_->ownFingerprint();
        const auto server = here ? std::nullopt : network::PlexusPeersStore::instance().byFingerprint(who->fp);
        if (here || server) synapsys::ui::friends::addEntry(menu, here ? QString() : who->fp, who->userId, c->username, here ? QString() : server->alias);
    }

private:
    static bool waiting(const QModelIndex& index) {
        return index.data(UiMessageModel::MessageIdRole).toString().startsWith(QLatin1String("hubwait-"));
    }

    bool inThread(const QModelIndex& index) const { return index.model() == hub_->threadModel_; }

    HubUiController* hub_;
};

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

/**
 * @class HubMembersModel
 * @brief A hub's members by server in the members list's roles. This server's members show as its roster does
 *        (presence, own status line, role color), read from it when drawn; a picture once it is held.
 */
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

/**
 * @class HubMemberSource
 * @brief The open hub's members for the members column: by server, with how many, where the hub is stored and Leave
 *        hub; while the host is offline, what still works. A member's card and menu as HubUiController's.
 */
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

/**
 * @class HubSearchSource
 * @brief The open hub's search for SearchController (17g-6b, F6/F7): the host runs it over the hub's posts and replies;
 *        every result is checked here as a post is, in the channel it is in, and results by people this account blocked
 *        are left out (E5). The host takes one author, one channel, one kind and a time.
 */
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
            if (hub_->isBlocked(key, f.post.authorFp, f.post.authorId)) {
                ++leftOut_;
                continue;
            }
            const Channel* c = hubs_->channel(key, f.channel);
            // The panel puts the channel's "#" before it; a reply: its channel and the thread it is in.
            const QString channel = c ? c->name : QString();
            const QString where = f.post.isReply() ? searchText("label.searchInThread").arg(channel, text("label.hubThread")) : channel;
            const Check check = hubs_->searchCheckOf(f.post.postId);
            const QString address = hub_->addressOf(key, f.post.authorFp, f.post.authorId);
            const Card* card = check == Check::Valid ? hubs_->card(key, f.post.authorFp, f.post.authorId) : nullptr;
            const QString author = card ? (card->displayName.isEmpty() ? card->username : card->displayName) : address;
            // Only verified words, mentions as names (17h-fix); one that fails says so, as its row does.
            const QString found = check == Check::Valid ? utils::MessageMarkup::body(hubs_->plainMentions(key, f.post.shownText())).left(kSearchExcerpt)
                                                        : text("label.hubQuietRow").arg(address);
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

/**
 * @class HubPinSource
 * @brief A hub channel's pins for PinController: asked from the host while the list is open, newest first, those of
 *        blocked people left out, Unpin for moderators and up; a hub's pins have no search.
 */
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
            if (hub_->isBlocked(key, p.authorFp, p.authorId)) continue;
            const Check check = pins.checks.value(p.postId, Check::NoCard);
            const Card* card = check == Check::Valid ? hubs->card(key, p.authorFp, p.authorId) : nullptr;
            PinsPanel::Entry e;
            e.messageId = p.postId;
            e.author = card ? (card->displayName.isEmpty() ? card->username : card->displayName) : hub_->addressOf(key, p.authorFp, p.authorId);
            e.sent = QDateTime::fromMSecsSinceEpoch(p.stored > 0 ? p.stored : p.time).toUTC();
            e.excerpt = hub_->excerptOf(key, p, check);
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

    // Rows drawn again once for a burst of changes; under a flood at most about half the time goes to drawing them.
    postsTimer_ = new QTimer(this);
    postsTimer_->setSingleShot(true);
    postsTimer_->setInterval(kPostsPauseMs);
    connect(postsTimer_, &QTimer::timeout, this, [this] {
        QElapsedTimer took;
        took.start();
        if (std::exchange(membersDue_, false) && page_) {
            refreshOpen();
            refreshSide();
        }
        refreshPosts();
        postsTimer_->setInterval(int(std::clamp<qint64>(took.elapsed(), kPostsPauseMs, 1000)));
    });

    // The members in the members column (MemberListController), by server (P12).
    members_ = new HubMemberSource(this);

    // 17g-6a: the Pinned and Threads pages and the open thread, the local panels' look in the same column.
    // The pins in the channel page's own Pinned list (PinController), from the hub (P11).
    pinSource_ = new HubPinSource(this);
    threadList_ = new ThreadListPanel(page_);
    threadList_->setHubMode(true);
    page_->addSidePanel(threadList_);
    // The open thread in the channel page's own thread panel (P10e): its replies as a model of that list's.
    threadPanel_ = page_->threadPanel();
    threadModel_ = new UiMessageModel(this);

    // 17h-fix: a send shows as waiting only once it is old enough (SendWaitGate): the rows again then.
    waitGate_ = new SendWaitGate(this);
    connect(waitGate_, &SendWaitGate::due, this, [this] {
        refreshPosts();
        refreshThread();
    });

    // 17g-6b: the hub's Search page, the local search panel's look in the same column.
    // The search in the channel page's own Search panel (SearchController), asked of the host (P13).
    searchSource_ = new HubSearchSource(this);
}

void HubUiController::setHomeMaxBytes(qint64 bytes) {
    homeMaxBytes_ = bytes > 0 ? bytes : ComposerAttachments::kDefaultMaxFileBytes;
    refreshOpen();
}

void HubUiController::setTransfer(network::AttachmentTransfer* transfer) {
    if (transfer_ || !transfer) return;
    transfer_ = transfer;
    // Two trays: the channel's composer and the open thread's (review 13), each bound to where its uploads go.
    main_.files = new ComposerAttachments(composer(), transfer_, prompts_, this);
    reply_.files = new ComposerAttachments(threadPanel_->input(), transfer_, prompts_, this);
    // A picked GIF goes up on its own, in no tray, and is posted alone once it is (17h-fix), as a channel's GIF.
    gif_.files = new ComposerAttachments(nullptr, transfer_, prompts_, this);
    connect(gif_.files, &ComposerAttachments::allUploaded, this, &HubUiController::sendGifWhenUp);
    connect(gif_.files, &ComposerAttachments::uploadFailed, this, [this](const QString& error) {
        dropTray(gif_);
        if (prompts_) prompts_->warn(QCoreApplication::translate("ComposerAttachments", "messageBox.gifNotSent.title"), error);
    });

    // Return pressed while files were still going up: sent the moment the last is in, only where it was pressed.
    connect(main_.files, &ComposerAttachments::allUploaded, this, [this] {
        if (main_.sendWhenReady && editing_.isEmpty() && trayHere(main_, false)) send(composer()->typedText());
    });
    connect(reply_.files, &ComposerAttachments::allUploaded, this, [this] {
        if (reply_.sendWhenReady && threadEditing_.isEmpty() && trayHere(reply_, true)) sendReply(threadPanel_->input()->typedText());
    });
    // The words with every file's token must fit a post: said as files are added, not only once they are up (review 11).
    connect(main_.files, &ComposerAttachments::trayChanged, this, [this] { checkTraySize(main_, composer()); });
    connect(reply_.files, &ComposerAttachments::trayChanged, this, [this] { checkTraySize(reply_, threadPanel_->input()); });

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
            prompts_->warn(text("messageBox.hubActFailed.title"), errorText(error));
    });
}

void HubUiController::abandon(const Reupload& r) {
    // What is still going up stops; what went up is let go on the server.
    for (const QString& other : r.oldByRef.keys()) transfer_->cancelUpload(other);
    for (const QString& id : r.done) transfer_->release(id);
}

qint64 HubUiController::fileCap() const {
    const Hub* h = hubs_->hub(hubs_->openHub());
    if (!h) return 0;
    constexpr qint64 kMiB = 1024LL * 1024;
    // The hub list's word on this member's posts there (min of both servers' and the link's caps), else this server's,
    // held to the host's cap as PEERS says it.
    if (h->maxFileMb == 0) return 0;
    if (h->maxFileMb > 0) return std::min<qint64>(homeMaxBytes_, qint64(h->maxFileMb) * kMiB);
    if (h->hostFp.isEmpty()) return homeMaxBytes_;
    const auto peer = network::PlexusPeersStore::instance().byFingerprint(h->hostFp);
    if (peer && peer->maxFileMb > 0) return std::min<qint64>(homeMaxBytes_, qint64(peer->maxFileMb) * kMiB);
    return homeMaxBytes_;
}

bool HubUiController::trayHere(const Tray& t, bool reply) const {
    const QString thread = reply ? hubs_->openThreadRoot() : QString();
    return hubs_->isOpen() && t.hub == hubs_->openHub() && t.channel == hubs_->openChannel() && t.thread == thread && (!reply || !thread.isEmpty());
}

void HubUiController::dropTray(Tray& t) {
    if (t.files) t.files->clear();
    t.sendWhenReady = false;
    t.hub.clear();
    t.channel.clear();
    t.thread.clear();
    t.warnedAt = 0;
}

void HubUiController::syncTrays() {
    // A tray holds files for one place: another hub, channel or thread opened, they go (and what the server holds of
    // them), as a channel's do (review 1).
    for (const bool reply : { false, true }) {
        Tray& t = reply ? reply_ : main_;
        if (t.files && !t.files->isEmpty() && !trayHere(t, reply)) dropTray(t);
        else if (!trayHere(t, reply)) t.sendWhenReady = false;
    }
    // A GIF going up for a place left goes with it.
    if (gif_.files && !gif_.files->isEmpty() && !trayHere(gif_, !gif_.thread.isEmpty())) {
        dropTray(gif_);
        gifsToSend_.clear();
    }
}

bool HubUiController::prepareTray(Tray& t, bool reply) {
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    const qint64 cap = fileCap();
    if (!t.files || !h || cap <= 0) return false;
    // The channel's composer where one may post, not while editing; the thread's while a thread is open (every member
    // replies, E6), not while editing a reply.
    if (reply ? (hubs_->openThreadRoot().isEmpty() || !threadEditing_.isEmpty())
              : (!hubs_->mayPost(key, hubs_->openChannel()) || !editing_.isEmpty()))
        return false;
    if (!trayHere(t, reply)) {
        dropTray(t);
        t.hub = key;
        t.channel = hubs_->openChannel();
        t.thread = reply ? hubs_->openThreadRoot() : QString();
    }
    t.files->setMaxFileBytes(cap);
    return true;
}

void HubUiController::offerFiles(Tray& t, bool reply, const QStringList& paths, const QByteArray& bytes, const QString& name) {
    if (!prepareTray(t, reply)) return;
    const Hub* h = hubs_->hub(t.hub);
    if (!h) return;
    const QString target = network::AttachmentTransfer::hubTarget(h->hostFp, h->hub);
    if (!paths.isEmpty()) t.files->addFiles(paths, target);
    else if (!bytes.isEmpty()) t.files->addData(bytes, name, target);
}

void HubUiController::pickFiles(Tray& t, bool reply, DynQTextEdit* composer) {
    if (!prepareTray(t, reply)) return;
    QSettings settings;
    const QString start = settings.value(QStringLiteral("composer/attachDir"),
                                         QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
    const QStringList paths = QFileDialog::getOpenFileNames(page_->window(),
        QCoreApplication::translate("ComposerAttachments", "dialog.attachFiles.title"), start,
        QCoreApplication::translate("ComposerAttachments", "dialog.attachFiles.filterAll") + QStringLiteral(" (*)"));
    if (paths.isEmpty()) return;
    settings.setValue(QStringLiteral("composer/attachDir"), QFileInfo(paths.first()).absolutePath());
    offerFiles(t, reply, paths);
    composer->setFocus();
}

void HubUiController::checkTraySize(Tray& t, DynQTextEdit* composer) {
    if (!t.files || t.files->isEmpty()) {
        t.warnedAt = 0;
        return;
    }
    // Tokens of what is up as they will be; for what is still going up, about as long as a token is.
    constexpr int kTokenGuess = 220;
    namespace markup = utils::MessageMarkup;
    int pending = 0;
    for (const AttachmentTray::Item& item : t.files->trayItems())
        if (item.state != AttachmentTray::State::Ready) ++pending;
    const QString composed = markup::withAttachments(t.files->attachments(), markup::withFiles(t.files->files(), composer->toPlainText().trimmed()));
    const int count = t.files->shownCount();
    if (composed.size() + pending * kTokenGuess <= kTextMax || count <= t.warnedAt) return;
    t.warnedAt = count;
    if (prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), text("error.hubTooLongWithFiles"));
}

HubJoinDialog* HubUiController::joinDialog() const {
    return joinDialog_.data();
}

QString HubUiController::homeName() const {
    return homeName_ ? homeName_() : QString();
}

quint64 HubUiController::numberOf(const QString& fp, const QString& userId, const char* salt) {
    // 62 bits of BLAKE2b with bit 62 set: no server hands out such an id, and one member is one number everywhere.
    const QByteArray key = (salt ? QByteArray(salt) + ':' : QByteArray()) + memberKey(fp, userId).toUtf8();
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

UiMessageView* HubUiController::list() const {
    return page_->form()->listMessages;
}

DynQTextEdit* HubUiController::composer() const {
    return page_->form()->inputMessage;
}

HubBanners* HubUiController::banners() const {
    return page_->hubBanners();
}

void HubUiController::setMessageLists(UiController* lists) {
    if (lists_ || !lists) return;
    lists_ = lists;
    model_ = new UiMessageModel(this);
    // Drawn, hovered and its files handled as the channel's list; the menu is the hub's.
    // A post's and a reply's right-click menu: the channel's, with what a hub allows.
    menuRules_ = std::make_shared<HubMenuRules>(this);
    rows_ = lists_->addListModel(list(), model_, menuRules_);
    threadDelegate_ = lists_->addListModel(threadPanel_->view(), threadModel_, menuRules_);
}

void HubUiController::showRows(bool hub) {
    if (!lists_ || !page_) return;
    lists_->showListModel(list(), hub ? model_ : lists_->getMessageModel());
}

void HubUiController::setComposer(const QString& placeholder, const QString& right, bool warn, bool enabled) {
    DynQTextEdit* edit = composer();
    edit->setPlaceholderText(placeholder);
    edit->setCapLine(right, warn);
    edit->setEnabled(enabled);
}

// --- The channel page's composer, handed over while a hub channel is open -------------------------------------

bool HubUiController::isReplyComposer(const DynQTextEdit* edit) const {
    return page_ && edit == threadPanel_->input();
}

bool HubUiController::takes(const DynQTextEdit* edit) const {
    if (!page_ || !session_->currentPlace().isValid() || session_->currentPlace().kind != model::PlaceKind::HubChannel) return false;
    if (edit == composer()) return true;
    return isReplyComposer(edit) && side_ == Side::Thread && !hubs_->openThreadRoot().isEmpty();
}

void HubUiController::send(DynQTextEdit* edit) {
    const bool reply = isReplyComposer(edit);
    const Tray& t = reply ? reply_ : main_;
    const QString typed = edit->typedText();
    if (typed.trimmed().isEmpty() && (!t.files || t.files->isEmpty())) return;
    if (reply) sendReply(typed);
    else send(typed);
}

bool HubUiController::escape(DynQTextEdit* edit) {
    QString& editing = isReplyComposer(edit) ? threadEditing_ : editing_;
    if (editing.isEmpty()) return false;
    editing.clear();
    edit->setEditingIndicatorVisible(false);
    edit->clear();
    return true;
}

void HubUiController::attach(DynQTextEdit* edit) {
    const bool reply = isReplyComposer(edit);
    pickFiles(reply ? reply_ : main_, reply, edit);
}

void HubUiController::offerFiles(DynQTextEdit* edit, const QStringList& paths, const QByteArray& bytes, const QString& name) {
    const bool reply = isReplyComposer(edit);
    offerFiles(reply ? reply_ : main_, reply, paths, bytes, name);
}

void HubUiController::openGifs(DynQTextEdit* edit, QWidget* anchor) {
    openGifPicker(isReplyComposer(edit), anchor);
}

void HubUiController::editLast(DynQTextEdit* edit) {
    // One's last post, or one's last reply (never the thread's root, a post of the channel).
    const bool reply = isReplyComposer(edit);
    const Tray& t = reply ? reply_ : main_;
    if (!(reply ? threadEditing_ : editing_).isEmpty() || (t.files && !t.files->isEmpty())) return;
    UiMessageModel* rows = reply ? threadModel_ : model_;
    UiMessageView* shown = reply ? threadPanel_->view() : list();
    const quint64 self = numberOf(QString(), QString::number(session_->user().userId()));
    for (int row = rows->rowCount() - 1; row >= (reply ? 1 : 0); --row) {
        const QModelIndex index = rows->index(row);
        const QString id = index.data(UiMessageModel::MessageIdRole).toString();
        if (id.isEmpty() || id.startsWith(QLatin1String("hubwait-")) || id.startsWith(QLatin1String("divider-"))) continue;
        if (index.data(UiMessageModel::UserIdRole).toULongLong() != self) continue;
        shown->scrollTo(index, QAbstractItemView::EnsureVisible);
        beginEdit(index, reply);
        return;
    }
}

QStringList HubUiController::mentionCandidates() const {
    buildMentionNames();
    return mentionNames_;
}

QString HubUiController::mentionLabel(const QString& name) const {
    buildMentionNames();
    return mentionLabels_.value(name);
}

QPixmap HubUiController::mentionPicture(const QString& name) const {
    buildMentionNames();
    const QString hash = mentionPictures_.value(name);
    const QString picture = hash.isEmpty() ? QString() : utils::AvatarStore::instance().get(hash);
    const int at = name.indexOf(QLatin1Char('@'));
    return ui::avatar::of(at > 0 ? name.left(at) : name, picture, 20, false, picture.isEmpty() ? QString() : ui::plexus::pictureKey(hash));
}

QStringList HubUiController::channelCandidates() const {
    buildMentionNames();
    QStringList names;
    for (const auto& [name, token] : std::as_const(channelTokens_)) names << name;
    return names;
}

QString HubUiController::draftKey(const DynQTextEdit* edit) const {
    const model::Place place = session_->currentPlace();
    const QString key = QStringLiteral("h") + place.hubId + QLatin1Char('/') + place.id;
    return isReplyComposer(edit) ? key + QStringLiteral("/t") + hubs_->openThreadRoot() : key;
}

void HubUiController::connectSignals() {
    UiMessageDelegate* delegate = rows_;

    connect(hubs_, &HubController::hubsChanged, this, [this] {
        mentionsStale_ = true;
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
    connect(hubs_, &HubController::postsChanged, this, [this] { refreshPostsSoon(); });
    connect(hubs_, &HubController::postChanged, this, &HubUiController::refreshPost);
    connect(hubs_, &HubController::waitingChanged, this, [this] {
        refreshPosts();
        refreshThread();
    });
    connect(hubs_, &HubController::membersChanged, this, [this](const QString& key) {
        if (key == hubs_->openHub()) mentionsStale_ = true;
        // Ranks of any hub may change who keeps its channels (the Hubs list's Edit channels…).
        refreshList();
        // The hub's servers came: the Move pop-up's list (17g-6d).
        if (moveDialog_ && key == moveHub_) moveDialog_->setTargets(moveTargets(key));
        if (key != hubs_->openHub()) return;
        refreshPostsSoon(true);
    });
    connect(hubs_, &HubController::threadsChanged, this, &HubUiController::refreshThreads);
    connect(hubs_, &HubController::threadChanged, this, [this] {
        if (hubs_->openThreadRoot().isEmpty() && side_ == Side::Thread) setSide(threadFrom_);
        else refreshThread();
    });
    connect(hubs_, &HubController::replyChanged, this, &HubUiController::refreshReply);
    connect(hubs_, &HubController::pictureStored, this, [this] {
        if (page_->isHubShown()) list()->viewport()->update();
        threadPanel_->view()->viewport()->update();
        members_->rows()->touchRows();
    });
    connect(hubs_, &HubController::joinFailed, this, [this](const QString&, const QString& error) {
        if (prompts_) prompts_->warn(text("messageBox.hubJoinFailed.title"),
                                     error == QLatin1String("NOT_ALLOWED") ? text("error.hubNotAllowedJoin") : errorText(error));
    });
    connect(hubs_, &HubController::actFailed, this, [this](const QString& op, const QString& error) {
        // A channel act the Channels pop-up sent: said there, where it was asked.
        if (op == QLatin1String("channel") && channelsDialog_) {
            channelsDialog_->showError(errorText(error));
            return;
        }
        // The owner's move (17g-6d): what the target's or the switch's refusals mean, not a join's or a post's.
        QString why = errorText(error);
        if (op == QLatin1String("move") && error == QLatin1String("NOT_LINKED")) why = text("error.hubMoveNotLinked");
        else if (op == QLatin1String("move") && error == QLatin1String("PEER_UNREACHABLE")) why = text("error.hubMoveUnreachable");
        else if (op == QLatin1String("move") && error == QLatin1String("NOT_SUPPORTED")) why = text("error.hubMoveNotSupported");
        else if (op == QLatin1String("movecancel") && error == QLatin1String("NOT_ALLOWED")) why = text("error.hubMoveSwitching");
        else if (op == QLatin1String("movecancel") && error == QLatin1String("NOT_FOUND")) why = text("error.hubMoveNone");
        if (prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), why);
    });
    connect(hubs_, &HubController::channelAnswered, this, [this](const QString& error) {
        if (channelsDialog_) channelsDialog_->showError(error.isEmpty() ? QString() : errorText(error));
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
        // A voice channel's row joins its call too (17g-6c).
        if (calls_) calls_->activate(key, channelId);
    });
    // Hub calls (17g-6c): who is in each, under its row; the call panel opens its channel.
    if (calls_) {
        calls_->connectSignals();
        connect(calls_, &HubCallUi::peopleChanged, page_->hubsPage(), [this, list = QPointer<HubsPage>(page_->hubsPage())](const QString& key,
                                                                                                                         const QString& channelId) {
            if (list) list->setCallPeople(key, channelId, calls_->peopleOf(key, channelId));
        });
        connect(calls_, &HubCallUi::openChannelRequested, this, &HubUiController::openChannel);
    }
    connect(page_->hubsPage(), &HubsPage::joinClicked, this, &HubUiController::openJoin);
    connect(page_->hubsPage(), &HubsPage::leaveRequested, this, &HubUiController::confirmLeave);
    connect(page_->hubsPage(), &HubsPage::editChannelsRequested, this, &HubUiController::openChannels);
    // Its owner's move (17g-6d): the pop-up, or the cancel's yes; the move's end re-keys everything held for the hub.
    connect(page_->hubsPage(), &HubsPage::moveRequested, this, &HubUiController::openMove);
    connect(page_->hubsPage(), &HubsPage::cancelMoveRequested, this, &HubUiController::confirmCancelMove);
    connect(hubs_, &HubController::hubMoved, this, &HubUiController::onHubMoved);
    connect(hubs_, &HubController::moveStarted, this, &HubUiController::onMoveStarted);
    connect(banners(), &HubBanners::movedNoticeClosed, this, [this] { movedNotices_.remove(hubs_->openHub()); });
    // A hub's ranks asked for when its menu opens and they are not known yet (it was never opened here).
    connect(page_->hubsPage(), &HubsPage::headerMenuOpened, hubs_, &HubController::fetchRanks);

    // The Search page (17g-6b): a result opens its channel, its thread, the post.

    // Files (17g-6b): the composer's "+", drops and pastes within the hub's cap; Retry of a post with files uploads
    // them again; a host back lets what failed meanwhile load again.
    // Another place opened: the trays bound to the one left go.
    // Bound to the page's composer: at teardown HubController may still speak after the widgets went.
    connect(hubs_, &HubController::postsChanged, banners(), [this] { syncTrays(); });
    connect(hubs_, &HubController::threadChanged, banners(), [this] { syncTrays(); });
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

    // The Threads page and the open thread.
    connect(threadList_, &ThreadListPanel::closeRequested, this, [this] { setSide(Side::Members); });
    connect(threadList_, &ThreadListPanel::moreWanted, hubs_, &HubController::loadMoreThreads);
    connect(threadList_, &ThreadListPanel::openRequested, this, &HubUiController::openThread);
    connect(threadPanel_, &ThreadPanel::closeRequested, this, [this] {
        if (side_ != Side::Thread) return;
        hubs_->closeThread();
        setSide(threadFrom_);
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
        if (!editing_.isEmpty()) composer()->setEditingIndicatorVisible(false);
        editing_.clear();
        threadEditing_.clear();
        threadPanel_->input()->setEditingIndicatorVisible(false);
        if (side_ == Side::Thread) releaseThreadPanel();
        if (side_ == Side::Thread || side_ == Side::Threads) side_ = Side::Members;
        // Files attached for the hub left go (and what the server holds of them), as a channel's do.
        dropTray(main_);
        dropTray(reply_);
        dropTray(gif_);
        gifsToSend_.clear();
        if (card_) card_->hide();
        // The streaming channel's header buttons go with the hub (17h-fix); the right column's buttons as the place left
        // has them (nothing open: no pins or threads to list).
        if (calls_) calls_->showOpen();
        if (session_->currentChannelId() == 0 && session_->currentDmPeerId().isEmpty())
            page_->button(ChatPage::RightPanel::Threads)->setEnabled(false);
        jumpPost_.clear();
        jumpRoot_.clear();
        for (QWidget* w : { static_cast<QWidget*>(threadList_),
                            static_cast<QWidget*>(threadPanel_),
                            static_cast<QWidget*>(page_->streamSide()) })
            if (page_->sidePanel() == w) page_->setSidePanel(nullptr);
        page_->hubsPage()->setChosen(QString(), QString());
    });

    // Blocks changed (E5): the lists hide or show again; the message rows follow on their own.
    connect(&network::BlockedUsers::instance(), &network::BlockedUsers::changed, this, &HubUiController::refreshThreads);

    // The lists: the app's message rows, with what a hub allows.
    wireRows(delegate, false);
    wireRows(threadDelegate_, true);
    for (UiMessageModel* model : { model_, threadModel_ })
        model->setBlockedTest([this](quint64 number) {
            const auto it = blockKeys_.constFind(number);
            return it != blockKeys_.constEnd() && network::BlockedUsers::instance().contains(*it);
        });

    // The channel's posts: Reply in thread, the "n replies" line, Pin or Unpin.
    connect(delegate, &UiMessageDelegate::threadRequested, this, [this](const QModelIndex& index) {
        openThread(index.data(UiMessageModel::MessageIdRole).toString());
    });
    connect(delegate, &UiMessageDelegate::threadChipClicked, this, &HubUiController::openThread);
    connect(delegate, &UiMessageDelegate::pinRequested, this, [this](const QModelIndex& index) {
        warnAct(hubs_->setPinned(index.data(UiMessageModel::MessageIdRole).toString(), !index.data(UiMessageModel::PinnedRole).toBool()));
    });
    delegate->setThreadInfoProvider([this](const QString& postId) {
        UiMessageDelegate::ThreadInfo info;
        const auto p = hubs_->findPost(postId);
        if (!p || p->replies <= 0) return info;
        info.messages = p->replies;
        info.name = p->replies == 1 ? text("label.hubOneReply") : text("label.hubReplies").arg(QLocale().toString(p->replies));
        info.lastActivity = QDateTime::fromMSecsSinceEpoch(p->repliesLast);
        info.note = p->repliesLast > 0 ? DateTimeFormat::instance().messageTimestamp(info.lastActivity.toLocalTime()) : QString();
        return info;
    });
    if (gifs_) {
        connect(gifs_, &network::GifService::fullReady, this, [this](const QString& id, const QByteArray& file) {
            const auto it = gifsToSend_.constFind(id);
            if (it == gifsToSend_.constEnd()) return;
            const QString name = it.value();
            gifsToSend_.remove(id);
            offerFiles(gif_, !gif_.thread.isEmpty(), {}, file, name);
        });
        connect(gifs_, &network::GifService::fullFailed, this, [this](const QString& id, const QString&) {
            if (!gifsToSend_.remove(id) || !prompts_) return;
            prompts_->warn(QCoreApplication::translate("ComposerAttachments", "messageBox.gifNotSent.title"),
                           QCoreApplication::translate("ComposerAttachments", "messageBox.gifNotSent.body"));
        });
    }


    // The right column's Search and Threads are the hub's while a hub channel is open (the home controllers leave them
    // alone then), each toggling its page beside the channel; the members page is where they come back to. Pinned is
    // PinController's, over the hub's PinSource.
    connect(page_->button(ChatPage::RightPanel::Threads), &QToolButton::clicked, this, [this] {
        if (page_->isHubShown()) setSide(side_ == Side::Threads || side_ == Side::Thread ? Side::Members : Side::Threads);
    });
    // The home controllers set the buttons for the place they see (none): the hub's states again after them.
    connect(session_, &session::ClientSession::currentChannelChanged, this, [this] {
        QTimer::singleShot(0, this, [this] { applyControls(); });
    });

    refreshList();
    refreshTab();
}

void HubUiController::wireRows(UiMessageDelegate* delegate, bool inThread) {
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
    connect(delegate, &UiMessageDelegate::deleteRequested, this, &HubUiController::deleteRow);
    connect(delegate, &UiMessageDelegate::editRequested, this, [this, inThread](const QModelIndex& index) { beginEdit(index, inThread); });

    // A name, a picture or a mention opens the person's card (17h-fix); a channel's mention opens it, a link as a channel's do.
    connect(delegate, &UiMessageDelegate::authorClicked, this, [this](const QModelIndex& index, const QRect& anchor) {
        const auto it = persons_.constFind(index.data(UiMessageModel::UserIdRole).toULongLong());
        if (it != persons_.constEnd()) showCard(it->fp, it->userId, anchor);
    });
    connect(delegate, &UiMessageDelegate::userMentionClicked, this, [this](quint64 number, const QRect& anchor) {
        const auto it = persons_.constFind(number);
        if (it != persons_.constEnd()) showCard(it->fp, it->userId, anchor);
    });
    connect(delegate, &UiMessageDelegate::linkActivated, this, [this](const QString& href, const QString& words) {
        const QLatin1String channelScheme(MessageDocument::kChannelLinkScheme);
        if (href.startsWith(channelScheme)) {
            const QString channel = channelOf_.value(href.mid(channelScheme.size()).toULongLong());
            if (!channel.isEmpty() && hubs_->isOpen()) openChannel(hubs_->openHub(), channel);
            return;
        }
        if (href.startsWith(QLatin1String(MessageDocument::kUserLinkScheme))) return;
        if (people_.openLink) people_.openLink(href, words);
    });
    connect(delegate, &UiMessageDelegate::reactionToggled, this, &HubUiController::reactFrom);
    connect(delegate, &UiMessageDelegate::reactionPickerRequested, this, [this](const QModelIndex& index, const QRect& anchor) {
        if (!pick_) return;
        const QPersistentModelIndex held(index);
        pick_(anchor, [this, held](const QString& key) {
            if (held.isValid()) reactFrom(held, key);
        });
    });
}

void HubUiController::deleteRow(const QModelIndex& index, bool confirm) {
    // Read now: the questions run their own loops, and the list may change under them.
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    MessageSource* target = messages();
    if (!target) return;
    if (id.startsWith(QLatin1String("hubwait-"))) {
        target->remove(id, hubs_->openChannel());
        return;
    }
    const Hub* h = hubs_->hub(hubs_->openHub());
    const auto post = hubs_->findPost(id);
    if (!h || !post) return;

    // Another's post: a moderator takes it down for everyone (E2); one's own is deleted as in 17g-5.
    if (!hubs_->isSelf(post->authorFp, post->authorId)) {
        // One call: names holding "%2" stay names.
        if (prompts_ && !prompts_->confirm(text("messageBox.hubRemovePost.title"),
                                           text("messageBox.hubRemovePost.body").arg(addressOf(h->key(), post->authorFp, post->authorId), h->name)))
            return;
        warn(target->remove(id, hubs_->openChannel()));
        return;
    }
    // One call: a name holding "%2" stays a name.
    if (confirm && prompts_ && !prompts_->confirm(text("messageBox.hubDeletePost.title"), text("messageBox.hubDeletePost.body").arg(hubs_->hostName(*h))))
        return;
    warn(target->remove(id, hubs_->openChannel()));
}

void HubUiController::beginEdit(const QModelIndex& index, bool inThread) {
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    if (id.startsWith(QLatin1String("hubwait-")) || id.startsWith(QLatin1String("divider-"))) return;
    // A reply is edited in the thread's composer, a post in the channel's; a send waiting for files there is off.
    DynQTextEdit* composer = inThread ? threadPanel_->input() : this->composer();
    (inThread ? threadEditing_ : editing_) = id;
    (inThread ? reply_ : main_).sendWhenReady = false;
    // Its mentions as they are typed (17h-fix): sent again as the hub's tokens.
    composer->setTextQuietly(typedAgain(index.data(UiMessageModel::BodyRole).toString()));
    composer->setEditingIndicatorVisible(true);
    composer->setFocus();
}

UiMessageDelegate::HubRules HubUiController::rulesFor(const QModelIndex& index, bool inThread) const {
    UiMessageDelegate::HubRules rules;
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    if (!hubs_->isOpen() || id.isEmpty() || id.startsWith(QLatin1String("hubwait-")) || id.startsWith(QLatin1String("divider-"))) return rules;
    const auto post = hubs_->findPost(id);
    if (!post || post->deleted || post->removed) return rules;
    const QString key = hubs_->openHub();
    const Rank me = hubs_->myRank(key);

    // Main posts start threads and take pins (E6, E7); in the open thread its root and replies do neither.
    rules.thread = !inThread && !post->isReply();
    rules.pin = !inThread && !post->isReply() && mayPin(me);
    rules.remove = !hubs_->isSelf(post->authorFp, post->authorId) && mayRemovePost(me, hubs_->rankOf(key, post->authorFp, post->authorId));
    return rules;
}

void HubUiController::reactFrom(const QModelIndex& index, const QString& key) {
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    if (id.startsWith(QLatin1String("hubwait-")) || id.startsWith(QLatin1String("divider-"))) return;
    bool mine = false;
    if (const auto p = hubs_->findPost(id))
        for (const Reaction& r : p->reactions)
            if (r.emoji == key) mine = r.mine;
    const auto result = hubs_->react(id, key, !mine);
    if (result == HubController::ActError::Full && prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), text("error.hubReactionsFull"));
}

void HubUiController::warnAct(HubController::ActError result) {
    warn(HubMessageSource::outcomeOf(result));
}

void HubUiController::warn(const MessageSource::Outcome& outcome) {
    if (!outcome.done && !outcome.title.isEmpty() && prompts_) prompts_->warn(outcome.title, outcome.text);
}

MessageSource* HubUiController::messages() const {
    const ChannelSource* source = sources_ ? sources_->current() : nullptr;
    return source && source->place().kind == model::PlaceKind::HubChannel ? source->messages() : nullptr;
}

void HubUiController::registerFiles(const QString& key, const QVector<FileRef>& files) {
    const Hub* h = hubs_->hub(key);
    if (!transfer_ || !h) return;
    for (const FileRef& f : files)
        transfer_->setHubFile(localFileId(key, f.id, f.hash),
                              network::AttachmentTransfer::HubFile{ h->hostFp, h->hub, f.id, QByteArray::fromHex(f.hash.toLatin1()), f.size });
}

bool HubUiController::trayReady(Tray& t) {
    // Held back while files are still going up, sent the moment the last is in; a failed one has to be taken off.
    t.sendWhenReady = false;
    if (t.files->allReady()) return true;
    if (t.files->anyFailed()) {
        if (prompts_)
            prompts_->warn(QCoreApplication::translate("ComposerAttachments", "messageBox.attachmentFailed.title"),
                           QCoreApplication::translate("ComposerAttachments", "messageBox.attachmentFailed.body"));
        return false;
    }
    t.sendWhenReady = true;
    t.files->setWaitingText(QCoreApplication::translate("ComposerAttachments", "label.sendingWhenUploaded"));
    return false;
}

std::optional<HubUiController::Composed> HubUiController::composeTray(const Tray& t, const QString& typed) {
    const Hub* h = hubs_->hub(t.hub);
    if (!h) return std::nullopt;

    // Each file by the id the host keeps it under (the derived one for a host elsewhere) and its blob's hash (F1, F3).
    Composed out;
    const QHash<QString, QString> hashes = t.files->blobHashes();
    const QString homeFp = hubs_->ownFingerprint();
    QHash<QString, QString> hostIds;
    for (const QString& raw : t.files->attachmentIds()) {
        const QString id = hostFileId(h->hostFp, homeFp, raw);
        const QString hash = hashes.value(raw);
        if (id.isEmpty() || !isBlobHash(hash)) {
            warnAct(HubController::ActError::NoKey);
            return std::nullopt;
        }
        hostIds.insert(raw, id);
        out.keepAs.insert(raw, localFileId(t.hub, id, hash));
        out.files.append({ id, hash, 0 });
    }
    namespace markup = utils::MessageMarkup;
    const QString composed = markup::withAttachments(t.files->attachments(), markup::withFiles(t.files->files(), typed.trimmed()));
    out.words = markup::rewriteAttachmentIds(composed, [&](const QString& raw) { return hostIds.value(raw); });
    return out;
}

void HubUiController::sendWithFiles(const QString& typed) {
    // Only where the files were attached for (review 1): another hub or channel opened meanwhile dropped them.
    if (!main_.files || !trayHere(main_, false) || !editing_.isEmpty() || !trayReady(main_)) return;
    const auto composed = composeTray(main_, typed);
    if (!composed) return;
    const auto result = hubs_->post(composed->words, composed->files);
    if (result != HubController::ActError::None) {
        warnAct(result);
        return;
    }
    // This client's copies kept under the ids its view names, so they show without being fetched back.
    main_.files->commitSent(false, true, [&](const QString& raw) { return composed->keepAs.value(raw); });
    main_.warnedAt = 0;
    composer()->clear();
}

void HubUiController::sendReplyWithFiles(const QString& typed) {
    if (!reply_.files || !trayHere(reply_, true) || !threadEditing_.isEmpty() || !trayReady(reply_)) return;
    const auto composed = composeTray(reply_, typed);
    if (!composed) return;
    const auto result = hubs_->reply(composed->words, composed->files);
    if (result != HubController::ActError::None) {
        warnAct(result);
        return;
    }
    reply_.files->commitSent(false, true, [&](const QString& raw) { return composed->keepAs.value(raw); });
    reply_.warnedAt = 0;
    threadPanel_->input()->clear();
    threadFollowing_ = true;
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

void HubUiController::send(const QString& typedWords) {
    // Its @ and # mentions as the hub's tokens (17h-fix).
    const QString typed = encodeTyped(typedWords);
    // A new post with files attached goes once they are up (17g-6b).
    if (editing_.isEmpty() && main_.files && !main_.files->isEmpty()) {
        sendWithFiles(typed);
        return;
    }
    if (typed.trimmed().isEmpty()) return;

    // Through the open hub channel's messages (an edit keeps the post's file tokens and files, F3).
    MessageSource* target = messages();
    if (!target) return;
    const MessageSource::Outcome outcome = editing_.isEmpty() ? target->send(hubs_->openChannel(), typed, {})
                                                              : target->edit(editing_, hubs_->openChannel(), typed);
    if (outcome.done) {
        composer()->clear();
        if (!editing_.isEmpty()) {
            editing_.clear();
            composer()->setEditingIndicatorVisible(false);
        }
        return;
    }
    warn(outcome);
}

void HubUiController::sendReply(const QString& typedWords) {
    const QString typed = encodeTyped(typedWords);
    if (threadEditing_.isEmpty() && reply_.files && !reply_.files->isEmpty()) {
        sendReplyWithFiles(typed);
        return;
    }
    if (typed.trimmed().isEmpty()) return;
    HubController::ActError result;
    if (threadEditing_.isEmpty()) {
        result = hubs_->reply(typed);
    } else {
        // A reply's edit keeps its files, as a post's does: the thread's copy (review 12).
        auto held = hubs_->heldPost(threadEditing_);
        if (!held) held = hubs_->findPost(threadEditing_);
        result = held ? hubs_->edit(threadEditing_, HubMessageSource::keepTokens(held->shownText(), typed.trimmed()), held->shownFiles())
                      : HubController::ActError::NotAllowed;
    }
    if (result == HubController::ActError::None || result == HubController::ActError::Empty) {
        threadPanel_->input()->clear();
        if (!threadEditing_.isEmpty()) {
            threadEditing_.clear();
            threadPanel_->input()->setEditingIndicatorVisible(false);
        }
        threadFollowing_ = true;
        return;
    }
    warnAct(result);
}

void HubUiController::pageGone() {
    // Every longer-lived sender into this controller (and into its file trays, whose composers go with the page). The
    // session is the window's and may be gone already: its connections went with it.
    const QList<const QObject*> senders{ hubs_, transfer_, calls_, main_.files, reply_.files, gif_.files, gifs_,
                                         &utils::AttachmentFiles::instance(), &utils::AttachmentImages::instance(),
                                         &network::BlockedUsers::instance(), &theme::DisplayPrefs::instance(), &AvatarCache::instance() };
    for (const QObject* sender : senders)
        if (sender) QObject::disconnect(sender, nullptr, this, nullptr);
    if (transfer_) {
        if (main_.files) QObject::disconnect(transfer_, nullptr, main_.files, nullptr);
        if (reply_.files) QObject::disconnect(transfer_, nullptr, reply_.files, nullptr);
        if (gif_.files) QObject::disconnect(transfer_, nullptr, gif_.files, nullptr);
    }
}

void HubUiController::setVoice(VoiceController* voice) {
    if (calls_ || !voice) return;
    calls_ = new HubCallUi(hubs_, voice, page_, session_, prompts_, this);
    calls_->setHomeName([this] { return homeName(); });
}

// --- Moves (17g-6d) -----------------------------------------------------------------------------------------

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
        // Its owner moves it, or cancels the move until the switch (17g-6d).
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
    session_->setCurrentHubChannel(hubKey, channelId);
    mentionsStale_ = true;
    editing_.clear();
    page_->showHub();
    composer()->setEditingIndicatorVisible(false);
    composer()->clear();
    showRows(true);
    page_->sidebarSwitch()->setPage(SidebarSwitch::Page::Hubs);
    page_->hubsPage()->setChosen(hubKey, channelId);
    refreshOpen();
    refreshPosts();
    if (calls_) calls_->showOpen();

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
    if (calls_) calls_->refreshBar();
    applySideButtons();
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

    // A move (17g-6d): its banner while it runs, posting paused; once it moved, the notice until it is closed.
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
    // A file waiting for the host says whom it waits for.
    rows_->setHubHost(host);
    threadDelegate_->setHubHost(host);
    list()->setChannelName(QString());

    // Files while the hub's cap allows them (F7): "Files up to N MB" with the host's name, as a remote DM says its cap.
    const qint64 cap = !moving && hubs_->mayPost(h->key(), c->id) ? fileCap() : 0;
    const int mb = cap > 0 ? int(std::max<qint64>(1, cap / (1024 * 1024))) : 0;
    composer()->setAttachmentsEnabled(cap > 0 && transfer_);
    // GIFs as a channel's composer has them: uploaded to the hub, so only while it takes files (17h-fix).
    composer()->setGifEnabled(cap > 0 && transfer_ && gifs_);
    if (main_.files && cap > 0) main_.files->setMaxFileBytes(cap);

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

quint64 HubUiController::authorOf(const QString& key, const QString& fp, const QString& userId, bool* added) {
    const quint64 n = numberOf(fp, userId);
    if (authors_.contains(n)) return n;
    if (added) *added = true;
    persons_.insert(n, { fp, userId });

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
    const Rank rank = hubs_->rankOf(key, fp, userId);
    if (rank >= Rank::Admin) a.tag = text("label.hubAdmin");
    else if (rank == Rank::Moderator) a.tag = text("label.hubModerator");
    authors_.insert(n, a);

    // Whom this account blocked (E5): this server's people by id, others by their server's remote key (17g-3a).
    blockKeys_.insert(n, fp.isEmpty() ? userId : network::peer::remoteKey(network::peer::tagOfServerKey(hubs_->serverKeyOf(key, fp)), userId));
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
        // A reply's seq is its thread's own: its quiet row is told apart from a post's.
        const QString id = QStringLiteral("divider-hubquiet-") + (p.isReply() ? QStringLiteral("r") : QString()) + QString::number(p.seq);
        quiet.setId(id);
        const QString server = hubs_->serverName(key, p.authorFp);
        quietWhy_.insert(id, check == Check::NoCard ? text("label.hubWhyNoCard").arg(who, host)
                           : check == Check::NoKey ? text("label.hubWhyNoKey").arg(server, homeName())
                           : check == Check::BadCard ? text("label.hubWhyBadCard").arg(who, server)
                                                     : text("label.hubWhyBadSignature").arg(who, host));
        return quiet;
    }
    // Its files by the ids this client keeps them under, fetched from the host and checked against their hashes (F3).
    // Nothing else in it resolves against this server (review E-L1): a sticker, an emoji, a mention, a channel or role, a
    // forward's source name another server's catalog and people as often as not, so they become words, for any author.
    registerFiles(key, p.shownFiles());
    // Its mentions of hub members and channels (17h-fix) are the hub's own tokens: named from verified cards, after the rest.
    const QString words = showMentions(key, plexuspeople::neutralizeRemote(p.shownText(), DmMessageController::neutralWords()));
    model::Message m(QString(), viewText(key, words, p.shownFiles()), when);
    m.setId(p.postId);
    m.setUserId(authorOf(key, p.authorFp, p.authorId));
    m.setUsername(names_.value(m.userId()));
    m.setEdited(p.edited);
    if (p.edited) m.setEditedAt(QDateTime::fromMSecsSinceEpoch(p.editTime).toUTC());

    // Pinned (E7), and a root's "n replies" line under it that opens its thread (E6).
    if (p.pinned) m.setPinned(when, 0);
    if (!p.isReply() && p.replies > 0) m.setThreadId(p.postId);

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
    if (!page_) return;  // the window closing (pageGone())
    UiMessageModel* model = model_;
    if (!hubs_->isOpen()) {
        authors_.clear();
        names_.clear();
        shown_.clear();
        blockKeys_.clear();
        persons_.clear();
        typed_.clear();
        channelOf_.clear();
        model->clear();
        threadModel_->clear();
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
    // The list shows them only while the hub channel is open.
    UiMessageView* list = page_->isHubShown() ? this->list() : nullptr;
    const bool following = !list || list->followsNewest() || model->rowCount() == 0;
    QString anchorId;
    int anchorOffset = 0;
    if (!following && list) {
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
    blockKeys_.clear();
    quietWhy_.clear();
    persons_.clear();
    typed_.clear();
    channelOf_.clear();
    for (const Post& p : hubs_->posts()) {
        if (p.deleted) continue;
        const Check check = hubs_->checkOf(p.seq);
        // Not checked yet while no card came and the members are still coming: shown once they are in.
        if (check == Check::NoCard && !members.complete && !members.failed) continue;
        rows.append(messageFor(key, p, check));
    }

    // What waits to send, under the posts (D12).
    const QVector<WaitingOp> waiting = hubs_->waitingPosts(key, hubs_->openChannel());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    waitingShown_ = !waiting.isEmpty();
    rows.append(waitingRows(key, waiting, now));
    if (!names_.contains(self)) authorOf(key, QString(), ownId);

    rows_->setCurrentUsername(names_.value(self));
    model->setOwnUserId(self);
    model->setUserNames(names_, shown_);
    model->setChannelNames(channelNames_);
    namesGrew_ = false;
    model->setMessages(rows);
    for (const WaitingOp& w : waiting) model->setSendState(QStringLiteral("hubwait-") + w.opId, waitShown(w, now) ? 1 : 0);

    // History missing while the host is away: "History is on <host>" over what waits.
    banners()->setHistoryMissing(hubs_->historyMissing() || (!h->up && hubs_->posts().isEmpty()), host, homeName());

    if (!list) {
    } else if (following) {
        list->scrollToBottom();
    } else if (!anchorId.isEmpty()) {
        const int row = model->rowForMessageId(anchorId);
        if (row >= 0) {
            list->scrollTo(model->index(row), QAbstractItemView::PositionAtTop);
            list->verticalScrollBar()->setValue(list->verticalScrollBar()->value() - anchorOffset);
        }
    }

    // The open thread's authors were dropped with the rest: its rows again.
    refreshThread();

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
    const int row = model_->rowForMessageId(postId);
    if (row < 0 || !page_->isHubShown()) return false;
    list()->scrollTo(model_->index(row), QAbstractItemView::PositionAtCenter);
    rows_->setFlashedMessageId(postId);
    list()->viewport()->update();
    QTimer::singleShot(1600, this, [this] {
        rows_->setFlashedMessageId(QString());
        if (page_ && page_->isHubShown()) list()->viewport()->update();
    });
    return true;
}

void HubUiController::refreshPostsSoon(bool members) {
    membersDue_ = membersDue_ || members;
    if (!postsTimer_->isActive()) postsTimer_->start();
}

void HubUiController::refreshPost(qint64 seq, bool added) {
    if (!page_) return;  // the window closing (pageGone())
    // All of them are drawn again in a moment: that draws this one too.
    if (postsTimer_->isActive()) return;
    // One post of an event (finding 7): its row alone, unless the shape of the list changes.
    UiMessageModel* model = model_;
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
    const model::Message m = messageFor(key, post, check);
    // Someone (or a channel) its words mention named for the first time: the names before the row (17h-fix).
    if (std::exchange(namesGrew_, false) || newAuthor) {
        model->setUserNames(names_, shown_);
        model->setChannelNames(channelNames_);
        threadModel_->setUserNames(names_, shown_);
        threadModel_->setChannelNames(channelNames_);
    }
    const bool following = page_->isHubShown() && list()->followsNewest();
    if (added) {
        // New at the end: appended, unless waiting rows are below the posts.
        if (waitingShown_ || (check == Check::NoCard && !hubs_->members(key).complete)) {
            refreshPosts();
            return;
        }
        model->addMessage(m);
        if (following) list()->scrollToBottom();
        return;
    }
    // Changed in place (an edit or a reaction); a row that turned quiet or verified changes its id: all again.
    const bool quietNow = check != Check::Valid;
    if (model->rowForMessageId(quietNow ? quietId : post.postId) < 0 || !model->replaceMessage(m)) refreshPosts();
}

// --- The side panel ------------------------------------------------------------------------------------------

void HubUiController::setSideShown(bool shown) {
    setSide(shown ? Side::Members : Side::None);
}

void HubUiController::setSide(Side side) {
    if (side == Side::Thread && hubs_->openThreadRoot().isEmpty()) side = Side::Members;
    const Side before = side_;
    side_ = side;

    // The Threads page asks afresh each time it opens, and drops what it held when it closes.
    if (side == Side::Threads && before != Side::Threads) threadList_->setLoading();
    hubs_->setThreadsShown(side == Side::Threads);
    hubs_->setMembersShown(side == Side::Members);
    if (side != Side::Thread && !hubs_->openThreadRoot().isEmpty() && before == Side::Thread) hubs_->closeThread();
    if (side == Side::Thread && before != Side::Thread) {
        page_->setThreadInMiddle(false);
        lists_->showListModel(threadPanel_->view(), threadModel_);
    } else if (side != Side::Thread && before == Side::Thread) {
        releaseThreadPanel();
    }
    applySideButtons();
    refreshSide();
    if (side == Side::Thread) refreshThread();
}

void HubUiController::applySideButtons() {
    if (!page_) return;  // the window closing (pageGone())
    applyControls();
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

    // Which page: the members (or, the host away, what still works), the pins, the threads, the open thread.
    QWidget* shown = nullptr;
    switch (side_) {
        case Side::None:    shown = nullptr; break;
        // A streaming channel's People and Chat, as a channel's (17h-fix); the members column otherwise.
        case Side::Members: {
            const Channel* open = hubs_->channel(key, hubs_->openChannel());
            shown = open && open->kind == model::ChannelType::Streaming ? static_cast<QWidget*>(page_->streamSide()) : nullptr;
            break;
        }
        case Side::Threads: shown = h->up ? static_cast<QWidget*>(threadList_) : nullptr; break;
        case Side::Thread:  shown = threadPanel_; break;
    }
    // A page of the hub's own over the Pinned list, which goes (it comes back from the button).
    if (side_ == Side::Threads || side_ == Side::Thread) page_->show(ChatPage::RightPanel::Pins, false);
    page_->setSidePanel(shown);
    applyControls();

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
            // Everyone else's menu has their card at least (17h-fix); what the viewer's rank allows after it.
            p.menu = !you;
            if (you) g.people.prepend(p);
            else g.people.append(p);
            hubs_->wantPicture(key, c);
        }
        groups.append(g);
    }
    // One call: numbers as the language writes them; the servers taking part, one or n (17h-fix).
    members_->rows()->show(groups);
    members_->setFrame({ text("label.hubMembers"),
                         m.servers.size() == 1 ? text("label.hubMembersCountOneServer").arg(locale.toString(m.total))
                                               : text("label.hubMembersCount").arg(locale.toString(m.total), locale.toString(m.servers.size())),
                         text("label.hubStoresNote").arg(host), text("button.hubLeave"), {} });
}

// --- Pins, threads and the open thread (17g-6a) --------------------------------------------------------------

bool HubUiController::isBlocked(const QString& key, const QString& fp, const QString& userId) const {
    const auto& blocks = network::BlockedUsers::instance();
    if (blocks.isEmpty() || hubs_->isSelf(fp, userId)) return false;
    const QString blockKey = fp.isEmpty() ? userId
                           : network::peer::remoteKey(network::peer::tagOfServerKey(hubs_->serverKeyOf(key, fp)), userId);
    return blocks.contains(blockKey);
}

QString HubUiController::excerptOf(const QString& key, const Post& post, Check check) const {
    // Only verified words, on one line; a post that fails its check says so, as its row does.
    if (check != Check::Valid) return text("label.hubQuietRow").arg(addressOf(key, post.authorFp, post.authorId));
    // The words alone: never a file token (it holds the file's key).
    // Mentions by name (17h-fix); another server's tokens as words.
    QString words = hubs_->plainMentions(key, plexuspeople::neutralizeRemote(utils::MessageMarkup::body(post.shownText()),
                                                                      DmMessageController::neutralWords())).left(400);
    words.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return words.simplified();
}

void HubUiController::refreshThreads() {
    if (!page_) return;  // the window closing (pageGone())
    if (!hubs_->isOpen()) return;
    const HubController::ListState& threads = hubs_->threads();
    if (!threads.loaded) {
        threadList_->setLoading();
        return;
    }
    const QString key = hubs_->openHub();
    QVector<ThreadListPanel::Entry> entries;
    for (const Post& p : threads.posts) {
        if (isBlocked(key, p.authorFp, p.authorId)) continue;
        ThreadListPanel::Entry e;
        e.threadId = p.postId;
        e.name = excerptOf(key, p, threads.checks.value(p.postId, Check::NoCard));
        e.messages = p.replies;
        e.lastActivity = QDateTime::fromMSecsSinceEpoch(p.repliesLast).toUTC();
        const QString replies = p.replies == 1 ? text("label.hubOneReply") : text("label.hubReplies").arg(QLocale().toString(p.replies));
        // One call: the words around the count and the time as the language puts them.
        e.summary = text("label.hubThreadSummary").arg(replies, DateTimeFormat::instance().messageTimestamp(e.lastActivity.toLocalTime()));
        entries.append(e);
    }
    threadList_->setThreads(entries, threads.more, false);
}

void HubUiController::releaseThreadPanel() {
    // The channel's own thread rows again, and its composer as a channel's thread has it.
    lists_->showListModel(threadPanel_->view(), nullptr);
    DynQTextEdit* input = threadPanel_->input();
    if (!threadEditing_.isEmpty()) input->setEditingIndicatorVisible(false);
    threadEditing_.clear();
    input->clear();
    input->setCapLine(QString());
    input->setGifEnabled(true);
}

void HubUiController::openThread(const QString& rootPostId) {
    if (!hubs_->openThread(rootPostId)) return;
    if (side_ != Side::Thread)
        threadFrom_ = side_ == Side::Threads || side_ == Side::None ? side_ : Side::Members;
    threadEditing_.clear();
    threadPanel_->input()->setEditingIndicatorVisible(false);
    threadPanel_->input()->clear();
    threadFollowing_ = true;
    setSide(Side::Thread);
    // Once the panel is laid out beside the channel: a hidden widget takes no focus.
    QTimer::singleShot(0, this, [this] { if (page_ && side_ == Side::Thread) threadPanel_->input()->setFocus(); });
}

void HubUiController::refreshReply(qint64 seq, bool added) {
    if (!page_) return;  // the window closing (pageGone())
    Q_UNUSED(seq);
    // A thread holds few rows: all again, held to the bottom when it was there.
    if (added) threadFollowing_ = threadPanel_->view()->followsNewest();
    refreshThread();
}

void HubUiController::refreshThread() {
    if (!page_) return;  // the window closing (pageGone())
    const auto root = hubs_->threadRootPost();
    if (!hubs_->isOpen() || !root) {
        threadModel_->clear();
        return;
    }
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    const Channel* c = hubs_->channel(key, hubs_->openChannel());
    if (!h || !c) return;

    // The header: "Thread" over "#lobby · 3 replies".
    const QString replies = root->replies == 1 ? text("label.hubOneReply") : text("label.hubReplies").arg(QLocale().toString(root->replies));
    // One call: a name holding "%2" stays a name.
    threadPanel_->setHubThread(text("label.hubThread"), text("label.hubThreadLine").arg(c->name, replies));
    // Replies pause too while the hub moves (17g-6d).
    threadPanel_->input()->setPlaceholderText(h->moving ? text("placeholder.hubMoving").arg(h->name) : text("placeholder.hubReplyInThread"));
    threadPanel_->input()->setEnabled(!h->moving);
    // Files in replies too (review 13), with the channel's cap line.
    const qint64 cap = h->moving ? 0 : fileCap();
    const int mb = cap > 0 ? int(std::max<qint64>(1, cap / (1024 * 1024))) : 0;
    threadPanel_->input()->setAttachmentsEnabled(cap > 0 && transfer_);
    threadPanel_->input()->setGifEnabled(cap > 0 && transfer_ && gifs_);
    if (reply_.files && cap > 0) reply_.files->setMaxFileBytes(cap);
    threadPanel_->input()->setCapLine(h->up ? (mb > 0 ? text("label.hubFilesStoredOn").arg(QString::number(mb), hubs_->hostName(*h)) : QString())
                                            : (mb > 0 ? text("label.hubFilesHostOffline").arg(mb) : text("label.hubHostOfflineShort")));

    UiMessageView* list = threadPanel_->view();
    const bool following = threadFollowing_ || list->followsNewest() || threadModel_->rowCount() == 0;
    const int scrolled = list->verticalScrollBar()->value();
    const int range = list->verticalScrollBar()->maximum();

    // The root on top, a line, the replies, then what waits to send.
    QList<model::Message> rows;
    Post shownRoot = *root;
    shownRoot.replies = 0;   // no "n replies" line under it here: the thread is what is open
    rows.append(messageFor(key, shownRoot, hubs_->threadRootCheck()));
    model::Message line(QString(), replies, QDateTime::fromMSecsSinceEpoch(root->stored > 0 ? root->stored : root->time).toUTC());
    line.setId(QStringLiteral("divider-hubreplies"));
    rows.append(line);
    for (const Post& p : hubs_->replies()) {
        if (p.deleted) continue;
        const Check check = hubs_->replyCheckOf(p.seq);
        if (check == Check::NoCard && !hubs_->members(key).complete && !hubs_->members(key).failed) continue;
        rows.append(messageFor(key, p, check));
    }
    const QString ownId = QString::number(session_->user().userId());
    // What waits to send, under the replies, as under the channel's posts.
    const QVector<WaitingOp> waiting = hubs_->waitingReplies();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    rows.append(waitingRows(key, waiting, now));
    const quint64 self = numberOf(QString(), ownId);
    if (!names_.contains(self)) authorOf(key, QString(), ownId);
    threadDelegate_->setCurrentUsername(names_.value(self));
    threadModel_->setOwnUserId(self);
    threadModel_->setUserNames(names_, shown_);
    threadModel_->setChannelNames(channelNames_);
    if (std::exchange(namesGrew_, false)) model_->setUserNames(names_, shown_);
    threadModel_->setMessages(rows);
    for (const WaitingOp& w : waiting) threadModel_->setSendState(QStringLiteral("hubwait-") + w.opId, waitShown(w, now) ? 1 : 0);

    if (following) {
        list->scrollToBottom();
    } else {
        // Older replies came in above: where the reader was stays put.
        list->verticalScrollBar()->setValue(scrolled + std::max(0, list->verticalScrollBar()->maximum() - range));
    }
    threadFollowing_ = false;
}

// --- The members' menu, bans and channels (17g-6a) -----------------------------------------------------------

QMenu* HubUiController::openMemberMenu(const QString& fp, const QString& userId, const QPoint& globalPos) {
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h || hubs_->isSelf(fp, userId)) return nullptr;
    const Rank me = hubs_->myRank(key);
    const Rank them = hubs_->rankOf(key, fp, userId);

    using synapsys::ui::menuIcon;
    auto* menu = new synapsys::ui::Menu(page_);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    // Their card and a conversation first, as the members list's menu has them (17h-fix).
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

    // Add friend (17h): a member here, or one of a server linked here; hidden for friends and servers without friend requests.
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
    auto* dialog = new HubBanDialog(addressOf(key, fp, userId), h->name);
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
    auto* dialog = new HubBlockDialog(addressOf(key, fp, userId), homeName(), h->name, h->hostFp.isEmpty());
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
                                       : result == HubController::ActError::Full ? text("error.hubWaitingFull") : errorText(QString()));
        }
    });
    ui::OverlayOptions options;
    options.heading = false;
    ui::Overlay::open(dialog, page_->window(), options);
}

// --- Mentions, the emoji picker and GIFs (17h-fix) -------------------------------------------------------------

void HubUiController::buildMentionNames() const {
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

    // The members whose card verifies, by their username: this server's alone, another server's as name@alias (the alias
    // makes two servers' "ada" two people).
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

QString HubUiController::encodeTyped(const QString& typed) const {
    if (!typed.contains(QLatin1Char('@')) && !typed.contains(QLatin1Char('#'))) return typed;
    buildMentionNames();
    return encodeMentions(typed, mentionTokens_, channelTokens_);
}

QString HubUiController::showMentions(const QString& key, const QString& words) {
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
            // Another server's person as name@alias, never a name alone: a number of its own, not their author entry's.
            n = numberOf(fp, userId, "mention");
            const QString address = c->username + QLatin1Char('@') + hubs_->serverName(key, fp);
            if (names_.value(n) != address) {
                names_.insert(n, address);
                shown_.insert(n, address);
                namesGrew_ = true;
            }
            typed_.insert(n, QLatin1Char('@') + address);
        }
        persons_.insert(n, { fp, userId });
        return QStringLiteral("<@") + QString::number(n) + QLatin1Char('>');
    }, [&](const QString& channelId) -> QString {
        const Channel* ch = hubs_->channel(key, channelId);
        if (!ch) return neutral.channel;
        const quint64 n = numberOf(QString(), channelId, "channel");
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

QString HubUiController::typedAgain(const QString& body) const {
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

void HubUiController::openGifPicker(bool reply, QWidget* anchor) {
    // Uploaded to the hub as a picture, within its cap, and posted alone, as a channel's GIF is.
    if (!gifs_ || !gif_.files || !prepareTray(gif_, reply)) return;
    if (!gifPicker_) {
        gifPicker_ = new GifPicker(gifs_, page_->window());
        connect(gifPicker_, &GifPicker::chosen, this, [this](const GifPicker::Choice& choice) {
            if (!trayHere(gif_, !gif_.thread.isEmpty())) return;
            if (choice.favorite) {
                const QByteArray file = network::GifFavorites::instance().file(choice.key);
                if (!file.isEmpty()) offerFiles(gif_, !gif_.thread.isEmpty(), {}, file, choice.name);
                return;
            }
            if (gifsToSend_.size() < 8) gifsToSend_.insert(choice.key, choice.name);
            gifs_->fetchFull(choice.key);
        });
    }
    gifPicker_->popUp(anchor);
}

void HubUiController::sendGifWhenUp() {
    const bool reply = !gif_.thread.isEmpty();
    if (!gif_.files || gif_.files->isEmpty() || !trayHere(gif_, reply) || !gif_.files->allReady()) return;
    const auto composed = composeTray(gif_, QString());
    if (!composed) {
        dropTray(gif_);
        return;
    }
    const auto result = reply ? hubs_->reply(composed->words, composed->files) : hubs_->post(composed->words, composed->files);
    if (result != HubController::ActError::None) {
        warnAct(result);
        dropTray(gif_);
        return;
    }
    gif_.files->commitSent(false, true, [&](const QString& raw) { return composed->keepAs.value(raw); });
    gif_.warnedAt = 0;
}

// --- A member's card and a post's menu (17h-fix) -----------------------------------------------------------------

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
    info.userId = numberOf(cardOf_.fp, userId);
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

// --- The right column's controls and waiting sends (17h-fix) ----------------------------------------------------

void HubUiController::applyControls() {
    if (!page_ || !page_->isHubShown()) return;
    const Hub* h = hubs_->hub(hubs_->openHub());
    const Channel* c = hubs_->channel(hubs_->openHub(), hubs_->openChannel());
    // As a channel has them: Threads for the posts (none for a call), lit while their page is up.
    const bool posts = h && c && !c->isCall();
    const std::pair<QToolButton*, bool> lit[] = { { page_->button(ChatPage::RightPanel::Threads), side_ == Side::Threads || side_ == Side::Thread } };
    for (const auto& [button, open] : lit) {
        if (!button) continue;
        button->setEnabled(posts);
        const bool shown = open && !page_->isShown(ChatPage::RightPanel::Inbox);
        if (button->property("open").toBool() == shown) continue;
        button->setProperty("open", shown);
        button->style()->unpolish(button);
        button->style()->polish(button);
    }
}

bool HubUiController::waitShown(const WaitingOp& op, qint64 nowMs) {
    if (op.state == WaitingOp::State::Expired || op.state == WaitingOp::State::Refused) return true;
    return SendWaitGate::shown(op.timeMs, nowMs);
}

QList<model::Message> HubUiController::waitingRows(const QString& key, const QVector<WaitingOp>& waiting, qint64 nowMs) {
    // "Waiting to send · n" once any send is old enough to show as waiting, then each send where its post will be. A
    // younger one is a plain row with no line and no state (17h-fix): one confirmed sooner shows no waiting at all.
    QList<model::Message> rows;
    if (waiting.isEmpty()) return rows;
    const qsizetype due = std::count_if(waiting.cbegin(), waiting.cend(), [nowMs](const WaitingOp& w) { return waitShown(w, nowMs); });
    if (due > 0) {
        model::Message line(QString(), text("label.hubWaitingToSend").arg(due), QDateTime::fromMSecsSinceEpoch(waiting.last().timeMs).toUTC());
        line.setId(QStringLiteral("divider-hubwaiting"));
        rows.append(line);
    }

    const quint64 me = authorOf(key, QString(), QString::number(session_->user().userId()));
    for (const WaitingOp& w : waiting) {
        registerFiles(key, w.files);
        model::Message m(QString(), viewText(key, showMentions(key, w.text), w.files), QDateTime::fromMSecsSinceEpoch(w.timeMs).toUTC());
        m.setId(QStringLiteral("hubwait-") + w.opId);
        m.setUserId(me);
        m.setUsername(names_.value(me));
        rows.append(m);
    }
    scheduleWaitShown(waiting, nowMs);
    return rows;
}

void HubUiController::scheduleWaitShown(const QVector<WaitingOp>& waiting, qint64 nowMs) {
    // The rows again once the youngest send turns old enough (a confirmation sooner takes it away, and nothing shows).
    for (const WaitingOp& w : waiting)
        if (!waitShown(w, nowMs)) waitGate_->wakeFor(w.timeMs, nowMs);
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
