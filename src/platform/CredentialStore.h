/**
 * @file CredentialStore.h
 * @brief Keeps a remembered login in the operating system's credential store.
 * @author SashexSRB
 *
 * On Linux this is the Secret Service (GNOME Keyring, KWallet's compatibility
 * layer) over D-Bus; on Windows it is DPAPI, which ties the blob to the user
 * account. Where neither exists (a Linux build without QtDBus, a macOS build)
 * nothing is kept at all: a remembered login in the plain settings file would
 * be a resume token and the key to the DM vault, for anyone who can read the
 * file.
 * store() refuses, load() finds nothing, and hasBackend() lets the login page
 * say so before anyone asks.
 */

#pragma once

#include <QByteArray>
#include <QString>

namespace synapsys::utils {

    /**
     * @class CredentialStore
     * @brief One secret in, one secret out, under a key of the caller's choosing.
     */
    class CredentialStore {
    public:
        /**
         * @brief Whether a real credential store backs this, rather than a file.
         * @return true on a platform backend.
         */
        static bool available();

        /**
         * @brief Whether this build has a credential store to talk to at all.
         *
         * Known when the client is built, unlike available(), which also asks
         * whether the store is running.
         *
         * @return false where remembering a login is never possible.
         */
        static bool hasBackend();

        /**
         * @brief Saves a secret under @p key, replacing any previous one.
         * @param key A stable name for the secret.
         * @param secret The bytes to keep.
         * @param label What the user sees in their keyring tool.
         * @return false if nothing was saved.
         */
        static bool store(const QString& key, const QByteArray& secret, const QString& label);

        /**
         * @brief Reads the secret saved under @p key.
         * @param key The name it was saved under.
         * @param out Receives the bytes.
         * @return false if there is no such secret or the store refused.
         */
        static bool load(const QString& key, QByteArray& out);

        /**
         * @brief Forgets the secret saved under @p key.
         * @param key The name it was saved under.
         * @return false if the store refused. A missing secret is not a failure.
         */
        static bool remove(const QString& key);
    };

}
