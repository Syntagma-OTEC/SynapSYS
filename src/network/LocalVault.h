/**
 * @file LocalVault.h
 * @brief The master key every local DM store is sealed under, and the sealed
 *        envelope they all share.
 * @author SashexSRB
 *
 * Before this class, each store stretched the account's storage secret into
 * its own key with Argon2id and a per-file salt. That made the password the
 * root of every seal, so changing it - whether from Edit Profile or through
 * recovery - orphaned every DM identity, session key and message already on
 * disk, with nothing to re-seal them.
 *
 * Now a single random master key seals everything, and the password only
 * wraps the master key. Changing the password rewrites one small file.
 *
 * The vault file holds a list of wraps, not one, and that is what makes the
 * two recovery paths behave differently on purpose:
 *
 *   - PASSWORD wrap - the everyday one.
 *   - BACKUP wraps  - one per unused backup code. Recovering with a backup
 *                     code reopens the master key, so the account keeps its
 *                     DM identity, session keys and history.
 *
 * Seed-phrase recovery has no wrap, deliberately. It is the nuclear option:
 * it restores access to the account and destroys the DM material on the
 * device, by calling purge(). That is a designed property, not a gap - see
 * SECURITY.md. Backup codes are the path that preserves data, and they are
 * regenerable while logged in; the seed phrase is the one that always works
 * and always costs you the history.
 *
 * @warning The master key is the root secret for all local DM data. It lives
 *          in ClientSession for the duration of a session and is zeroed on
 *          logout; do not copy it anywhere longer-lived.
 */

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace synapsys::network {

    class LocalVault {
    public:
        /**
         * @brief Outcome of opening an account's vault.
         */
        struct Unlocked {
            /** @brief 32-byte master key. Every store seals under this. */
            QByteArray masterKey;

            /**
             * @brief True if material that could not be opened was discarded.
             *
             * Happens when the password changed somewhere this device did not
             * see - the files are sealed under a secret that no longer exists,
             * so they are unreadable by anyone, including their owner. The
             * caller should regenerate the DM identity and prekeys.
             */
            bool reset = false;

            /**
             * @brief How many store files were discarded, for the log line.
             *
             * Store files only - the vault itself is not counted, because this
             * number stands for conversations lost.
             */
            int discarded = 0;
        };

        /**
         * @brief Opens this account's vault, creating it on first use.
         *
         * Also migrates any store files still in the pre-vault format, and
         * discards the ones that will not open (see @ref Unlocked::reset).
         *
         * @param storageSecret The account's storage secret - SHA-256 of the
         *        password, which is also what the server holds. Derived in
         *        exactly one place, AuthController::storageSecretFor().
         * @throws std::runtime_error only on I/O or Argon2 failure; a wrong
         *         secret resets the vault rather than throwing, because the
         *         caller has no way to ask for a different one.
         */
        static Unlocked unlock(const QString& accountId, const QString& storageSecret);

        /**
         * @brief Re-wraps the master key under @p newSecret.
         *
         * The master key itself does not change, so nothing else on disk has
         * to be touched. Wraps that are not password wraps are preserved.
         *
         * @throws std::runtime_error if @p oldSecret does not open the vault,
         *         which leaves the file untouched.
         */
        static void rekey(const QString& accountId,
                          const QString& oldSecret,
                          const QString& newSecret);

        /** @brief True if this account already has a vault on this device. */
        static bool exists(const QString& accountId);

        // --- Backup-code wraps ---------------------------------------------------

        /**
         * @brief Derives the wrapping secret for one backup code.
         *
         * Normalises the code the same way RecoveryDialog does before sending it
         * (trimmed and upper-cased), so a code typed in lower case produces the
         * same secret as the one the server issued. Domain-separated, so this
         * value is not interchangeable with anything else derived from the code.
         */
        static QString backupCodeSecret(const QString& code);

        /**
         * @brief Replaces every backup wrap with one per code in @p codes.
         *
         * Called at registration, and again whenever codes are regenerated -
         * both are moments when the client briefly holds the plaintext codes.
         * Replacing rather than appending is what keeps the wraps in step with
         * the server: regenerating invalidates the old codes, so their wraps
         * must go with them.
         */
        static void setBackupCodeWraps(const QString& accountId,
                                       const QByteArray& masterKey,
                                       const QStringList& codes);

        /** @brief How many unused backup-code wraps this vault holds. */
        static int backupCodeWrapCount(const QString& accountId);

        /**
         * @brief Reopens the master key with @p code and re-wraps it under
         *        @p newStorageSecret, then discards that code's wrap.
         *
         * The master key does not change, so everything sealed under it stays
         * readable - which is the entire point of the backup-code path. The
         * wrap is removed because the server has just consumed the code, and a
         * spent code must not keep opening the vault.
         *
         * @throws std::runtime_error if there is no vault, or no wrap matching
         *         @p code. The file is left untouched.
         */
        static void recoverWithBackupCode(const QString& accountId,
                                          const QString& code,
                                          const QString& newStorageSecret);

        /**
         * @brief Deletes the vault and every DM store file for this account.
         *
         * The nuclear option, called on successful seed-phrase recovery. It is
         * a named, deliberate operation rather than a side effect of failing to
         * unwrap, because the difference matters when reading this later: the
         * data is destroyed because that is what the user asked for.
         *
         * @return How many files were deleted.
         */
        static int purge(const QString& accountId);

        // --- The envelope every store shares ------------------------------------

        /**
         * @brief Seals @p plaintext under @p key.
         * @return An object carrying `nonce` and `cipher`, to be merged into
         *         whatever else the store keeps in the clear.
         */
        static QJsonObject seal(const QByteArray& key, const QByteArray& plaintext);

        /**
         * @brief Opens an envelope produced by @ref seal.
         * @throws std::runtime_error if @p key is wrong or the envelope is corrupt.
         */
        static QByteArray open(const QByteArray& key, const QJsonObject& envelope);

        // --- Paths and shared file handling -------------------------------------

        /** @brief Directory the stores live in. */
        static QString dataDir();

        /**
         * @brief Writes @p obj through a temporary file and renames it into place.
         *
         * Every store goes through this. A half-written seal is a lost
         * conversation, and rename is the only cheap way to avoid one.
         */
        static void writeJsonAtomically(const QString& path, const QJsonObject& obj);

        /** @brief Reads and parses a JSON file. Returns an empty object if absent. */
        static QJsonObject readJson(const QString& path);

    private:
        static QString vaultPathFor(const QString& accountId);

        /** @brief Argon2id. Used for wraps, and for reading pre-vault files. */
        static QByteArray deriveWrappingKey(const QString& secret, const QByteArray& salt);

        /** @brief Builds a fresh wrap of @p type around @p masterKey. */
        static QJsonObject makeWrap(const QByteArray& masterKey,
                                    const QString& secret,
                                    const char* type);

        /**
         * @brief Tries every wrap of @p type in @p vault against @p secret.
         * @param indexOut Optional: receives the index of the wrap that opened,
         *        so the caller can remove it.
         * @return The master key, or an empty QByteArray if none opened.
         */
        static QByteArray openWrapOfType(const QJsonObject& vault,
                                         const char* type,
                                         const QString& secret,
                                         int* indexOut = nullptr);

        /**
         * @brief Swaps @p vault's password wrap for a fresh one under
         *        @p newSecret, leaving every other wrap in place.
         *
         * Does not write - the caller does, so the whole change lands in one
         * atomic rename.
         */
        static void replacePasswordWrap(QJsonObject& vault,
                                        const QByteArray& masterKey,
                                        const QString& newSecret);

        /**
         * @brief Every store file belonging to @p accountId, vault excluded.
         */
        static QStringList storeFilesFor(const QString& accountId);

        /**
         * @brief Re-seals pre-vault files under @p masterKey, discarding the
         *        ones @p storageSecret does not open.
         * @return How many were discarded.
         */
        static int migrateLegacyFiles(const QString& accountId,
                                      const QString& storageSecret,
                                      const QByteArray& masterKey);

        /** @brief True if @p obj carries a `salt`, i.e. predates the vault. */
        static bool isLegacyEnvelope(const QJsonObject& obj);
    };

}
