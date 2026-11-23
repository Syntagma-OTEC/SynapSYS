/**
 * @file CardController.h
 * @brief Polls and forms: making them, voting, filling forms in, reading the answers, closing them.
 * @author SashexSRB
 *
 * A card's words and every written answer are sealed under its channel's
 * key before they leave, like any message; its shape, votes and the other
 * answers go as the server checks them (model/Card.h). How a card stands
 * comes back from the server, after a vote or answer of this account's with
 * what it gave, and for everyone without; both message lists, the channel's
 * and the open thread's, follow it.
 */

#pragma once

#include "src/model/Card.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QModelIndex>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>

class FormAnswersDialog;
class QWidget;
class UiMessageDelegate;
class UiMessageModel;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class MessageController;
    class UiController;

    /**
     * @class CardController
     * @brief Drives the poll and form dialogs and the cards in the message lists.
     */
    class CardController : public QObject {
        Q_OBJECT
    public:
        /**
         * @param window What the dialogs open over.
         * @param uiController The context menu's requests, and names to show.
         * @param messageController The server's answers, and the channels' keys.
         * @param socketManager The connection to the server.
         * @param session What may be done where.
         * @param prompts How the user is told something did not work.
         */
        CardController(QWidget* window, UiController* uiController, MessageController* messageController,
                       network::SocketManager* socketManager, session::ClientSession* session,
                       ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief A message list whose cards this drives: its clicks, and how its cards stand. */
        void addList(UiMessageModel* model, UiMessageDelegate* delegate);

        /** @brief Connects everything. Call once, after addList(). */
        void connectSignals();

    public slots:
        /**
         * @brief Asks what to post, then posts it.
         * @param kind "poll" or "form".
         * @param channelId Where: a channel, or a thread.
         */
        void start(const QString& kind, quint64 channelId);

        /** @brief Picks an option of a poll, or takes it back. */
        void vote(const QModelIndex& index, int option);

        /** @brief Opens a form to fill in, with what this account answered before. */
        void fill(const QModelIndex& index);

        /** @brief Opens a form's answers, a page at a time. */
        void readAnswers(const QModelIndex& index);

        /** @brief Asks, then closes a card to further votes or answers. */
        void close(const QModelIndex& index);

    private:
        /** @brief A card as a list shows it: its kind, its words and its state. */
        struct Card {
            QString     messageId;
            QString     channelId;
            QString     kind;
            QJsonObject words;
            QJsonObject state;
        };

        /** @return The card at @p index; an empty id for anything else. */
        static Card cardAt(const QModelIndex& index);

        /** @return @p text sealed under the key of @p channelId; empty when the key is not here. */
        QString seal(const QString& channelId, const QString& text) const;

        /** @return @p text opened with the key of @p channelId; a placeholder when it will not open. */
        QString open(const QString& channelId, const QString& sealed) const;

        /** @brief A request, sent if connected. */
        void send(quint32 magic, const QJsonObject& request);

        /** @brief Asks for the next page of the open answers. */
        void requestAnswers();

        QWidget*                window_;
        UiController*           uiController_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        ui::IUserPrompts*       prompts_;

        struct List { UiMessageModel* model; UiMessageDelegate* delegate; };
        QVector<List> lists_;

        /** @brief The form whose own answers were asked for, to fill in once they come. */
        Card filling_;

        /** @brief The form whose answers are open, and how far they have come. */
        Card reading_;
        QPointer<FormAnswersDialog> answers_;
        int  answersShown_ = 0;
        bool answersMore_ = false;
        bool answersAsked_ = false;
    };

}
