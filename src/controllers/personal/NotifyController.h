/**
 * @file NotifyController.h
 * @brief Where this device's notification settings show and are changed: the menus, the dialog, the dimmed rows.
 * @author SashexSRB
 */

#pragma once

#include "src/store/NotifySettings.h"

#include <QModelIndex>
#include <QObject>
#include <QString>

class ChatPage;
class DmConversationsView;

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class Menu; }

namespace synapsys::controller {

    class ReadingController;
    class UiController;

    /** @brief The notification settings' entries and marks in the chat. */
    class NotifyController : public QObject {
        Q_OBJECT

    public:
        NotifyController(ChatPage* page, DmConversationsView* conversations, UiController* uiController,
                         ReadingController* reading, session::ClientSession* session, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

        /** @brief Opens a channel's or a category's Notifications dialog. */
        void openDialog(network::NotifySettings::Kind kind, const QString& id);

    private:
        /** @brief Adds "Notifications…" to a channel's or a category's menu. */
        void fillChannelMenu(ui::Menu& menu, const QModelIndex& index);

        /** @return Whether a row of a channel list is muted: a channel, its category, a thread's channel. */
        bool rowMuted(const QModelIndex& index) const;

        /** @return A category's name, from the channel list. */
        QString categoryName(quint64 categoryId) const;

        /** @brief Redraws every row that may show a mute. */
        void repaint();

        ChatPage*               page_;
        DmConversationsView*    conversations_;
        UiController*           uiController_;
        ReadingController*      reading_;
        session::ClientSession* session_;
    };

}
