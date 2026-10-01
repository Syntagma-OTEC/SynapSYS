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
 * device, by calling purge(). That is a designed property, not a gap; see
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
#include <QDir>
#include <QString>
#include <QStringList>

namespace synapsys::network {

    /**
     * @class LocalVault
     * @brief Holds the master key every local DM store seals under, and the
     *        envelope they all share.
     */
    class LocalVault {
    public:
        /**
         * @struct Unlocked
         * @brief Outcome of opening an account's vault.
         */
        struct Unlocked {
            /** @brief 32-byte master key. Every store seals under this. */
            QByteArray masterKey;

            /**
             * @brief True if material that could not be opened was discarded.
             *
             * Means the password changed somewhere this device did not see, so
             * the caller must regenerate the DM identity and prekeys.
             */
            bool reset = false;

            /** @brief How many store files were discarded, vault excluded. */
            int discarded = 0;
        };

        /**
         * @brief Opens this account's vault, creating it on first use.
         *
         * Also migrates pre-vault store files and discards those that will not
         * open (see @ref Unlocked::reset).
         *
         * @param accountId The account whose vault to open.
         * @param storageSecret The account's storage secret, derived from the
         *        password under a domain of its own, which the server never
         *        sees; see storageSecretFor() in AuthUtils.h.
         * @return The master key, and whether anything had to be discarded.
         * @throws std::runtime_error only on I/O or Argon2 failure; a wrong
         *         secret sets the old material aside and starts a fresh vault
         *         rather than throwing, because the
         *         caller has no way to ask for a different one.
         */
        static Unlocked unlock(const QString& accountId, const QString& storageSecret,
                               const QString& legacySecret = QString());

        /**
         * @brief Re-wraps the master key under @p newSecret.
         *
         * The master key does not change, so nothing else on disk is touched.
         * Backup-code wraps are preserved.
         *
         * @param accountId The account whose vault to re-wrap.
         * @param oldSecret The storage secret currently on the vault.
         * @param newSecret The storage secret to wrap under instead.
         * @throws std::runtime_error if @p oldSecret does not open the vault,
         *         which leaves the file untouched.
         */
        static void rekey(const QString& accountId,
                          const QString& oldSecret,
                          const QString& newSecret,
                          const QString& legacyOldSecret = QString());

        /**
         * @brief Whether this account already has a vault on this device.
         * @param accountId The account to check.
         * @return true if a vault file exists.
         */
        static bool exists(const QString& accountId);

        /**
         * @brief What a vault records of the server it belongs to.
         *
         * The account id that names a vault is the server's to choose, so a
         * server could name an account of another server's. A vault records
         * the server it was opened for, and is opened, or set aside when it
         * will not open, only for that one.
         *
         * @param serverIdentityKey The server's pinned identity key.
         * @return 32 hex characters; empty for a key of the wrong length.
         */
        static QString serverTag(const QByteArray& serverIdentityKey);

        /**
         * @brief The server this account's vault belongs to.
         * @param accountId The account.
         * @return Its serverTag(), or empty if the vault records none or there is no vault.
         */
        static QString boundServer(const QString& accountId);

        /**
         * @brief Records the server this account's vault belongs to.
         * @param accountId The account.
         * @param tag The server's serverTag().
         * @throws std::runtime_error if there is no vault, or it cannot be written.
         */
        static void bindToServer(const QString& accountId, const QString& tag);

        // --- Backup-code wraps ---------------------------------------------------

        /**
         * @brief Derives the wrapping secret for one backup code.
         *
         * Reads a code of the current kind however it was typed, as
         * synapsys::auth::normalizedBackupCode() does, and one of the older
         * kind trimmed and upper-cased, as its wraps were made. Domain-separated
         * from every other use of the code, the verifier the server holds included.
         *
         * @param code One backup code, as the user typed it.
         * @return The secret that wraps the master key for that code.
         */
        static QString backupCodeSecret(const QString& code);

        /**
         * @brief Replaces every backup wrap with one per code in @p codes.
         *
         * Replaces rather than appends: regenerating invalidates the old codes
         * on the server, so their wraps have to go with them.
         *
         * @param accountId The account whose vault to rewrite.
         * @param masterKey The master key to wrap.
         * @param codes The full current set of backup codes.
         */
        static void setBackupCodeWraps(const QString& accountId,
                                       const QByteArray& masterKey,
                                       const QStringList& codes);

        /**
         * @brief How many unused backup-code wraps this vault holds.
         * @param accountId The account to count for.
         * @return The number of wraps, zero if there is no vault.
         */
        static int backupCodeWrapCount(const QString& accountId);

        /**
         * @brief Reopens the master key with @p code and re-wraps it under
         *        @p newStorageSecret, then discards that code's wrap.
         *
         * The master key does not change, so everything sealed under it stays
         * readable. The wrap goes because the server has spent the code.
         *
         * @param accountId The account being recovered.
         * @param code The backup code the user supplied.
         * @param newStorageSecret The storage secret to wrap under from now on.
         * @throws std::runtime_error if there is no vault, or no wrap matching
         *         @p code. The file is left untouched.
         */
        static void recoverWithBackupCode(const QString& accountId,
                                          const QString& code,
                                          const QString& newStorageSecret);

        /**
         * @brief Deletes the vault and every DM store file for this account,
         *        its DM images and GIF favourites with them.
         *
         * Called on successful seed-phrase recovery. Named and deliberate, so
         * it is never confused with a failure to unwrap.
         *
         * @param accountId The account to wipe.
         * @return How many files and folders were deleted.
         */
        static int purge(const QString& accountId);

        /**
         * @brief Renames every file and folder of an account's DM material out of the way.
         *
         * What unlock() does when the vault will not open: the material is
         * kept under a dated ".unreadable-" suffix instead of being deleted,
         * so a mistaken password, or a server naming the wrong account, does
         * not cost it for good.
         *
         * @param accountId The account.
         * @return How many files and folders were moved.
         */
        static int setAside(const QString& accountId);

        /**
         * @brief Whether a string is an account id as the server makes them.
         *
         * Exactly 32 hex digits. The server hands it out, and it becomes part
         * of file names, name filters and folders that get deleted here.
         *
         * @param accountId The id.
         * @return true if it is shaped like one.
         */
        static bool isAccountId(const QString& accountId);

        /**
         * @brief Whether a string is a user id as the server sends them: decimal digits.
         * @param userId The id.
         * @return true if it is shaped like one.
         */
        static bool isPeerId(const QString& userId);

        /**
         * @brief A file of an account's under the data directory.
         * @param prefix What the name starts with, as "dm_vault_".
         * @param accountId The account; see isAccountId().
         * @param peerUserId The peer, for files kept per conversation; null for none.
         * @return The path, or empty when either id is not shaped like one.
         */
        static QString accountFile(const QString& prefix, const QString& accountId,
                                   const QString& peerUserId = QString());

        /**
         * @brief A folder of an account's under the data directory.
         * @param sub The folder it is in, as "gifs".
         * @param accountId The account; see isAccountId().
         * @return The path, or empty when the id is not shaped like one.
         */
        static QString accountFolder(const QString& sub, const QString& accountId);

        /**
         * @brief Whether a folder is inside the data directory, resolved.
         * @param dir The folder, which must exist.
         * @return false for anything outside it, or for the directory itself.
         */
        static bool insideDataDir(const QDir& dir);

        // --- The envelope every store shares ------------------------------------

        /**
         * @brief Seals a payload under a key.
         * @param key The key to seal under, normally the master key.
         * @param plaintext The bytes to seal.
         * @return An object carrying `nonce` and `cipher`, to be merged into
         *         whatever else the store keeps in the clear.
         */
        static QJsonObject seal(const QByteArray& key, const QByteArray& plaintext);

        /**
         * @brief Opens an envelope produced by @ref seal.
         * @param key The key it was sealed under.
         * @param envelope The object carrying `nonce` and `cipher`.
         * @return The recovered plaintext.
         * @throws std::runtime_error if @p key is wrong or the envelope is corrupt.
         */
        static QByteArray open(const QByteArray& key, const QJsonObject& envelope);

        // --- Paths and shared file handling -------------------------------------

        /**
         * @brief Directory the stores live in.
         * @return Absolute path, created if it did not exist.
         */
        static QString dataDir();

        /**
         * @brief Writes @p obj through a temporary file and renames it into place.
         *
         * Every store goes through this: a half-written seal is a lost
         * conversation.
         *
         * @param path Where the file should end up.
         * @param obj What to write.
         */
        static void writeJsonAtomically(const QString& path, const QJsonObject& obj);

        /**
         * @brief Reads and parses a JSON file.
         * @param path The file to read.
         * @return The object, or an empty one if the file is absent or unparseable.
         */
        static QJsonObject readJson(const QString& path);

    private:
        /**
         * @brief Where this account's vault file lives.
         * @param accountId The account to build a path for.
         * @return Absolute path to the vault.
         */
        static QString vaultPathFor(const QString& accountId);

        /**
         * @brief Argon2id. Used for wraps, and for reading pre-vault files.
         * @param secret The secret to stretch.
         * @param salt The salt stored alongside the wrap.
         * @return The wrapping key.
         */
        static QByteArray deriveWrappingKey(const QString& secret, const QByteArray& salt);

        /**
         * @brief Builds a fresh wrap around the master key.
         * @param masterKey The key to wrap.
         * @param secret The secret that will open it.
         * @param type Which kind of wrap this is, password or backup.
         * @return The wrap, ready to append to the vault.
         */
        static QJsonObject makeWrap(const QByteArray& masterKey,
                                    const QString& secret,
                                    const char* type);

        /**
         * @brief Tries every wrap of one type against a secret.
         * @param vault The vault to search.
         * @param type Which kind of wrap to try, password or backup.
         * @param secret The secret to try them with.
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
         * Does not write; the caller does, so the change lands in one rename.
         *
         * @param vault The vault to edit in place.
         * @param masterKey The key to wrap again.
         * @param newSecret The secret the new wrap opens under.
         */
        static void replacePasswordWrap(QJsonObject& vault,
                                        const QByteArray& masterKey,
                                        const QString& newSecret);

        /**
         * @brief Every store file belonging to one account, vault excluded.
         * @param accountId The account to list for.
         * @return Absolute paths.
         */
        static QStringList storeFilesFor(const QString& accountId);

        /**
         * @brief Re-seals pre-vault files under @p masterKey, setting aside the
         *        ones none of @p secrets opens.
         *
         * Every secret is tried on every file before the file is given up on:
         * one sealed under the legacy secret is not lost to having been tried
         * with the current one first. A file nothing opens is renamed out of
         * the way under a dated ".unreadable-" suffix, as setAside() does, not
         * deleted.
         *
         * @param accountId The account whose files to migrate.
         * @param secrets The secrets the old files may be sealed under, in the order to try them.
         * @param masterKey The key to re-seal them under.
         * @return How many were set aside.
         */
        static int migrateLegacyFiles(const QString& accountId,
                                      const QStringList& secrets,
                                      const QByteArray& masterKey);

        /**
         * @brief Whether an envelope predates the vault.
         * @param obj The envelope to inspect.
         * @return true if it carries a `salt`, which only pre-vault files do.
         */
        static bool isLegacyEnvelope(const QJsonObject& obj);
    };

}
