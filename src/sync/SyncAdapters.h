/**
 * @file SyncAdapters.h
 * @brief The stores the sync log keeps in step between one's devices, each behind one face (17d-2).
 * @author SashexSRB
 *
 * An adapter names the item keys of one store (a prefix of SyncKeys), says
 * what the store holds now as key → value, and applies a value read from
 * the log (null deletes). Values carry only what a store reproduces exactly
 * once applied: anything a store sets on its own (when an entry was saved,
 * whether a reminder was shown) stays out, or the devices would hand the
 * same item back and forth.
 *
 * Which item was changed here is the ledger's business (SyncLedger), not
 * the adapter's: SyncLogController compares what items() says with what the
 * ledger last saw.
 *
 *   note:<userId>            member notes                 "text"
 *   fav:<channelId>          favourite channels           true (order stays per device)
 *   notify:<scope>:<id>      notification settings        {l, e, m}; scope channel|category|dm
 *   saved:<entry key>        saved messages               {dm, pl, id, ai, a, w, x, s, r}
 *   devname:<deviceId>       the account's device names   {n, p}
 *   verified:<userId>        safety words confirmed       {fp}: the pinned keys' fingerprint
 *   agree:<userId>           history agreement            {o, i, m}
 *   ident:dm                 the DM identity (17d-3)      {dh, sign}: never applied over another one held
 *   read:channel:<id>, read:dm:<peer>, pin:<conv>:<msgId>: FunctionAdapter, over state the controllers hold.
 */

#pragma once

#include <QByteArray>
#include <QJsonValue>
#include <QMap>
#include <QString>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace synapsys::network {

    /**
     * @class SyncAdapter
     * @brief One store as the sync log sees it.
     */
    class SyncAdapter {
    public:
        /** @brief The account the stores are of. */
        struct Context {
            QString accountId;
            QByteArray masterKey;
            QString ownUserId;
        };

        virtual ~SyncAdapter() = default;

        /** @return What every key of this store starts with. */
        virtual QString prefix() const = 0;

        /**
         * @return Every item the store holds now whose key starts with @p within (which starts with prefix()).
         *         Defaults and deletions are absent.
         */
        virtual QMap<QString, QJsonValue> items(const Context& ctx, const QString& within) const = 0;

        /** @brief Applies a value read from the log; null deletes. @return Whether the store took it. */
        virtual bool apply(const Context& ctx, const QString& key, const QJsonValue& value) = 0;

        /** @return Whether a scan of every store reads this one too (false: only when told it changed). */
        virtual bool scanned() const { return true; }

        /** @brief The store changed (its signal, or another account): what was read of it is read again. */
        virtual void invalidate() {}
    };

    /**
     * @class CachedSyncAdapter
     * @brief A store that takes decrypting files to read: read once, then again only when told it changed.
     */
    class CachedSyncAdapter : public SyncAdapter {
    public:
        QMap<QString, QJsonValue> items(const Context& ctx, const QString& within) const final;
        void invalidate() override { cache_.reset(); }

    protected:
        /** @return Every item of the store, read from its files. */
        virtual QMap<QString, QJsonValue> readAll(const Context& ctx) const = 0;

    private:
        mutable std::optional<QMap<QString, QJsonValue>> cache_;
        mutable QString cacheAccount_;
    };

    /** @brief member_notes: note:<userId> → the text. */
    class NotesAdapter : public SyncAdapter {
    public:
        QString prefix() const override { return QStringLiteral("note:"); }
        QMap<QString, QJsonValue> items(const Context& ctx, const QString& within) const override;
        bool apply(const Context& ctx, const QString& key, const QJsonValue& value) override;
    };

    /** @brief favourite_channels: fav:<channelId> → true. */
    class FavouritesAdapter : public SyncAdapter {
    public:
        QString prefix() const override { return QStringLiteral("fav:"); }
        QMap<QString, QJsonValue> items(const Context& ctx, const QString& within) const override;
        bool apply(const Context& ctx, const QString& key, const QJsonValue& value) override;
    };

    /** @brief notify_settings: notify:<channel|category|dm>:<id> → {l: level, e: ignore @everyone, m: muted until}. */
    class NotifyAdapter : public SyncAdapter {
    public:
        QString prefix() const override { return QStringLiteral("notify:"); }
        QMap<QString, QJsonValue> items(const Context& ctx, const QString& within) const override;
        bool apply(const Context& ctx, const QString& key, const QJsonValue& value) override;
    };

    /** @brief saved_messages: saved:<entry key> → the entry without when it was saved or reminded. */
    class SavedAdapter : public SyncAdapter {
    public:
        QString prefix() const override { return QStringLiteral("saved:"); }
        QMap<QString, QJsonValue> items(const Context& ctx, const QString& within) const override;
        bool apply(const Context& ctx, const QString& key, const QJsonValue& value) override;
    };

    /** @brief dm_device_names: devname:<deviceId> → {n: name, p: platform}. */
    class DeviceNamesAdapter : public CachedSyncAdapter {
    public:
        explicit DeviceNamesAdapter(std::function<void(const QString&, const QString&)> named = {}) : named_(std::move(named)) {}
        QString prefix() const override { return QStringLiteral("devname:"); }
        bool apply(const Context& ctx, const QString& key, const QJsonValue& value) override;

    protected:
        QMap<QString, QJsonValue> readAll(const Context& ctx) const override;

    private:
        std::function<void(const QString&, const QString&)> named_;
    };

    /**
     * @brief dm_peers' verified flag: verified:<userId> → {fp}, the fingerprint of the keys confirmed.
     *
     * Taken only where the same keys are pinned here: a sibling never pins
     * keys for this device, it only says these were confirmed.
     */
    class VerifiedAdapter : public CachedSyncAdapter {
    public:
        explicit VerifiedAdapter(std::function<void(const QString&, bool)> changed = {}) : changed_(std::move(changed)) {}
        QString prefix() const override { return QStringLiteral("verified:"); }
        bool apply(const Context& ctx, const QString& key, const QJsonValue& value) override;

        /** @return The fingerprint of a pair of identity keys. */
        static QByteArray fingerprint(const QByteArray& dhPublicKey, const QByteArray& signPublicKey);

    protected:
        QMap<QString, QJsonValue> readAll(const Context& ctx) const override;

    private:
        std::function<void(const QString&, bool)> changed_;
    };

    /**
     * @brief dm_conv: agree:<userId> → {o: keep outgoing, i: keep incoming, m: agreed mode}.
     *
     * A conversation this device does not have is not made from it, and a
     * deletion is not applied: ending a conversation stays each device's own.
     */
    class AgreementAdapter : public CachedSyncAdapter {
    public:
        explicit AgreementAdapter(std::function<void(const QString&, bool)> changed = {}) : changed_(std::move(changed)) {}
        QString prefix() const override { return QStringLiteral("agree:"); }
        bool apply(const Context& ctx, const QString& key, const QJsonValue& value) override;

    protected:
        QMap<QString, QJsonValue> readAll(const Context& ctx) const override;

    private:
        std::function<void(const QString&, bool)> changed_;
    };

    /**
     * @brief first_contact: hint:<userId> → true, the unverified banner dismissed for a conversation (17b).
     *
     * Read from FirstContactStore, which says when it changed; null shows the
     * banner again.
     */
    class HintAdapter : public SyncAdapter {
    public:
        QString prefix() const override { return QStringLiteral("hint:"); }
        QMap<QString, QJsonValue> items(const Context& ctx, const QString& within) const override;
        bool apply(const Context& ctx, const QString& key, const QJsonValue& value) override;
    };

    /**
     * @brief first_contact: pref:verifiedOnly → bool, "Only accept direct messages from verified contacts" (17b).
     */
    class PrefAdapter : public SyncAdapter {
    public:
        QString prefix() const override { return QStringLiteral("pref:"); }
        QMap<QString, QJsonValue> items(const Context& ctx, const QString& within) const override;
        bool apply(const Context& ctx, const QString& key, const QJsonValue& value) override;
    };

    /**
     * @brief dm_identity: ident:dm → {dh, sign}, the identity's private keys (17d-3).
     *
     * Every linked device writes it, so the log holds the identity a device
     * that recovers the account needs. Never applied over another identity
     * held here (logged, ignored); taken only by a device that holds none.
     * Read from its file at each scan, never cached.
     */
    class IdentityAdapter : public SyncAdapter {
    public:
        QString prefix() const override { return QStringLiteral("ident:"); }
        QMap<QString, QJsonValue> items(const Context& ctx, const QString& within) const override;
        bool apply(const Context& ctx, const QString& key, const QJsonValue& value) override;
    };

    /** @brief State a controller holds (read positions, DM unread, DM pins), through two functions. */
    class FunctionAdapter : public SyncAdapter {
    public:
        using Items = std::function<QMap<QString, QJsonValue>(const QString& within)>;
        using Apply = std::function<bool(const QString& key, const QJsonValue& value)>;

        FunctionAdapter(const QString& prefix, Items items, Apply apply, bool scanned = true)
            : prefix_(prefix), items_(std::move(items)), apply_(std::move(apply)), scanned_(scanned) {}

        QString prefix() const override { return prefix_; }
        QMap<QString, QJsonValue> items(const Context&, const QString& within) const override {
            return items_ ? items_(within) : QMap<QString, QJsonValue>();
        }
        bool apply(const Context&, const QString& key, const QJsonValue& value) override {
            return apply_ && apply_(key, value);
        }
        bool scanned() const override { return scanned_; }

    private:
        QString prefix_;
        Items items_;
        Apply apply_;
        bool scanned_ = true;
    };

    using SyncAdapters = std::vector<std::unique_ptr<SyncAdapter>>;

    /** @return The adapter whose prefix @p key starts with (the longest), or null. */
    SyncAdapter* adapterFor(const SyncAdapters& adapters, const QString& key);

}
