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

        /**
         * @brief Records that a request under one signed prekey has been answered.
         *
         * A request that used no one-time prekey can be sent again, word for
         * word, for as long as the signed prekey lives, and would derive the
         * same key and read the same first messages. One answered already is
         * therefore refused.
         *
         * @param spkKeyId The signed prekey the request used.
         * @param ephemeralPublicKey The initiator's ephemeral key, which names the request.
         * @return false if this request was answered before; nothing changes then.
         */
        virtual bool claimHandshake(qint64 spkKeyId, const QByteArray& ephemeralPublicKey) = 0;

        /**
         * @brief Publishes every prekey this device holds in place of what the server has.
         *
         * After a request made with a key this device no longer holds: the
         * server still hands such keys out, and the next request would fail the same way.
         */
        virtual void republishPrekeys() = 0;
    };

} // namespace synapsys::controller