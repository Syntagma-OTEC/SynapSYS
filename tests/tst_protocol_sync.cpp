/**
 * @file tst_protocol_sync.cpp
 * @brief Protocol part: the sync log (protocol 56) — append, read, once, caps, compaction, pins, the switch, the catch-up relay.
 *
 * The server never opens an entry, so the blobs here are random bytes of
 * the sizes a seal makes (a bucket plus 40); only their shape and the
 * server's own rules are under test.
 */

#include "support/ProtocolCase.h"

namespace {
    /** @brief A sealed size: one of the buckets plus nonce and tag. */
    constexpr int kSmallBlob = 256 + 40;
    constexpr int kLargestBlob = 1024 * 1024 + 40;

    QString b64(const QByteArray& b) { return QString::fromLatin1(b.toBase64()); }
}

class TestProtocolSync : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolSync() : ProtocolCase(Setup::Owner) {
        // The smallest cap the server takes, so a case can fill it.
        envOverrides_.insert(QStringLiteral("MAX_SYNC_LOG_MB"), QStringLiteral("16"));
    }

private:
    /** @brief A throwaway account with its test record, so its devices can be named. */
    bool throwaway(const QString& prefix, QString* id, QString* name = nullptr, QString* pass = nullptr) {
        QString n, p;
        if (!registerThrowaway(prefix, &n, &p, id)) return false;
        rememberDmAccount(*id, n, p);
        if (name) *name = n;
        if (pass) *pass = p;
        return true;
    }

    /** @brief Logs @p c in as the account of @p userId and names its device @p k. */
    bool device(ProtocolClient& c, const QString& userId, int k) {
        const DmAccount& a = dmAccount(userId);
        Frame f;
        if (!login(c, a.user, a.pass, &f)) return false;
        QString why;
        if (!bindDevice(c, userId, k, &why)) {
            qWarning() << "could not name the device:" << why;
            return false;
        }
        c.collect(300);
        c.forget();
        return true;
    }

    static QByteArray tagOf(const QString& name) {
        QByteArray tag(32, 0);
        const QByteArray in = name.toUtf8();
        crypto_generichash(reinterpret_cast<unsigned char*>(tag.data()), 32, reinterpret_cast<const unsigned char*>(in.constData()),
                           static_cast<unsigned long long>(in.size()), nullptr, 0);
        return tag;
    }

    static QJsonObject entry(const QString& tagName, int kind, bool once = false, int blobBytes = kSmallBlob,
                             const QStringList& pins = {}, const QString& compactionId = {}) {
        QJsonObject e{ {"skv", 1}, {"tag", b64(tagOf(tagName))}, {"kind", kind}, {"blob", b64(randomBlob(blobBytes))} };
        if (once) e["once"] = true;
        if (!pins.isEmpty()) e["pins"] = QJsonArray::fromStringList(pins);
        if (!compactionId.isEmpty()) e["compactionId"] = compactionId;
        return e;
    }

    /** @brief One APPEND and its answer. */
    static Frame append(ProtocolClient& c, const QJsonArray& entries) {
        c.send(MAGIC_SYNC_APPEND, { {"entries", entries} });
        Frame f;
        if (!c.await(MAGIC_SYNC_APPEND_RESPONSE, &f, 15000)) f.payload = { {"error", "NO_ANSWER"} };
        return f;
    }

    static QJsonArray results(const Frame& f) { return f.payload.value("results").toArray(); }

    static qint64 seqAt(const Frame& f, int i) {
        return static_cast<qint64>(results(f).at(i).toObject().value("seq").toDouble());
    }

    static QString errorAt(const Frame& f, int i) { return results(f).at(i).toObject().value("error").toString(); }

    /** @brief Every entry after @p after, following more. */
    static QJsonArray readAll(ProtocolClient& c, qint64 after, Frame* last = nullptr) {
        QJsonArray all;
        for (int guard = 0; guard < 200; ++guard) {
            c.send(MAGIC_SYNC_READ, { {"after", after}, {"max", 256} });
            Frame f;
            if (!c.await(MAGIC_SYNC_READ_RESPONSE, &f, 15000) || f.status != 0) break;
            if (last) *last = f;
            const QJsonArray page = f.payload.value("entries").toArray();
            for (const QJsonValue& v : page) {
                all.append(v);
                after = static_cast<qint64>(v.toObject().value("seq").toDouble());
            }
            if (!f.payload.value("more").toBool() || page.isEmpty()) break;
        }
        return all;
    }

    static Frame setEnabled(ProtocolClient& c, bool on) {
        c.send(MAGIC_SYNC_SET_ENABLED, { {"enabled", on} });
        Frame f;
        c.await(MAGIC_SYNC_SET_ENABLED_RESPONSE, &f);
        return f;
    }

private slots:
    void appendThenReadInOrder() {
        REQUIRE_SERVER();
        QString id;
        QVERIFY(throwaway(QStringLiteral("syncrw"), &id));
        ProtocolClient c;
        QVERIFY(device(c, id, 0));

        const Frame f = append(c, { entry("item:a", 1), entry("item:b", 1), entry("msg:1", 2, true) });
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(results(f).size(), 3);
        QVERIFY(seqAt(f, 0) > 0);
        QVERIFY(seqAt(f, 1) > seqAt(f, 0));
        QVERIFY(seqAt(f, 2) > seqAt(f, 1));
        QVERIFY(f.payload.value("used").toDouble() >= 3 * kSmallBlob);
        QCOMPARE(f.payload.value("cap").toDouble(), 16.0 * 1024 * 1024);
        QVERIFY(f.payload.value("enabled").toBool());

        Frame last;
        const QJsonArray all = readAll(c, 0, &last);
        QCOMPARE(all.size(), 3);
        for (int i = 0; i < 3; ++i) {
            const QJsonObject e = all.at(i).toObject();
            QCOMPARE(static_cast<qint64>(e.value("seq").toDouble()), seqAt(f, i));
            QCOMPARE(e.value("device").toString(), c.deviceId);
            QCOMPARE(QByteArray::fromBase64(e.value("blob").toString().toLatin1()).size(), kSmallBlob);
            QCOMPARE(e.value("skv").toInt(), 1);
        }
        QCOMPARE(all.at(2).toObject().value("kind").toInt(), 2);
        QVERIFY(!last.payload.value("more").toBool());
        QVERIFY(last.payload.value("enabled").toBool());

        // After a seq, only what came later.
        QCOMPARE(readAll(c, seqAt(f, 1)).size(), 1);
    }

    void onceEntriesAreRefusedTwice() {
        REQUIRE_SERVER();
        QString id;
        QVERIFY(throwaway(QStringLiteral("synconce"), &id));
        ProtocolClient c, d;
        QVERIFY(device(c, id, 0));
        QVERIFY(device(d, id, 1));

        // In one frame, and from another device later: the second copy is EXISTS.
        Frame f = append(c, { entry("msg:x", 2, true), entry("msg:x", 2, true) });
        QVERIFY(seqAt(f, 0) > 0);
        QCOMPARE(errorAt(f, 1), QStringLiteral("EXISTS"));
        f = append(d, { entry("msg:x", 2, true) });
        QCOMPARE(errorAt(f, 0), QStringLiteral("EXISTS"));

        // Items (and edits) may repeat their tag.
        f = append(d, { entry("item:k", 1), entry("item:k", 1), entry("edit:x", 2, false) , entry("edit:x", 2, false) });
        for (int i = 0; i < 4; ++i) QVERIFY2(seqAt(f, i) > 0, qPrintable(errorAt(f, i)));
    }

    void shapesAreChecked() {
        REQUIRE_SERVER();
        QString id;
        QVERIFY(throwaway(QStringLiteral("syncfmt"), &id));
        ProtocolClient c;
        QVERIFY(device(c, id, 0));

        // Each entry on its own: no bucket size, a once page, pins on an item, a compaction id on an item.
        QJsonObject noBucket = entry("a", 1);
        noBucket["blob"] = b64(randomBlob(300));
        QJsonObject badKind = entry("b", 1);
        badKind["kind"] = 9;
        Frame f = append(c, { noBucket, entry("c", 3, true), entry("d", 1, false, kSmallBlob, { newTestDeviceId() }),
                              entry("e", 1, false, kSmallBlob, {}, newTestDeviceId()), badKind, entry("ok", 1) });
        QCOMPARE(f.status, quint8(0));
        for (int i = 0; i < 5; ++i) QCOMPARE(errorAt(f, i), QStringLiteral("INVALID_FORMAT"));
        QVERIFY(seqAt(f, 5) > 0);

        // A page outside a compaction.
        f = append(c, { entry("p", 3) });
        QCOMPARE(errorAt(f, 0), QStringLiteral("NO_COMPACTION"));

        // Too many entries, or more than 2816 KiB of blobs, refuse the frame whole.
        QJsonArray many;
        for (int i = 0; i < 65; ++i) many.append(entry(QStringLiteral("m%1").arg(i), 1));
        f = append(c, many);
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        // Two of the largest and three of 256 KiB: 2816 KiB and 200 bytes, still under the 4 MiB frame as base64.
        f = append(c, { entry("big1", 1, false, kLargestBlob), entry("big2", 1, false, kLargestBlob),
                        entry("q1", 1, false, 256 * 1024 + 40), entry("q2", 1, false, 256 * 1024 + 40),
                        entry("q3", 1, false, 256 * 1024 + 40) });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // A device not linked writes and reads nothing.
        ProtocolClient fresh;
        Frame login_;
        const DmAccount& a = dmAccount(id);
        QVERIFY(login(fresh, a.user, a.pass, &login_));
        QCOMPARE(hello(fresh, newTestDeviceId()), QStringLiteral("unlinked"));
        fresh.collect(300);
        fresh.forget();
        f = append(fresh, { entry("z", 1) });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DEVICE_NOT_LINKED"));
    }

    void theOtherDevicesAreTold() {
        REQUIRE_SERVER();
        QString id;
        QVERIFY(throwaway(QStringLiteral("syncpush"), &id));
        ProtocolClient c, d;
        QVERIFY(device(c, id, 0));
        QVERIFY(device(d, id, 1));

        const Frame f = append(c, { entry("i1", 1), entry("i2", 1) });
        Frame pushed;
        QVERIFY(d.await(MAGIC_SYNC_APPENDED, &pushed, 5000));
        QCOMPARE(pushed.payload.value("device").toString(), c.deviceId);
        QCOMPARE(static_cast<qint64>(pushed.payload.value("seq").toDouble()), seqAt(f, 1));

        // The writer itself is not told.
        c.collect(1500);
        QVERIFY(!c.sawAny(MAGIC_SYNC_APPENDED));
    }

    void pinsKeepTheAccountsDmFiles() {
        REQUIRE_SERVER();
        QString idA, idB;
        QVERIFY(throwaway(QStringLiteral("syncpinA"), &idA));
        QVERIFY(throwaway(QStringLiteral("syncpinB"), &idB));
        ProtocolClient a, b;
        QVERIFY(device(a, idA, 0));
        QVERIFY(device(b, idB, 0));

        // A DM file goes only into an accepted conversation.
        QVERIFY(establishDmSession(a, b, idA, idB));
        a.collect(300); a.forget();

        QString error;
        const QString file = uploadBlob(a, randomBlob(5000), idB, &error);
        QVERIFY2(!file.isEmpty(), qPrintable(error));
        const QString other = newTestDeviceId();

        // The account's own DM file is taken; an id it has nothing to do with is listed as missing.
        Frame f = append(a, { entry("msg:pinned", 2, true, kSmallBlob, { file, other }) });
        QVERIFY(seqAt(f, 0) > 0);
        QCOMPARE(results(f).at(0).toObject().value("missing").toArray(), QJsonArray{ other });
        QVERIFY(f.payload.value("used").toDouble() >= kSmallBlob + 5000);

        // Pins on an item are not a thing.
        f = append(a, { entry("item:pins", 1, false, kSmallBlob, { file }) });
        QCOMPARE(errorAt(f, 0), QStringLiteral("INVALID_FORMAT"));
    }

    void theSwitchDeletesMessagesAndPins() {
        REQUIRE_SERVER();
        QString idA, idB;
        QVERIFY(throwaway(QStringLiteral("syncoffA"), &idA));
        QVERIFY(throwaway(QStringLiteral("syncoffB"), &idB));
        ProtocolClient a, b;
        QVERIFY(device(a, idA, 0));
        QVERIFY(device(b, idB, 0));
        QVERIFY(establishDmSession(a, b, idA, idB));
        a.collect(300); a.forget();

        QString error;
        const QString file = uploadBlob(a, randomBlob(4000), idB, &error);
        QVERIFY2(!file.isEmpty(), qPrintable(error));

        Frame f = append(a, { entry("item:keep", 1), entry("msg:go", 2, true, kSmallBlob, { file }), entry("stub:x", 4) });
        for (int i = 0; i < 3; ++i) QVERIFY(seqAt(f, i) > 0);

        // Off: message entries and pins go; items and stubs stay; message entries are refused.
        f = setEnabled(a, false);
        QCOMPARE(f.status, quint8(0));
        QVERIFY(!f.payload.value("enabled").toBool());
        QVERIFY(f.payload.value("used").toDouble() < kSmallBlob * 3 + 4000);
        const QJsonArray left = readAll(a, 0);
        QCOMPARE(left.size(), 2);
        for (const QJsonValue& v : left) QVERIFY(v.toObject().value("kind").toInt() != 2);
        f = append(a, { entry("msg:later", 2, true), entry("item:later", 1) });
        QCOMPARE(errorAt(f, 0), QStringLiteral("DISABLED"));
        QVERIFY(seqAt(f, 1) > 0);
        QVERIFY(!f.payload.value("enabled").toBool());

        Frame read;
        readAll(a, 0, &read);
        QVERIFY(!read.payload.value("enabled").toBool());

        // On again.
        f = setEnabled(a, true);
        QVERIFY(f.payload.value("enabled").toBool());
        f = append(a, { entry("msg:again", 2, true) });
        QVERIFY(seqAt(f, 0) > 0);
    }

    void compactionReplacesWhatItFolds() {
        REQUIRE_SERVER();
        QString id;
        QVERIFY(throwaway(QStringLiteral("syncfold"), &id));
        ProtocolClient c, d;
        QVERIFY(device(c, id, 0));
        QVERIFY(device(d, id, 1));

        Frame f = append(c, { entry("i1", 1), entry("i2", 1), entry("m1", 2, true) });
        const qint64 upto = seqAt(f, 2);

        // One compaction at a time.
        c.send(MAGIC_SYNC_COMPACT_BEGIN, {});
        QVERIFY(c.await(MAGIC_SYNC_COMPACT_BEGIN_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        const QString compaction = f.payload.value("compactionId").toString();
        QCOMPARE(compaction.size(), 32);
        QCOMPARE(f.payload.value("leaseSeconds").toInt(), 600);
        d.send(MAGIC_SYNC_COMPACT_BEGIN, {});
        QVERIFY(d.await(MAGIC_SYNC_COMPACT_BEGIN_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BUSY"));
        QVERIFY(f.payload.value("retryAfterSeconds").toInt() > 0);

        // Pages only from the holder, never once; pending pages are not read yet.
        f = append(d, { entry("snap:0", 3, false, kSmallBlob, {}, compaction) });
        QCOMPARE(errorAt(f, 0), QStringLiteral("NO_COMPACTION"));
        f = append(c, { entry("snap:0", 3, false, kSmallBlob, {}, compaction) });
        const qint64 page = seqAt(f, 0);
        QVERIFY(page > upto);
        QCOMPARE(readAll(d, 0).size(), 3);

        // A commit that would keep nothing of the pages is refused; the right one replaces the entries.
        c.send(MAGIC_SYNC_COMPACT_COMMIT, { {"compactionId", compaction}, {"uptoSeq", page}, {"pageSeqs", QJsonArray{ page }} });
        QVERIFY(c.await(MAGIC_SYNC_COMPACT_COMMIT_RESPONSE, &f));
        QVERIFY(f.status != 0);
        c.send(MAGIC_SYNC_COMPACT_COMMIT, { {"compactionId", compaction}, {"uptoSeq", upto}, {"pageSeqs", QJsonArray{ page }} });
        QVERIFY(c.await(MAGIC_SYNC_COMPACT_COMMIT_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("deleted").toInt(), 3);

        // The committed pages move past the log's end: their seqs are the answer's, none below the old next seq.
        const QJsonArray committed = f.payload.value("pageSeqs").toArray();
        QCOMPARE(committed.size(), 1);
        const qint64 oldNext = page + 1;
        for (const QJsonValue& s : committed) QVERIFY(static_cast<qint64>(s.toDouble()) >= oldNext);
        const qint64 moved = static_cast<qint64>(committed.at(0).toDouble());

        const QJsonArray after = readAll(d, 0);
        QCOMPARE(after.size(), 1);
        QCOMPARE(after.at(0).toObject().value("kind").toInt(), 3);
        QCOMPARE(static_cast<qint64>(after.at(0).toObject().value("seq").toDouble()), moved);

        // Folded once rows are gone: the tag can come again.
        f = append(d, { entry("m1", 2, true) });
        QVERIFY(seqAt(f, 0) > 0);

        // The lease is free again.
        d.send(MAGIC_SYNC_COMPACT_BEGIN, {});
        QVERIFY(d.await(MAGIC_SYNC_COMPACT_BEGIN_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
    }

    void theCapRefusesWithLogFull() {
        REQUIRE_SERVER();
        QString id;
        QVERIFY(throwaway(QStringLiteral("synccap"), &id));
        ProtocolClient c;
        QVERIFY(device(c, id, 0));

        // 16 MiB in entries of 1 MiB, two a frame, until the server says it is full.
        QString last;
        qint64 used = 0, cap = 0;
        for (int i = 0; i < 12 && last != QLatin1String("LOG_FULL"); ++i) {
            const Frame f = append(c, { entry(QStringLiteral("big%1a").arg(i), 1, false, kLargestBlob),
                                        entry(QStringLiteral("big%1b").arg(i), 1, false, kLargestBlob) });
            QCOMPARE(f.status, quint8(0));
            for (int k = 0; k < 2; ++k)
                if (!errorAt(f, k).isEmpty()) last = errorAt(f, k);
            used = static_cast<qint64>(f.payload.value("used").toDouble());
            cap = static_cast<qint64>(f.payload.value("cap").toDouble());
            QVERIFY(used <= cap);
        }
        QCOMPARE(last, QStringLiteral("LOG_FULL"));
        QCOMPARE(cap, 16LL * 1024 * 1024);

        // A small entry still fits where a large one does not.
        const Frame little = append(c, { entry("small", 1) });
        QVERIFY(seqAt(little, 0) > 0 || errorAt(little, 0) == QLatin1String("LOG_FULL"));
    }

    void theCatchUpRelayPairsTwoDevices() {
        REQUIRE_SERVER();
        QString id;
        QVERIFY(throwaway(QStringLiteral("syncpeer"), &id));
        ProtocolClient asker, giver;
        QVERIFY(device(asker, id, 0));
        QVERIFY(device(giver, id, 1));
        Frame f;

        // To a device not online: OFFLINE; to oneself: refused.
        asker.send(MAGIC_SYNC_PEER_OFFER, { {"toDeviceId", newTestDeviceId()} });
        QVERIFY(asker.await(MAGIC_SYNC_PEER_OFFER_RESPONSE, &f));
        QVERIFY(f.status != 0);
        asker.send(MAGIC_SYNC_PEER_OFFER, { {"toDeviceId", asker.deviceId} });
        QVERIFY(asker.await(MAGIC_SYNC_PEER_OFFER_RESPONSE, &f));
        QVERIFY(f.status != 0);

        asker.send(MAGIC_SYNC_PEER_OFFER, { {"toDeviceId", giver.deviceId} });
        QVERIFY(asker.await(MAGIC_SYNC_PEER_OFFER_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        const QString pair = f.payload.value("pairId").toString();
        QCOMPARE(f.payload.value("toDeviceId").toString(), giver.deviceId);
        Frame pa, pg;
        QVERIFY(asker.await(MAGIC_SYNC_PEER_PAIRED, &pa));
        QVERIFY(giver.await(MAGIC_SYNC_PEER_PAIRED, &pg));
        QCOMPARE(pa.payload.value("role").toString(), QStringLiteral("asker"));
        QCOMPARE(pg.payload.value("role").toString(), QStringLiteral("giver"));
        QCOMPARE(pa.payload.value("pairId").toString(), pair);
        QCOMPARE(pg.payload.value("peerDeviceId").toString(), asker.deviceId);

        // Relayed verbatim with its pair id; the acknowledgement goes back.
        const QString payload = b64(randomBlob(2000));
        asker.send(MAGIC_SYNC_PEER_MSG, { {"pairId", pair}, {"payload", payload} });
        QVERIFY(giver.await(MAGIC_SYNC_PEER_MSG, &f));
        QCOMPARE(f.payload.value("pairId").toString(), pair);
        QCOMPARE(f.payload.value("payload").toString(), payload);
        giver.send(MAGIC_SYNC_PEER_MSG, { {"pairId", pair}, {"ack", 1} });
        QVERIFY(asker.await(MAGIC_SYNC_PEER_MSG, &f));
        QCOMPARE(f.payload.value("ack").toInt(), 1);

        // Eight unacknowledged are fine; a ninth ends the pair for both.
        for (int i = 0; i < 8; ++i) giver.send(MAGIC_SYNC_PEER_MSG, { {"pairId", pair}, {"payload", b64(randomBlob(64))} });
        asker.collect(500);
        giver.send(MAGIC_SYNC_PEER_MSG, { {"pairId", pair}, {"payload", b64(randomBlob(64))} });
        QVERIFY(giver.await(MAGIC_SYNC_PEER_END, &f));
        QCOMPARE(f.payload.value("reason").toString(), QStringLiteral("FLOW_CONTROL"));
        QVERIFY(asker.await(MAGIC_SYNC_PEER_END, &f));
        QCOMPARE(f.payload.value("pairId").toString(), pair);

        // A new pair, ended from one side: the other is told why.
        asker.forget();
        giver.forget();
        asker.send(MAGIC_SYNC_PEER_OFFER, { {"toDeviceId", giver.deviceId} });
        QVERIFY(asker.await(MAGIC_SYNC_PEER_PAIRED, &pa));
        QVERIFY(giver.await(MAGIC_SYNC_PEER_PAIRED, &pg));
        const QString second = pa.payload.value("pairId").toString();
        QVERIFY(second != pair);
        asker.send(MAGIC_SYNC_PEER_END, { {"pairId", second}, {"reason", "DONE"} });
        QVERIFY(giver.await(MAGIC_SYNC_PEER_END, &f));
        QCOMPARE(f.payload.value("pairId").toString(), second);
        QCOMPARE(f.payload.value("reason").toString(), QStringLiteral("DONE"));

        // A payload for a pair that is over: NOT_PAIRED.
        asker.send(MAGIC_SYNC_PEER_MSG, { {"pairId", second}, {"payload", payload} });
        QVERIFY(asker.await(MAGIC_SYNC_PEER_END, &f));
        QCOMPARE(f.payload.value("reason").toString(), QStringLiteral("NOT_PAIRED"));
    }
};

QTEST_MAIN(TestProtocolSync)
#include "tst_protocol_sync.moc"
