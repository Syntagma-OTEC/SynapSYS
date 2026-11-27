/**
 * @file CredentialStore.h
 * @brief Keeps a remembered login in the operating system's credential store.
 * @author SashexSRB
 */

#pragma once

#include <QByteArray>
#include <QString>

namespace synapsys::utils {

    /** @brief One secret in, one secret out, under a key of the caller's choosing. */
    class CredentialStore {
    public:
        /** @brief Whether a real credential store backs this, rather than a file. @return true on a platform backend. */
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

        /** @brief Saves a secret under @p key, replacing any previous one. @p secret: The bytes to keep. */
        static bool store(const QString& key, const QByteArray& secret, const QString& label);

        /** @brief Reads the secret saved under @p key. @p out: Receives the bytes. */
        static bool load(const QString& key, QByteArray& out);

        /** @brief Forgets the secret saved under @p key. @return false if the store refused. A missing secret is not a failure. */
        static bool remove(const QString& key);
    };

}
