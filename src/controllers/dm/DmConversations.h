/**
 * @file DmConversations.h
 * @brief Whether a conversation exists on this device, since protocol 54 (linked devices, 17d).
 * @author SashexSRB
 *
 * A conversation with a person used to be its one session file. Now it is a
 * set of device sessions (DmSessionStore), which come and go with the
 * person's devices, plus its agreement (DmConversationState), which stays.
 * A device that linked has the agreements but no sessions yet, and still
 * has the conversations. The sessions with one's own other devices
 * (peer = one's own user id) are no conversation.
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include "src/network/DmConversationState.h"
#include "src/network/DmSessionStore.h"

namespace synapsys::controller::dmconv {

    /**
     * @brief Whether there is a conversation with @p peerUserId here.
     *
     * The agreement first: a file's existence, where the sessions are a scan of the folder.
     */
    inline bool exists(const QString& accountId, const QString& peerUserId, const QString& ownUserId) {
        if (accountId.isEmpty() || peerUserId.isEmpty() || peerUserId == ownUserId) return false;
        return network::DmConversationState::exists(accountId, peerUserId)
            || network::DmSessionStore::existsAny(accountId, peerUserId);
    }

    /** @return Everyone there is a conversation with, each once; never oneself. */
    inline QStringList peers(const QString& accountId, const QString& ownUserId) {
        QStringList out = network::DmConversationState::peers(accountId);
        for (const QString& p : network::DmSessionStore::peers(accountId))
            if (!out.contains(p)) out << p;
        out.removeAll(ownUserId);
        out.removeAll(QString());
        return out;
    }

    /**
     * @brief The conversation's agreement.
     * @param ok Set to false when it is stored but cannot be read.
     * @return It; history kept both ways when none is stored or it cannot be read.
     */
    inline network::DmConversationState::State state(const QString& accountId, const QString& peerUserId,
                                                     const QByteArray& masterKey, bool* ok = nullptr) {
        if (ok) *ok = true;
        try {
            return network::DmConversationState::load(accountId, peerUserId, masterKey);
        } catch (const std::exception&) {
            if (ok) *ok = false;
            return network::DmConversationState::State{};
        }
    }

    /** @brief Ends a conversation here: every device session with the person and the agreement. */
    inline void forget(const QString& accountId, const QString& peerUserId) {
        network::DmSessionStore::removeAll(accountId, peerUserId);
        network::DmConversationState::remove(accountId, peerUserId);
    }
}
