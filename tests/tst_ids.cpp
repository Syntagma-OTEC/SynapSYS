/**
 * @file tst_ids.cpp
 * @brief Every place that reads a user id takes the one written form, and every one refuses "007".
 * @author SashexSRB
 */
#include <QtTest>
#include <QJsonValue>
#include <sodium.h>

#include "src/controllers/dm/DmWire.h"
#include "src/controllers/friends/FriendsStore.h"
#include "src/controllers/hub/HubWire.h"
#include "src/model/Ids.h"
#include "src/network/BlockedUsers.h"
#include "src/network/KeyLog.h"
#include "src/network/LocalVault.h"
#include "src/network/PeerRef.h"
#include "src/utils/DmControl.h"
#include "src/voice/CallPeers.h"

using namespace synapsys;
using namespace synapsys::network;

class TestIds : public QObject {
    Q_OBJECT

    const QString kTag = QStringLiteral("0123456789abcdef0123456789abcdef");

    // Ids no server writes: a leading zero, zero, too long, past 64 bits, signs, spaces, other digits.
    static QStringList offIds() {
        return { QStringLiteral("007"), QStringLiteral("0"), QStringLiteral("00"), QString(),
                 QStringLiteral("123456789012345678901"), QStringLiteral("18446744073709551616"),
                 QStringLiteral("99999999999999999999"), QStringLiteral("+7"), QStringLiteral("-7"),
                 QStringLiteral(" 7"), QStringLiteral("7 "), QString::fromUtf8("\xef\xbc\x97"), QStringLiteral("7a") };
    }

    static QStringList goodIds() {
        return { QStringLiteral("7"), QStringLiteral("10"), QStringLiteral("18446744073709551615") };
    }

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
    }

    void theRule() {
        for (const QString& id : offIds()) QVERIFY2(!model::ids::isUserId(id), qPrintable(id));
        for (const QString& id : goodIds()) QVERIFY2(model::ids::isUserId(id), qPrintable(id));
    }

    // "007" and an overlong id fed to each place that reads a user id: none takes them.
    void everyEntryPointRefuses() {
        for (const QString& id : offIds()) {
            const QByteArray what = id.toUtf8();
            QVERIFY2(!peer::isKey(id), what);
            QVERIFY2(peer::remoteKey(kTag, id).isEmpty(), what);
            QVERIFY2(!peer::isKey(QLatin1Char('r') + kTag + QLatin1Char('-') + id), what);
            QVERIFY2(peer::numericId(id) == 0, what);
            QVERIFY2((PeerRef{ {}, id, {} }.key({}).isEmpty()), what);
            QVERIFY2(!controller::dmwire::isPeer(id), what);
            QVERIFY2(!LocalVault::isPeerId(id), what);
            QVERIFY2(controller::hubwire::userIdOf(QJsonValue(id)).isEmpty(), what);
            QVERIFY2(!controller::friends::isPersonId(id), what);
            QVERIFY2(!keylog::userIdOf(id).has_value(), what);
            QVERIFY2(voice::callpeers::keyOfIdentity(QLatin1Char('u') + id).isEmpty(), what);

            QString peerUserId;
            bool accepted = false;
            const QString answered = utils::DmControl::requestAnsweredPrefix() + id + QStringLiteral(":accept");
            QVERIFY2(!utils::DmControl::parseRequestAnswered(answered, peerUserId, accepted), what);

            BlockedUsers::instance().apply(id, true, 1);
            QVERIFY2(!BlockedUsers::instance().contains(id), what);
        }
    }

    void everyEntryPointTakesTheWrittenForm() {
        for (const QString& id : goodIds()) {
            const QByteArray what = id.toUtf8();
            QVERIFY2(peer::isKey(id), what);
            QCOMPARE(peer::userIdOf(peer::remoteKey(kTag, id)), id);
            QCOMPARE(PeerRef({ {}, id, {} }).key({}), id);
            QVERIFY2(controller::dmwire::isPeer(id), what);
            QVERIFY2(LocalVault::isPeerId(id), what);
            QCOMPARE(controller::hubwire::userIdOf(QJsonValue(id)), id);
            QVERIFY2(controller::friends::isPersonId(id), what);
            QVERIFY2(keylog::userIdOf(id).has_value(), what);
            QCOMPARE(voice::callpeers::keyOfIdentity(QLatin1Char('u') + id), id);
        }
    }

    // A block is found by the number a home model carries and by a PeerRef, never under a second spelling.
    void oneBlockKeyPerPerson() {
        auto& blocks = BlockedUsers::instance();
        blocks.apply(QStringLiteral("42"), true, 1);

        QVERIFY(blocks.isBlocked(quint64(42)));
        QVERIFY(blocks.isBlocked(PeerRef{ {}, QStringLiteral("42"), {} }));
        QVERIFY(!blocks.isBlocked(PeerRef{ {}, QStringLiteral("042"), {} }));
        QVERIFY(!blocks.contains(QStringLiteral("042")));

        blocks.apply(QStringLiteral("42"), false, 0);
        QVERIFY(!blocks.isBlocked(quint64(42)));
    }

    void hexIds() {
        QVERIFY(model::ids::isHexId(kTag));
        QVERIFY(model::ids::isDeviceId(kTag));
        QVERIFY(model::ids::isTag(kTag));
        QVERIFY(!model::ids::isHexId(kTag.toUpper()));
        QVERIFY(!model::ids::isHexId(kTag.left(31)));
        QVERIFY(!model::ids::isHexId(kTag + QLatin1Char('0')));
        QVERIFY(!model::ids::isHexId(kTag.left(31) + QLatin1Char('g')));
        QVERIFY(model::ids::isLowerHex(kTag + kTag, 64));
    }
};

QTEST_GUILESS_MAIN(TestIds)
#include "tst_ids.moc"
