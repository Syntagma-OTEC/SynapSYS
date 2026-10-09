/**
 * @file ReactionController.h
 * @brief Reacting to messages: in a channel through the server, in a conversation sealed inside it.
 * @author SashexSRB
 *
 * A reaction under a message is clicked to add one's own or take it back;
 * anything else to react with is chosen from a picker, opened from the hover
 * bar, from the chip after the reactions or from the context menu. In a
 * channel the server keeps them and tells everyone who sees it; in a
 * conversation they go to the other side as a sealed marker, like a pin.
 */

#pragma once

#include <QModelIndex>
#include <QObject>
#include <QPersistentModelIndex>
#include <QRect>

#include <functional>

class EmojiPicker;
class QWidget;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class DmMessageController;
    class MessageController;
    class UiController;

    /**
     * @class ReactionController
     * @brief Adds and takes back reactions, and keeps the open conversation's in step.
     */
    class ReactionController : public QObject {
        Q_OBJECT
    public:
        ReactionController(QWidget* window, UiController* uiController, MessageController* messageController,
                           network::SocketManager* socketManager, session::ClientSession* session,
                           DmMessageController* dmMessages, ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Connects the message list, the context menu and the server's answers. Call once. */
        void connectSignals();

    public slots:
        /** @brief Adds the account's own reaction with @p key, or takes it back if it is there. */
        void toggle(const QModelIndex& index, const QString& key);

        /** @brief Opens the picker by @p anchor, to react to @p index with what is chosen. */
        void openPicker(const QModelIndex& index, const QRect& anchor);

    public:
        /**
         * @brief Opens the picker by @p anchor, for something other than the message list.
         * @param anchor Where it was asked from, on the screen.
         * @param chosen Given the reaction's key, once one is chosen.
         */
        void pick(const QRect& anchor, std::function<void(const QString&)> chosen);

        /**
         * @brief Adds or takes back the account's own reaction to a channel's message.
         * @param messageId The message.
         * @param key The reaction.
         * @param on Whether it is added.
         */
        void sendToChannel(const QString& messageId, const QString& key, bool on);

        /**
         * @brief Takes a reaction off a channel's message for everyone; for those who manage its messages.
         * @param messageId The message.
         * @param key The reaction.
         */
        void clearForEveryone(const QString& messageId, const QString& key);

    private:
        /** @brief Sends one change, to the server or to the other side of the conversation. */
        void send(const QString& messageId, const QString& key, bool on);

        QWidget*                window_;
        UiController*           uiController_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        DmMessageController*    dmMessages_;
        ui::IUserPrompts*       prompts_;

        EmojiPicker* picker_ = nullptr;
        /** @brief What a choice in the picker goes to. */
        std::function<void(const QString&)> chosen_;
    };

}
