/**
 * @file GifFavorites.h
 * @brief The GIFs this account has starred, kept on this device.
 * @author SashexSRB
 *
 * Nothing about them reaches the server: which GIFs someone keeps says more
 * about them than it seems to. Each is kept whole, so a favourite outlives
 * the provider it came from, or the message it was starred in. Index and
 * files are sealed under the account's master key, the same as DM history
 * (see LocalVault.h), and go with the vault if it is ever reset.
 *
 * A GIF is named by the SHA-256 of its bytes, so starring the same one twice,
 * from the picker and from a message, keeps one copy.
 */

#pragma once

#include <QByteArray>
#include <QCache>
#include <QObject>
#include <QSize>
#include <QString>
#include <QVector>

namespace synapsys::network {

    /**
     * @class GifFavorites
     * @brief Adds, lists and removes starred GIFs for the logged-in account.
     */
    class GifFavorites : public QObject {
        Q_OBJECT

    public:
        /**
         * @struct Entry
         * @brief One starred GIF, without its bytes.
         */
        struct Entry {
            QString hash;        ///< SHA-256 of the file, hex.
            QString name;        ///< File name it is sent under.
            QSize   size;        ///< In pixels.
            qint64  addedMs = 0; ///< When it was starred.
            QString source;      ///< The KLIPY id it was starred from, empty if from a message.
        };

        /** @brief Most GIFs kept; starring one more drops the oldest. */
        static constexpr int kMaxEntries = 200;

        /** @brief The largest GIF kept, and the largest the server fetches. */
        static constexpr qint64 kMaxFileBytes = 10ll * 1024 * 1024;

        /**
         * @brief Widest and tallest a favourite, or a full GIF fetched, may be.
         *
         * They play in the picker's tiles, each frame decoded at full size on
         * the UI thread first: a canvas of millions of pixels would hold it.
         */
        static constexpr int kMaxCanvas = 1024;

        /** @return The process-wide store. */
        static GifFavorites& instance();

        /**
         * @brief Opens an account's favourites.
         * @param accountId The local account.
         * @param masterKey Its master key, which the store is sealed under.
         */
        void open(const QString& accountId, const QByteArray& masterKey);

        /** @brief Forgets the key and everything held in memory, as at logout. */
        void close();

        /**
         * @brief Seals under @p newKey from now on, the old key wiped; for a rotation (LocalVault::beginRotation).
         * @param newKey The master key that replaced the one this was opened with.
         */
        void replaceKey(const QByteArray& newKey);

        /** @return Whether an account's favourites are open. */
        bool isOpen() const { return !accountId_.isEmpty(); }

        /** @return The favourites, the most recently starred first. */
        QVector<Entry> entries() const { return entries_; }

        /**
         * @brief Whether a GIF is starred.
         * @param hash Its hash, from hashOf().
         * @return true if it is.
         */
        bool contains(const QString& hash) const;

        /**
         * @brief Stars a GIF, or brings it back to the front if it already is.
         * @param file The GIF file.
         * @param name Its file name.
         * @param size Its size in pixels.
         * @param source The KLIPY id it came from, if it came from a search.
         * @return false if no account is open or the file is not a GIF.
         */
        bool add(const QByteArray& file, const QString& name, const QSize& size, const QString& source = QString());

        /**
         * @brief The favourite starred from a search result, if there is one.
         * @param source The result's KLIPY id.
         * @return Its hash, empty if it is not starred.
         */
        QString hashForSource(const QString& source) const;

        /**
         * @brief Unstars a GIF and deletes this device's copy.
         * @param hash Its hash.
         */
        void remove(const QString& hash);

        /**
         * @brief A starred GIF's file.
         * @param hash Its hash.
         * @return The file, empty if it is not starred or cannot be opened.
         */
        QByteArray file(const QString& hash);

        /**
         * @brief The name a file is starred under.
         * @param file The GIF file.
         * @return SHA-256, hex.
         */
        static QString hashOf(const QByteArray& file);

        /**
         * @brief Where an account's favourites live.
         * @param accountId The account.
         * @return The directory, which may not exist.
         */
        static QString dirFor(const QString& accountId);

    signals:
        /** @brief A GIF was starred or unstarred, or another account's were opened. */
        void changed();

    private:
        GifFavorites() { files_.setMaxCost(32 * 1024); }

        /** @brief Seals and writes the index. */
        void saveIndex();

        QString accountId_;
        QByteArray masterKey_;
        QVector<Entry> entries_;
        QCache<QString, QByteArray> files_;   ///< Recently opened files, cost in KiB.
    };

}
