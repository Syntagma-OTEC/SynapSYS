/**
 * @file ControllerContext.h
 * @brief What the chat page's feature controllers are wired to, built once by AppController and held by each.
 * @author SashexSRB
 */

#pragma once

#include <QPointer>

enum class Magic : quint32;

class QJsonObject;

class ChatPage;

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class ChannelController;
    class ChannelSources;
    class MessageController;
    class UiController;

    /** The page, the session, the socket and the shared controllers; a controller leaves out what it does not use. */
    struct ControllerContext {
        QPointer<ChatPage> page;   ///< Goes with the window before the controllers.
        UiController* ui = nullptr;
        MessageController* messages = nullptr;
        network::SocketManager* socket = nullptr;
        session::ClientSession* session = nullptr;
        ui::IUserPrompts* prompts = nullptr;
        const ChannelSources* sources = nullptr;
        ChannelController* channels = nullptr;

        /** @brief Sends @p request as @p magic when connected; dropped when not. */
        void send(Magic magic, const QJsonObject& request) const;
    };
}
