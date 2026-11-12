/**
 * @file tst_syncwire.cpp
 * @brief The protocol-56 sync frames as the client builds and reads them (SyncWire.h, 17d-2).
 */

#include <QtTest>
#include <sodium.h>

#include "src/controllers/SyncWire.h"

using namespace synapsys::controller;
using synapsys::network::SyncCrypto;

namespace {
    const QString kDev = QStringLiteral("0123456789abcdef0123456789abcdef");

    QString b64(const QByteArray& b) { return QString::fromLatin1(b.toBase64()); }

    QJsonObject row(qint64 seq, int kind = 1, int blobBytes = 256 + 40) {
        return QJsonObject{ { "seq", seq }, { "skv", 1 }, { "tag", b64(QByteArray(32, 't')) }, { "kind", kind },
                            { "blob", b64(QByteArray(blobBytes, 'b')) }, { "device", kDev } };
    }
}

class TestSyncWire : public QObject {
    Q_OBJECT

private slots:
    void appendRequestShape() {
        syncwire::AppendEntry e;
        e.skv = 3;
        e.tag = QByteArray(32, 'x');
        e.once = true;
        e.kind = SyncCrypto::Kind::Message;
        e.blob = QByteArray(296, 'b');
        for (int i = 0; i < 20; ++i) e.pins << QStringLiteral("%1").arg(i, 32, 10, QLatin1Char('0'));
        syncwire::AppendEntry page;
        page.skv = 3;
        page.tag = QByteArray(32, 'y');
        page.kind = SyncCrypto::Kind::SnapshotPage;
        page.blob = QByteArray(296, 'p');
        page.compactionId = kDev;

        const QJsonArray entries = syncwire::appendRequest({ e, page }).value("entries").toArray();
        QCOMPARE(entries.size(), 2);
        const QJsonObject first = entries.at(0).toObject();
        QCOMPARE(first.value("skv").toInt(), 3);
        QVERIFY(first.value("once").toBool());
        QCOMPARE(first.value("kind").toInt(), 2);
        QCOMPARE(first.value("pins").toArray().size(), syncwire::kMaxEntryPins);   // never more than the server takes
        QVERIFY(!first.contains("compactionId"));
        const QJsonObject second = entries.at(1).toObject();
        QVERIFY(!second.contains("once"));
        QCOMPARE(second.value("compactionId").toString(), kDev);
    }

    void appendAnswer() {
        const auto a = syncwire::parseAppendAnswer(QJsonObject{
            { "status", "success" },
            { "results", QJsonArray{ QJsonObject{ { "seq", 5 } }, QJsonObject{ { "error", "EXISTS" } },
                                     QJsonObject{ { "seq", "6" }, { "missing", QJsonArray{ kDev, "nope" } } } } },
            { "used", 1000 }, { "cap", 2000 }, { "enabled", false } });
        QVERIFY(a.refusal.error.isEmpty());
        QCOMPARE(a.results.size(), 3);
        QCOMPARE(a.results.at(0).seq, 5);
        QCOMPARE(a.results.at(1).error, QStringLiteral("EXISTS"));
        QCOMPARE(a.results.at(2).seq, 6);
        QCOMPARE(a.results.at(2).missing, QStringList{ kDev });
        QCOMPARE(a.used, 1000);
        QCOMPARE(a.cap, 2000);
        QCOMPARE(a.enabled, std::optional<bool>(false));

        const auto refused = syncwire::parseAppendAnswer(QJsonObject{ { "error", "RATE_LIMITED" }, { "retryAfterSeconds", 7 } });
        QCOMPARE(refused.refusal.error, QStringLiteral("RATE_LIMITED"));
        QCOMPARE(refused.refusal.retryAfterSeconds, 7);
    }

    void readAnswerDropsMalformedRows() {
        QJsonObject wrongDevice = row(4);
        wrongDevice["device"] = "XYZ";
        const auto a = syncwire::parseReadAnswer(QJsonObject{
            { "entries", QJsonArray{ row(2), row(2), row(3, 9), row(5, 1, 100), wrongDevice, row(7, 3, 1024 * 1024 + 40) } },
            { "more", true }, { "used", 5 }, { "cap", 10 }, { "enabled", true } });
        // Duplicate seq, unknown kind, a size no bucket has, a bad device: four rows dropped.
        QCOMPARE(a.entries.size(), 2);
        QCOMPARE(a.malformed, 4);
        QCOMPARE(a.entries.at(0).seq, 2);
        QCOMPARE(a.entries.at(1).kind, SyncCrypto::Kind::SnapshotPage);
        QVERIFY(a.more);
        QCOMPARE(a.enabled, std::optional<bool>(true));

        const QJsonObject req = syncwire::readRequest(9, 1000);
        QCOMPARE(req.value("after").toInteger(), 9);
        QCOMPARE(req.value("max").toInt(), syncwire::kMaxReadEntries);
    }

    void compactionAndSwitch() {
        const auto begun = syncwire::parseCompactBegin(QJsonObject{ { "compactionId", kDev }, { "leaseSeconds", 600 } });
        QVERIFY(begun.refusal.error.isEmpty());
        QCOMPARE(begun.compactionId, kDev);
        QCOMPARE(syncwire::parseCompactBegin(QJsonObject{ { "compactionId", "short" } }).refusal.error, QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(syncwire::parseCompactBegin(QJsonObject{ { "error", "BUSY" }, { "retryAfterSeconds", 30 } }).refusal.retryAfterSeconds, 30);

        const QJsonObject commit = syncwire::compactCommitRequest(kDev, 10, { 11, 12 }, { kDev });
        QCOMPARE(commit.value("uptoSeq").toInteger(), 10);
        QCOMPARE(commit.value("pageSeqs").toArray().size(), 2);
        QCOMPARE(commit.value("unpin").toArray().size(), 1);
        QVERIFY(!syncwire::compactCommitRequest(kDev, 10, { 11 }, {}).contains("unpin"));

        const auto state = syncwire::parseStateAnswer(QJsonObject{ { "status", "success" }, { "enabled", false }, { "used", 3 }, { "cap", 4 } });
        QCOMPARE(state.enabled, std::optional<bool>(false));
        QCOMPARE(state.used, 3);
    }

    void catchUpFrames() {
        const auto offer = syncwire::parseOfferAnswer(QJsonObject{ { "status", "success" }, { "pairId", kDev }, { "toDeviceId", kDev } });
        QVERIFY(offer.refusal.error.isEmpty());
        QCOMPARE(offer.pairId, kDev);
        const auto offline = syncwire::parseOfferAnswer(QJsonObject{ { "error", "OFFLINE" }, { "toDeviceId", kDev } });
        QCOMPARE(offline.refusal.error, QStringLiteral("OFFLINE"));
        QCOMPARE(offline.toDeviceId, kDev);

        const auto paired = syncwire::parsePaired(QJsonObject{ { "pairId", kDev }, { "role", "giver" }, { "peerDeviceId", kDev } });
        QVERIFY(paired && !paired->asker);
        QVERIFY(!syncwire::parsePaired(QJsonObject{ { "pairId", kDev }, { "role", "boss" }, { "peerDeviceId", kDev } }));

        const auto msg = syncwire::parsePeerMessage(QJsonObject{ { "pairId", kDev }, { "payload", b64("abc") }, { "ack", 2 } });
        QVERIFY(msg);
        QCOMPARE(msg->payload, QByteArray("abc"));
        QCOMPARE(msg->ack, 2);
        QVERIFY(syncwire::parsePeerMessage(QJsonObject{ { "pairId", kDev }, { "payload", "***" } })->malformed);
        QVERIFY(!syncwire::parsePeerMessage(QJsonObject{ { "pairId", "x" } }));

        const QJsonObject out = syncwire::peerMessageRequest(kDev, "xy", 1);
        QCOMPARE(out.value("payload").toString(), b64("xy"));
        QCOMPARE(out.value("ack").toInt(), 1);
        QVERIFY(!syncwire::peerMessageRequest(kDev, QByteArray(), 0).contains("payload"));
    }
};

QTEST_GUILESS_MAIN(TestSyncWire)
#include "tst_syncwire.moc"
