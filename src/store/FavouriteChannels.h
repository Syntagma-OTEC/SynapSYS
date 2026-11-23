/**
 * @file FavouriteChannels.h
 * @brief The channels one account keeps on top of the channel list, in its order.
 * @author SashexSRB
 *
 * Kept on this device only and sealed under the account's master key, like
 * favourite GIFs: which channels someone reads most is theirs to know. A
 * channel this account cannot see right now stays on the list, unshown, so
 * a permission taken away and given back does not lose it.
 */

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>

namespace synapsys::network {

    /**
     * @class FavouriteChannels
     * @brief The open account's favourite channels, by id, in the order they are shown.
     */
    class FavouriteChannels : public QObject {
        Q_OBJECT

    public:
        /** @brief Most channels kept; one more is refused. */
        static constexpr int kMaxEntries = 50;

        /** @return The one list, for the account that is open. */
        static FavouriteChannels& instance();

        /**
         * @brief Opens an account's list, once its master key is known.
         * @param accountId The account.
         * @param masterKey Its master key; the list stays closed without one.
         */
        void open(const QString& accountId, const QByteArray& masterKey);

        /** @brief Forgets the list and the key, at logout. */
        void close();

        /**
         * @brief Seals under @p newKey from now on, the old key wiped; for a rotation (LocalVault::beginRotation).
         * @param newKey The master key that replaced the one this was opened with.
         */
        void replaceKey(const QByteArray& newKey);

        /** @return Whether a list is open. */
        bool isOpen() const { return !accountId_.isEmpty(); }

        /** @return The channel ids, in order. */
        const QStringList& ids() const { return ids_; }

        /** @return Whether @p channelId is a favourite. */
        bool contains(const QString& channelId) const { return ids_.contains(channelId); }

        /**
         * @brief Adds a channel at the end.
         * @param channelId The channel, a positive id.
         * @return true if it was added; false if closed, already there, not an id, or the list is full.
         */
        bool add(const QString& channelId);

        /** @brief Takes a channel off the list. */
        void remove(const QString& channelId);

        /**
         * @brief Puts the list in a new order, as dragged.
         * @param order The same ids, reordered; anything else is ignored.
         */
        void reorder(const QStringList& order);

        /** @return Where an account's list lives. */
        static QString pathFor(const QString& accountId);

    signals:
        /** @brief The list or its order changed. */
        void changed();

    private:
        FavouriteChannels() = default;

        /** @brief Seals and writes the list. */
        void save() const;

        QString accountId_;
        QByteArray masterKey_;
        QStringList ids_;
    };
}
