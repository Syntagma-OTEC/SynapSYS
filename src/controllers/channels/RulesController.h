/**
 * @file RulesController.h
 * @brief The server's rules: their channel's page and panel, agreeing to them, writing them.
 * @author SashexSRB
 *
 * The rules' words are sealed under their channel's key like a message's;
 * the server keeps the versions, who agreed to which, and holds back whoever
 * must agree from writing. The session keeps where this account stands, so
 * the composer can say why it is shut.
 */

#pragma once

#include "src/model/Rules.h"

#include <QJsonObject>
#include <QObject>

class ChatPage;
class SidePanel;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class MessageController;
    class UiController;

    /**
     * @class RulesController
     * @brief Drives the rules page, its side panel and its "Edit rules".
     */
    class RulesController : public QObject {
        Q_OBJECT
    public:
        RulesController(ChatPage* page, UiController* uiController, MessageController* messageController,
                        network::SocketManager* socketManager, session::ClientSession* session,
                        ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

    public slots:
        /** @brief Opens the rules channel, wherever one is. */
        void openRules();

    private:
        /** @brief What is open changed: the rules' page and panel come or go. */
        void placeChanged();

        /** @brief Shows the rules as the server sent them. */
        void showRules(const QJsonObject& rules);

        /** @brief Opens the editor, and saves what it gives. */
        void edit();

        /** @brief Agrees to the version shown. */
        void agree();

        /** @return Whether the rules channel is what is open. */
        bool rulesOpen() const;

        /** @brief A request, sent if connected. */
        void send(quint32 magic, const QJsonObject& request);

        ChatPage*               page_;
        UiController*           uiController_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        ui::IUserPrompts*       prompts_;

        SidePanel* panel_ = nullptr;

        /** @brief The rules shown, and their version. */
        synapsys::model::rules::RulesText words_;
        int shownVersion_ = 0;

        /**
         * @brief The rules channel they were last asked for while it stays open, or 0.
         *
         * placeChanged() comes for every change of permissions as well as of
         * channel, several at login: the rules are asked for once per opening.
         */
        quint64 askedFor_ = 0;
    };

}
