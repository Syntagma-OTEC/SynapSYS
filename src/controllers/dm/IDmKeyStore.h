/**
* @file IDmKeyStore.h
 * @brief Abstraction over the account's prekey private-key material.
 * @author SashexSRB
 *
 * DmSessionController needs the signed/one-time prekey private keys to
 * complete an incoming handshake, but it must not hold a DmIdentityController*
 * (the four DM controllers don't point at each other). DmIdentityController
 * implements this interface instead, and AppController (the composition root)
 * wires it in as IDmKeyStore* — same pattern as IUserPrompts.
 */

#pragma once

#include <QByteArray>

namespace synapsys::controller {

    class IDmKeyStore {
    public:
        virtual ~IDmKeyStore() = default;

        IDmKeyStore() = default;
        IDmKeyStore(const IDmKeyStore&) = delete;
        IDmKeyStore& operator=(const IDmKeyStore&) = delete;

        /** @brief Private key for the signed prekey matching @p spkKeyId, or empty if unknown. */
        virtual QByteArray signedPrekeyPrivateKey(qint64 spkKeyId) const = 0;

        /** @brief Private key for the one-time prekey @p opkKeyId, or empty if unknown/consumed. */
        virtual QByteArray oneTimePrekeyPrivateKey(qint64 opkKeyId) const = 0;

        /** @brief Removes @p opkKeyId from the bundle and persists the change. */
        virtual void consumeOneTimePrekey(qint64 opkKeyId) = 0;
    };

} // namespace synapsys::controller