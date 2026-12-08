#include "MemberCardController.h"

#include <QApplication>
#include <QClipboard>

#include "src/controllers/core/UiController.h"
#include "src/session/ClientSession.h"
#include "src/store/BlockedUsers.h"
#include "src/ui/base/Menu.h"
#include "src/ui/notify/NotifyMenus.h"
#include "src/ui/people/UsersTreeView.h"
#include "src/ui/people/friends/FriendMenu.h"
#include "src/ui/shell/OverlayMessages.h"

namespace synapsys::controller {

MemberCardController::MemberCardController(UiController* ui, UsersTreeView* list, QMainWindow* window)
    : MemberSource(ui), ui_(ui), list_(list), window_(window) {}

QAbstractItemModel* MemberCardController::model() const { return list_ ? list_->rosterRows() : nullptr; }

MemberCard* MemberCardController::card() {
    if (!card_) {
        card_ = new MemberCard(session_, window_);
        if (memberMenu_) card_->setMenuExtension(memberMenu_);
        connect(card_, &MemberCard::sendMessageRequested, ui_, &UiController::requestStartDm);
        connect(card_, &MemberCard::editProfileRequested, ui_, &UiController::editProfileActionTriggered);
        connect(card_, &MemberCard::presenceChosen, ui_, &UiController::presenceChosen);
        connect(card_, &MemberCard::blockRequested, ui_, &UiController::requestBlockChange);
        connect(card_, &MemberCard::blockKeyRequested, ui_, &UiController::requestBlockChangeKey);
        connect(card_, &MemberCard::hidden, this, [this] { if (list_) list_->setChosenUserId(0); });

        connect(card_, &MemberCard::roleAddRequested, this, [this](quint64 userId, quint64 roleId) {
            emit requestUserManagementAction(QStringLiteral("add_role"), userId, QString::number(roleId));
        });
        connect(card_, &MemberCard::roleRemoveRequested, this, &MemberCardController::removeRoleFromCard);
        connect(card_, &MemberCard::endTimeoutRequested, this, [this](quint64 userId) {
            emit requestUserManagementAction(QStringLiteral("end_timeout"), userId, QString());
        });

        // The card follows the member's roles while it is open, as soon as the server says so.
        UsersTreeModel* roster = ui_->getUsersTreeModel();
        const auto follow = [this, roster] {
            if (!card_->isVisible()) return;
            const QModelIndex row = roster->indexOfUser(card_->userId());
            if (!row.isValid()) return;
            card_->setRoles(row.data(UsersTreeModel::RoleIdsRole).value<QVector<quint64>>());
            card_->setTimedOutUntil(row.data(UsersTreeModel::TimedOutUntilRole).toLongLong());
        };
        connect(roster, &UsersTreeModel::treeRebuilt, card_, follow);
        connect(roster, &UsersTreeModel::membersChanged, card_, [this, follow](const QSet<quint64>& ids) {
            if (ids.contains(card_->userId())) follow();
        });
    }

    return card_;
}

void MemberCardController::removeRoleFromCard(quint64 userId, quint64 roleId) {
    const auto role = session_ ? session_->role(roleId) : std::nullopt;
    if (!role) return;

    auto send = [this, userId, roleId] {
        emit requestUserManagementAction(QStringLiteral("remove_role"), userId, QString::number(roleId));
    };

    // Taking from oneself the role that lets one give roles back is asked first: nobody below can undo it.
    const bool self = userId == session_->user().userId();
    if (!self || !(role->permissions & (model::ManageRoles | model::Administrator))) {
        send();
        return;
    }

    card_->hide();
    synapsys::ui::askToConfirm(window_,
        QCoreApplication::translate("UiController", "messageBox.removeOwnRole.title"),
        QCoreApplication::translate("UiController", "messageBox.removeOwnRole.body").arg(role->name),
        send);
}

void MemberCardController::showOwnCard(const QRect& anchor) {
    if (!session_ || !session_->isAuthenticated()) return;

    const User& me = session_->user();
    MemberCard::Info info;
    info.userId       = me.userId();
    info.username     = me.username();
    info.displayName  = me.displayName();
    info.avatarBase64 = me.profilePicture();
    info.bannerHash   = me.bannerHash();
    info.bio          = me.bio();
    info.customStatus = me.customStatus();
    info.roles        = me.roles();
    info.createdAt    = me.createdAt();
    info.mark         = synapsys::model::shownOf(session_->shownPresence());

    card()->showFor(info, anchor, MemberCard::Placement::Above);
}

void MemberCardController::openCard(const QModelIndex& index, const QRect& rowRect) {
    if (!session_) return;
    card()->showFor(cardInfoFor(index), rowRect);

    // Their row stays marked while the card is open.
    if (list_) list_->setChosenUserId(index.data(UsersTreeModel::UserIdRole).toULongLong());
}

bool MemberCardController::showMemberCard(quint64 userId, const QRect& anchor, bool leftOf) {
    if (!session_) return false;

    // Only someone the roster knows: an account since deleted has no card.
    const QModelIndex row = ui_->getUsersTreeModel()->indexOfUser(userId);
    if (!row.isValid()) return false;

    showCardAt(cardInfoFor(row), anchor, leftOf);
    return true;
}

void MemberCardController::showCardAt(const MemberCard::Info& info, const QRect& anchor, bool leftOf) {
    card()->showFor(info, anchor, leftOf ? MemberCard::Placement::LeftOf : MemberCard::Placement::RightOf);
}

MemberCard::Info MemberCardController::cardInfoFor(const QModelIndex& index) const {
    MemberCard::Info info;
    info.userId       = index.data(UsersTreeModel::UserIdRole).toULongLong();
    info.username     = index.data(UsersTreeModel::UsernameRole).toString();
    info.displayName  = index.data(UsersTreeModel::DisplayNameRole).toString();
    info.avatarBase64 = index.data(UsersTreeModel::AvatarBase64Role).toString();
    info.bannerHash   = index.data(UsersTreeModel::BannerHashRole).toString();
    info.bio          = index.data(UsersTreeModel::BioRole).toString();
    info.customStatus = index.data(UsersTreeModel::CustomStatusRole).toString();
    info.roles        = index.data(UsersTreeModel::RoleIdsRole).value<QVector<quint64>>();
    info.createdAt    = index.data(UsersTreeModel::CreatedAtRole).toDateTime();
    info.timedOutUntil = index.data(UsersTreeModel::TimedOutUntilRole).toLongLong();
    info.mark   = static_cast<synapsys::model::Shown>(index.data(UsersTreeModel::StatusRole).toInt());
    info.banned = info.mark == synapsys::model::Shown::Banned;
    return info;
}

void MemberCardController::setMemberMenuExtension(std::function<void(QMenu&, quint64)> extend) {
    memberMenu_ = std::move(extend);
    if (card_) card_->setMenuExtension(memberMenu_);
}

void MemberCardController::openMenu(const QModelIndex& index, const QPoint& globalPos) {
    const quint64 userId = index.data(UsersTreeModel::UserIdRole).toULongLong();
    if (userId == 0 || !session_ || !list_) return;

    using synapsys::ui::menuIcon;
    const auto words = [](const char* key) { return QCoreApplication::translate("UiController", key); };
    const QString username = index.data(UsersTreeModel::UsernameRole).toString();
    const QRect row(list_->viewport()->mapToGlobal(list_->visualRect(index).topLeft()), list_->visualRect(index).size());
    const bool self = userId == session_->user().userId();

    synapsys::ui::Menu menu;
    const QPersistentModelIndex member(index);
    menu.addAction(menuIcon(u"user"), words("contextAction.profile.text"),
                   [this, member, row] { if (member.isValid()) openCard(member, row); });
    if (!self && !username.isEmpty())
        menu.addAction(menuIcon(u"dm"), words("contextAction.sendMessage.text"),
                       [this, userId, username] { emit ui_->requestStartDm(QString::number(userId), username); });
    if (!self) synapsys::ui::notify::addDmMuteEntry(menu, QString::number(userId));
    if (session_->mayOpenMembersPage())
        menu.addAction(menuIcon(u"id"), words("contextAction.copyUserId.text"),
                       [userId] { QApplication::clipboard()->setText(QString::number(userId)); });

    // Add friend: hidden for a friend, for oneself and when friends are not wired.
    if (!self) synapsys::ui::friends::addEntry(menu, QString(), QString::number(userId), username, QString());

    // The server's reflexes for a member, in a section of their own.
    if (memberMenu_) memberMenu_(menu, userId);

    // Blocking last, after a line, in red; unblocking is not dangerous and stays plain.
    if (!self) {
        menu.addSeparator();
        if (synapsys::network::BlockedUsers::instance().isBlocked(userId)) {
            menu.addAction(menuIcon(u"block"), words("contextAction.unblockUser.text"),
                           [this, userId] { ui_->requestBlockChange(userId, false); });
        } else {
            QAction* block = menu.addAction(words("contextAction.blockUser.text"),
                                            [this, userId] { ui_->requestBlockChange(userId, true); });
            synapsys::ui::Menu::markDanger(block, u"block");
        }
    }

    menu.exec(globalPos);
}

}
