/**
 * @file tst_syncadapters.cpp
 * @brief The stores as the sync log sees them: what each says it holds, and that a value applied reads back the same (17d-2).
 *
 * The last is what keeps two devices from handing an item back and forth:
 * after apply(), items() must say exactly the value applied.
 */

#include <QtTest>
#include <sodium.h>

#include "src/store/DeviceNames.h"
#include "src/store/dm/DmConversationState.h"
#include "src/crypto/DmIdentityService.h"
#include "src/store/dm/DmPeerIdentityStore.h"
#include "src/store/FavouriteChannels.h"
#include "src/store/FirstContactStore.h"
#include "src/vault/AccountFiles.h"
#include "src/store/MemberNotes.h"
#include "src/store/NotifySettings.h"
#include "src/store/SavedMessages.h"
#include "src/store/DmUnreadStore.h"
#include "src/sync/SyncAdapters.h"
#include "src/sync/SyncItems.h"

using namespace synapsys::network;

namespace {
    const QString kAccount = QStringLiteral("ACC000000000000000000000000000AD");
    const QString kDev = QStringLiteral("0123456789abcdef0123456789abcdef");
    const QByteArray kKey(32, 'k');

    SyncAdapter::Context ctx() { return { kAccount, kKey, QStringLiteral("1") }; }

    /** @brief Applies @p value and checks the store hands back exactly it, and nothing changed for the ledger. */
    void roundTrip(SyncAdapter& a, const QString& key, const QJsonValue& value) {
        QVERIFY2(a.apply(ctx(), key, value), qPrintable(key));
        const QMap<QString, QJsonValue> held = a.items(ctx(), a.prefix());
        if (value.isNull()) {
            QVERIFY2(!held.contains(key), qPrintable(key));
        } else {
            QVERIFY2(held.contains(key), qPrintable(key));
            QCOMPARE(held.value(key), value);
        }

        SyncLedger ledger;
        ledger.offer(key, Hlc{ 1, 0, kDev }, value);
        QMap<QString, QJsonValue> only;
        if (held.contains(key)) only.insert(key, held.value(key));
        QVERIFY(ledger.changes(key, only).isEmpty());
    }
}

class TestSyncAdapters : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_syncadapters"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
        QDir(AccountFiles::dataDir()).removeRecursively();
        QDir().mkpath(AccountFiles::dataDir());
    }

    void init() {
        MemberNotes::instance().open(kAccount, kKey);
        FavouriteChannels::instance().open(kAccount, kKey);
        NotifySettings::instance().open(kAccount, kKey);
        SavedMessages::instance().open(kAccount, kKey);
        FirstContactStore::instance().open(kAccount, kKey);
    }

    void cleanup() {
        MemberNotes::instance().close();
        FavouriteChannels::instance().close();
        NotifySettings::instance().close();
        SavedMessages::instance().close();
        FirstContactStore::instance().close();
        QDir(AccountFiles::dataDir()).removeRecursively();
        QDir().mkpath(AccountFiles::dataDir());
    }

    void longestPrefixWins() {
        SyncAdapters adapters;
        adapters.push_back(std::make_unique<FunctionAdapter>(QStringLiteral("read:channel:"), nullptr, nullptr));
        adapters.push_back(std::make_unique<FunctionAdapter>(QStringLiteral("read:dm:"), nullptr, nullptr));
        adapters.push_back(std::make_unique<NotesAdapter>());
        QCOMPARE(adapterFor(adapters, QStringLiteral("read:dm:5"))->prefix(), QStringLiteral("read:dm:"));
        QCOMPARE(adapterFor(adapters, QStringLiteral("note:5"))->prefix(), QStringLiteral("note:"));
        QVERIFY(!adapterFor(adapters, QStringLiteral("fav:5")));
    }

    void notes() {
        NotesAdapter a;
        roundTrip(a, QStringLiteral("note:42"), QStringLiteral("met at the meetup"));
        QCOMPARE(MemberNotes::instance().note(42), QStringLiteral("met at the meetup"));
        roundTrip(a, QStringLiteral("note:42"), QJsonValue(QJsonValue::Null));
        QVERIFY(!a.apply(ctx(), QStringLiteral("note:42"), 5));
        QVERIFY(!a.apply(ctx(), QStringLiteral("fav:42"), QStringLiteral("x")));
        for (const char* bad : { "note:abc", "note:007", "note:0" }) QVERIFY2(!a.apply(ctx(), QLatin1String(bad), QStringLiteral("x")), bad);
    }

    // 17b: a banner dismissed per conversation, and the verified-only setting, reach one's other devices.
    void firstContactHintsAndPref() {
        HintAdapter hints;
        roundTrip(hints, QStringLiteral("hint:42"), true);
        QVERIFY(FirstContactStore::instance().hintDismissed(QStringLiteral("42")));
        roundTrip(hints, QStringLiteral("hint:42"), QJsonValue(QJsonValue::Null));
        QVERIFY(!FirstContactStore::instance().hintDismissed(QStringLiteral("42")));
        QVERIFY(!hints.apply(ctx(), QStringLiteral("hint:42"), false));
        QVERIFY(!hints.apply(ctx(), QStringLiteral("hint:abc"), true));
        QVERIFY(!hints.apply(ctx(), QStringLiteral("hint:1"), true));   // one's own id

        // A linked server's person (17g-2a), by store key; a forged remote form is not one.
        const QString remote = QStringLiteral("r") + QString(32, QLatin1Char('e')) + QStringLiteral("-42");
        roundTrip(hints, QStringLiteral("hint:") + remote, true);
        QVERIFY(FirstContactStore::instance().hintDismissed(remote));
        roundTrip(hints, QStringLiteral("hint:") + remote, QJsonValue(QJsonValue::Null));
        QVERIFY(!hints.apply(ctx(), QStringLiteral("hint:r") + QString(31, QLatin1Char('e')) + QStringLiteral("-42"), true));

        PrefAdapter pref;
        roundTrip(pref, QStringLiteral("pref:verifiedOnly"), true);
        QVERIFY(FirstContactStore::instance().verifiedOnly());
        roundTrip(pref, QStringLiteral("pref:verifiedOnly"), QJsonValue(QJsonValue::Null));
        QVERIFY(!FirstContactStore::instance().verifiedOnly());
        QVERIFY(!pref.apply(ctx(), QStringLiteral("pref:other"), true));
        QVERIFY(!pref.apply(ctx(), QStringLiteral("pref:verifiedOnly"), 3));

        // Both kept across a close, sealed; a held request too, and only one per person.
        QVERIFY(FirstContactStore::instance().setHintDismissed(QStringLiteral("7"), true));
        QVERIFY(FirstContactStore::instance().setVerifiedOnly(true));
        FirstContactStore::HeldRequest r;
        r.fromUserId = QStringLiteral("9");
        r.fromDeviceId = kDev;
        r.ephemeralPublicKey = QByteArray(32, 'e');
        r.spkKeyId = 4;
        FirstContactStore::instance().hold(r);
        r.spkKeyId = 5;
        FirstContactStore::instance().hold(r);
        FirstContactStore::instance().close();
        FirstContactStore::instance().open(kAccount, kKey);
        QVERIFY(FirstContactStore::instance().hintDismissed(QStringLiteral("7")));
        QVERIFY(FirstContactStore::instance().verifiedOnly());
        QCOMPARE(FirstContactStore::instance().held().size(), 1);
        QCOMPARE(FirstContactStore::instance().heldFrom(QStringLiteral("9"))->spkKeyId, 5);
        QVERIFY(FirstContactStore::instance().drop(QStringLiteral("9")));
        QVERIFY(!FirstContactStore::instance().heldFrom(QStringLiteral("9")));
    }

    void heldRequestKeepsHistoryMode() {
        // A request held until verified keeps the requester's history mode (and replaces) across a close; one
        // without them, as files before 17b's review fixes held, reads back as false.
        FirstContactStore::HeldRequest noHistory;
        noHistory.fromUserId = QStringLiteral("11");
        noHistory.fromDeviceId = kDev;
        noHistory.ephemeralPublicKey = QByteArray(32, 'f');
        noHistory.spkKeyId = 6;
        noHistory.ephemeral = true;
        noHistory.replaces = true;
        FirstContactStore::instance().hold(noHistory);
        FirstContactStore::HeldRequest withHistory = noHistory;
        withHistory.fromUserId = QStringLiteral("12");
        withHistory.ephemeral = false;
        withHistory.replaces = false;
        FirstContactStore::instance().hold(withHistory);

        FirstContactStore::instance().close();
        FirstContactStore::instance().open(kAccount, kKey);
        const auto first = FirstContactStore::instance().heldFrom(QStringLiteral("11"));
        const auto second = FirstContactStore::instance().heldFrom(QStringLiteral("12"));
        QVERIFY(first && second);
        QVERIFY(first->ephemeral);
        QVERIFY(first->replaces);
        QVERIFY(!second->ephemeral);
        QVERIFY(!second->replaces);
        QVERIFY(FirstContactStore::instance().drop(QStringLiteral("11")));
        QVERIFY(FirstContactStore::instance().drop(QStringLiteral("12")));
    }

    void favourites() {
        FavouritesAdapter a;
        roundTrip(a, QStringLiteral("fav:11"), true);
        roundTrip(a, QStringLiteral("fav:12"), true);
        QCOMPARE(FavouriteChannels::instance().ids(), (QStringList{ QStringLiteral("11"), QStringLiteral("12") }));
        roundTrip(a, QStringLiteral("fav:11"), QJsonValue(QJsonValue::Null));
        QCOMPARE(a.items(ctx(), QStringLiteral("fav:")).size(), 1);
    }

    void notify() {
        NotifyAdapter a;
        roundTrip(a, QStringLiteral("notify:channel:7"), QJsonObject{ { "l", 2 } });
        roundTrip(a, QStringLiteral("notify:dm:9"), QJsonObject{ { "l", 0 }, { "m", -1.0 } });
        roundTrip(a, QStringLiteral("notify:category:3"), QJsonObject{ { "l", 3 }, { "e", true } });
        QVERIFY(NotifySettings::instance().isMuted(NotifySettings::Kind::Dm, QStringLiteral("9")));
        roundTrip(a, QStringLiteral("notify:dm:9"), QJsonValue(QJsonValue::Null));
        QVERIFY(!a.apply(ctx(), QStringLiteral("notify:server:9"), QJsonObject{ { "l", 1 } }));
        QVERIFY(!a.apply(ctx(), QStringLiteral("notify:channel:7"), QJsonObject{ { "l", 99 } }));
    }

    void saved() {
        SavedAdapter a;
        const QJsonObject v{ { "dm", false }, { "pl", "100" }, { "id", "200" }, { "ai", "5" }, { "a", "someone" },
                             { "w", "#general" }, { "x", "worth keeping" }, { "s", 1700000000000.0 } };
        roundTrip(a, QStringLiteral("saved:c:100:200"), v);

        // A reminder moves; the entry is not saved twice.
        QJsonObject reminded = v;
        reminded["r"] = 1800000000000.0;
        roundTrip(a, QStringLiteral("saved:c:100:200"), reminded);
        QCOMPARE(SavedMessages::instance().entries().size(), 1);

        // The key must be the entry's own.
        QVERIFY(!a.apply(ctx(), QStringLiteral("saved:c:100:999"), v));
        roundTrip(a, QStringLiteral("saved:c:100:200"), QJsonValue(QJsonValue::Null));
    }

    void deviceNames() {
        QStringList named;
        DeviceNamesAdapter a([&named](const QString& device, const QString&) { named << device; });
        roundTrip(a, QStringLiteral("devname:%1").arg(kDev), QJsonObject{ { "n", "Desk" }, { "p", "linux" } });
        QCOMPARE(named, QStringList{ kDev });
        QCOMPARE(DeviceNames::load(kAccount, kKey).value(kDev).name, QStringLiteral("Desk"));
        roundTrip(a, QStringLiteral("devname:%1").arg(kDev), QJsonValue(QJsonValue::Null));
    }

    void agreementOnlyForKnownConversations() {
        QStringList told;
        AgreementAdapter a([&told](const QString& peer, bool) { told << peer; });

        // Not made from the log: ending or starting a conversation stays each device's own.
        QVERIFY(!a.apply(ctx(), QStringLiteral("agree:77"), QJsonObject{ { "o", false }, { "i", false } }));
        QVERIFY(!DmConversationState::exists(kAccount, QStringLiteral("77")));

        DmConversationState::store(kAccount, QStringLiteral("77"), kKey, {});
        roundTrip(a, QStringLiteral("agree:77"), QJsonObject{ { "o", false }, { "i", false }, { "m", "off" } });
        QCOMPARE(told, QStringList{ QStringLiteral("77") });
        QVERIFY(DmConversationState::load(kAccount, QStringLiteral("77"), kKey).ephemeral());
        QVERIFY(!a.apply(ctx(), QStringLiteral("agree:77"), QJsonValue(QJsonValue::Null)));
    }

    void verifiedNeedsTheSameKeys() {
        QList<bool> told;
        VerifiedAdapter a([&told](const QString&, bool v) { told << v; });
        const QByteArray dh(32, 'd'), sign(32, 's');
        const QString fp = QString::fromLatin1(VerifiedAdapter::fingerprint(dh, sign).toBase64());

        // No keys pinned here: nothing to confirm.
        QVERIFY(!a.apply(ctx(), QStringLiteral("verified:8"), QJsonObject{ { "fp", fp } }));

        DmPeerIdentityStore::pin(kAccount, QStringLiteral("8"), kKey, dh, sign);
        QVERIFY(!a.apply(ctx(), QStringLiteral("verified:8"),
                         QJsonObject{ { "fp", QString::fromLatin1(VerifiedAdapter::fingerprint(dh, dh).toBase64()) } }));
        roundTrip(a, QStringLiteral("verified:8"), QJsonObject{ { "fp", fp } });
        QVERIFY(DmPeerIdentityStore::load(kAccount, QStringLiteral("8"), kKey).verified);
        roundTrip(a, QStringLiteral("verified:8"), QJsonValue(QJsonValue::Null));
        QCOMPARE(told, (QList<bool>{ true, false }));
    }

    void anIdentityIsNeverTakenOverAnotherHeld() {
        IdentityAdapter a;
        QVERIFY(a.items(ctx(), QStringLiteral("ident:")).isEmpty());

        // Held here: the log gets it; the same one read back changes nothing.
        DmIdentityService::Identity held = DmIdentityService::generateAndStore(kAccount, kKey);
        const QMap<QString, QJsonValue> items = a.items(ctx(), QStringLiteral("ident:"));
        QCOMPARE(items.size(), 1);
        QVERIFY(a.apply(ctx(), QStringLiteral("ident:dm"), items.value(QStringLiteral("ident:dm"))));

        // Another identity in the log: refused, the one held stays.
        DmIdentityService::Identity other = DmIdentityService::generateAndStore(QStringLiteral("B1B2C3D4E5F60718293A4B5C6D7E8F92"), kKey);
        QVERIFY(!a.apply(ctx(), QStringLiteral("ident:dm"), DmIdentityService::toJson(other)));
        QCOMPARE(DmIdentityService::load(kAccount, kKey).signPublicKey, held.signPublicKey);

        // None here (a recovering device): taken.
        DmIdentityService::remove(kAccount);
        QVERIFY(a.apply(ctx(), QStringLiteral("ident:dm"), DmIdentityService::toJson(other)));
        QCOMPARE(DmIdentityService::load(kAccount, kKey).signPublicKey, other.signPublicKey);

        // Malformed or a deletion: nothing.
        QVERIFY(!a.apply(ctx(), QStringLiteral("ident:dm"), QJsonValue(QJsonValue::Null)));
        QVERIFY(!a.apply(ctx(), QStringLiteral("ident:dm"), QJsonObject{ { "dh", "AAAA" } }));
        DmIdentityService::wipe(held);
        DmIdentityService::wipe(other);
    }

    void readPositionClearsWhatWasSentBefore() {
        // Unread at 100, 200, 300; another device read up to 200: one stays.
        DmUnreadStore::Extra extra;
        extra.unreadTs.insert(QStringLiteral("5"), { 100, 200, 300 });
        QCOMPARE(DmUnreadStore::readUpTo(extra, QStringLiteral("5"), 3, 200, 0), 1);
        QCOMPARE(extra.unreadTs.value(QStringLiteral("5")), (QList<qint64>{ 300 }));

        // Never more than shown; read past everything: none.
        QCOMPARE(DmUnreadStore::readUpTo(extra, QStringLiteral("5"), 1, 50, 0), 1);
        QCOMPARE(DmUnreadStore::readUpTo(extra, QStringLiteral("5"), 1, 400, 0), 0);
        QVERIFY(!extra.unreadTs.contains(QStringLiteral("5")));

        // Counts from before times were kept are older than every known one.
        extra.unreadTs.insert(QStringLiteral("6"), { 500 });
        QCOMPARE(DmUnreadStore::readUpTo(extra, QStringLiteral("6"), 4, 400, 0), 4);     // the oldest known is later
        QCOMPARE(DmUnreadStore::readUpTo(extra, QStringLiteral("6"), 4, 500, 0), 0);
        QCOMPARE(DmUnreadStore::readUpTo(extra, QStringLiteral("7"), 2, 900, 0), 2);     // nothing known at all
        QCOMPARE(DmUnreadStore::readUpTo(extra, QStringLiteral("7"), 2, 900, 800), 0);   // the newest came before it

        // Kept with the counts; an older file's counts read as they were.
        extra.positions.insert(QStringLiteral("5"), { 400, QStringLiteral("m4") });
        extra.unreadTs.insert(QStringLiteral("8"), { 10, 20 });
        DmUnreadStore::save(kAccount, kKey, { { QStringLiteral("8"), 2 } }, extra);
        QCOMPARE(DmUnreadStore::load(kAccount, kKey), (QHash<QString, int>{ { QStringLiteral("8"), 2 } }));
        const DmUnreadStore::Extra back = DmUnreadStore::loadExtra(kAccount, kKey);
        QCOMPARE(back.positions.value(QStringLiteral("5")).ts, 400);
        QCOMPARE(back.positions.value(QStringLiteral("5")).id, QStringLiteral("m4"));
        QCOMPARE(back.unreadTs.value(QStringLiteral("8")), (QList<qint64>{ 10, 20 }));
    }

    void readPositionsComeFromThePeersMessagesOnly() {
        // The peer's messages may be a position; an own one (its own-clock time) or a divider never is.
        QVERIFY(DmUnreadStore::isPositionCandidate(QStringLiteral("5"), QStringLiteral("5"), QStringLiteral("m1")));
        QVERIFY(!DmUnreadStore::isPositionCandidate(QStringLiteral("5"), QStringLiteral("1"), QStringLiteral("m2")));
        QVERIFY(!DmUnreadStore::isPositionCandidate(QStringLiteral("5"), QStringLiteral("5"), QStringLiteral("divider-1")));
        QVERIFY(!DmUnreadStore::isPositionCandidate(QStringLiteral("5"), QStringLiteral("5"), QString()));
        QVERIFY(!DmUnreadStore::isPositionCandidate(QString(), QString(), QStringLiteral("m3")));

        // So an own message stamped ahead clears nothing the peer sent after the peer's last read one.
        DmUnreadStore::Extra extra;
        extra.unreadTs.insert(QStringLiteral("5"), { 300, 400 });
        const struct { qint64 ts; QString sender; QString id; } timeline[] = {
            { 200, QStringLiteral("5"), QStringLiteral("p1") }, { 9000, QStringLiteral("1"), QStringLiteral("o1") } };
        DmUnreadStore::Position position;
        for (const auto& m : timeline)
            if (DmUnreadStore::isPositionCandidate(QStringLiteral("5"), m.sender, m.id)) position = { m.ts, m.id };
        QCOMPARE(position.id, QStringLiteral("p1"));
        QCOMPARE(DmUnreadStore::readUpTo(extra, QStringLiteral("5"), 2, position.ts, 0), 2);
    }

    void filesAreReadOnceUntilTold() {
        // A store read from files is read again only when told it changed (or applied to).
        DeviceNamesAdapter a;
        const QString other(32, QLatin1Char('e'));
        QVERIFY(DeviceNames::set(kAccount, kKey, other, QStringLiteral("Laptop"), QStringLiteral("linux")));
        QVERIFY(a.items(ctx(), a.prefix()).contains(SyncKeys::devname(other)));
        QVERIFY(DeviceNames::set(kAccount, kKey, other, QStringLiteral("Desk"), QStringLiteral("linux")));
        QCOMPARE(a.items(ctx(), a.prefix()).value(SyncKeys::devname(other)).toObject().value("n").toString(), QStringLiteral("Laptop"));
        a.invalidate();
        QCOMPARE(a.items(ctx(), a.prefix()).value(SyncKeys::devname(other)).toObject().value("n").toString(), QStringLiteral("Desk"));
        QCOMPARE(a.items(ctx(), SyncKeys::devname(other)).size(), 1);   // within a key
    }

    void functionAdapter() {
        QMap<QString, QJsonValue> held{ { "read:dm:5", 3 } };
        FunctionAdapter a(QStringLiteral("read:dm:"), [&held](const QString& within) {
            QMap<QString, QJsonValue> out;
            for (auto it = held.cbegin(); it != held.cend(); ++it)
                if (it.key().startsWith(within)) out.insert(it.key(), it.value());
            return out;
        }, [&held](const QString& key, const QJsonValue& v) {
            if (v.isNull()) held.remove(key);
            else held.insert(key, v);
            return true;
        }, false);
        QVERIFY(!a.scanned());
        roundTrip(a, QStringLiteral("read:dm:5"), 0);
        roundTrip(a, QStringLiteral("read:dm:5"), QJsonValue(QJsonValue::Null));
    }
};

QTEST_GUILESS_MAIN(TestSyncAdapters)
#include "tst_syncadapters.moc"
