/**
 * @file PinController.h
 * @brief Pinned messages: pinning and unpinning, the list of them, and going to one.
 * @author SashexSRB
 *
 * In a channel the server keeps the pins, and says when one changes; it
 * also writes the notice that a message was pinned. In a conversation the
 * pins are said inside it, sealed like everything else, and kept with its
 * history on each device; see DmMessageController::sendDmPin().
 */

#pragma once

#include <QObject>
#include <QString>

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }

class ChatPage;
class PinsPanel;

namespace synapsys::controller {

    class ChannelController;
    class DmConversationController;
    class DmMessageController;
    class MessageController;
    class UiController;

    /**
     * @class PinController
     * @brief Drives the pin button, the pins panel and the pin actions on messages.
     */
    class PinController : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Builds the controller.
         * @param page The chat page, for its pin button.
         * @param uiController The message model and the context menu's requests.
         * @param messageController The server's answers.
         * @param socketManager The connection to the server.
         * @param session What is open, and what may be done there.
         * @param channelController Where a jump to a message goes.
         * @param dmMessages Pins inside conversations.
         * @param dmConversations A conversation's timeline.
         * @param prompts How the user is told something did not work.
         * @param parent Qt parent object.
         */
        PinController(ChatPage* page, UiController* uiController, MessageController* messageController,
                      network::SocketManager* socketManager, session::ClientSession* session,
                      ChannelController* channelController, DmMessageController* dmMessages,
                      DmConversationController* dmConversations, ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

    public slots:
        /**
         * @brief Pins or unpins a message of what is open.
         * @param messageId The message.
         * @param pin true to pin, false to unpin.
         */
        void setPinned(const QString& messageId, bool pin);

        /** @brief Opens the pinned messages of what is open, under the pin button. */
        void openPanel();

    private:
        /** @brief Fills the panel with a conversation's pins, which are all on this device. */
        void showConversationPins();

        /** @return The channel open now, or empty in a conversation or with nothing open. */
        QString openChannel() const;

        ChatPage*                 page_;
        UiController*             uiController_;
        MessageController*        messageController_;
        network::SocketManager*   socketManager_;
        session::ClientSession*   session_;
        ChannelController*        channelController_;
        DmMessageController*      dmMessages_;
        DmConversationController* dmConversations_;
        ui::IUserPrompts*         prompts_;

        /** @brief Made on first use. */
        PinsPanel* panel_ = nullptr;
    };

}
