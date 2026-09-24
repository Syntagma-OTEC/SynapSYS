/**
 * @file IDmKeyStore.h
 * @brief Abstraction over the account's prekey private-key material.
 * @author SashexSRB
 *
 * DmSessionController needs the prekey private keys to complete an incoming
 * handshake, but the four DM controllers may not point at each other.
 * DmIdentityController implements this instead, and the composition root wires
 * it in, the same way it does IUserPrompts.
 */

#pragma once

#include <QByteArray>

namespace synapsys::controller {

    /**
     * @class IDmKeyStore
     * @brief Read access to this account's prekey private keys.
     */
    class IDmKeyStore {
    public:
        /** @brief Virtual, because implementations are owned through this type. */
        virtual ~IDmKeyStore() = default;

        /** @brief Default-constructible by implementations. */
        IDmKeyStore() = default;

        /** @brief Not copyable: an implementation owns key material. */
        IDmKeyStore(const IDmKeyStore&) = delete;

        /** @brief Not copy-assignable, for the same reason. */
        IDmKeyStore& operator=(const IDmKeyStore&) = delete;

        /**
         * @brief The private half of one signed prekey.
         * @param spkKeyId Which signed prekey is wanted.
         * @return The key, or empty if that id is unknown.
         */
        virtual QByteArray signedPrekeyPrivateKey(qint64 spkKeyId) const = 0;

        /**
         * @brief The private half of one one-time prekey.
         * @param opkKeyId Which one-time prekey is wanted.
         * @return The key, or empty if that id is unknown or already consumed.
         */
        virtual QByteArray oneTimePrekeyPrivateKey(qint64 opkKeyId) const = 0;

        /**
         * @brief Removes a one-time prekey and persists the change.
         * @param opkKeyId The prekey a handshake has used.
         */
        virtual void consumeOneTimePrekey(qint64 opkKeyId) = 0;
    };

} // namespace synapsys::controller