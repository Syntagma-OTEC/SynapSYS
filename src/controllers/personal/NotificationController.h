/**
 * @file NotificationController.h
 * @brief Decides which incoming messages deserve a desktop notification.
 * @author SashexSRB
 *
 * Desktop notifications only while the window is not in front: inside the
 * app, the unread badges already say it; the sound plays in front too, but
 * never for what is in view. Channel messages notify as their channel is set
 * on this device (network::NotifySettings): by default when they mention the
 * user, reply to them with a mention, or carry an @everyone or @here their
 * author was allowed to use; a muted channel or conversation tells of
 * nothing. Direct messages notify by who sent them and never by what they
 * say, since a notification is kept by the desktop, outside the encryption.
 * Under Do Not Disturb none are shown and none sound; the badges still count.
 */

#pragma once

#include <QObject>
#include <functional>
#include <QString>

#include "src/model/Message.h"

class QWidget;

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class DesktopNotifier; }

namespace synapsys::controller {

    class MessageController;
    class UiController;

    /** @brief Turns the messages that concern the user into desktop notifications. */
    class NotificationController : public QObject {
        Q_OBJECT
    public:
        /** @brief Builds the controller. */
        NotificationController(QWidget* window, UiController* uiController, MessageController* messageController,
                               session::ClientSession* session, QObject* parent = nullptr);

        /** @brief Connects to the message controller. Call once. */
        void connectSignals();

        /**
         * @brief Where it learns which forum posts this account follows.
         * @param followed Given a thread's id: its name, if it is a forum post's this account follows; empty otherwise.
         */
        void setFollowedForumThreads(std::function<QString(quint64)> followed) { followed_ = std::move(followed); }

    public slots:
        /** @brief A direct message arrived that nobody is looking at. */
        void onDirectMessageArrived(const QString& fromUserId, const QString& displayName);

        /** @brief An item of a list was just assigned to this account by somebody else. */
        void onItemAssigned(const QString& channelId, const QString& itemTitle);

        /** @brief A post this account has not pressed Got it on, and its author reminded them. */
        void onPostReminder(const QString& channelId, const QString& title, const QString& author);

        /** @brief An event this device was asked to remind of is about to start. */
        void onEventStarting(const QString& channelId, const QString& title, const QString& when);

        /** @brief An event of My calendar is about to start, or started while the app was closed. */
        void onMyEventStarting(const QString& title, const QString& when);

        /** @brief Somebody asks when this account is free, in a scheduling channel's poll it has not answered. */
        void onPollReminder(const QString& channelId, const QString& title, const QString& askedBy);

        /** @brief A reminder this account set on a saved message came due. */
        void onSavedReminder(const QString& author, const QString& words);

    signals:
        /** @brief A saved message's reminder was clicked: the inbox's Saved page. */
        void openSavedRequested();

        /** @brief A notification of My calendar was clicked. */
        void openMyCalendarRequested();

        /** @brief A channel message pinged the account (a mention, a reply, a role, everyone) while not in view. */
        void pinged();

        /** @brief A channel notification was clicked. */
        void openChannelRequested(const QString& channelId);

        /** @brief A direct message notification was clicked. */
        void openDirectMessageRequested(const QString& peerUserId);

    private slots:
        /** @brief A channel message arrived live. */
        void onChannelMessageArrived(const synapsys::model::Message& message);

        /** @brief A notification was clicked. */
        void onActivated(const QString& key);

    private:
        /** @brief See setFollowedForumThreads(). */
        std::function<QString(quint64)> followed_;

        /** @return Whether the account chose Do Not Disturb, which holds every notification. */
        bool held() const;

        /** @brief Shows a desktop notification, unless the app lock is up. */
        void showOnDesktop(const QString& key, const QString& title, const QString& body);

        /** @brief What a channel message is to the user. */
        enum class Reason { None, Mention, Reply, Role, Everyone };

        UiController*           uiController_;
        MessageController*      messageController_;
        session::ClientSession* session_;
        ui::DesktopNotifier*    notifier_;

        /** @brief Why a channel message concerns the user, if it does. @return The reason, or Reason::None. */
        Reason reasonFor(const synapsys::model::Message& message, QString& plaintext, quint64& roleId, bool everyoneCounts) const;

        /** @return Whether a channel (a thread: its channel) is muted or set to nothing on this device. */
        bool silenced(const QString& channelId) const;

        /** @return Whether the user is looking at the app right now. */
        static bool inFront();
    };

}
