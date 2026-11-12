/**
 * @file LinkTransfer.h
 * @brief What a linked device hands a new one: the account's stores, sealed end to end (17d).
 * @author SashexSRB
 *
 * Once the link exchange (CPace.h) has given both devices the same key (ISK)
 * and the confirmation tags matched, the old device streams the account's
 * material to the new one over LINK_MSG payloads, which the server relays
 * without reading:
 *
 *   key      = BLAKE2b-256(key = ISK, "SynapSYS/link/stream/v1")
 *   stream   = crypto_secretstream_xchacha20poly1305 under that key; its
 *              24-byte header opens the first payload
 *   payload  = one stream message (TAG_MESSAGE, the last one TAG_FINAL),
 *              at most kMaxPayloadBytes on the wire
 *   message  = records: type (1 byte), length (4 bytes, big-endian), bytes
 *     'H'  {v: 1, accountId, userId, serverTag, deviceId,   first, once
 *           platform, total}
 *     'I'  {kind, name, size}                               an item begins
 *     'D'  the item's bytes (compact JSON), in slices, until size is reached
 *     'F'  {items, bytes}                                   last, in the TAG_FINAL message
 *
 * Items: "identity" (dm_identity_), "accountKeys" (dm_account_keys_),
 * "store" (every other exported account store), "gif" (the GIF favourites
 * folder), then one "devices" {names: {deviceId: name}, platforms:
 * {deviceId: platform}}, then, when the old device has one, "gate": who
 * wrote to the sync log (SyncGate::seedJson(), checked with parseSeed()),
 * so the new device takes the rows of devices removed before it came
 * (17d-3). Identity and account keys are required: the writer
 * fails without them and the reader refuses the end record unless both
 * came. Store items are
 * opened copies (LocalVault::openedCopy): every envelope opened, so the
 * receiver seals them under its own master key (writeStore()).
 *
 * Never exported: dm_prekeys_, dm_session_, dm_vault_, dm_device_ (each
 * device has its own); names outside the allow-list (kindOf()) are neither
 * sent nor accepted. A new kind of account store must be added there.
 *
 * The reader refuses anything out of order, a name off the allow-list or
 * for another account, an item over kMaxItemBytes, a transfer over
 * kMaxTotalBytes, a payload that does not open (tampered, or another key),
 * and data after the end. A transfer is complete only once 'F' arrived in
 * the TAG_FINAL message: a link that ends before is a truncated transfer.
 *
 * The header names the new device (its id and platform, as it said them in
 * its authenticated handshake message, deviceTag()), so the new device can
 * tell the old one is putting it, and not another, on the list. The new
 * device says it took everything with an authenticated "done" (doneTag());
 * only then does the old device publish the list.
 */

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QtGlobal>

#include <sodium.h>

#include <functional>
#include <optional>

namespace synapsys::network {

    /**
     * @class LinkTransfer
     * @brief Framing, allow-list and file helpers of the link transfer; see Writer and Reader.
     */
    class LinkTransfer {
    public:
        /** @brief Largest payload on the wire, in bytes. */
        static constexpr int kMaxPayloadBytes = 160 * 1024;

        /** @brief Largest item (its compact JSON), in bytes. */
        static constexpr qint64 kMaxItemBytes = 64LL * 1024 * 1024;

        /** @brief Largest transfer (all items), in bytes. */
        static constexpr qint64 kMaxTotalBytes = 4LL * 1024 * 1024 * 1024;

        /** @brief Version in the header record. */
        static constexpr int kVersion = 1;

        /** @brief Most entries in the "devices" item. */
        static constexpr int kMaxDeviceNames = 5;

        /** @brief What an item is. */
        enum class Kind { Identity, AccountKeys, Store, Gif, Devices, Gate };

        /**
         * @struct Header
         * @brief Whose material it is; the reader refuses a transfer for anyone else.
         */
        struct Header {
            QString accountId;  ///< 32 upper-case hex digits.
            QString userId;     ///< Decimal.
            QString serverTag;  ///< LocalVault::serverTag() of the server.
            QString deviceId;   ///< The new device the old one puts on the list (32 lower-case hex).
            QString platform;   ///< That device's platform, as it said it.
        };

        /**
         * @struct Entry
         * @brief One file to send.
         */
        struct Entry {
            Kind kind = Kind::Store;
            QString name;          ///< Path relative to LocalVault::dataDir(), as kindOf() accepts it.
            qint64 sizeHint = 0;   ///< On-disk size, for progress only.
        };

        /**
         * @struct Item
         * @brief One item as the reader hands it on.
         */
        struct Item {
            Kind kind = Kind::Store;
            QString name;      ///< As sent; "devices" for the device names.
            QJsonObject json;  ///< The opened copy; {names: {id: name}, platforms: {id: platform}} for Devices; the seed for Gate.
        };

        /** @brief Told how far a transfer has come: bytes done of an estimated total. */
        using Progress = std::function<void(qint64 done, qint64 total)>;

        /** @return The wire name of @p kind: "identity", "accountKeys", "store", "gif", "devices", "gate". */
        static QString kindName(Kind kind);

        /** @return The kind of a wire name, or nothing for an unknown one. */
        static std::optional<Kind> kindFromName(const QString& name);

        /**
         * @brief The allow-list: what an exported file of @p accountId is, by its name.
         * @param name Path relative to the data directory.
         * @param accountId The account (32 upper-case hex).
         * @return Identity, AccountKeys, Store or Gif; nothing for a name not exported.
         */
        static std::optional<Kind> kindOf(const QString& name, const QString& accountId);

        /**
         * @brief Every exported file of an account, in sending order (identity, keys, stores, GIFs).
         * @return The entries, with on-disk sizes as hints.
         */
        static QList<Entry> exportableFiles(const QString& accountId);

        /**
         * @brief Reads an exported file as an opened copy, for Writer's store reader.
         * @return It, or nothing when the name is not exported, the file is gone or does not open.
         */
        static std::optional<QJsonObject> readStore(const QString& accountId, const QString& name,
                                                    const QByteArray& masterKey);

        /**
         * @brief Writes a received item as the file it was, sealed under this device's key.
         * @param accountId The account (the header's).
         * @param name The item's name; checked against the allow-list again.
         * @param opened The item's JSON.
         * @param masterKey This device's master key for the account.
         * @return false when the name is not a file kind, a "$plain" is malformed, or the write failed.
         */
        static bool writeStore(const QString& accountId, const QString& name, const QJsonObject& opened,
                               const QByteArray& masterKey);

        /**
         * @brief The stream key: BLAKE2b-256 keyed by @p isk over "SynapSYS/link/stream/v1".
         * @return 32 bytes, empty when @p isk is not 32 bytes.
         */
        static QByteArray streamKey(const QByteArray& isk);

        /**
         * @brief The key of the link's handshake tags: BLAKE2b-256 keyed by @p isk over "SynapSYS/link/mac/v1".
         *
         * Derived before the ISK is wiped, so the "done" at the end can still be checked.
         *
         * @return 32 bytes, empty when @p isk is not 32 bytes.
         */
        static QByteArray macKey(const QByteArray& isk);

        /**
         * @brief The new device's tag over who it is: "SynapSYS/link/device/v1" and framed(sid, deviceId, platform).
         * @param macKey macKey() of the link.
         * @return 32 bytes, empty when @p macKey is not 32 bytes.
         */
        static QByteArray deviceTag(const QByteArray& macKey, const QString& sid, const QString& deviceId,
                                    const QString& platform);

        /**
         * @brief The new device's tag saying it took the whole transfer: "SynapSYS/link/done/v1" and framed(sid, deviceId).
         * @param macKey macKey() of the link.
         * @return 32 bytes, empty when @p macKey is not 32 bytes.
         */
        static QByteArray doneTag(const QByteArray& macKey, const QString& sid, const QString& deviceId);

        /**
         * @class Writer
         * @brief The old device's side: produces the payloads, one at a time.
         *
         * Reads one file at a time through the store reader, so at most one
         * item is in memory. Not thread-safe; may run on a worker.
         */
        class Writer {
        public:
            /** @brief Returns the opened copy of a file, or nothing to skip it (gone meanwhile). */
            using StoreReader = std::function<std::optional<QJsonObject>(const QString& name)>;

            /**
             * @param isk The key the link exchange gave (32 bytes).
             * @param header Whose material it is.
             * @param entries What to send, as exportableFiles() lists it.
             * @param reader Reads each entry (normally LinkTransfer::readStore()).
             * @param deviceNames The names of the account's devices, by id, sent last.
             * @param progress Told after each payload.
             */
            Writer(const QByteArray& isk, const Header& header, const QList<Entry>& entries,
                   StoreReader reader, const QMap<QString, QString>& deviceNames, Progress progress = {});

            /**
             * @brief The platforms of the account's devices, by id, sent with their names.
             *
             * Call before the first next(). Only "linux", "windows", "macos" and "other" go.
             */
            void setDevicePlatforms(const QMap<QString, QString>& platforms) { devicePlatforms_ = platforms; }

            /** @brief Who wrote to the sync log (SyncGate::seedJson()), sent after the names. Call before the first next(). */
            void setGate(const QJsonObject& gate) { gate_ = gate; }
            ~Writer();

            Writer(const Writer&) = delete;
            Writer& operator=(const Writer&) = delete;

            /**
             * @brief The next payload to send.
             * @return At most kMaxPayloadBytes; empty once finished() or failed().
             */
            QByteArray next();

            /** @return Whether the last payload (TAG_FINAL) was produced. */
            bool finished() const { return finished_; }

            /** @return Whether it stopped on an error; see error(). */
            bool failed() const { return !error_.isEmpty(); }

            /** @return What went wrong, empty while all is well. */
            QString error() const { return error_; }

            qint64 bytesDone() const { return done_; }   ///< Item bytes sent so far.
            qint64 bytesTotal() const { return total_; } ///< Estimated item bytes in all.

        private:
            bool loadNextItem();
            void fail(const QString& why);

            crypto_secretstream_xchacha20poly1305_state state_{};
            QByteArray streamHeader_;
            bool started_ = false;
            bool finished_ = false;
            QString error_;

            Header header_;
            QList<Entry> entries_;
            int nextEntry_ = 0;
            StoreReader reader_;
            QMap<QString, QString> deviceNames_;
            QMap<QString, QString> devicePlatforms_;
            bool devicesQueued_ = false;
            QJsonObject gate_;
            bool gateQueued_ = false;
            bool identitySent_ = false;     ///< An identity item was read and queued.
            bool accountKeysSent_ = false;  ///< An account keys item was read and queued.
            Progress progress_;

            QByteArray itemBytes_;   ///< The item being sent, wiped when done.
            QByteArray itemRecord_;  ///< Its 'I' record, until it is in a message.
            qint64 itemOffset_ = 0;
            bool itemOpen_ = false;

            qint64 items_ = 0;
            qint64 done_ = 0;
            qint64 total_ = 0;
        };

        /**
         * @class Reader
         * @brief The new device's side: consumes payloads and hands each item to a sink.
         */
        class Reader {
        public:
            /** @brief Takes one item (writes it); false aborts the transfer. */
            using Sink = std::function<bool(const Item& item)>;

            /** @brief Where a transfer stands. */
            enum class Status { InProgress, Finished, Failed };

            /**
             * @param isk The key the link exchange gave (32 bytes).
             * @param expected Whose material this device expects; a header for anyone else fails.
             * @param sink Takes each item as it completes.
             * @param progress Told after each payload.
             */
            Reader(const QByteArray& isk, const Header& expected, Sink sink, Progress progress = {});
            ~Reader();

            Reader(const Reader&) = delete;
            Reader& operator=(const Reader&) = delete;

            /**
             * @brief Consumes the next payload, in order.
             * @return The status after it; Failed is final, and so is Finished
             *         (a payload after the end fails the transfer).
             */
            Status consume(const QByteArray& payload);

            Status status() const { return status_; }
            QString error() const { return error_; }      ///< What went wrong, for logs; empty while all is well.
            qint64 bytesDone() const { return done_; }    ///< Item bytes received so far.
            qint64 bytesTotal() const { return total_; }  ///< The sender's estimate, at least bytesDone().

            /** @return The device names received (also handed to the sink as the Devices item). */
            QMap<QString, QString> deviceNames() const { return deviceNames_; }

            /** @return The device platforms received with the names. */
            QMap<QString, QString> devicePlatforms() const { return devicePlatforms_; }

        private:
            bool record(char type, const QByteArray& bytes, bool lastInFinal);
            bool completeItem();
            Status fail(const QString& why);
            bool refuse(const QString& why);  ///< fail(), for the record steps.

            crypto_secretstream_xchacha20poly1305_state state_{};
            QByteArray key_;
            bool started_ = false;
            bool headerSeen_ = false;
            Status status_ = Status::InProgress;
            QString error_;

            Header expected_;
            Sink sink_;
            Progress progress_;

            bool itemOpen_ = false;
            Kind itemKind_ = Kind::Store;
            QString itemName_;
            qint64 itemSize_ = 0;
            QByteArray itemBytes_;
            QSet<QString> seenNames_;

            qint64 items_ = 0;
            qint64 announced_ = 0;
            qint64 done_ = 0;
            qint64 total_ = 0;
            QMap<QString, QString> deviceNames_;
            QMap<QString, QString> devicePlatforms_;
            bool identityIn_ = false;     ///< The identity item arrived.
            bool accountKeysIn_ = false;  ///< The account keys item arrived.
        };
    };

}
