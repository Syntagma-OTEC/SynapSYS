/**
 * @file ReflexChatController.h
 * @brief Reflexes where people chat: the "/" list, a command's form, answers only one sees, and actions in menus.
 * @author SashexSRB
 *
 * What may be used comes from the server, per user and per channel, and the
 * server checks every use again; this only offers it. Answers only this user
 * sees are kept by ReflexController and shown among the open channel's
 * messages, in a box of their own, until dismissed.
 */
#pragma once

#include <QIcon>
#include <QJsonObject>
#include <QObject>
#include <QPointer>

#include "src/model/Message.h"

class QMenu;
class QModelIndex;
class ReflexMenuPopup;
class UiMessageDelegate;
class UiMessageModel;

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class MessageController;
    class ReflexController;
    class UiController;

    class ReflexChatController : public QObject {
        Q_OBJECT
    public:
        ReflexChatController(UiController* ui, MessageController* messages, ReflexController* reflexes,
                             synapsys::session::ClientSession* session, synapsys::ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Takes back what it lent the composer, the lists and the menus: they may outlive it. */
        ~ReflexChatController() override;

        /** @brief Another list reflex posts show in, the thread panel's: its buttons pressed, its posts decided. */
        void addList(UiMessageModel* model, UiMessageDelegate* delegate);

    private:
        /** @brief A command was picked from the list: its form where the composer is. */
        void openForm(const QString& name);

        /** @brief The composer again, with the focus. */
        void closeForm();

        /** @brief A post's dropdown of roles was clicked: the role picker as that dropdown, under it. */
        void openMenu(const QString& messageId, const QJsonObject& menu, const QRect& anchor);

        /** @brief Paints the lists again: what their dropdowns show has changed. */
        void repaintLists();

        /** @brief The REFLEXES part of a message's menu, or what can be done with an answer only this user sees. */
        void extendMessageMenu(QMenu& menu, const QModelIndex& index);

        /** @brief The REFLEXES part of a member's menu. */
        void extendMemberMenu(QMenu& menu, quint64 userId);

        /** @return A menu action's icon, by the name the server sent. */
        static QIcon actionIcon(const QJsonObject& action);

        /** @return A menu action's label, plain and fitted to @p menu. */
        static QString actionLabel(const QMenu& menu, const QJsonObject& action);

        /** @return An answer only this user sees, as a message of the channel's. */
        synapsys::model::Message toMessage(const QJsonObject& answer) const;

        /** @return Whether the open channel's messages are on screen, not a DM's or another kind of channel's. */
        bool showsChannel(quint64 channelId) const;

        QPointer<UiController> ui_;
        QPointer<MessageController> messages_;
        QPointer<QObject> composer_;    ///< The channel's composer, a DynQTextEdit.
        QPointer<QObject> form_;        ///< The command form, a CommandForm.
        QPointer<QObject> list_;        ///< The channel's messages, a UiMessageView.
        /** @brief A list reflex posts show in. */
        struct List {
            QPointer<UiMessageModel> model;
            QPointer<UiMessageDelegate> delegate;
        };
        QVector<List> lists_;
        QPointer<ReflexMenuPopup> menuPicker_;   ///< A post's dropdown, open; made the first time one is clicked.
        QString menuMessage_;               ///< Whose dropdown it shows.

        ReflexController* reflexes_;
        synapsys::session::ClientSession* session_;
        synapsys::ui::IUserPrompts* prompts_;
    };
}
