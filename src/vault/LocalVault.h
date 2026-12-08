/**
 * @file LocalVault.h
 * @brief The vault: the master key every local store is sealed under, the wraps that open it, and its rotation.
 *
 * One random master key seals everything; the password only wraps it. The wraps: the password's; at most one device
 * wrap while the login is remembered, opened by a random key in the system's credential store, so nothing derived
 * from the password is kept (forgetting the login removes it, a password change leaves it); and backup-code wraps of
 * older vaults, dropped when the vault opens (the codes open the account's code key on the server now, CodeWraps.h).
 * Every password change, and an asked-for rotation, makes a new master key; the old ones stay in the vault, sealed
 * under it, until VaultRotation has sealed every file again. Each envelope names its key ("kid"), so nothing waits for
 * that; once no file names an old key it leaves the vault, and a copy of the vault taken before, with the old
 * password, then opens only what was in that copy. Seed-phrase recovery has no wrap on purpose, a designed property
 * (SECURITY.md): it restores the account and costs this device's DM history (purge()).
 *
 * @warning The master key is the root secret for all local DM data. It lives in ClientSession for the duration of a
 *          session and is zeroed on logout; do not copy it anywhere longer-lived.
 */

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QList>

namespace synapsys::network {

    /** @brief The vault file: the wraps that open the master key, its rotation, and the account files it owns. */
    class LocalVault {
    public:
        /** @brief Outcome of opening an account's vault. */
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

        /** @brief A new master key, and the wrap that opens it. */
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

        // --- The device wrap -----------------------------------------------------

        /** @brief Size of a device key, in bytes. */
        static constexpr int kDeviceKeyBytes = 32;

        /** @brief A new random device key. @return kDeviceKeyBytes random bytes. */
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

        // --- Backup-code wraps -------------------------------

        /**
         * @brief Removes the backup-code wraps an older vault holds.
         *
         * The codes open the account's code key on the server now
         * (CodeWraps.h); a wrap of the master key under a code would only be
         * one more way into this device's files.
         *
         * @param accountId The account.
         * @return How many went.
         */
        static int dropBackupCodeWraps(const QString& accountId);

    private:
        /** @brief dropBackupCodeWraps() on the vault file at @p path, the vault files' lock already held. */
        static int dropBackupCodeWrapsLocked(const QString& path);

    public:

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
         * @brief The old keys of a vault's rotation or pending entry, opened under @p key.
         * @param entry The "rotation" or "pending" object.
         * @param key The key the entry is to.
         * @return The keys, newest first; empty if the entry is not to @p key.
         */
        static QList<QByteArray> openOldKeys(const QJsonObject& entry, const QByteArray& key);

        /** @brief A rotation entry: to @p newKey, holding @p oldKeys sealed under it. */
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
