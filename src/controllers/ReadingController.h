/**
 * @file ReadingController.h
 * @brief Marking as read and unread, favourites, moving between channels by keyboard, and the shortcuts sheet.
 * @author SashexSRB
 */

#pragma once

#include <QObject>
#include <QStringList>
#include <QVector>

#include <functional>

class ChatPage;
class QModelIndex;
class QPoint;

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class Menu; }

namespace synapsys::controller {

    class ChannelUnreadController;
    class ComposerController;
    class FavouritesController;
    class UiController;

    /**
     * @class ReadingController
     * @brief Everything about where the user has read up to that the user does by hand.
     *
     * All of it stays on this device: read positions are ReadStateStore's and
     * favourites FavouriteChannels', so nothing here sends a frame.
     *
     * - Mark as read: a channel (Esc while it is open), a category, the server
     *   (Shift+Esc, or the server header's menu).
     * - Mark unread from here: a message's menu, or Alt+click on it.
     * - Favourites: added and taken off from a channel's menu, shown above the list.
     * - Alt+Up / Alt+Down: the channel above or below; with Shift, the next one
     *   with something unread, mentions first.
     * - Ctrl+/: the shortcuts sheet.
     */
    class ReadingController : public QObject {
        Q_OBJECT

    public:
        /**
         * @brief Wires the controller.
         * @param page The chat page.
         * @param ui The UI controller, for the channel list and the menus.
         * @param unread Where read positions are kept and unread state counted.
         * @param session The login.
         * @param openChannel Opens a channel by id, as a click on it does.
         * @param parent Parent object.
         */
        ReadingController(ChatPage* page, UiController* ui, ChannelUnreadController* unread,
                          session::ClientSession* session, std::function<void(const QString&)> openChannel,
                          QObject* parent = nullptr);

        /**
         * @brief Connects the keys, menus and lists. Call once.
         * @param composer The main composer, whose unused Escape marks the channel read.
         */
        void connectSignals(ComposerController* composer);

        /** @brief Opens the shortcuts sheet over the window. */
        void openShortcuts();

        /**
         * @brief Opens the channel above or below the open one.
         * @param direction -1 for above, 1 for below.
         */
        void step(int direction);

        /**
         * @brief Opens the next channel with something unread, one that mentions this account first.
         * @param direction -1 to look upwards, 1 downwards; the search wraps around.
         */
        void stepUnread(int direction);

        /** @return The channels in the order Alt+Up and Alt+Down walk them: favourites, then the list. */
        QStringList channelOrder() const;

        /** @brief What follows marking as read and favourites on a channel's or a category's menu. */
        void setChannelMenuTail(std::function<void(synapsys::ui::Menu&, const QModelIndex&)> tail) { channelMenuTail_ = std::move(tail); }

    signals:
        /** @brief "About this server" in the server header's menu. */
        void aboutServerRequested();

    protected:
        /** @brief Takes Escape that nothing in the chat page used: it marks the channel read. */
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        /** @brief A row's menu, in the list or the favourites: its reading entries, then the tail. */
        void fillChannelMenu(synapsys::ui::Menu& menu, const QModelIndex& index);

        /** @brief Adds marking as read and favourites to a row's menu. */
        void fillReadingEntries(synapsys::ui::Menu& menu, const QModelIndex& index);

        /** @brief The favourites section's menu, for the row under @p pos. */
        void showFavouritesMenu(const QPoint& pos);

        /** @brief The server header's menu: marking everything read. */
        void showServerMenu(const QPoint& pos);

        /** @brief Marks the open channel read, or with @p server every channel. */
        void markRead(bool server);

        /** @return Every channel in the list, by id. */
        QStringList allChannels() const;

        /** @return The channels of the list's category at @p category. */
        QStringList channelsOf(const QModelIndex& category) const;

        /** @brief One channel on the way Alt+Up and Alt+Down go, and what it has unread. */
        struct Stop {
            QString id;
            bool unread = false;
            int mentions = 0;
        };

        /** @return The channels in channelOrder()'s order, with their unread state. */
        QVector<Stop> stops() const;

        /** @return The open channel's id; empty in a conversation or with none open. */
        QString openChannelId() const;

        ChatPage* page_;
        UiController* ui_;
        ChannelUnreadController* unread_;
        session::ClientSession* session_;
        std::function<void(const QString&)> openChannel_;
        FavouritesController* favourites_ = nullptr;

        /** @brief See setChannelMenuTail(). */
        std::function<void(synapsys::ui::Menu&, const QModelIndex&)> channelMenuTail_;
    };
}
