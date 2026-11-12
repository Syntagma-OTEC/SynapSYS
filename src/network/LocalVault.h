/**
 * @file LocalVault.h
 * @brief The master key every local DM store is sealed under, and the sealed
 *        envelope they all share.
 * @author SashexSRB
 *
 * A single random master key seals everything, and the password only wraps
 * the master key.
 *
 * The vault file holds a list of wraps, not one, and that is what makes the
 * two recovery paths behave differently on purpose:
 *
 *   - PASSWORD wrap - the everyday one.
 *   - BACKUP wraps  - one per unused backup code. Recovering with a backup
 *                     code reopens the master key, so the account keeps its
 *                     DM identity, session keys and history.
 *   - DEVICE wrap   - at most one, while the login is remembered on this
 *                     device: a random key kept in the system's credential
 *                     store opens it, so nothing derived from the password
 *                     is kept anywhere. Forgetting the login removes it, and
 *                     a password change leaves it as it is.
 *
 * The master key is replaced at every password change, at a backup-code
 * recovery and when asked for (Phase 17c): a new one is made, the old one is
 * kept in the vault sealed under the new one, and every file is sealed again
 * under the new key in the background (VaultRotation). Each envelope names
 * the key it is sealed under ("kid"), so nothing waits for that: a file opens
 * under whichever key it names. When no file names an old key any more, the
 * old keys leave the vault. A copy of the vault taken before, with the old
 * password or code, then opens only what was in that copy.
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
#include <QList>

#include <optional>

class QRecursiveMutex;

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

            /**
             * @brief The unreadable material was erased rather than set aside, as eraseUnreadable asked.
             *
             * Nothing is said about it: the account was erased by its
             * Apoptosis Code, and nothing of it was worth keeping.
             */
            bool erased = false;

            /** @brief How many store files were discarded, vault excluded. */
            int discarded = 0;

            /**
             * @brief The keys a rotation still in progress replaced, newest first.
             *
             * Files not yet sealed again open under them; see holdKeys() and
             * VaultRotation. Empty when no rotation is in progress.
             */
            QList<QByteArray> oldKeys;
        };

        /**
         * @struct Rotation
         * @brief A new master key, and the wrap that opens it.
         */
        struct Rotation {
            /** @brief The new master key. */
            QByteArray newKey;

            /** @brief The new password wrap's id, for settleRotation(). */
            QString wrapId;
        };

        /**
         * @brief Opens this account's vault, creating it on first use.
         *
         * A vault that will not open is set aside, and a new one made (see
         * @ref Unlocked::reset); or erased instead, when @p eraseUnreadable.
         *
         * @param accountId The account whose vault to open.
         * @param storageSecret The account's storage secret, derived from the
         *        password under a domain of its own, which the server never
         *        sees; see storageSecretFor() in AuthUtils.h.
         * @param serverTag The server's serverTag(), recorded in a vault made now.
         * @param eraseUnreadable The account was erased by its Apoptosis Code: what does not open was
         *        made under the other of its two sign-ins, and goes rather than being set aside.
         * @return The master key, and whether anything had to be discarded.
         * @throws std::runtime_error only on I/O or Argon2 failure; a wrong
         *         secret sets the old material aside and starts a fresh vault
         *         rather than throwing, because the
         *         caller has no way to ask for a different one.
         */
        static Unlocked unlock(const QString& accountId, const QString& storageSecret,
                               const QString& serverTag, bool eraseUnreadable = false);

        /**
         * @brief Opens the master key with a password, and changes nothing.
         *
         * For the app lock: unlike unlock(), a secret that does not open the
         * vault sets nothing aside and starts nothing, it only fails. Slow
         * (Argon2id); call it off the UI thread.
         *
         * @param accountId The account whose vault to open.
         * @param storageSecret The storage secret of the password typed.
         * @return The master key, or empty if there is no vault or the password does not open it.
         */
        static QByteArray openWithPassword(const QString& accountId, const QString& storageSecret);

        // --- Rotating the master key ---------------------------------------------

        /**
         * @brief Makes a new master key, wrapped under @p newSecret.
         *
         * The current key and the old keys a rotation in progress still holds
         * are kept in the vault, sealed under the new one.
         *
         * Pending (@p settled false), for a password change before its answer:
         * the new wrap goes in next to the old one, both open the vault, and
         * settleRotation() says which stays; if the answer never comes, the
         * next login with a password keeps the one it opens. Settled, when
         * nothing waits: the new key is the vault's at once, the password wraps
         * before it go, and so do the backup-code and device wraps, which hold
         * the old key.
         *
         * Slow (Argon2id); call it off the UI thread.
         *
         * @param accountId The account whose vault to rewrite.
         * @param currentKey The master key the session holds.
         * @param newSecret The storage secret that opens the new key.
         * @param settled false while the password change waits for its answer.
         * @return The new key and its wrap's id.
         * @throws std::runtime_error if there is no vault, or @p currentKey is not its key.
         */
        static Rotation beginRotation(const QString& accountId, const QByteArray& currentKey,
                                      const QString& newSecret, bool settled);

        /**
         * @brief Settles a pending rotation: the new key stays, or goes.
         *
         * Kept: the other password wraps go, and the backup-code and device
         * wraps that hold another key; the old keys stay, sealed under the
         * new one, until finishRotation(). Dropped: the new wrap and the
         * pending entry go, and nothing else changes.
         *
         * @param accountId The account whose vault to rewrite.
         * @param wrapId What beginRotation() returned.
         * @param keep true to keep the new key.
         * @return true if a pending rotation with that wrap was settled.
         */
        static bool settleRotation(const QString& accountId, const QString& wrapId, bool keep);

        /**
         * @brief The old keys a settled rotation still holds, newest first.
         * @param accountId The account.
         * @param currentKey The vault's current key, which they are sealed under.
         * @return The keys, empty when no rotation is in progress.
         */
        static QList<QByteArray> oldKeysFor(const QString& accountId, const QByteArray& currentKey);

        /**
         * @brief Ends a rotation: the old keys leave the vault.
         *
         * Called once no file names one of them any more. Does nothing when
         * the rotation the vault records is not to @p currentKey.
         *
         * @param accountId The account whose vault to rewrite.
         * @param currentKey The key every file is now sealed under.
         * @return true if the vault no longer holds a rotation.
         */
        static bool finishRotation(const QString& accountId, const QByteArray& currentKey);

        /**
         * @brief Whether this account's vault records a rotation or a pending one.
         * @param accountId The account.
         */
        static bool rotationInProgress(const QString& accountId);

        /**
         * @brief Whether a password change is still waiting for its answer in this vault.
         *
         * Nothing settled is made meanwhile (beginRotation): only a sign-in
         * with a password, or the answer, says which password the server holds.
         *
         * @param accountId The account.
         */
        static bool hasPendingChange(const QString& accountId);

        /**
         * @brief Whether a rotation dropped the backup-code wraps and no new ones were wrapped since.
         *
         * The codes still recover the account, but not this device's history,
         * until new ones are made.
         *
         * @param accountId The account.
         */
        static bool backupCodesStale(const QString& accountId);

        /**
         * @brief Adds a password wrap of the current key under @p newSecret, keeping the one there.
         *
         * For a password change whose rotation could not be made: the key
         * stays, and both passwords open it until settlePasswordWrap(), or the
         * next login with a password, which keeps the wrap it opens. Slow
         * (Argon2id); call it off the UI thread.
         *
         * @param accountId The account whose vault to rewrite.
         * @param masterKey The vault's current key, as the session holds it.
         * @param newSecret The new password's storage secret.
         * @return The new wrap's id.
         * @throws std::runtime_error if there is no vault, or @p masterKey is not its current key.
         */
        static QString addPasswordWrap(const QString& accountId, const QByteArray& masterKey,
                                       const QString& newSecret);

        /**
         * @brief Keeps only one of two password wraps of the same key.
         * @param accountId The account whose vault to rewrite.
         * @param wrapId What addPasswordWrap() returned.
         * @param keep true to keep that wrap and drop the others, false to drop it.
         */
        static void settlePasswordWrap(const QString& accountId, const QString& wrapId, bool keep);

        // --- Key ids and the keys in memory ---------------------------------------

        /**
         * @brief A key's id, as an envelope sealed under it names it.
         *
         * A hash under a domain of its own: it says which key, and nothing of it.
         *
         * @param key A master key.
         * @return 16 hex characters; empty for a key of the wrong size.
         */
        static QString keyId(const QByteArray& key);

        /**
         * @brief Keeps a session's keys at hand, so a file opens under whichever key it names.
         *
         * Sealing under one of @p oldKeys seals under @p currentKey instead,
         * for as long as the process runs: a copy of an old key a worker still
         * holds never writes under it.
         *
         * @param currentKey The session's master key.
         * @param oldKeys The keys it replaced and files may still be sealed under.
         */
        static void holdKeys(const QByteArray& currentKey, const QList<QByteArray>& oldKeys);

        /**
         * @brief Wipes the old keys held for @p currentKey; sealing under them still goes to it.
         * @param currentKey The key that replaced them.
         */
        static void releaseOldKeys(const QByteArray& currentKey);

        /** @brief Wipes every key held; for the end of a session. */
        static void forgetKeys();

        /**
         * @brief Wipes these keys if held, and what they redirect to; for an opening whose result was dropped.
         * @param keys The keys.
         */
        static void dropKeys(const QList<QByteArray>& keys);

        /**
         * @brief Whether @p newKey is @p key, or the key that replaced it through the rotations held.
         * @param key A master key, perhaps an old copy.
         * @param newKey The session's master key.
         */
        static bool isSucceededBy(const QByteArray& key, const QByteArray& newKey);

        /**
         * @brief Removes a file under its fileLock(), so a reseal never writes it back.
         * @param path The file.
         * @return Whether it was removed.
         */
        static bool removeFile(const QString& path);

        /**
         * @brief The key to seal under in place of @p key: the key that replaced it, or itself.
         * @param key A master key.
         */
        static QByteArray sealingKey(const QByteArray& key);

        // --- The device wrap -----------------------------------------------------

        /** @brief Size of a device key, in bytes. */
        static constexpr int kDeviceKeyBytes = 32;

        /**
         * @brief A new random device key.
         * @return kDeviceKeyBytes random bytes.
         */
        static QByteArray newDeviceKey();

        /**
         * @brief Opens the master key with the remembered login's device key.
         *
         * Unlike unlock(), never sets anything aside and never starts a vault:
         * without the password there would be no password wrap to open it
         * again at the next login.
         *
         * @param accountId The account whose vault to open.
         * @param deviceKey The key setDeviceWrap() was given.
         * @return The master key, or empty if there is no vault or no device
         *         wrap that this key opens.
         */
        static QByteArray unlockWithDeviceKey(const QString& accountId, const QByteArray& deviceKey);

        /**
         * @brief Wraps the master key under @p deviceKey, replacing any device wrap.
         *
         * A key a rotation replaced is wrapped as the key that replaced it.
         * @param accountId The account whose vault to rewrite.
         * @param masterKey The master key to wrap.
         * @param deviceKey A key from newDeviceKey().
         * @throws std::runtime_error if there is no vault; std::invalid_argument
         *         for a key of the wrong size.
         */
        static void setDeviceWrap(const QString& accountId, const QByteArray& masterKey,
                                  const QByteArray& deviceKey);

        /**
         * @brief Removes the device wrap, if there is one.
         * @param accountId The account whose vault to rewrite.
         */
        static void removeDeviceWrap(const QString& accountId);

        /**
         * @brief Whether this account's vault holds a device wrap.
         * @param accountId The account.
         * @return true if it does.
         */
        static bool hasDeviceWrap(const QString& accountId);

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
         * the server it was made for, and is opened, or set aside when it
         * will not open, only for that one.
         *
         * @param serverIdentityKey The server's pinned identity key.
         * @return 32 hex characters; empty for a key of the wrong length.
         */
        static QString serverTag(const QByteArray& serverIdentityKey);

        /**
         * @brief The server this account's vault belongs to.
         * @param accountId The account.
         * @return Its serverTag(), or empty if there is no vault or it records none.
         */
        static QString boundServer(const QString& accountId);

        // --- Backup-code wraps ---------------------------------------------------

        /**
         * @brief Derives the wrapping secret for one backup code.
         *
         * Reads a code however it was typed, as
         * synapsys::auth::normalizedBackupCode() does. Domain-separated from
         * every other use of the code, the verifier the server holds included.
         *
         * @param code One backup code, as the user typed it.
         * @return The secret that wraps the master key for that code; empty
         *         for something that is not a code.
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
         * @brief Reopens the master key with @p code and replaces it, under
         *        @p newStorageSecret.
         *
         * A rotation, settled at once: the key the code opened is kept as an
         * old key, so everything sealed under it stays readable until it is
         * sealed again. Every backup-code wrap goes, the spent code's because
         * the server has spent it, the others' because they hold the old
         * key; so does the device wrap.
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
         * Called on successful seed-phrase recovery and when the account is
         * deleted from this device. Named and deliberate, so it is never
         * confused with a failure to unwrap. What setAside() kept for the
         * account goes as well.
         *
         * @param accountId The account to wipe.
         * @return How many files and folders were deleted.
         */
        static int purge(const QString& accountId);

        /**
         * @brief Erases everything this device keeps for an account, as if it had never been here.
         *
         * What purge() removes, and every other file named after the account:
         * saved messages, member notes, read state, notification settings,
         * favourite channels, whatever a later store adds under the same
         * naming. What an account's Apoptosis Code calls for; files the user
         * saved elsewhere are theirs and stay.
         *
         * @param accountId The account.
         * @return How many files and folders were deleted.
         */
        static int eraseAccount(const QString& accountId);

        /**
         * @brief Erases what eraseAccount() erases, but for the vault and this device's own file.
         *
         * For a device another of the account's devices removed: what it
         * held for the account goes, and it can be linked again at once,
         * under the same master key and as the same device.
         *
         * @param accountId The account.
         * @return How many files and folders were deleted.
         */
        static int eraseKeepingVault(const QString& accountId);

        /**
         * @brief Moves what eraseKeepingVault() would erase into a quarantine folder, deleting nothing.
         *
         * For a removal this device cannot confirm (a list it cannot verify,
         * or none at all): the files go to quarantine/<account>-<time>/ in
         * the data directory, still sealed under the master key the vault
         * keeps, where somebody can put them back.
         *
         * @param accountId The account.
         * @return How many files and folders were moved.
         */
        static int quarantine(const QString& accountId);

        /**
         * @brief Whether anything eraseAccount() removes is still there for the account.
         *
         * For telling an erase that ran to its end from one cut short, so the
         * second is tried again at the next sign-in.
         */
        static bool holdsAnythingFor(const QString& accountId);

    private:
        /** @brief purge(), with the vault files' lock already held. */
        static int purgeLocked(const QString& accountId);

        /** @brief eraseAccount(), with the vault files' lock already held. */
        static int eraseLocked(const QString& accountId);

    public:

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
         * @brief Whether a string is a device id: exactly 32 lower-case hex digits.
         *
         * Made by each device for itself (DeviceIdentity), and part of file
         * names (dm_session_<account>_<peer>_<device>.json).
         *
         * @param deviceId The id.
         * @return true if it is shaped like one.
         */
        static bool isDeviceId(const QString& deviceId);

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
         * @brief A file of an account's kept per device of a peer, as "dm_session_<account>_<peer>_<device>.json".
         * @param prefix What the name starts with.
         * @param accountId The account; see isAccountId().
         * @param peerUserId The peer; see isPeerId().
         * @param deviceId The peer's device; see isDeviceId().
         * @return The path, or empty when any id is not shaped like one.
         */
        static QString deviceFile(const QString& prefix, const QString& accountId,
                                  const QString& peerUserId, const QString& deviceId);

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
         *
         * The envelope names the key ("kid"). A key a rotation replaced seals
         * under the key that replaced it; see holdKeys().
         *
         * @param key The key to seal under, normally the master key.
         * @param plaintext The bytes to seal.
         * @return An object carrying `nonce` and `cipher`, to be merged into
         *         whatever else the store keeps in the clear.
         */
        static QJsonObject seal(const QByteArray& key, const QByteArray& plaintext);

        /**
         * @brief Opens an envelope produced by @ref seal.
         *
         * Under the key the envelope names when that one is held (holdKeys());
         * one from before key ids under @p key, or else any key held.
         *
         * @param key The key it was sealed under.
         * @param envelope The object carrying `nonce` and `cipher`.
         * @return The recovered plaintext.
         * @throws std::runtime_error if @p key is wrong or the envelope is corrupt.
         */
        static QByteArray open(const QByteArray& key, const QJsonObject& envelope);

        /**
         * @brief A store file with every envelope in it opened, for handing to another device.
         *
         * Each object carrying `nonce` and `cipher` is replaced by
         * {"$plain": base64 of its plaintext}; everything else is copied as
         * it is. sealedCopy() undoes it under another key. The result holds
         * the store's secrets in the clear: wipe it when done.
         *
         * @param path The file.
         * @param key The key its envelopes are sealed under (or one the key ring holds).
         * @return The opened copy, or nothing when the file is absent, unparseable,
         *         or holds an envelope that does not open.
         */
        static std::optional<QJsonObject> openedCopy(const QString& path, const QByteArray& key);

        /**
         * @brief The reverse of openedCopy(): every {"$plain": ...} sealed under @p key.
         * @param opened An opened copy.
         * @param key The key to seal under.
         * @return The file to write, or nothing when a "$plain" is not base64.
         */
        static std::optional<QJsonObject> sealedCopy(const QJsonObject& opened, const QByteArray& key);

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
         * conversation. Holds fileLock() for @p path while it writes.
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

        /**
         * @brief The lock a file is written under.
         *
         * One of a fixed set, picked by the path. Recursive, so a caller that
         * reads, changes and writes a file holds it across all three.
         *
         * @param path The file.
         */
        static QRecursiveMutex& fileLock(const QString& path);

        /**
         * @brief Every file sealed under an account's master key, oldest written first.
         *
         * The stores, the GIF favourites and the notes keyring; not the vault,
         * and not the DM attachments, which have keys of their own.
         *
         * @param accountId The account.
         * @return Absolute paths.
         */
        static QStringList sealedFilesFor(const QString& accountId);

        /**
         * @brief What resealFile() did to one file.
         */
        struct Resealed {
            int resealed = 0;   ///< Envelopes sealed again under the current key.
            int unreadable = 0; ///< Envelopes naming an old key that did not open under it.
        };

        /**
         * @brief Seals again, under @p currentKey, every envelope in a file that one of @p oldKeys opens.
         *
         * Read, sealed and written under fileLock(), so a store's write is
         * never lost to it. The file is left as it is when nothing changed.
         *
         * @param path The file.
         * @param currentKey The key to seal under.
         * @param oldKeys The keys to open with.
         * @return What was done.
         * @throws std::runtime_error when the file cannot be written.
         */
        static Resealed resealFile(const QString& path, const QByteArray& currentKey, const QList<QByteArray>& oldKeys);

    private:
        /**
         * @brief Where this account's vault file lives.
         * @param accountId The account to build a path for.
         * @return Absolute path to the vault.
         */
        static QString vaultPathFor(const QString& accountId);

        /**
         * @brief Argon2id, for the wraps.
         * @param secret The secret to stretch.
         * @param salt The salt stored alongside the wrap.
         * @param opsLimit Argon2id's operations limit, as stored with the wrap.
         * @param memLimit Argon2id's memory limit in bytes, likewise.
         * @return The wrapping key.
         */
        static QByteArray deriveWrappingKey(const QString& secret, const QByteArray& salt,
                                            unsigned long long opsLimit, size_t memLimit);

        /**
         * @brief The key a device wrap is sealed under.
         * @param deviceKey The remembered login's device key.
         * @return A key of its own domain.
         */
        static QByteArray deviceWrappingKey(const QByteArray& deviceKey);

        /**
         * @brief The Argon2id setting a wrap was made under.
         *
         * A wrap that stores none is from before the setting was stored, and
         * was made under the interactive one.
         *
         * @param wrap The wrap.
         * @param opsLimit Receives the operations limit.
         * @param memLimit Receives the memory limit.
         * @return false for a setting outside what this version would ever use.
         */
        static bool wrapCost(const QJsonObject& wrap, unsigned long long& opsLimit, size_t& memLimit);

        /**
         * @brief open() under exactly @p key, whatever the envelope names.
         * @param key The key to open with.
         * @param envelope The object carrying `nonce` and `cipher`.
         * @throws std::runtime_error if @p key does not open it.
         */
        static QByteArray openRaw(const QByteArray& key, const QJsonObject& envelope);

        /**
         * @brief seal() without a key id: for wraps, whose key is derived.
         * @param key The key to seal under.
         * @param plaintext The bytes to seal.
         */
        static QJsonObject sealRaw(const QByteArray& key, const QByteArray& plaintext);

        /**
         * @brief The old keys of a vault's rotation or pending entry, opened under @p key.
         * @param entry The "rotation" or "pending" object.
         * @param key The key the entry is to.
         * @return The keys, newest first; empty if the entry is not to @p key.
         */
        static QList<QByteArray> openOldKeys(const QJsonObject& entry, const QByteArray& key);

        /**
         * @brief A rotation entry: to @p newKey, holding @p oldKeys sealed under it.
         */
        static QJsonObject makeRotationEntry(const QByteArray& newKey, const QList<QByteArray>& oldKeys);

        /**
         * @brief Whether a key id is the vault's current key.
         *
         * The rotation's when there is one; else the key a password wrap
         * holds, or any, for a vault from before key ids.
         *
         * @param vault The vault.
         * @param kid The key id.
         */
        static bool isCurrentKey(const QJsonObject& vault, const QString& kid);

        /**
         * @brief Removes the wraps that hold another key than the one named.
         *
         * Notes in the vault when backup-code wraps went ("codesStale").
         * @param vault The vault to edit in place.
         * @param kid The key id the wraps kept must hold.
         * @param types Which kinds of wrap to look at.
         */
        static void dropWrapsNotHolding(QJsonObject& vault, const QString& kid, const QStringList& types);

        /**
         * @brief Builds a fresh wrap around the master key.
         * @param masterKey The key to wrap.
         * @param secret The secret that will open it.
         * @param type Which kind of wrap this is, password or backup.
         * @param opsLimit Argon2id's operations limit, stored with the wrap.
         * @param memLimit Argon2id's memory limit, likewise.
         * @return The wrap, ready to append to the vault.
         */
        static QJsonObject makeWrap(const QByteArray& masterKey,
                                    const QString& secret,
                                    const char* type,
                                    unsigned long long opsLimit,
                                    size_t memLimit);

        /**
         * @brief Tries every wrap of one type against a secret.
         * @param vault The vault to search.
         * @param type Which kind of wrap to try, password or backup.
         * @param secret The secret to try them with.
         * @param indexOut Optional: receives the index of the wrap that opened,
         *        so the caller can remove it.
         * @param outdatedOut Optional: set for a password wrap made under a
         *        lighter setting than today's, which the caller re-wraps.
         * @return The master key, or an empty QByteArray if none opened.
         */
        static QByteArray openWrapOfType(const QJsonObject& vault,
                                         const char* type,
                                         const QString& secret,
                                         int* indexOut = nullptr,
                                         bool* outdatedOut = nullptr);

        /**
         * @brief Swaps @p vault's password wrap for a fresh one of the same
         *        key under @p newSecret, leaving every other wrap in place.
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
         * @param setAsideCopies true for what setAside() renamed instead,
         *        the vault included.
         * @return Absolute paths.
         */
        static QStringList storeFilesFor(const QString& accountId, bool setAsideCopies = false);
    };

}
