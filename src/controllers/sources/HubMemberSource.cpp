#include "HubMemberSource.h"

#include "src/controllers/hub/HubController.h"
#include "src/session/ClientSession.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/store/AvatarStore.h"

#include <QCoreApplication>
#include <QLocale>
#include <QPointer>
#include <QStandardItemModel>

namespace synapsys::controller {

using namespace hubwire;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("HubUiController", key); }
}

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

HubMemberSource::HubMemberSource(HubController* hubs, session::ClientSession* session, QObject* parent)
    : MemberSource(parent), hubs_(hubs), session_(session), rows_(new HubMembersModel(this)) {
    connect(hubs_, &HubController::pictureStored, rows_, &HubMembersModel::touchRows);
}

QAbstractItemModel* HubMemberSource::model() const {
    return rows_;
}

void HubMemberSource::setFrame(const MembersPanel::Frame& frame) {
    if (frame == frame_) return;
    frame_ = frame;
    emit frameChanged();
}

void HubMemberSource::setRoster(const UsersTreeModel* roster) {
    rows_->setRoster(roster);
    if (!roster) return;
    connect(roster, &UsersTreeModel::membersChanged, rows_, &HubMembersModel::touchRows);
    connect(roster, &UsersTreeModel::treeRebuilt, rows_, &HubMembersModel::touchRows);
}

// Copies: a slot may list the members again, and the row with them.
void HubMemberSource::openCard(const QModelIndex& row, const QRect& globalRow) {
    emit cardWanted(row.data(UsersTreeModel::PeerServerRole).toString(), row.data(UsersTreeModel::PeerUserRole).toString(), globalRow);
}

void HubMemberSource::openMenu(const QModelIndex& row, const QPoint& globalPos) {
    if (!row.data(HubMembersModel::MenuRole).toBool()) return;
    emit menuWanted(row.data(UsersTreeModel::PeerServerRole).toString(), row.data(UsersTreeModel::PeerUserRole).toString(), globalPos);
}

void HubMemberSource::act() {
    if (hubs_->isOpen()) emit leaveWanted(hubs_->openHub());
}

void HubMemberSource::refresh() {
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!hubs_->isOpen() || !h) return;
    const QString host = hubs_->hostName(*h);

    // While the host is away: what still works (board HubOffline).
    if (!h->up) {
        QStringList others;
        for (const ServerEntry& s : hubs_->members(key).servers)
            if (!s.fp.isEmpty() && !s.host && others.size() < 2) others << hubs_->serverName(key, s.fp);
        QVector<MembersPanel::Fact> facts;
        // One call each: names holding "%2" stay names.
        facts.append({ true, others.isEmpty() ? text("label.hubFactWorks").arg(hubs_->homeName())
                                              : text("label.hubFactWorksWith").arg(hubs_->homeName(), others.join(QStringLiteral(", "))) });
        facts.append({ true, text("label.hubFactWrite").arg(hubs_->homeName(), host) });
        facts.append({ true, text("label.hubFactDelete") });
        facts.append({ false, text("label.hubFactWait").arg(host) });
        facts.append({ false, text("label.hubFactExpire") });
        setFrame({ text("label.hubWhileOffline").arg(host), {}, {}, {}, facts });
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
    rows_->show(groups);
    setFrame({ text("label.hubMembers"),
                         m.servers.size() == 1 ? text("label.hubMembersCountOneServer").arg(locale.toString(m.total))
                                               : text("label.hubMembersCount").arg(locale.toString(m.total), locale.toString(m.servers.size())),
                         text("label.hubStoresNote").arg(host), text("button.hubLeave"), {} });
}

}
