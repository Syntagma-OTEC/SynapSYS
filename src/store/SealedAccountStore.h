/**
 * @file SealedAccountStore.h
 * @brief An account's store sealed under the DM master key, and the one list every such store is on.
 * @author SashexSRB
 */

#pragma once

#include <QJsonDocument>
#include <QObject>
#include <QSet>

namespace synapsys::network {

    /** @brief One per-account file the registry knows: where it lives, and whether a link to a new device carries it. */
    struct StorePolicy {
        QString (*pathFor)(const QString& accountId) = nullptr;
        bool linkExport = false;
    };

    /** @brief One sealed file per account: its key copy, opening, wiping and sealing are the base's; what it holds is the store's. */
    class SealedAccountStore : public QObject {
        Q_OBJECT

    public:
        /** @brief Opens @p accountId's file under @p masterKey, closing what was open; a file that does not open leaves it empty and read-only. */
        virtual void open(const QString& accountId, const QByteArray& masterKey);

        /** @brief Wipes its key copy and forgets what it held. */
        void close();

        /** @brief Seals under @p newKey from now on, as after a rotation. */
        void replaceKey(const QByteArray& newKey);

        bool isOpen() const { return !accountId_.isEmpty(); }

        /** @return Where its file lives and whether a link carries it. */
        const StorePolicy& policy() const { return policy_; }

    protected:
        /** @brief For the file @p policy names, exported only when it says so. */
        explicit SealedAccountStore(StorePolicy policy);

        /** @brief Takes what was saved (empty for nothing, or a file that did not open), then settles as just opened. */
        virtual void readPlain(const QJsonDocument& file) = 0;

        /** @return What it saves. */
        virtual QJsonDocument writePlain() const = 0;

        /** @brief Forgets what it holds, as on close. */
        virtual void clearState() = 0;

        /** @brief Seals writePlain() and writes it, unless read-only; a save that fails costs that save, never what is held. */
        void save() const;

        bool isReadOnly() const { return readOnly_; }
        /** @return The key it seals under, for a store that seals more files than its own. */
        const QByteArray& key() const { return masterKey_; }

        QString accountId_;

    private:
        StorePolicy policy_;
        QByteArray masterKey_;
        bool readOnly_ = false;
    };

    /** @brief Every SealedAccountStore, each added from its own file: open, close, rotation and link export reach them all. */
    namespace SealedStores {
        /** @brief Adds the store @p instance returns; returns true, for a static initializer. */
        bool add(SealedAccountStore& (*instance)());

        /** @brief Adds a per-account file kept outside the base, for link export; returns true, for a static initializer. */
        bool addFile(StorePolicy policy);

        /** @return The names of @p accountId's files a link to a new device carries (opt-in per policy). */
        QSet<QString> linkFiles(const QString& accountId);

        void openAll(const QString& accountId, const QByteArray& masterKey);
        void closeAll();
        void replaceKeyAll(const QByteArray& newKey);
    }
}
