/**
 * @file PlexusUiController.h
 * @brief The cross-server DM screens (17g-2b): the Messages list's New message and Requests, the Requests view, a
 *        linked server's person's header chip, profile panel, author badges and state lines.
 * @author SashexSRB
 */

#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

#include "src/controllers/SendWaitGate.h"

class ChatPage;
class QTimer;
class NewMessageDialog;
class RemoteProfilePanel;
class UsersTreeModel;

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {
    class UiController;
    class DmConversationController;
    class DmMessageController;
    class DmSessionController;
    class FirstContactController;

    /**
     * @class PlexusUiController
     * @brief Wires the boards' cross-server DM UI to the controllers 17g-2a built; holds no state of its own beyond
     *        which pop-up and panel are open.
     */
    class PlexusUiController : public QObject {
        Q_OBJECT
    public:
        PlexusUiController(session::ClientSession* session, DmSessionController* sessions, DmMessageController* messages,
                           DmConversationController* conversations, FirstContactController* firstContact, UiController* ui,
                           UsersTreeModel* members, QObject* parent = nullptr);

        /** @brief Connects everything; call once, after the controllers it uses are wired. */
        void connectSignals();

        /** @brief Where this server's name comes from, as its saved entry names it ("Syntagma"). */
        void setHomeName(std::function<QString()> homeName) { homeName_ = std::move(homeName); }

        /** @brief What leaves the open channel's message routing when the Requests view opens (MessageController's). */
        void setLeavePlace(std::function<void()> leave) { leavePlace_ = std::move(leave); }

        /** @brief Whether a call with a linked server's person has a way (DmCallController::hostFor(), 17g-4b). */
        void setCallWay(std::function<bool(const QString&)> way) { callWay_ = std::move(way); }

        /** @brief What a call with linked servers' people can use changed (this server's flags): the panel again. */
        void callWayChanged();

        /** @brief Opens the New message pop-up. */
        void openNewMessage();

        /** @brief Opens the Requests view in the middle. */
        void openRequests();

        /** @return The New message pop-up while it is open, for the UI harness. */
        NewMessageDialog* newMessageDialog() const;

        /** @return The profile panel, for the UI harness. */
        RemoteProfilePanel* profilePanel() const { return profile_; }

        /** @brief Shows or hides the open conversation's profile panel (its header's info button). */
        void setProfileShown(bool shown);

        /** @brief Pictures were stored or decoded (imagesStored, AvatarCache::avatarReady): repainted a moment later, together. */
        void picturesStored();

        /** @return How a linked server's person's name shows beside name@alias: display name, username, or "#<userId>" (17g-3). */
        static QString nameShown(const QString& peer);

        /** @return A linked server's person's picture hash; empty for none (17g-3). */
        static QString pictureHashOf(const QString& peer);

    signals:
        /** @brief "Request settings" in the Requests view: User Settings › Privacy. */
        void requestSettingsWanted();

        /** @brief A contact link was pasted into New message: the 17b link path. */
        void contactLinkOpened(const QString& link);

        /** @brief Someone on this server was written to who is not a member here. */
        void localNameUnknown(const QString& name);

    private:
        /** @brief Every place a linked server's person's picture or a server's badge shows draws again. */
        void repaintPictures();

        QTimer* repaintSoon_ = nullptr;

        /** @brief The state lines and rows again once the youngest queued send is old enough to show as waiting. */
        void waitLater(qint64 sentMs) const;
        SendWaitGate* waitGate_ = nullptr;

        /** @brief The Requests view's cards and header again. */
        void refreshRequests();

        /** @brief The open conversation's chip, info button, panel and state lines again. */
        void refreshConversation();

        /** @brief A linked server's link went up or down, or names or aliases changed: everything that shows them. */
        void refreshLinks();

        /** @return Whether @p peer's server's link is up now. */
        bool linkUp(const QString& peer) const;

        /** @return @p peer's server's alias here; empty when not known. */
        QString aliasOf(const QString& peer) const;

        /** @return This server's name. */
        QString homeName() const;

        /** @return A member's userId by username (exactly, else in any case); empty when there is none. */
        QString userIdOf(const QString& username) const;

        session::ClientSession* session_;
        DmSessionController* sessions_;
        DmMessageController* messages_;
        DmConversationController* conversations_;
        FirstContactController* firstContact_;
        UiController* ui_;
        QPointer<UsersTreeModel> members_;
        std::function<QString()> homeName_;
        std::function<void()> leavePlace_;
        std::function<bool(const QString&)> callWay_;
        QPointer<NewMessageDialog> dialog_;
        RemoteProfilePanel* profile_ = nullptr;
    };
}
