/**
 * @file SealedAccountStore.h
 * @brief An account's store sealed under the DM master key, and the one list every such store is on.
 * @author SashexSRB
 */

#pragma once

#include <QJsonDocument>
#include <QObject>

namespace synapsys::network {

    /** @brief One sealed file per account: its key copy, opening, wiping and sealing are the base's; what it holds is the store's. */
    class SealedAccountStore : public QObject {
        Q_OBJECT

    public:
        /** @brief Opens @p accountId's file under @p masterKey, closing what was open; a file that does not open leaves it empty. */
        virtual void open(const QString& accountId, const QByteArray& masterKey);

        /** @brief Wipes its key copy and forgets what it held. */
        void close();

        /** @brief Seals under @p newKey from now on, as after a rotation. */
        void replaceKey(const QByteArray& newKey);

        bool isOpen() const { return !accountId_.isEmpty(); }

    protected:
        /** @brief For the file @p pathFor names for an account. */
        explicit SealedAccountStore(QString (*pathFor)(const QString& accountId));

        /** @brief Takes what was saved (empty for nothing, or a file that did not open), then settles as just opened. */
        virtual void readPlain(const QJsonDocument& file) = 0;

        /** @return What it saves. */
        virtual QJsonDocument writePlain() const = 0;

        /** @brief Forgets what it holds, as on close. */
        virtual void clearState() = 0;

        /** @brief Seals writePlain() and writes it; a save that fails costs that save, never what is held. */
        void save() const;

        /** @return The key it seals under, for a store that seals more files than its own. */
        const QByteArray& key() const { return masterKey_; }

        QString accountId_;

    private:
        QString (*pathFor_)(const QString& accountId);
        QByteArray masterKey_;
    };

    /** @brief Every SealedAccountStore, each added from its own file: open, close and rotation reach them all. */
    namespace SealedStores {
        /** @brief Adds the store @p instance returns; returns true, for a static initializer. */
        bool add(SealedAccountStore& (*instance)());

        void openAll(const QString& accountId, const QByteArray& masterKey);
        void closeAll();
        void replaceKeyAll(const QByteArray& newKey);
    }
}
