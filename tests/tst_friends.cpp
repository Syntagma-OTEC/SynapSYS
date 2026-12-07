/**
 * @file tst_friends.cpp
 * @brief Friends (17h): the sealed markers, the record and its merge rule, the limits, presence expiry.
 */

#include <QtTest>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <sodium.h>

#include "src/crypto/ContactLink.h"
#include "src/store/FriendsStore.h"
#include "src/sync/SyncEntry.h"
#include "src/network/wire/DmControl.h"

using namespace synapsys::controller::friends;
namespace DmControl = synapsys::utils::DmControl;

namespace {
    const QString kFp = QString(64, QLatin1Char('a'));
    const QString kFp2 = QString(64, QLatin1Char('b'));

    QString id(int n) { return QString::number(1000 + n); }

    qint64 bytesOf(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact).size(); }
}

class TestFriends : public QObject {
    Q_OBJECT

private slots:
    // --- The sealed markers --------------------------------------------------------------------------------------

    void friendMarkersRoundTrip() {
        bool accept = true;
        const QString request = DmControl::encodeFriend(false);
        QVERIFY(request.startsWith(QChar(u'\0')));
        QVERIFY(DmControl::parseFriend(request, accept));
        QVERIFY(!accept);
        QCOMPARE(DmControl::parse(request), DmControl::Kind::Friend);
        QVERIFY(request.contains(QLatin1String("\"kind\":\"friend/request\"")));

        const QString answer = DmControl::encodeFriend(true);
        QVERIFY(DmControl::parseFriend(answer, accept));
        QVERIFY(accept);
        QVERIFY(DmControl::isFriendMarker(answer));
        QVERIFY(DmControl::isMarker(answer));
    }

    void friendMarkersAreStrict() {
        bool accept = false;
        const QString prefix = DmControl::friendPrefix();
        QVERIFY(!DmControl::parseFriend(prefix + QStringLiteral("{\"kind\":\"friend/maybe\"}"), accept));
        QVERIFY(!DmControl::parseFriend(prefix + QStringLiteral("[\"friend/request\"]"), accept));
        QVERIFY(!DmControl::parseFriend(prefix + QStringLiteral("not json"), accept));
        QVERIFY(!DmControl::parseFriend(QStringLiteral("friend:{\"kind\":\"friend/request\"}"), accept));   // typed: no NUL

        // Too long to be one, however it reads.
        const QString padded = prefix + QStringLiteral("{\"kind\":\"friend/request\",\"x\":\"%1\"}").arg(QString(200, QLatin1Char('x')));
        QVERIFY(!DmControl::parseFriend(padded, accept));
        QCOMPARE(DmControl::parse(padded), DmControl::Kind::None);

        // Typed text can never pass for one.
        QVERIFY(!DmControl::isFriendMarker(DmControl::stripTyped(DmControl::encodeFriend(false))));
    }

    void presenceMarkersRoundTripAndBounds() {
        QString state;
        qint64 until = 0;
        const QString p = DmControl::encodePresence(QStringLiteral("away"), 1700000000123);
        QVERIFY(DmControl::parsePresence(p, state, until));
        QCOMPARE(state, QStringLiteral("away"));
        QCOMPARE(until, qint64(1700000000123));
        QCOMPARE(DmControl::parse(p), DmControl::Kind::Presence);

        const QString prefix = DmControl::presencePrefix();
        QVERIFY(!DmControl::parsePresence(prefix + QStringLiteral("{\"kind\":\"presence\",\"state\":\"dnd\",\"until\":5}"), state, until));
        QVERIFY(!DmControl::parsePresence(prefix + QStringLiteral("{\"kind\":\"presence\",\"state\":\"online\",\"until\":-5}"), state, until));
        QVERIFY(!DmControl::parsePresence(prefix + QStringLiteral("{\"kind\":\"presence\",\"state\":\"online\",\"until\":1.5}"), state, until));
        QVERIFY(!DmControl::parsePresence(prefix + QStringLiteral("{\"kind\":\"presence\",\"state\":\"online\",\"until\":\"5\"}"), state, until));
        QVERIFY(!DmControl::parsePresence(prefix + QStringLiteral("{\"kind\":\"presence\",\"state\":\"online\",\"until\":1e300}"), state, until));
        QVERIFY(!DmControl::parsePresence(prefix + QStringLiteral("{\"kind\":\"friend\",\"state\":\"online\",\"until\":5}"), state, until));
        QVERIFY(!DmControl::parsePresence(prefix + QStringLiteral("{\"kind\":\"presence\",\"state\":\"online\",\"until\":5,\"pad\":\"%1\"}")
                                                       .arg(QString(200, QLatin1Char('p'))), state, until));
    }

    // --- The record ------------------------------------------------------------------------------------------------

    void requestsBecomeFriends() {
        FriendsStore s;
        QCOMPARE(s.addOutgoing(QString(), id(1), QStringLiteral("robin"), QString(), 10), FriendsStore::Result::Ok);
        QCOMPARE(s.addOutgoing(QString(), id(1), QStringLiteral("robin"), QString(), 11), FriendsStore::Result::Unchanged);
        QCOMPARE(s.count(State::Outgoing), 1);

        QCOMPARE(s.makeFriend(QString(), id(1), QString(), QString(), 20, 20), FriendsStore::Result::Ok);
        QVERIFY(s.isFriend(QLatin1Char('/') + id(1)));
        QCOMPARE(s.get(QLatin1Char('/') + id(1))->username, QStringLiteral("robin"));

        // An incoming request from someone asked already: the two cross.
        QCOMPARE(s.addOutgoing(kFp, id(2), QStringLiteral("juno"), QStringLiteral("kestrel"), 30), FriendsStore::Result::Ok);
        QCOMPARE(s.addIncoming(kFp, id(2), QStringLiteral("juno"), QStringLiteral("kestrel"), 31, 31), FriendsStore::Result::Ok);
        QVERIFY(s.isFriend(kFp + QLatin1Char('/') + id(2)));

        // Removed: a tombstone, not a friend.
        QCOMPARE(s.remove(kFp + QLatin1Char('/') + id(2), 40), FriendsStore::Result::Ok);
        QVERIFY(!s.isFriend(kFp + QLatin1Char('/') + id(2)));
        QCOMPARE(s.get(kFp + QLatin1Char('/') + id(2))->state, State::Removed);

        // Bad parts are refused.
        QCOMPARE(s.addOutgoing(QStringLiteral("xyz"), id(3), QString(), QString(), 1), FriendsStore::Result::Invalid);
        QCOMPARE(s.addOutgoing(QString(), QStringLiteral("0"), QString(), QString(), 1), FriendsStore::Result::Invalid);
        QCOMPARE(s.makeFriend(kFp, QStringLiteral("@nobody"), QString(), QString(), 1, 1), FriendsStore::Result::Invalid);
        QCOMPARE(s.addOutgoing(kFp, QStringLiteral("@nobody"), QStringLiteral("nobody"), QString(), 1), FriendsStore::Result::Ok);
    }

    void nicknameAndSharing() {
        FriendsStore s;
        s.makeFriend(QString(), id(1), QStringLiteral("robin"), QString(), 1, 1);
        s.makeFriend(kFp, id(2), QStringLiteral("juno"), QStringLiteral("kestrel"), 1, 1);

        QCOMPARE(s.setNickname(QLatin1Char('/') + id(1), QStringLiteral("  Rob\u0007in \n "), 5), FriendsStore::Result::Ok);
        QCOMPARE(s.get(QLatin1Char('/') + id(1))->nickname, QStringLiteral("Robin"));
        QCOMPARE(s.setNickname(QLatin1Char('/') + id(1), QString(100, QLatin1Char('n')), 6), FriendsStore::Result::Ok);
        QCOMPARE(s.get(QLatin1Char('/') + id(1))->nickname.size(), kMaxNickname);
        QCOMPARE(s.setNickname(QLatin1Char('/') + id(9), QStringLiteral("x"), 6), FriendsStore::Result::NotFound);

        // Sharing is for friends on other servers only.
        QCOMPARE(s.setShareMyStatus(QLatin1Char('/') + id(1), true, 7), FriendsStore::Result::Invalid);
        QCOMPARE(s.setShareMyStatus(kFp + QLatin1Char('/') + id(2), true, 7), FriendsStore::Result::Ok);
        QCOMPARE(s.sharing(), 1);
    }

    void limitsHold() {
        FriendsStore s;
        for (int i = 0; i < kMaxFriends; ++i) QCOMPARE(s.makeFriend(kFp, id(i), QString(), QString(), i + 1, i + 1), FriendsStore::Result::Ok);
        QCOMPARE(s.makeFriend(kFp, id(kMaxFriends), QString(), QString(), 1, 1), FriendsStore::Result::TooManyFriends);

        for (int i = 0; i < kMaxOutgoing; ++i)
            QCOMPARE(s.addOutgoing(kFp2, id(i), QString(), QString(), 5000 + i), FriendsStore::Result::Ok);
        QCOMPARE(s.addOutgoing(kFp2, id(kMaxOutgoing), QString(), QString(), 9000), FriendsStore::Result::TooManyOutgoing);

        // Past 200 held, the oldest goes.
        for (int i = 0; i < kMaxIncoming + 5; ++i)
            QCOMPARE(s.addIncoming(QString(), id(i), QString(), QString(), 100 + i, 10000 + i), FriendsStore::Result::Ok);
        QCOMPARE(s.count(State::Incoming), kMaxIncoming);
        QCOMPARE(s.get(QLatin1Char('/') + id(0))->state, State::Removed);
        QCOMPARE(s.get(QLatin1Char('/') + id(kMaxIncoming + 4))->state, State::Incoming);

        // A hundred shared with, no more.
        for (int i = 0; i < kMaxSharing; ++i)
            QCOMPARE(s.setShareMyStatus(kFp + QLatin1Char('/') + id(i), true, 20000 + i), FriendsStore::Result::Ok);
        QCOMPARE(s.setShareMyStatus(kFp + QLatin1Char('/') + id(kMaxSharing), true, 30000), FriendsStore::Result::TooManySharing);

        // Tombstones: the oldest go past 300 of each kind (removed friends; the ended requests above are the other kind).
        for (int i = 0; i < kMaxRemoved + 50; ++i) s.remove(kFp + QLatin1Char('/') + id(i), 40000 + i);
        int friendsGone = 0, requestsGone = 0;
        for (const Entry& e : s.entries())
            if (e.state == State::Removed) ++(e.requestOnly ? requestsGone : friendsGone);
        QCOMPARE(friendsGone, kMaxRemoved);
        QCOMPARE(requestsGone, 5);
        QVERIFY(s.prunedThrough() >= 40000);
    }

    void aFullRecordFitsTheSyncLog() {
        FriendsStore s;
        qint64 t = 1700000000000;
        const QString nick = QString(kMaxNickname, QChar(0x00e9));

        // 300 friends removed (one budget), before the 1,000 friends now.
        for (int i = 0; i < kMaxRemoved; ++i) {
            ++t;
            s.makeFriend(kFp2, id(20000 + i), QStringLiteral("g%1abcdefghijkl").arg(i), QStringLiteral("kestrel"), t, t);
            s.remove(kFp2 + QLatin1Char('/') + id(20000 + i), ++t);
        }
        for (int i = 0; i < kMaxFriends; ++i) {
            s.makeFriend(kFp, QStringLiteral("1234567890123456%1").arg(i, 4, 10, QLatin1Char('0')), QStringLiteral("u%1abcdefghijkl").arg(i),
                         QStringLiteral("kestrel-relay-north"), t, t);
            s.setNickname(kFp + QLatin1Char('/') + QStringLiteral("1234567890123456%1").arg(i, 4, 10, QLatin1Char('0')), nick, ++t);
        }
        for (int i = 0; i < kMaxOutgoing; ++i) s.addOutgoing(kFp2, id(i), QStringLiteral("o%1abcdefghijkl").arg(i), QStringLiteral("kestrel"), ++t);
        for (int i = 0; i < kMaxIncoming - kMaxOutgoing; ++i) {
            ++t;
            s.addIncoming(QString(), id(5000 + i), QStringLiteral("i%1abcdefghijkl").arg(i), QString(), t, t);
        }
        for (int i = 0; i < kMaxRemoved; ++i) {
            ++t;
            s.addIncoming(kFp2, id(9000 + i), QStringLiteral("r%1abc").arg(i), QString(), t, t);
            s.remove(kFp2 + QLatin1Char('/') + id(9000 + i), ++t);
        }
        const QJsonObject record = s.toJson();
        QCOMPARE(s.count(State::Removed), kMaxRemoved + kMaxRemovedRequests);

        // The sync log seals at most 1 MiB of plaintext per entry; the entry's own fields need some room.
        QVERIFY2(bytesOf(record) < 900 * 1024, qPrintable(QString::number(bytesOf(record))));

        FriendsStore back;
        QVERIFY(back.load(record));
        QCOMPARE(back.toJson(), record);
    }

    // --- The merge rule --------------------------------------------------------------------------------------------

    void laterChangePerPersonWins() {
        FriendsStore a, b;
        a.makeFriend(QString(), id(1), QStringLiteral("robin"), QString(), 1, 100);
        b.makeFriend(QString(), id(1), QStringLiteral("robin"), QString(), 1, 100);
        a.setNickname(QLatin1Char('/') + id(1), QStringLiteral("Rob"), 200);
        b.setNickname(QLatin1Char('/') + id(1), QStringLiteral("Bin"), 300);
        b.makeFriend(kFp, id(2), QStringLiteral("juno"), QStringLiteral("kestrel"), 1, 150);
        a.addOutgoing(QString(), id(3), QStringLiteral("sky"), QString(), 160);

        FriendsStore ab = a, ba = b;
        QVERIFY(ab.merge(b.toJson()));
        QVERIFY(ba.merge(a.toJson()));
        QCOMPARE(ab.toJson(), ba.toJson());
        QCOMPARE(ab.get(QLatin1Char('/') + id(1))->nickname, QStringLiteral("Bin"));
        QVERIFY(ab.isFriend(kFp + QLatin1Char('/') + id(2)));
        QCOMPARE(ab.get(QLatin1Char('/') + id(3))->state, State::Outgoing);

        // Merged again: nothing changes (no ping-pong between devices).
        QVERIFY(!ab.merge(ba.toJson()));
    }

    void aRemovalIsNotUndoneByAnOlderCopy() {
        FriendsStore a;
        a.makeFriend(QString(), id(1), QStringLiteral("robin"), QString(), 1, 100);
        const QJsonObject old = a.toJson();
        a.remove(QLatin1Char('/') + id(1), 200);

        QVERIFY(!a.merge(old));
        QVERIFY(!a.isFriend(QLatin1Char('/') + id(1)));

        // A later add on another device does win.
        FriendsStore b;
        b.makeFriend(QString(), id(1), QStringLiteral("robin"), QString(), 300, 300);
        QVERIFY(a.merge(b.toJson()));
        QVERIFY(a.isFriend(QLatin1Char('/') + id(1)));
    }

    // 17h review M2: strangers' requests never push a removal out, and once one is pruned, the watermark keeps a stale
    // device from bringing the friend back.
    void endedRequestsHaveABudgetOfTheirOwn() {
        FriendsStore a;
        a.makeFriend(kFp, id(1), QStringLiteral("bob"), QStringLiteral("kestrel"), 1, 100);
        a.remove(kFp + QLatin1Char('/') + id(1), 200);
        QVERIFY(!a.get(kFp + QLatin1Char('/') + id(1))->requestOnly);

        // Hundreds of requests ignored, withdrawn or dropped past the cap: the removal stays.
        qint64 t = 1000;
        for (int i = 0; i < 2 * kMaxRemovedRequests; ++i) {
            const QString who = id(100 + i);
            a.addIncoming(kFp2, who, QString(), QString(), t, t);
            a.remove(kFp2 + QLatin1Char('/') + who, ++t);
            ++t;
        }
        QCOMPARE(a.get(kFp + QLatin1Char('/') + id(1))->state, State::Removed);
        int requests = 0;
        for (const Entry& e : a.entries()) requests += e.state == State::Removed && e.requestOnly;
        QCOMPARE(requests, kMaxRemovedRequests);

        // A canceled request out is one of them too, a friend removed never.
        a.addOutgoing(QString(), id(9), QString(), QString(), ++t);
        a.remove(QLatin1Char('/') + id(9), ++t);
        QVERIFY(a.get(QLatin1Char('/') + id(9))->requestOnly);

        // The kind travels with the record and reads back.
        FriendsStore back;
        QVERIFY(back.load(a.toJson()));
        QCOMPARE(back.toJson(), a.toJson());
    }

    void aStaleDeviceCannotBringBackARemovedFriend() {
        // Both devices: bob a friend, status shared with him.
        FriendsStore desk;
        desk.makeFriend(kFp, id(1), QStringLiteral("bob"), QStringLiteral("kestrel"), 1, 100);
        desk.setShareMyStatus(kFp + QLatin1Char('/') + id(1), true, 110);
        FriendsStore laptop;
        QVERIFY(laptop.load(desk.toJson()));

        // The laptop is off. Bob is removed (or blocked), then 300 more friends removed: bob's tombstone is pruned.
        desk.remove(kFp + QLatin1Char('/') + id(1), 200);
        for (int i = 0; i < kMaxRemoved; ++i) {
            desk.makeFriend(QString(), id(1000 + i), QString(), QString(), 300 + 2 * i, 300 + 2 * i);
            desk.remove(QLatin1Char('/') + id(1000 + i), 301 + 2 * i);
        }
        QVERIFY(!desk.get(kFp + QLatin1Char('/') + id(1)));
        QVERIFY(desk.prunedThrough() >= 200);

        // The laptop comes back: its copy of bob is older than the watermark and the desk lacks him, so he goes there.
        QVERIFY(laptop.merge(desk.toJson()));
        QVERIFY(!laptop.isFriend(kFp + QLatin1Char('/') + id(1)));

        // And the laptop's old record, read on the desk, does not bring him back either.
        FriendsStore stale;
        stale.makeFriend(kFp, id(1), QStringLiteral("bob"), QStringLiteral("kestrel"), 1, 100);
        stale.setShareMyStatus(kFp + QLatin1Char('/') + id(1), true, 110);
        const QJsonObject before = desk.toJson();
        QVERIFY(!desk.merge(stale.toJson()));
        QCOMPARE(desk.toJson(), before);

        // Both converge, and stop.
        QCOMPARE(laptop.toJson(), desk.toJson());
        QVERIFY(!laptop.merge(desk.toJson()));

        // A friend added after the watermark is never caught by it.
        FriendsStore later;
        later.makeFriend(kFp, id(2), QStringLiteral("ann"), QStringLiteral("kestrel"), 5000, 5000);
        QVERIFY(desk.merge(later.toJson()));
        QVERIFY(desk.isFriend(kFp + QLatin1Char('/') + id(2)));
    }

    void tiesAreDecidedTheSameEverywhere() {
        FriendsStore a, b;
        a.makeFriend(QString(), id(1), QStringLiteral("robin"), QString(), 1, 100);
        b.addIncoming(QString(), id(1), QStringLiteral("robin"), QString(), 1, 100);
        FriendsStore ab = a, ba = b;
        ab.merge(b.toJson());
        ba.merge(a.toJson());
        QCOMPARE(ab.toJson(), ba.toJson());
    }

    void onlyFriendsMerges() {
        FriendsStore a, b;
        QVERIFY(!a.onlyFriends());
        a.setOnlyFriends(true, 100);
        b.setOnlyFriends(false, 200);
        FriendsStore ab = a;
        ab.merge(b.toJson());
        QVERIFY(!ab.onlyFriends());
        b.merge(a.toJson());
        QVERIFY(!b.onlyFriends());
        a.merge(b.toJson());
        QVERIFY(!a.onlyFriends());
    }

    void aRecordIsReadStrictly() {
        FriendsStore s;
        QVERIFY(!s.load(QJsonObject{ { "v", 2 }, { "e", QJsonArray() } }));
        QVERIFY(!s.load(QJsonObject{ { "v", 1 } }));

        QJsonArray list;
        list.append(QJsonObject{ { "f", QStringLiteral("XYZ") }, { "u", id(1) }, { "s", 0 }, { "t", 5 } });          // bad fp
        list.append(QJsonObject{ { "f", QString() }, { "u", QStringLiteral("abc") }, { "s", 0 }, { "t", 5 } });       // bad id
        list.append(QJsonObject{ { "f", QString() }, { "u", id(2) }, { "s", 7 }, { "t", 5 } });                       // bad state
        list.append(QJsonObject{ { "f", QString() }, { "u", id(3) }, { "s", 0 }, { "t", -1 } });                      // bad time
        list.append(QJsonObject{ { "f", QString() }, { "u", id(4) }, { "s", 0 }, { "t", 5.5 } });                     // not whole
        list.append(QJsonObject{ { "f", QString() }, { "u", id(5) }, { "s", 1 }, { "t", 5 }, { "k", QStringLiteral("nick") },
                                 { "sh", true }, { "n", QStringLiteral("bad name!") } });                              // kept, cleaned
        list.append(QJsonObject{ { "f", QString() }, { "u", id(6) }, { "s", 0 }, { "t", 5 }, { "sh", true },
                                 { "k", QString(500, QLatin1Char('k')) } });
        QVERIFY(s.load(QJsonObject{ { "v", 1 }, { "e", list } }));
        QCOMPARE(s.entries().size(), 2);
        const Entry out = *s.get(QLatin1Char('/') + id(5));
        QCOMPARE(out.state, State::Outgoing);
        QVERIFY(out.nickname.isEmpty());       // only a friend has one
        QVERIFY(!out.shareMyStatus);
        QVERIFY(out.username.isEmpty());       // not a username
        const Entry f = *s.get(QLatin1Char('/') + id(6));
        QCOMPARE(f.nickname.size(), kMaxNickname);
        QVERIFY(!f.shareMyStatus);             // this server: no sharing

        // Never more friends than the cap, whatever a record says.
        QJsonArray many;
        for (int i = 0; i < kMaxFriends + 40; ++i)
            many.append(QJsonObject{ { "f", kFp }, { "u", id(i) }, { "s", 0 }, { "t", i + 1 } });
        FriendsStore capped;
        capped.load(QJsonObject{ { "v", 1 }, { "e", many } });
        QCOMPARE(capped.count(State::Friend), kMaxFriends);
        QVERIFY(capped.isFriend(kFp + QLatin1Char('/') + id(0)));   // the oldest stay
    }

    void theSyncKeyIsValid() {
        using synapsys::network::SyncKeys::Family;
        QCOMPARE(synapsys::network::SyncKeys::friends(), QStringLiteral("friends:list"));
        QCOMPARE(synapsys::network::SyncKeys::family(QStringLiteral("friends:list")), std::optional<Family>(Family::Friends));
        QVERIFY(!synapsys::network::SyncKeys::isValid(QStringLiteral("friends:other")));
        QVERIFY(!synapsys::network::SyncKeys::isMessageKey(QStringLiteral("friends:list")));
    }

    // --- Presence --------------------------------------------------------------------------------------------------

    void presenceExpires() {
        PresenceBook b;
        const QString k = kFp + QLatin1Char('/') + id(1);
        QCOMPARE(b.shown(k, 1000), synapsys::model::Shown::Unknown);

        QVERIFY(b.note(k, QStringLiteral("dev1"), QStringLiteral("online"), 1000 + 60000, 1000));
        QCOMPARE(b.shown(k, 2000), synapsys::model::Shown::Online);
        QCOMPARE(b.nextChange(2000), qint64(61000));

        // Run out: offline, since they share; a day later nobody knows.
        QCOMPARE(b.shown(k, 62000), synapsys::model::Shown::Offline);
        QVERIFY(b.shares(k, 62000));
        QCOMPARE(b.shown(k, 1000 + PresenceBook::kSharesForMs + 1), synapsys::model::Shown::Unknown);
    }

    void presenceIsBoundedAndMostPresentWins() {
        PresenceBook b;
        const QString k = kFp + QLatin1Char('/') + id(1);

        // A far future until counts for 25 minutes at most.
        QVERIFY(b.note(k, QStringLiteral("dev1"), QStringLiteral("away"), 1000LL * 1000 * 1000 * 1000, 0));
        QCOMPARE(b.shown(k, PresenceBook::kValidMs - 1), synapsys::model::Shown::Idle);
        QCOMPARE(b.shown(k, PresenceBook::kValidMs + 1), synapsys::model::Shown::Offline);

        // Per device, the most present one shows.
        QVERIFY(b.note(k, QStringLiteral("dev1"), QStringLiteral("away"), 100000, 0));
        QVERIFY(b.note(k, QStringLiteral("dev2"), QStringLiteral("offline"), 100000, 0));
        QCOMPARE(b.shown(k, 10), synapsys::model::Shown::Idle);
        QVERIFY(b.note(k, QStringLiteral("dev3"), QStringLiteral("online"), 50000, 0));
        QCOMPARE(b.shown(k, 10), synapsys::model::Shown::Online);
        QCOMPARE(b.shown(k, 60000), synapsys::model::Shown::Idle);

        QVERIFY(!b.note(k, QStringLiteral("dev4"), QStringLiteral("dnd"), 100000, 0));
        QVERIFY(!b.note(k, QString(), QStringLiteral("online"), 100000, 0));

        // A flood of devices keeps no more than the cap.
        for (int i = 0; i < 100; ++i) QVERIFY(b.note(k, QStringLiteral("d%1").arg(i), QStringLiteral("offline"), 100000, 0));
        QVERIFY(b.shown(k, 10) != synapsys::model::Shown::Unknown);
    }

    // 17h review M3: presence keeps out of the way of real DMs (the account's 30 per 10 s).
    void presenceIsCoalescedAndPaced() {
        PresencePacer p;
        QCOMPARE(p.nextDue(0, 0), qint64(0));

        // A hundred friends told at once, then a flip back before most went: the latest state each, once.
        for (int i = 0; i < 100; ++i) p.queue(QStringLiteral("peer%1").arg(i), QStringLiteral("away"));
        for (int i = 0; i < 100; ++i) p.queue(QStringLiteral("peer%1").arg(i), QStringLiteral("online"));
        QCOMPARE(p.size(), 100);
        QCOMPARE(*p.queued(QStringLiteral("peer7")), QStringLiteral("online"));

        // Driven as the timer drives it: never more than 10 in any 10 s, never two closer than a second.
        QList<qint64> at;
        QSet<QString> told;
        qint64 now = 0;
        while (p.size() > 0 && now < 1000LL * 1000) {
            while (const auto s = p.take(now, 0)) {
                QCOMPARE(s->state, QStringLiteral("online"));
                QVERIFY(!told.contains(s->peer));
                told.insert(s->peer);
                at.append(now);
            }
            const qint64 due = p.nextDue(now, 0);
            QVERIFY(due == 0 || due > now);
            now = due == 0 ? now : due;
        }
        QCOMPARE(told.size(), 100);
        for (int i = 1; i < at.size(); ++i) QVERIFY(at[i] - at[i - 1] >= PresencePacer::kGapMs);
        for (int i = PresencePacer::kPerWindow; i < at.size(); ++i)
            QVERIFY(at[i] - at[i - PresencePacer::kPerWindow] >= PresencePacer::kWindowMs);

        // Real DMs first: each one this device sent in the window takes a presence's place; a full window holds them all.
        PresencePacer q;
        for (int i = 0; i < 20; ++i) q.queue(QStringLiteral("p%1").arg(i), QStringLiteral("online"));
        QCOMPARE(q.room(0, 6), PresencePacer::kPerWindow - 6);
        QVERIFY(!q.take(0, PresencePacer::kPerWindow));
        QVERIFY(q.nextDue(0, PresencePacer::kPerWindow) > 0);
        int sent = 0;
        for (qint64 t = 0; t < PresencePacer::kWindowMs; t += PresencePacer::kGapMs) sent += q.take(t, 6).has_value();
        QVERIFY(sent <= PresencePacer::kPerWindow - 6 + 1);

        // Dropped (blocked): nothing goes to them.
        q.drop(QStringLiteral("p19"));
        QVERIFY(!q.queued(QStringLiteral("p19")));
    }

    void oneDeviceRefreshes() {
        OwnDevices d;
        const QString a = QStringLiteral("aaaa"), b = QStringLiteral("bbbb");

        // Alone: this device refreshes.
        QVERIFY(d.refresher(b, QStringLiteral("online"), 0));

        // Both online: the smaller id refreshes; the other's offline at quit changes nothing anyone sees.
        d.note(a, QStringLiteral("online"), 60000, 0);
        QVERIFY(!d.refresher(b, QStringLiteral("online"), 10));
        QVERIFY(d.covered(b, QStringLiteral("online"), 10));

        // The other goes away: this one, more present, refreshes, and its offline would matter.
        d.note(a, QStringLiteral("away"), 60000, 20);
        QVERIFY(d.refresher(b, QStringLiteral("online"), 30));
        QVERIFY(!d.covered(b, QStringLiteral("online"), 30));
        QVERIFY(!d.refresher(b, QStringLiteral("offline"), 30));

        // Its word runs out (it quit without saying so): this one again, at the latest 25 minutes on.
        d.note(a, QStringLiteral("online"), 1000LL * 1000 * 1000, 40);
        QVERIFY(!d.refresher(b, QStringLiteral("online"), 50));
        QCOMPARE(d.nextExpiry(50), 40 + PresenceBook::kValidMs);
        QVERIFY(d.refresher(b, QStringLiteral("online"), 41 + PresenceBook::kValidMs));

        // Nothing from oneself counts, nor a state that is none.
        d.note(b, QStringLiteral("online"), 60000, 0);
        d.note(QStringLiteral("cccc"), QStringLiteral("dnd"), 60000, 0);
        QCOMPARE(OwnDevices::rankOf(QStringLiteral("dnd")), -1);
    }

    // 17h review M1: a contact link's keys are compared before anything is pinned.
    void aContactLinksKeysAreComparedFirst() {
        if (sodium_init() < 0) QSKIP("libsodium did not start");
        QByteArray dh(32, '\0'), sign(32, '\0'), other(32, '\0');
        randombytes_buf(dh.data(), static_cast<size_t>(dh.size()));
        randombytes_buf(sign.data(), static_cast<size_t>(sign.size()));
        randombytes_buf(other.data(), static_cast<size_t>(other.size()));
        const QByteArray pin = synapsys::network::contact::identityFingerprint(dh, sign);
        QVERIFY(!pin.isEmpty());

        QVERIFY(synapsys::network::contact::identityMatches(pin, dh, sign));
        QVERIFY(!synapsys::network::contact::identityMatches(pin, other, sign));
        QVERIFY(!synapsys::network::contact::identityMatches(pin, dh, other));
        QVERIFY(!synapsys::network::contact::identityMatches(QByteArray(), dh, sign));
        QVERIFY(!synapsys::network::contact::identityMatches(pin.left(pin.size() - 1), dh, sign));
    }
};

QTEST_MAIN(TestFriends)
#include "tst_friends.moc"
