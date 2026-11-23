/**
 * @file NotifySettings.h
 * @brief How much each channel, category and conversation may tell this account, and for how long it is muted.
 * @author SashexSRB
 *
 * Kept on this device only and sealed under the account's master key, like
 * favourite channels: what someone mutes is theirs to know. A channel
 * follows its category unless it is set apart; a category follows the
 * defaults (only mentions, every post in an announcement channel). A mute
 * silences notifications and sounds, never the unread count.
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

class QTimer;

namespace synapsys::network {

    /**
     * @class NotifySettings
     * @brief The open account's notification settings per place, by id.
     */
    class NotifySettings : public QObject {
        Q_OBJECT

    public:
        /** @brief What a place notifies of. */
        enum class Level : quint8 {
            Follow,   ///< As its category says; a category: as the defaults say.
            All,      ///< Every new message.
            Mentions, ///< Only the account's name, its roles, and @everyone or @here.
            Nothing   ///< No notifications at all.
        };

        /** @brief What kind of place an id names. */
        enum class Kind : quint8 { Channel, Category, Dm };

        /** @brief A mute's end for "until I turn it back on". */
        static constexpr qint64 kForever = -1;

        /** @brief Most places kept; settings for one more are refused. */
        static constexpr int kMaxEntries = 2000;

        /** @brief One place's settings. The defaults are not stored. */
        struct Settings {
            Level  level = Level::Follow;
            bool   ignoreEveryone = false; ///< @everyone and @here count for nothing here.
            qint64 mutedUntilMs = 0;       ///< 0: not muted; kForever: until unmuted; else when it ends.

            bool isDefault() const { return level == Level::Follow && !ignoreEveryone && mutedUntilMs == 0; }
            bool operator==(const Settings& other) const {
                return level == other.level && ignoreEveryone == other.ignoreEveryone && mutedUntilMs == other.mutedUntilMs;
            }
        };

        /** @brief A place set apart from the defaults, as the settings list shows it. */
        struct Entry {
            Kind     kind;
            QString  id;
            Settings place;
        };

        static NotifySettings& instance();

        /**
         * @brief Opens an account's settings; closes any other first.
         * @param accountId Whose; empty or a missing key leaves it closed.
         * @param masterKey The key they are sealed under.
         */
        void open(const QString& accountId, const QByteArray& masterKey);

        /** @brief Forgets the open account's settings (they stay saved). */
        void close();

        /**
         * @brief Seals under @p newKey from now on, the old key wiped; for a rotation (LocalVault::beginRotation).
         * @param newKey The master key that replaced the one this was opened with.
         */
        void replaceKey(const QByteArray& newKey);

        bool isOpen() const { return !accountId_.isEmpty(); }

        /** @return A place's own settings; the defaults when it has none. */
        Settings place(Kind kind, const QString& id) const;

        /**
         * @brief Sets a place's own settings; the defaults remove it.
         * @return false when closed, the id is not one, or the list is full.
         */
        bool setPlace(Kind kind, const QString& id, const Settings& place);

        /** @brief Mutes a place for @p forMs milliseconds, or kForever. */
        bool mute(Kind kind, const QString& id, qint64 forMs);

        /** @brief Ends a place's mute. */
        void unmute(Kind kind, const QString& id);

        /** @return Whether a place itself is muted now. */
        bool isMuted(Kind kind, const QString& id) const;

        /** @return Whether a channel is muted now, by itself or by its category. */
        bool channelMuted(const QString& channelId, const QString& categoryId) const;

        /**
         * @return What a channel notifies of, never Follow: its own level, else its category's, else the default.
         * @param posts Whether it is an announcement channel, whose default is every post.
         */
        Level levelFor(const QString& channelId, const QString& categoryId, bool posts) const;

        /** @return Whether @everyone and @here count for nothing in a channel, by itself or by its category. */
        bool ignoresEveryone(const QString& channelId, const QString& categoryId) const;

        /** @return Every place set apart from the defaults; muted ones first, then by kind. */
        QVector<Entry> entries() const;

        /** @return The channels and categories muted now, for the inbox to leave out. */
        QStringList mutedPlaces() const;

        /** @return Milliseconds since the epoch; a test may set it. */
        qint64 nowMs() const;

        /** @brief For tests: the clock nowMs() reads, or 0 for the real one. */
        void setClockForTests(qint64 ms);

        static QString pathFor(const QString& accountId);

    signals:
        /** @brief Something changed, a mute ending on its own included. */
        void changed();

    private:
        NotifySettings();

        static QString keyOf(Kind kind, const QString& id);
        void save() const;

        /** @brief Drops mutes that ended; arms the timer for the next one. */
        void sweep();

        /** @brief Moves the old per-device announcement choices in, once. */
        void takeOldAnnouncementChoices();

        QString accountId_;
        QByteArray masterKey_;
        QHash<QString, Settings> places_;
        QTimer* expiry_ = nullptr;
        qint64 clock_ = 0;
    };

}
