/**
 * @file FriendsUi.h
 * @brief The Friends screens wired to FriendsController (17h): the Messages list's Friends row, the Friends page and its
 *        header, the selected friend's panel, the Add friend pop-up, and "Add friend" in people's menus.
 * @author SashexSRB
 *
 * Uses FriendsController's public interface only. AppController makes one with attach() once the chat page and the
 * controller exist; it lives as long as AppController, and takes its menu entries out again when either goes.
 */

#pragma once

#include "src/ui/components/elements/Friends/FriendsWords.h"

#include <QObject>
#include <QPointer>
#include <QSet>

#include <functional>

class ChatPage;
class FriendAddDialog;
class FriendPanel;

namespace synapsys::controller { class UiController; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::ui {

    /**
     * @class FriendsUi
     * @brief What the person sees of their friends, and what each click asks the controller for.
     */
    class FriendsUi : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Makes and wires it: the one call AppController needs.
         * @param friends The controller.
         * @param ui The UI controller (the chat page, the member list's model).
         * @param session The session (who this account is; what is open).
         * @param leavePlace Leaves the channel open, as the Requests view does when it opens.
         * @param homeName This server's name as shown.
         * @param parent Its owner.
         */
        static FriendsUi* attach(synapsys::controller::FriendsController* friends, synapsys::controller::UiController* ui,
                                 synapsys::session::ClientSession* session, std::function<void()> leavePlace,
                                 std::function<QString()> homeName, QObject* parent);

        FriendsUi(synapsys::controller::FriendsController* friends, synapsys::controller::UiController* ui,
                  synapsys::session::ClientSession* session, QObject* parent = nullptr);

        /** @brief Takes "Add friend" out of every menu. */
        ~FriendsUi() override;

        void setLeavePlace(std::function<void()> leave) { leavePlace_ = std::move(leave); }
        void setHomeName(std::function<QString()> homeName) { homeName_ = std::move(homeName); }

        /** @brief Connects everything; call once, after the setters. */
        void connectSignals();

        /** @brief Opens the Friends page, on @p tab when given (0 Online, 1 All, 2 Pending; -1 keeps the last). */
        void open(int tab = -1);

        /** @brief Opens the Add friend pop-up, with @p who in its field and @p error under it when given. */
        void openAdd(const QString& who = QString(), const QString& error = QString());

        /** @brief Selects a friend: marked in the list, their panel beside it (opened over the middle when @p reveal). */
        void select(const QString& fp, const QString& userId, bool reveal);

        /** @return The side panel, for the UI harness. */
        FriendPanel* panel() const { return panel_; }

        /** @return The Add friend pop-up while it is open, for the UI harness. */
        FriendAddDialog* addDialog() const { return addDialog_; }

        /** @return How someone looks (display name; the picture too unless @p picture is false). */
        friends::Look lookOf(const QString& fp, const QString& userId, bool picture = true) const;

        /** @brief A contact link whose keys were not the ones found: the link's red pop-up. @return Whether @p who was a link. */
        bool showLinkMismatch(const QString& who);

        /** @brief Opens a friend's menu (Message, Compare safety words, Remove friend, Block) at @p globalPos; for the harness too. */
        void showFriendMenu(const QString& fp, const QString& userId, const QPoint& globalPos);

    private:
        /** @brief The list, the counts, the header and the panel again from the controller. */
        void refresh();

        /** @brief The middle header while the page is open. */
        void refreshHeader();

        /** @brief The panel for the friend selected, or another one when that one went. */
        void refreshPanel();

        /** @brief A friend request answered: the pop-up closes, or says why it did not go. */
        void onRequestDone(const QString& who, const QString& error);

        /** @brief Add friend from a person's menu: accepts their request if they asked, else sends one. */
        void addFrom(const QString& fp, const QString& userId, const QString& who);

        /** @brief Asks before Remove friend or Block, then does it. */
        void confirm(const QString& fp, const QString& userId, bool block);

        QString homeName() const { return homeName_ ? homeName_() : QString(); }

        QPointer<synapsys::controller::FriendsController> friends_;
        synapsys::controller::UiController* ui_;
        synapsys::session::ClientSession* session_;
        std::function<void()> leavePlace_;
        std::function<QString()> homeName_;
        QPointer<ChatPage> page_;      ///< The chat page, held for the teardown (the UI controller may go first).
        QPointer<FriendPanel> panel_;
        QPointer<FriendAddDialog> addDialog_;
        QString selected_;          ///< "<fp>/<userId>" of the friend whose panel shows.
        QSet<QString> sentFromMenus_;   ///< Requests sent from a person's menu, by what was sent, until answered.
    };

}
