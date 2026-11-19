/**
 * @file MessageMenuRules.h
 * @brief What a message's right-click menu offers in a list, and what its shared entries do: this server's rules for its
 *        channels, conversations and threads, a Plexus Hub's for a hub channel's posts. UiController lays the menu out.
 * @author SashexSRB
 */

#pragma once

#include <QModelIndex>
#include <QPair>
#include <QPoint>
#include <QString>
#include <QVector>

class QMenu;

namespace synapsys::controller {

    /**
     * @class MessageMenuRules
     * @brief One list's menu rules. The entries only this server has (reply, forward, save, lists, cards, mark unread)
     *        are offered by its rules alone and handled by UiController.
     */
    class MessageMenuRules {
    public:
        virtual ~MessageMenuRules() = default;

        /** @brief The thread entry: none, Open thread, Create thread, or a hub's Reply in thread. */
        enum class Thread { None, Open, Start, Reply };

        /** @brief The destroying entry: none, Delete message (one's own), or a hub moderator's Remove post. */
        enum class Removal { None, Delete, Remove };

        /** @brief What a row's menu offers, in the order the menu shows it. */
        struct Offers {
            bool reply = false;
            bool react = false;
            Thread thread = Thread::None;
            bool forward = false;
            QVector<QPair<QString, quint64>> lists;   ///< Lists it may be added to, by name.
            QString listWords;                         ///< What an added list item says.
            bool save = false;
            bool saved = false;
            bool notes = false;
            bool pin = false;
            bool pinned = false;
            bool edit = false;
            bool editPost = false;
            bool cardAnswers = false;
            bool cardClose = false;
            bool poll = false;
            bool clearReactions = false;   ///< A reaction's chip under the pointer may be cleared for everyone.
            bool lineBeforeCopy = false;   ///< A line before Mark unread, Copy and what follows.
            quint64 markUnread = 0;        ///< The channel Mark unread marks; 0 for none.
            QString copyText;              ///< What Copy text copies; empty for none.
            bool copyId = false;
            bool profile = false;
            bool extend = false;           ///< The list's extension (reflexes) adds to it.
            Removal removal = Removal::None;
        };

        /** @return Whether the row has a menu at all (a hub post gone, a divider: none). */
        virtual bool hasMenu(const QModelIndex& index) const { return index.isValid(); }

        /** @return What the row's menu offers. */
        virtual Offers offers(const QModelIndex& index) const = 0;

        /** @brief Add reaction: the picker beside @p at. */
        virtual void react(const QModelIndex& index, const QPoint& at) = 0;

        /** @brief The thread entry chosen. */
        virtual void openThread(const QModelIndex& index) = 0;

        /** @brief Pin or Unpin chosen. */
        virtual void pin(const QModelIndex& index, bool pin) = 0;

        /** @brief Edit chosen. */
        virtual void edit(const QModelIndex& index) = 0;

        /** @brief Delete or Remove chosen. */
        virtual void remove(const QModelIndex& index) = 0;

        /** @brief Profile chosen: the author's card at @p at. */
        virtual void profile(const QModelIndex&, const QPoint&) {}

        /** @brief Adds Add friend for the row's author when it may (synapsys::ui::friends). */
        virtual void addFriendEntry(QMenu& menu, const QModelIndex& index) const = 0;
    };
}
