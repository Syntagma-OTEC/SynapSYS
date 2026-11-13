#include "SyncAdapters.h"

#include "DeviceIdentity.h"
#include "DeviceNames.h"
#include "DmConversationState.h"
#include "DmIdentityService.h"
#include "DmPeerIdentityStore.h"
#include "LocalVault.h"
#include "PeerRef.h"
#include "FavouriteChannels.h"
#include "FirstContactStore.h"
#include "MemberNotes.h"
#include "NotifySettings.h"
#include "SavedMessages.h"
#include "SyncCrypto.h"
#include "SyncEntry.h"

#include <QDebug>
#include <QJsonObject>
#include <QScopeGuard>

namespace synapsys::network {

namespace {
    /** @return The key's part after @p prefix, or empty when it is not a valid key of that store. */
    QString partOf(const QString& key, const QString& prefix) {
        if (!key.startsWith(prefix) || !SyncKeys::isValid(key)) return {};
        return key.mid(prefix.size());
    }

    /** @brief Whether @p s names a DM peer: decimal digits, or someone on a linked server (PeerRef.h, 17g-2). */
    bool isPeer(const QString& s) {
        if (peer::isRemote(s)) return true;
        if (s.isEmpty() || s.size() > 20) return false;
        for (QChar c : s)
            if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
        return true;
    }

    /** @brief Puts @p key in @p out when it is valid and starts with @p within. */
    void put(QMap<QString, QJsonValue>& out, const QString& within, const QString& key, const QJsonValue& value) {
        if (!key.isEmpty() && key.startsWith(within)) out.insert(key, value);
    }

    const char* scopeName(NotifySettings::Kind kind) {
        switch (kind) {
            case NotifySettings::Kind::Channel:  return "channel";
            case NotifySettings::Kind::Category: return "category";
            case NotifySettings::Kind::Dm:       return "dm";
        }
        return "channel";
    }
}

SyncAdapter* adapterFor(const SyncAdapters& adapters, const QString& key) {
    SyncAdapter* best = nullptr;
    for (const auto& a : adapters)
        if (key.startsWith(a->prefix()) && (!best || a->prefix().size() > best->prefix().size())) best = a.get();
    return best;
}

// --- Stores read from files -----------------------------------------------------------

QMap<QString, QJsonValue> CachedSyncAdapter::items(const Context& ctx, const QString& within) const {
    if (!cache_ || cacheAccount_ != ctx.accountId) {
        cache_ = readAll(ctx);
        cacheAccount_ = ctx.accountId;
    }
    if (within == prefix()) return *cache_;

    QMap<QString, QJsonValue> out;
    for (auto it = cache_->lowerBound(within); it != cache_->constEnd() && it.key().startsWith(within); ++it)
        out.insert(it.key(), it.value());
    return out;
}

// --- Member notes ------------------------------------------------------------------

QMap<QString, QJsonValue> NotesAdapter::items(const Context&, const QString& within) const {
    QMap<QString, QJsonValue> out;
    const MemberNotes& notes = MemberNotes::instance();
    if (!notes.isOpen()) return out;
    for (auto it = notes.notes().constBegin(); it != notes.notes().constEnd(); ++it)
        put(out, within, SyncKeys::note(it.key()), it.value());
    return out;
}

bool NotesAdapter::apply(const Context&, const QString& key, const QJsonValue& value) {
    const QString user = partOf(key, prefix());
    if (user.isEmpty() || !(value.isString() || value.isNull())) return false;
    return MemberNotes::instance().setNote(user, value.toString());
}

// --- Favourite channels --------------------------------------------------------------

QMap<QString, QJsonValue> FavouritesAdapter::items(const Context&, const QString& within) const {
    QMap<QString, QJsonValue> out;
    const FavouriteChannels& favs = FavouriteChannels::instance();
    if (!favs.isOpen()) return out;
    for (const QString& id : favs.ids()) put(out, within, SyncKeys::fav(id), true);
    return out;
}

bool FavouritesAdapter::apply(const Context&, const QString& key, const QJsonValue& value) {
    const QString id = partOf(key, prefix());
    FavouriteChannels& favs = FavouriteChannels::instance();
    if (id.isEmpty() || !favs.isOpen()) return false;

    if (value.isNull()) {
        favs.remove(id);
        return true;
    }
    return value.toBool() && (favs.contains(id) || favs.add(id));
}

// --- Notification settings -------------------------------------------------------------

QMap<QString, QJsonValue> NotifyAdapter::items(const Context&, const QString& within) const {
    QMap<QString, QJsonValue> out;
    const NotifySettings& settings = NotifySettings::instance();
    if (!settings.isOpen()) return out;
    for (const NotifySettings::Entry& e : settings.entries()) {
        QJsonObject v{ { "l", static_cast<int>(e.place.level) } };
        if (e.place.ignoreEveryone) v["e"] = true;
        if (e.place.mutedUntilMs != 0) v["m"] = static_cast<double>(e.place.mutedUntilMs);
        put(out, within, SyncKeys::notify(QLatin1String(scopeName(e.kind)), e.id), v);
    }
    return out;
}

bool NotifyAdapter::apply(const Context&, const QString& key, const QJsonValue& value) {
    const QString rest = partOf(key, prefix());
    const qsizetype colon = rest.indexOf(QLatin1Char(':'));
    NotifySettings& settings = NotifySettings::instance();
    if (colon <= 0 || !settings.isOpen()) return false;

    const QString scope = rest.left(colon);
    const QString id = rest.mid(colon + 1);
    NotifySettings::Kind kind;
    if (scope == QLatin1String("channel")) kind = NotifySettings::Kind::Channel;
    else if (scope == QLatin1String("category")) kind = NotifySettings::Kind::Category;
    else if (scope == QLatin1String("dm")) kind = NotifySettings::Kind::Dm;
    else return false;

    NotifySettings::Place place;
    if (value.isObject()) {
        const QJsonObject v = value.toObject();
        const int level = v.value("l").toInt(-1);
        if (level < 0 || level > static_cast<int>(NotifySettings::Level::Nothing)) return false;
        place.level = static_cast<NotifySettings::Level>(level);
        place.ignoreEveryone = v.value("e").toBool(false);
        const double muted = v.value("m").toDouble(0);
        if (muted != static_cast<double>(NotifySettings::kForever) && muted < 0) return false;
        place.mutedUntilMs = static_cast<qint64>(muted);
    } else if (!value.isNull()) {
        return false;
    }
    return settings.setPlace(kind, id, place);
}

// --- Saved messages ---------------------------------------------------------------------

QMap<QString, QJsonValue> SavedAdapter::items(const Context&, const QString& within) const {
    QMap<QString, QJsonValue> out;
    const SavedMessages& saved = SavedMessages::instance();
    if (!saved.isOpen()) return out;
    for (const SavedMessages::Entry& e : saved.entries()) {
        QJsonObject v{ { "dm", e.dm }, { "pl", e.placeId }, { "id", e.messageId }, { "ai", e.authorId },
                       { "a", e.author }, { "w", e.where }, { "x", e.text }, { "s", static_cast<double>(e.sentMs) } };
        if (e.remindMs != 0) v["r"] = static_cast<double>(e.remindMs);
        put(out, within, SyncKeys::saved(e.key()), v);
    }
    return out;
}

bool SavedAdapter::apply(const Context&, const QString& key, const QJsonValue& value) {
    const QString entryKey = partOf(key, prefix());
    SavedMessages& saved = SavedMessages::instance();
    if (entryKey.isEmpty() || !saved.isOpen()) return false;

    if (value.isNull()) {
        saved.remove(entryKey);
        return true;
    }
    if (!value.isObject()) return false;

    const QJsonObject v = value.toObject();
    SavedMessages::Entry e;
    e.dm = v.value("dm").toBool();
    e.placeId = v.value("pl").toString();
    e.messageId = v.value("id").toString();
    e.authorId = v.value("ai").toString();
    e.author = v.value("a").toString();
    e.where = v.value("w").toString();
    e.text = v.value("x").toString();
    e.sentMs = static_cast<qint64>(v.value("s").toDouble());
    const qint64 remind = static_cast<qint64>(v.value("r").toDouble());
    if (e.key() != entryKey) return false;

    // Held already: only the reminder can differ; anything else is the same message saved.
    if (saved.find(entryKey)) {
        if (saved.find(entryKey)->remindMs != remind) saved.setReminder(entryKey, remind);
        return true;
    }
    if (!saved.add(e)) return false;
    if (remind != 0) saved.setReminder(entryKey, remind);
    return true;
}

// --- First contact (17b) -----------------------------------------------------------------

QMap<QString, QJsonValue> HintAdapter::items(const Context& ctx, const QString& within) const {
    QMap<QString, QJsonValue> out;
    const FirstContactStore& store = FirstContactStore::instance();
    if (!store.isOpen()) return out;
    for (const QString& peer : store.dismissedHints())
        if (peer != ctx.ownUserId) put(out, within, SyncKeys::hint(peer), true);
    return out;
}

bool HintAdapter::apply(const Context& ctx, const QString& key, const QJsonValue& value) {
    const QString peer = partOf(key, prefix());
    FirstContactStore& store = FirstContactStore::instance();
    if (!isPeer(peer) || peer == ctx.ownUserId || !store.isOpen()) return false;

    // true dismisses; null shows it again; nothing else is a value of this item.
    if (!value.isNull() && !(value.isBool() && value.toBool())) return false;
    store.setHintDismissed(peer, !value.isNull());
    return true;
}

QMap<QString, QJsonValue> PrefAdapter::items(const Context&, const QString& within) const {
    QMap<QString, QJsonValue> out;
    const FirstContactStore& store = FirstContactStore::instance();
    if (!store.isOpen()) return out;

    // Only once it was turned on: a device that never touched it says nothing over another's choice.
    if (store.verifiedOnly()) put(out, within, SyncKeys::pref(QStringLiteral("verifiedOnly")), true);
    return out;
}

bool PrefAdapter::apply(const Context&, const QString& key, const QJsonValue& value) {
    FirstContactStore& store = FirstContactStore::instance();
    if (partOf(key, prefix()) != QLatin1String("verifiedOnly") || !store.isOpen()) return false;
    if (!value.isNull() && !value.isBool()) return false;

    store.setVerifiedOnly(value.isBool() && value.toBool());
    return true;
}

// --- The DM identity (17d-3) -------------------------------------------------------------

QMap<QString, QJsonValue> IdentityAdapter::items(const Context& ctx, const QString& within) const {
    QMap<QString, QJsonValue> out;
    if (!DmIdentityService::exists(ctx.accountId)) return out;

    try {
        DmIdentityService::Identity identity = DmIdentityService::load(ctx.accountId, ctx.masterKey);
        put(out, within, SyncKeys::ident(), DmIdentityService::toJson(identity));
        DmIdentityService::wipe(identity);
    } catch (const std::exception& e) {
        qWarning() << "Sync: the DM identity does not open:" << e.what();
    }
    return out;
}

bool IdentityAdapter::apply(const Context& ctx, const QString& key, const QJsonValue& value) {
    if (key != SyncKeys::ident() || !value.isObject()) return false;
    std::optional<DmIdentityService::Identity> incoming = DmIdentityService::fromJson(value);
    if (!incoming) return false;
    const auto wipeIncoming = qScopeGuard([&incoming] { DmIdentityService::wipe(*incoming); });

    // Held already: the same one is nothing new; another is never taken over it.
    if (DmIdentityService::exists(ctx.accountId)) {
        try {
            DmIdentityService::Identity held = DmIdentityService::load(ctx.accountId, ctx.masterKey);
            const bool same = held.signPublicKey == incoming->signPublicKey && held.dhPublicKey == incoming->dhPublicKey;
            DmIdentityService::wipe(held);
            if (!same) qWarning() << "Sync: the log holds another DM identity than this device's; ignored";
            return same;
        } catch (const std::exception& e) {
            qWarning() << "Sync: the DM identity here does not open; the one in the log is not taken over it:" << e.what();
            return false;
        }
    }

    // None here: a device recovering the account takes it.
    try {
        return DmIdentityService::store(ctx.accountId, ctx.masterKey, *incoming);
    } catch (const std::exception& e) {
        qWarning() << "Sync: the DM identity from the log could not be kept:" << e.what();
        return false;
    }
}

// --- Device names -------------------------------------------------------------------

QMap<QString, QJsonValue> DeviceNamesAdapter::readAll(const Context& ctx) const {
    const QString within = prefix();
    QMap<QString, QJsonValue> out;
    QMap<QString, DeviceNames::Entry> names = DeviceNames::load(ctx.accountId, ctx.masterKey);

    // This device's own name is kept in its device file.
    const DeviceIdentity::Device self = DeviceIdentity::load(ctx.accountId, ctx.masterKey);
    if (LocalVault::isDeviceId(self.deviceId)) names.insert(self.deviceId, { self.name, self.platform });
    for (auto it = names.constBegin(); it != names.constEnd(); ++it) {
        QJsonObject v{ { "n", it->name } };
        if (!it->platform.isEmpty()) v["p"] = it->platform;
        put(out, within, SyncKeys::devname(it.key()), v);
    }
    return out;
}

bool DeviceNamesAdapter::apply(const Context& ctx, const QString& key, const QJsonValue& value) {
    invalidate();

    const QString device = partOf(key, prefix());
    if (device.isEmpty()) return false;

    // This device's own name, as another device renamed it.
    const DeviceIdentity::Device self = DeviceIdentity::load(ctx.accountId, ctx.masterKey);
    if (device == self.deviceId) {
        if (!value.isObject()) return false;
        const QString name = DeviceIdentity::cleanName(value.toObject().value("n").toString());
        if (name == self.name) return true;
        if (!DeviceIdentity::setName(ctx.accountId, ctx.masterKey, name)) return false;
        if (named_) named_(device, name);
        return true;
    }

    QMap<QString, DeviceNames::Entry> names = DeviceNames::load(ctx.accountId, ctx.masterKey);
    if (value.isNull()) {
        if (names.remove(device) == 0) return true;
        return DeviceNames::store(ctx.accountId, ctx.masterKey, names);
    }
    if (!value.isObject()) return false;

    const QJsonObject v = value.toObject();
    const QString name = DeviceIdentity::cleanName(v.value("n").toString());
    const QString platform = v.value("p").toString();
    if (!DeviceNames::set(ctx.accountId, ctx.masterKey, device, name, platform)) return false;
    if (named_) named_(device, name);
    return true;
}

// --- Verified peers ---------------------------------------------------------------------

QByteArray VerifiedAdapter::fingerprint(const QByteArray& dhPublicKey, const QByteArray& signPublicKey) {
    return SyncCrypto::hash(QByteArrayLiteral("SynapSYS/sync/verified/v1") + dhPublicKey + signPublicKey);
}

QMap<QString, QJsonValue> VerifiedAdapter::readAll(const Context& ctx) const {
    const QString within = prefix();
    QMap<QString, QJsonValue> out;
    for (const QString& peer : DmPeerIdentityStore::verifiedPeers(ctx.accountId, ctx.masterKey)) {
        if (peer == ctx.ownUserId || !isPeer(peer)) continue;
        const DmPeerIdentityStore::PeerIdentity id = DmPeerIdentityStore::load(ctx.accountId, peer, ctx.masterKey);
        if (!id.isValid()) continue;
        put(out, within, SyncKeys::verified(peer),
            QJsonObject{ { "fp", QString::fromLatin1(fingerprint(id.dhPublicKey, id.signPublicKey).toBase64()) } });
    }
    return out;
}

bool VerifiedAdapter::apply(const Context& ctx, const QString& key, const QJsonValue& value) {
    invalidate();

    const QString peer = partOf(key, prefix());
    if (!isPeer(peer) || peer == ctx.ownUserId) return false;

    const DmPeerIdentityStore::PeerIdentity id = DmPeerIdentityStore::load(ctx.accountId, peer, ctx.masterKey);
    if (!id.isValid()) return false;

    // Confirmed elsewhere for the keys pinned here, or not confirmed any more.
    bool verified = false;
    if (value.isObject()) {
        const QByteArray fp = QByteArray::fromBase64(value.toObject().value("fp").toString().toLatin1());
        if (fp != fingerprint(id.dhPublicKey, id.signPublicKey)) return false;
        verified = true;
    } else if (!value.isNull()) {
        return false;
    }
    if (id.verified == verified) return true;

    DmPeerIdentityStore::setVerified(ctx.accountId, peer, ctx.masterKey, verified);
    if (changed_) changed_(peer, verified);
    return true;
}

// --- History agreements -------------------------------------------------------------------

QMap<QString, QJsonValue> AgreementAdapter::readAll(const Context& ctx) const {
    const QString within = prefix();
    QMap<QString, QJsonValue> out;
    for (const QString& peer : DmConversationState::peers(ctx.accountId)) {
        if (peer == ctx.ownUserId || !isPeer(peer)) continue;
        try {
            const DmConversationState::State s = DmConversationState::load(ctx.accountId, peer, ctx.masterKey);
            QJsonObject v{ { "o", s.keepOutgoing }, { "i", s.keepIncoming } };
            if (!s.agreedMode.isEmpty()) v["m"] = s.agreedMode;
            put(out, within, SyncKeys::agree(peer), v);
        } catch (const std::exception&) {
            // Unreadable here: not logged until it reads again.
        }
    }
    return out;
}

bool AgreementAdapter::apply(const Context& ctx, const QString& key, const QJsonValue& value) {
    invalidate();

    const QString peer = partOf(key, prefix());
    if (!isPeer(peer) || peer == ctx.ownUserId || !value.isObject()) return false;
    if (!DmConversationState::exists(ctx.accountId, peer)) return false;

    const QJsonObject v = value.toObject();
    if (!v.value("o").isBool() || !v.value("i").isBool()) return false;
    try {
        DmConversationState::State s = DmConversationState::load(ctx.accountId, peer, ctx.masterKey);
        const bool wasEphemeral = s.ephemeral();
        s.keepOutgoing = v.value("o").toBool();
        s.keepIncoming = v.value("i").toBool();
        s.agreedMode = v.value("m").toString().left(32);
        DmConversationState::store(ctx.accountId, peer, ctx.masterKey, s);
        if (changed_ && wasEphemeral != s.ephemeral()) changed_(peer, s.ephemeral());
    } catch (const std::exception& e) {
        qWarning() << "Sync: the agreement with" << peer << "could not be applied:" << e.what();
        return false;
    }
    return true;
}

}
