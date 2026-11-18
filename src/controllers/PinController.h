/**
 * @file PinController.h
 * @brief Pinned messages: pinning and unpinning, the list of them, and going to one.
 * @author SashexSRB
 *
 * In a channel the server keeps the pins, as many as are pinned, and says
 * when one changes; it also writes the notice that a message was pinned. The
 * list of them comes a page at a time, and the server's search finds words
 * among them. In a conversation the
 * pins are said inside it, sealed like everything else, and kept with its
 * history on each device; see DmMessageController::sendDmPin().
 */

#pragma once

#include "src/controllers/sources/ChannelSources.h"
#include "src/model/Message.h"
#include "src/ui/components/elements/Pins/PinsPanel.h"

#include <QDateTime>
#include <QJsonObject>
#include <QObject>
#include <QString>

class QTimer;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }

class ChatPage;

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
                      network::SocketManager* socketManager, session::ClientSession* session, const ChannelSources* sources,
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

        /** @brief Opens the pinned messages of what is open, in the right-hand column. */
        void openPanel();

        /** @brief Puts the pinned messages away. */
        void closePanel();

    private:
        /** @brief Fills the panel with a conversation's pins, which are all on this device, or those of them with the words typed. */
        void showConversationPins();

        /** @return The channel open now, or empty in a conversation or with nothing open. */
        QString openChannel() const;

        /** @brief Asks for the first page of the open channel's pins, or of those with the words typed. */
        void requestFirstPage();

        /** @brief Asks for the page after the last one shown. */
        void requestNextPage();

        /** @brief Asks the server for the pins of the open channel with the words typed; @p olderThan for the page after it. */
        void requestSearch(const QString& olderThan = QString());

        /** @brief A page of what the server found among the pins. */
        void onSearchAnswer(const QJsonObject& answer);

        /** @return A page of messages as the panel shows them. */
        QVector<PinsPanel::Entry> entriesFor(const QList<model::Message>& messages) const;

        ChatPage*                 page_;
        UiController*             uiController_;
        MessageController*        messageController_;
        network::SocketManager*   socketManager_;
        session::ClientSession*   session_;
        const ChannelSources*     sources_;
        ChannelController*        channelController_;
        DmMessageController*      dmMessages_;
        DmConversationController* dmConversations_;
        ui::IUserPrompts*         prompts_;

        /** @brief The page's pinned messages. */
        PinsPanel* panel_;

        /** @brief The channel the panel lists; empty for a conversation's pins. */
        QString listing_;

        /** @brief Where the next page of pins starts: when the last one shown was pinned, and its id. */
        QDateTime nextAt_;
        QString   nextId_;

        /** @brief Whether a next page has been asked for and not come. */
        bool pageAsked_ = false;

        /** @brief The search the panel asked last; answers to any other are dropped. */
        int searchRequest_ = 0;

        /** @brief Whether that search asks for the page after the ones shown. */
        bool searchAppends_ = false;

        /** @brief Asks again when the server was not ready for a search. */
        QTimer* searchRetry_ = nullptr;
    };

}
