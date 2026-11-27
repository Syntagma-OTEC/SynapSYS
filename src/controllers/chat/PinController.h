/**
 * @file PinController.h
 * @brief Pinned messages: pinning and unpinning, the list of them, and going to one.
 * @author SashexSRB
 *
 * A channel's pins come from its source (PinSource: this server's channel, a page at a time with
 * the server's search among them, or a Plexus Hub's channel). In a conversation the pins are
 * said inside it, sealed like everything else, and kept with its history on each device; see
 * DmMessageController::sendDmPin().
 */

#pragma once

#include "src/controllers/channels/ControllerContext.h"

#include "src/controllers/sources/ChannelSources.h"
#include "src/controllers/sources/SourceBinding.h"
#include "src/model/Message.h"
#include "src/ui/panels/PinsPanel.h"

#include <QDateTime>
#include <QJsonObject>
#include <QObject>
#include <QString>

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

    /** @brief Drives the pin button, the pins panel and the pin actions on messages. */
    class PinController : public QObject {
        Q_OBJECT
    public:
        /** @brief Builds the controller. */
        PinController(const ControllerContext& context, DmMessageController* dmMessages, DmConversationController* dmConversations, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

    public slots:
        /** @brief Pins or unpins a message of what is open. */
        void setPinned(const QString& messageId, bool pin);

        /** @brief Opens the pinned messages of what is open, in the right-hand column. */
        void openPanel();

        /** @brief Puts the pinned messages away. */
        void closePanel();

    private:

        const ControllerContext context_;

        /** @brief Fills the panel with a conversation's pins, which are all on this device, or those of them with the words typed. */
        void showConversationPins();

        /** @return The open channel's pins; nullptr in a conversation, with nothing open, or in a channel without pins. */
        PinSource* pins() const;

        /** @brief The panel shows what @p source gives (nullptr: nothing more). */
        void listen(PinSource* source);
        DmMessageController*      dmMessages_;
        DmConversationController* dmConversations_;

        /** @brief The page's pinned messages. */
        PinsPanel* panel_;

        /** @brief The source the panel shows; null for a conversation's pins. */
        SourceBinding<PinSource> listened_;
    };

}
