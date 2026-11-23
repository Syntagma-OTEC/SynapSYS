/**
 * @file ListController.h
 * @brief List channels: their items on a board, in a table and as a checklist, one open beside them.
 * @author SashexSRB
 *
 * A list's titles, words, column names and label names are sealed under the
 * channel's key, and opened here; the rest of an item is the server's to
 * keep. Changes go to the server and come back to everyone who sees the list,
 * this account too, which is when the board changes.
 */

#pragma once

#include "src/model/Lists.h"
#include "src/ui/components/elements/Lists/ListView.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

class ChatPage;
class ListItemPanel;
class QTimer;
class SidePanel;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class MessageController;
    class NotificationController;
    class ThreadController;
    class UiController;

    /**
     * @class ListController
     * @brief Drives a list's board, table and checklist, its open item, and writing items.
     */
    class ListController : public QObject {
        Q_OBJECT
    public:
        ListController(ChatPage* page, UiController* uiController, MessageController* messageController,
                       network::SocketManager* socketManager, session::ClientSession* session,
                       ThreadController* threadController, NotificationController* notifications,
                       ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

    public slots:
        /**
         * @brief Makes a channel message an item of list @p listId, in its first column: titled from its first line,
         *        its words as the description, and where it came from, all sealed under that list's key.
         */
        void addFromMessage(quint64 listId, const QString& channelId, const QString& messageId, const QString& words);

    signals:
        /** @brief The message an item was made from is to be shown, in its channel. */
        void messageRequested(const QString& channelId, const QString& messageId);

    private:
        /** @brief An item as this client knows it: what the server says, its title opened. */
        struct Item {
            model::lists::ItemInfo info;
            QString title;
        };

        /** @return Whether a list is what is open. */
        bool listOpen() const;

        /** @brief What is open changed: the list, its bar and its panel come or go. */
        void placeChanged();

        /** @brief One frame of MAGIC_LIST_*. */
        void handleFrame(quint32 magic, const QJsonObject& obj);

        /** @brief The list's settings and items, as the server sent them. */
        void showList(const QJsonObject& answer);

        /** @brief A change somebody made, as the server told everyone who sees the list. */
        void applyUpdate(const QJsonObject& update);

        /** @brief The open item's words and activity, as the server sent them. */
        void showItem(const QJsonObject& answer);

        /** @brief Draws the board, the table and the checklist again from what is known, once for a burst of asks. */
        void refreshView();

        /** @brief Draws item @p id again where it is, when it stayed in its place; as refreshView() if it did not. */
        void refreshCard(const QString& id);

        /** @brief What refreshView() and refreshCard() asked for, drawn. */
        void applyView();

        /** @return The item as the view's card shows it. */
        ListView::Card cardOf(const QString& id, const Item& item) const;

        /** @brief The assignees' pictures, from the member list, or from their messages when it has none yet. */
        void refreshPictures();

        /** @brief The panel beside: the open item, or the list's columns and labels. */
        void refreshPanel();

        /** @brief Opens an item in the panel; empty closes it. */
        void openItem(const QString& itemId);

        /** @brief Asks for a new item, in @p columnId, then adds it. */
        void newItem(const QString& columnId);

        /** @brief Asks for the changes to the open item, then saves them. */
        void editItem();

        /** @brief Asks for the list's columns and labels, then saves them. */
        void editSettings();

        /** @brief The open item's comments, made with the first. */
        void openComments();

        /** @brief Asks for the server's templates, to pick one to start this list from. */
        void requestTemplates();

        /** @brief The built-in templates and the server's, to pick from, as the server sent its own. */
        void showTemplates(const QJsonObject& answer);

        /** @brief After asking: this list's columns and labels from @p content, and its sample items added. */
        void applyTemplate(const QJsonObject& content);

        /** @brief Asks for a name, then keeps this list's columns, labels and, if wanted, its items' titles for the server. */
        void saveTemplate();

        /** @return Whether this account may change @p item: its maker, its assignee, or a moderator. */
        bool mayChange(const model::lists::ItemInfo& item) const;

        /** @return The columns: the list's, or the four every list starts with, named in this language. */
        QVector<model::lists::SettingsText::Entry> columns() const;

        /** @return Who an item may be assigned to, by name. */
        QVector<QPair<quint64, QString>> members() const;

        QString seal(const QString& plain) const;
        QString unseal(const QString& sealed) const;
        QString nameOf(quint64 userId) const;
        void send(quint32 magic, const QJsonObject& request);

        QPointer<ChatPage>      page_;
        UiController*           uiController_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        ThreadController*       threadController_;
        NotificationController* notifications_;
        ui::IUserPrompts*       prompts_;

        SidePanel*     summary_ = nullptr;
        ListItemPanel* panel_ = nullptr;

        /** @brief The list shown: its settings, items by id, and the members it may assign to. */
        QString channel_;
        model::lists::SettingsText settings_;
        bool settingsSet_ = false;
        QStringList columnIds_;
        QHash<QString, Item> items_;
        /** @brief Everyone on the server, by user id, with the name they are shown by; see members(). */
        QHash<quint64, QString> memberNames_;
        bool known_ = false;

        /** @brief What the next drawing is for: every card, or only these; and the timer that gathers the asks. */
        bool viewAll_ = false;
        QSet<QString> viewCards_;
        QTimer* viewTimer_ = nullptr;

        /** @brief The open item, and what is known of it beyond the board. */
        QString open_;
        model::lists::ItemText openText_;
        QVector<model::lists::Activity> openActivity_;
        bool openLoaded_ = false;

        /** @brief The board's view, by list. */
        QHash<QString, int> modes_;
        /** @brief Lists this account just added a message to, by list: said once the item is there. */
        QHash<QString, int> addedFromMessage_;

        /** @brief The templates were asked for, for this list. */
        bool templatesAsked_ = false;

        /** @brief Items this account just assigned to itself: no need to be told. */
        QStringList selfAssigned_;
    };

}
