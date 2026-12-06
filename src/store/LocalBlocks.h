/**
 * @file LocalBlocks.h
 * @brief The blocks only this device holds: an address nobody was found at never leaves the device, so its block is kept here.
 * @author SashexSRB
 */

#pragma once

#include "SealedAccountStore.h"

#include <QHash>

namespace synapsys::network {

    /** @brief Blocks of unanswered addresses (peer::isUnanswered()), sealed per account; opened, they join BlockedUsers' list. */
    class LocalBlocks : public SealedAccountStore {
        Q_OBJECT

    public:
        /** @return The one store. */
        static LocalBlocks& instance();

        /** @return The file the device-only blocks of @p accountId live in. */
        static QString pathFor(const QString& accountId);

        /** @return The blocks, by address, with when each was set. */
        const QHash<QString, qint64>& blocks() const { return blocks_; }

        /** @brief Keeps (@p blocked) or drops the block of @p peerKey set at @p atMs, and saves. */
        void set(const QString& peerKey, bool blocked, qint64 atMs);

    private:
        LocalBlocks();

        void readPlain(const QJsonDocument& file) override;
        QJsonDocument writePlain() const override;
        void clearState() override;

        QHash<QString, qint64> blocks_;
    };
}
