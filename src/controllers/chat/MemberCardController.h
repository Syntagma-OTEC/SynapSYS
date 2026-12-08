/**
 * @file MemberCardController.h
 * @brief This server's members in the members column, and the one member card every list opens.
 * @author SashexSRB
 */
#pragma once

#include <QPointer>
#include <functional>

#include "src/controllers/sources/MemberSource.h"
#include "src/ui/people/MemberCard.h"

class QMainWindow;
class QMenu;
class UsersTreeView;

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

class UiController;

/** @brief This server's roster as the members column lists it: a member's card on a click, their menu on a right click. */
class MemberCardController : public MemberSource {
    Q_OBJECT
public:
    MemberCardController(UiController* ui, UsersTreeView* list, QMainWindow* window);

    /** @brief The session, for permissions and who is signed in. */
    void setSession(session::ClientSession* session) { session_ = session; }

    QAbstractItemModel* model() const override;

    void openCard(const QModelIndex& row, const QRect& globalRow) override;

    void openMenu(const QModelIndex& row, const QPoint& globalPos) override;

    /** @brief More for a member's context menu: on their card, and in the members list. */
    void setMemberMenuExtension(std::function<void(QMenu&, quint64)> extend);

    /** @brief A member's card beside what was clicked elsewhere (an author, a call's person, a Plexus Hub's lists), or to its left. @return False for someone the roster does not hold. */
    bool showMemberCard(quint64 userId, const QRect& anchor, bool leftOf = false);

    /** @brief The one card, for someone this roster may not hold. */
    void showCardAt(const MemberCard::Info& info, const QRect& anchor, bool leftOf);

    /** @brief Opens the logged-in account's own card above the profile panel. */
    void showOwnCard(const QRect& anchor);

    /** @brief Pictures arrived by hash; an open card re-reads its banner. */
    void refreshImages() { if (card_ && card_->isVisible()) card_->refreshImages(); }

    /** @brief Closes the card, as the session ends. */
    void hideCard() { if (card_) card_->hide(); }

signals:
    /** @brief The user asked for a moderation action. @p roleId: The role, for role actions; empty otherwise. */
    void requestUserManagementAction(const QString& action, quint64 userId, const QString& roleId);

private:
    /** @return The member card, created and wired on first use. */
    MemberCard* card();

    /** @brief Takes a role from a member, as their card asked; asks first when it is one's own way to manage roles. */
    void removeRoleFromCard(quint64 userId, quint64 roleId);

    /** @brief What a member's card shows, from their row in the roster. @return The card's contents. */
    MemberCard::Info cardInfoFor(const QModelIndex& index) const;

    UiController* ui_;
    QPointer<UsersTreeView> list_;   ///< Goes with the page when the window closes.
    QMainWindow* window_;
    session::ClientSession* session_ = nullptr;
    MemberCard* card_ = nullptr;   ///< Created on first use.
    std::function<void(QMenu&, quint64)> memberMenu_;   ///< See setMemberMenuExtension().
};

}
