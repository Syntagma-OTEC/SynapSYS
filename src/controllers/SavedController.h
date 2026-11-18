/**
 * @file SavedController.h
 * @brief Saved messages: saving one from its menu or with Ctrl+S, the inbox's Saved page, and reminders.
 * @author SashexSRB
 *
 * The list itself is network::SavedMessages, sealed on this device. A message
 * just saved offers a reminder at once; a reminder that comes due shows as a
 * desktop notification (held, like every other, by Do Not Disturb) and marks
 * its card on the Saved page until it is done with. One that came due while
 * the app was closed shows once, at the next start.
 */

#pragma once

#include "src/model/Place.h"
#include "src/network/SavedMessages.h"

#include <QModelIndex>
#include <QObject>
#include <QPoint>
#include <QString>
#include <functional>

class ChatPage;
class InboxPanel;
class QTimer;
class UiMessageModel;
class UiMessageView;

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class ChannelController;
    class DmConversationController;
    class NotificationController;
    class ThreadController;
    class UiController;

    /**
     * @class SavedController
     * @brief Saves messages, fills the Saved page, jumps to a saved message and reminds of it.
     */
    class SavedController : public QObject {
        Q_OBJECT

    public:
        SavedController(ChatPage* page, UiController* uiController, ChannelController* channelController,
                        ThreadController* threadController, DmConversationController* dmConversations,
                        NotificationController* notifications, session::ClientSession* session, ui::IUserPrompts* prompts,
                        QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

        /**
         * @brief Saves a message, or takes it off the list if it is there.
         * @param index A row of the channel's list or the open thread's.
         * @param at Where to offer a reminder, on screen.
         */
        void toggle(const QModelIndex& index, const QPoint& at);

        /**
         * @brief What the Saved page would keep of a message: where it is, who wrote it, when, an excerpt.
         * @return false for a row that is not a message that can be saved.
         */
        bool describe(const QModelIndex& index, network::SavedMessages::Entry* out) const;

        /**
         * @brief Asks when to be reminded, as a menu at @p at, and for a time of one's own a dialog after it.
         * @param current The time set now, 0 for none, for its tick.
         * @param justSaved Whether it was saved this moment, which its heading says.
         * @param picked Given the new time, 0 for none; not called when nothing was picked.
         */
        void askReminder(const QPoint& at, qint64 current, bool justSaved, const std::function<void(qint64)>& picked);

    private:
        /** @brief Fills the Saved page and its count from the list. */
        void refresh();

        /** @brief Shows the reminders that are due, and sets the timer for the next. */
        void remindDue();

        void jump(const QString& key);
        void remindAgain(const QString& key, const QPoint& at);

        /** @brief Where a row of @p model is: the open channel or thread, or the conversation; invalid for neither. */
        model::Place placeOf(const UiMessageModel* model) const;

        /** @brief What a reminder's chip says. */
        static QString reminderText(qint64 remindMs, qint64 nowMs);

        /** @brief Repaints the lists, whose rows mark what is saved. */
        void repaintLists();

        ChatPage*                 page_;
        UiController*             uiController_;
        ChannelController*        channelController_;
        ThreadController*         threadController_;
        DmConversationController* dmConversations_;
        NotificationController*   notifications_;
        session::ClientSession*   session_;
        ui::IUserPrompts*         prompts_;
        InboxPanel*               panel_;
        QTimer*                   timer_ = nullptr;
        bool                      reminding_ = false;
    };

}
