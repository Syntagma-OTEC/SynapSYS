/**
 * @file ReadStateStore.h
 * @brief How far this account has read in each channel, kept on this machine only.
 * @author SashexSRB
 *
 * Read positions are private: they say when someone was reading and what.
 * They are never sent to the server to keep. At login the client sends them
 * in a query the server answers and forgets, and counts what came after
 * them itself, mentions included, since only the client can read content.
 */

#pragma once

#include <QHash>
#include <QString>

namespace synapsys::network {

    /**
     * @class ReadStateStore
     * @brief The newest message read, per channel, for one account.
     */
    class ReadStateStore {
    public:
        /**
         * @brief Loads the positions saved for an account.
         * @param accountId The account they belong to.
         */
        explicit ReadStateStore(const QString& accountId);

        /**
         * @brief Where an account's positions are kept.
         * @param accountId The account.
         * @return The file's path.
         */
        static QString pathFor(const QString& accountId);

        /**
         * @brief The newest message read in a channel.
         * @param channelId The channel.
         * @return Its id, empty if the channel has never been read here.
         */
        QString lastRead(const QString& channelId) const;

        /** @return Every channel's position (the sync log keeps them in step). */
        const QHash<QString, QString>& positions() const { return positions_; }

        /**
         * @brief Moves a channel's position forward. Never moves it back.
         * @param channelId The channel.
         * @param messageId The newest message now read.
         * @return true if the position changed.
         */
        bool setLastRead(const QString& channelId, const QString& messageId);

        /**
         * @brief Moves a channel's position back to just before a message, so it reads as unread again.
         *
         * Only back: a message after the position is unread already.
         *
         * @param channelId The channel.
         * @param messageId The first message to call unread.
         * @return true if the position changed.
         */
        bool unreadFrom(const QString& channelId, const QString& messageId);

        /** @brief Writes the positions to disk, owner-only. */
        void save() const;

    private:
        /** @brief Where this account's positions live. */
        QString path_;

        /** @brief Message id per channel id. */
        QHash<QString, QString> positions_;

        /** @brief Most channels remembered; the file is read whole at every login. */
        static constexpr int kMaxChannels = 10000;
    };

}
