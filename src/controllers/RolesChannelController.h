/**
 * @file RolesChannelController.h
 * @brief A Roles channel: its page asked for when it opens, picks sent, edits saved.
 * @author SashexSRB
 */
#pragma once

#include "src/ui/components/elements/Roles/RolesView.h"

#include <QJsonObject>
#include <QObject>

class ChatPage;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {
    class MessageController;

    /**
     * @class RolesChannelController
     * @brief Shows the open Roles channel and sends what is done in it. The server decides every pick.
     */
    class RolesChannelController : public QObject {
        Q_OBJECT
    public:
        RolesChannelController(ChatPage* page, MessageController* messageController, network::SocketManager* socketManager,
                               session::ClientSession* session, ui::IUserPrompts* prompts, QObject* parent = nullptr);

        void connectSignals();

    private:
        /** @brief Another channel opened, or what the account may do changed. */
        void placeChanged();

        /** @brief Shows a page the server sent. */
        void showPage(const QJsonObject& page);

        /** @brief Shows the Edit button only for one who may edit and only once the page is here: an editor built from nothing would save an empty page. */
        void updateEditButton();

        /** @brief Shows the page kept, with the role list as it is now. */
        void render();

        /** @brief The page's groups: each role's current name and color with gone ones left out, or raw for the editor. */
        QList<RolesView::Group> pageGroups(bool resolved) const;

        /** @brief Opens the editor. */
        void edit();

        /** @return Whether a Roles channel is open. */
        bool rolesOpen() const;

        /** @return Whether the account may edit the open one: Manage Channels there and Manage Roles. */
        bool mayEdit() const;

        /** @return The roles the account holds. */
        QSet<quint64> held() const;

        void send(quint32 magic, const QJsonObject& request);

        ChatPage*               page_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        ui::IUserPrompts*       prompts_;

        QJsonObject shownPage_;         ///< The page last sent for the open channel.
        int savesWaiting_ = 0;          ///< Saves sent from here and not yet answered.
        quint64 askedFor_ = 0;          ///< The channel the page was asked for.
        QHash<quint64, int> counts_;
    };
}
