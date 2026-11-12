/**
 * @file tst_protocol_sync.cpp
 * @brief Protocol part: the sync log (protocol 56) — append, read, once, caps, compaction, pins, the switch, the catch-up relay;
 *        and recovery on any device (protocol 57) — the codes' wraps and their set id, BACKUP_CODE_OPEN, the admitted
 *        list (with a device making room), linked-only code writers, codes cleared with their writer.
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

    // --- Recovery on any device (protocol 57) ---------------------------------------------

    /** @brief Eight wraps of the shapes a client makes: 16-byte salts, 72-byte blobs. The server opens none. */
    static QJsonArray randomWraps() {
        QJsonArray wraps;
        for (int i = 0; i < 8; ++i) wraps.append(QJsonObject{ {"salt", b64(randomBlob(16))}, {"blob", b64(randomBlob(72))} });
        return wraps;
    }

    static QJsonObject randomKeyring(quint32 version, int bytes = 300) {
        return { {"version", static_cast<qint64>(version)}, {"blob", b64(randomBlob(bytes))} };
    }

    /** @brief A throwaway with its verifiers known, and its record. */
    bool coded(const QString& prefix, QString* id, QStringList* verifiers, QString* accountId = nullptr) {
        QString n, p;
        if (!registerThrowaway(prefix, &n, &p, id, verifiers, nullptr, accountId)) return false;
        rememberDmAccount(*id, n, p);
        return true;
    }

    static Frame regenerate(ProtocolClient& c, const QString& current, const QStringList& verifiers,
                            const QJsonValue& wraps = QJsonValue(), const QJsonValue& keyring = QJsonValue()) {
        QJsonObject body{ {"current", current}, {"verifiers", QJsonArray::fromStringList(verifiers)} };
        if (!wraps.isUndefined() && !wraps.isNull()) body["wraps"] = wraps;
        if (!keyring.isUndefined() && !keyring.isNull()) body["keyring"] = keyring;
        c.send(MAGIC_BACKUP_REGENERATE, body);
        Frame f;
        if (!c.await(MAGIC_BACKUP_REGENERATE_RESPONSE, &f)) f.payload = { {"error", "NO_ANSWER"} };
        return f;
    }

    static Frame openCode(ProtocolClient& c, const QString& verifier) {
        c.send(MAGIC_BACKUP_CODE_OPEN, { {"verifier", verifier} });
        Frame f;
        if (!c.await(MAGIC_BACKUP_CODE_OPEN_RESPONSE, &f)) f.payload = { {"error", "NO_ANSWER"} };
        return f;
    }

    static QStringList freshVerifiers() {
        QStringList out;
        verifierSet(&out);
        return out;
    }

    /** @brief The account's list as the server holds it: version and devices. */
    static bool listOf(ProtocolClient& c, const QString& userId, quint32* version, QStringList* devices) {
        c.send(MAGIC_DEVICE_LIST_FETCH, { {"userId", userId} });
        Frame f;
        if (!c.await(MAGIC_DEVICE_LIST_FETCH_RESPONSE, &f) || f.status != 0) return false;
        *version = static_cast<quint32>(f.payload.value("version").toInteger());
        devices->clear();
        for (const QJsonValue& v : f.payload.value("devices").toArray()) *devices << v.toString();
        return true;
    }

    /**
     * @brief The server's id of a set of codes (CODE_WRAPS_SET setId), base64: BLAKE2b-256 over
     *        "SynapSYS/codes/set/v1\0" and "b2:" + hex(BLAKE2b-256(verifier)) + "\n" per code, in order.
     */
    static QString setIdOf(const QStringList& verifiers) {
        QByteArray input = QByteArrayLiteral("SynapSYS/codes/set/v1") + '\0';
        for (const QString& v : verifiers) {
            const QByteArray raw = QByteArray::fromHex(v.toLatin1());
            QByteArray d(32, 0);
            crypto_generichash(reinterpret_cast<unsigned char*>(d.data()), 32, reinterpret_cast<const unsigned char*>(raw.constData()),
                               static_cast<unsigned long long>(raw.size()), nullptr, 0);
            input += QByteArrayLiteral("b2:") + d.toHex() + '\n';
        }
        QByteArray id(32, 0);
        crypto_generichash(reinterpret_cast<unsigned char*>(id.data()), 32, reinterpret_cast<const unsigned char*>(input.constData()),
                           static_cast<unsigned long long>(input.size()), nullptr, 0);
        return b64(id);
    }

    /** @brief CODE_WRAPS_SET for the set @p verifiers, and its answer. */
    static Frame setWraps(ProtocolClient& c, const QStringList& verifiers, const QJsonArray& wraps, const QJsonObject& keyring) {
        c.send(MAGIC_CODE_WRAPS_SET, { {"wraps", wraps}, {"keyring", keyring}, {"setId", setIdOf(verifiers)} });
        Frame f;
        if (!c.await(MAGIC_CODE_WRAPS_SET_RESPONSE, &f)) f.payload = { {"error", "NO_ANSWER"} };
        return f;
    }

    /** @brief A publish from a linked device, and its answer (codesCleared and all). */
    Frame publishFrame(ProtocolClient& c, const QJsonObject& list, const QStringList& removed = {}) {
        QJsonObject body = list;
        if (!removed.isEmpty()) body["removed"] = QJsonArray::fromStringList(removed);
        c.send(MAGIC_DEVICE_LIST_PUBLISH, body);
        Frame f;
        if (!c.await(MAGIC_DEVICE_LIST_PUBLISH_RESPONSE, &f)) f.payload = { {"error", "NO_ANSWER"} };
        return f;
    }

    /** @brief A publish with an admit token; empty on success, the error otherwise. */
    static QString publishAdmitted(ProtocolClient& c, const QJsonObject& list, const QString& admit,
                                   const QStringList& removed = {}, Frame* out = nullptr) {
        QJsonObject body = list;
        body["admit"] = admit;
        if (!removed.isEmpty()) body["removed"] = QJsonArray::fromStringList(removed);
        c.send(MAGIC_DEVICE_LIST_PUBLISH, body);
        Frame f;
        if (!c.await(MAGIC_DEVICE_LIST_PUBLISH_RESPONSE, &f)) return QStringLiteral("NO_ANSWER");
        if (out) *out = f;
        return f.status == 0 ? QString() : f.payload.value("error").toString();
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
    // --- Recovery on any device (protocol 57) ---

    void regenerateWantsWrapsOnceTheAccountHasAList() {
        REQUIRE_SERVER();
        QString id;
        QStringList verifiers;
        QVERIFY(coded(QStringLiteral("cwreg"), &id, &verifiers));
        const QString pass = dmAccount(id).pass;

        // Before any device list: a set without wraps is still taken (registration's path).
        ProtocolClient bare;
        Frame f;
        QVERIFY(login(bare, dmAccount(id).user, pass, &f));
        QCOMPARE(regenerate(bare, pass, freshVerifiers()).status, quint8(0));
        bare.close();

        // With a list: wraps and keyring both, or nothing changes.
        ProtocolClient c;
        QVERIFY(device(c, id, 0));
        QCOMPARE(regenerate(c, pass, freshVerifiers()).payload.value("error").toString(), QStringLiteral("WRAPS_REQUIRED"));
        QCOMPARE(regenerate(c, pass, freshVerifiers(), randomWraps()).payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));
        QJsonArray seven = randomWraps();
        seven.removeLast();
        QVERIFY(regenerate(c, pass, freshVerifiers(), seven, randomKeyring(2)).status != 0);
        QJsonArray twice = randomWraps();
        twice[1] = twice[0];
        QVERIFY(regenerate(c, pass, freshVerifiers(), twice, randomKeyring(2)).status != 0);

        QCOMPARE(regenerate(c, pass, freshVerifiers(), randomWraps(), randomKeyring(3)).status, quint8(0));
        QCOMPARE(regenerate(c, pass, freshVerifiers(), randomWraps(), randomKeyring(3)).status, quint8(0));   // equal replaces
        QCOMPARE(regenerate(c, pass, freshVerifiers(), randomWraps(), randomKeyring(2)).payload.value("error").toString(),
                 QStringLiteral("STALE_VERSION"));

        // Never past the list's version + 1 (the list is at 2 here).
        QCOMPARE(regenerate(c, pass, freshVerifiers(), randomWraps(), randomKeyring(4)).payload.value("error").toString(),
                 QStringLiteral("VERSION_TOO_NEW"));

        // The linked HELLO says the codes wrap the code key now.
        ProtocolClient other;
        QVERIFY(login(other, dmAccount(id).user, pass, &f));
        Frame h;
        while (dmAccount(id).devices.size() < 2) dmAccount(id).devices << newTestDeviceId();
        QVERIFY(ensureListed(dmAccount(id), dmAccount(id).devices.at(1)));
        QCOMPARE(hello(other, dmAccount(id).devices.at(1), &h), QStringLiteral("linked"));
        QVERIFY(h.payload.value("codeWraps").toBool());
    }

    void codeWrapsAreSetOnceForASet() {
        REQUIRE_SERVER();
        QString id;
        QStringList verifiers;
        QVERIFY(coded(QStringLiteral("cwset"), &id, &verifiers));
        ProtocolClient c;
        QVERIFY(device(c, id, 0));

        // Wraps of another set than the one on file: SET_MISMATCH, nothing stored.
        Frame h;
        Frame f = setWraps(c, freshVerifiers(), randomWraps(), randomKeyring(1));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("SET_MISMATCH"));
        c.send(MAGIC_CODE_WRAPS_SET, { {"wraps", randomWraps()}, {"keyring", randomKeyring(1)} });
        QVERIFY(c.await(MAGIC_CODE_WRAPS_SET_RESPONSE, &f));
        QVERIFY(f.status != 0);   // no setId at all

        // Past the list's version + 1: VERSION_TOO_NEW, with the highest taken.
        f = setWraps(c, verifiers, randomWraps(), randomKeyring(9));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("VERSION_TOO_NEW"));
        QCOMPARE(f.payload.value("version").toInteger(), 3);

        // The first device after registration: the set it registered with gets its wraps, once.
        QCOMPARE(setWraps(c, verifiers, randomWraps(), randomKeyring(1)).status, quint8(0));
        QCOMPARE(setWraps(c, verifiers, randomWraps(), randomKeyring(1)).payload.value("error").toString(), QStringLiteral("ALREADY_SET"));

        // Only from a linked device.
        ProtocolClient stranger;
        QVERIFY(login(stranger, dmAccount(id).user, dmAccount(id).pass, &h));
        QCOMPARE(hello(stranger, newTestDeviceId()), QStringLiteral("unlinked"));
        QCOMPARE(setWraps(stranger, verifiers, randomWraps(), randomKeyring(1)).payload.value("error").toString(),
                 QStringLiteral("DEVICE_NOT_LINKED"));

        // KEYRING_SET: never past the list's version + 1.
        c.send(MAGIC_KEYRING_SET, randomKeyring(4));
        QVERIFY(c.await(MAGIC_KEYRING_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("VERSION_TOO_NEW"));
        QCOMPARE(f.payload.value("version").toInteger(), 3);

        // KEYRING_SET: strictly newer only.
        c.send(MAGIC_KEYRING_SET, randomKeyring(1));
        QVERIFY(c.await(MAGIC_KEYRING_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("STALE_VERSION"));
        c.send(MAGIC_KEYRING_SET, randomKeyring(2));
        QVERIFY(c.await(MAGIC_KEYRING_SET_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
    }

    void aCodeOpensItsWrapOnceAndAWraplessOneIsNotSpent() {
        REQUIRE_SERVER();
        QString id;
        QStringList verifiers;
        QVERIFY(coded(QStringLiteral("cwopen"), &id, &verifiers));
        ProtocolClient c;
        QVERIFY(device(c, id, 0));

        // An unlinked device; no wraps yet: NO_WRAP, and the code stays good.
        Frame f;
        ProtocolClient d;
        QVERIFY(login(d, dmAccount(id).user, dmAccount(id).pass, &f));
        QCOMPARE(hello(d, newTestDeviceId()), QStringLiteral("unlinked"));
        QCOMPARE(openCode(d, verifiers.at(2)).payload.value("error").toString(), QStringLiteral("NO_WRAP"));

        const QJsonArray wraps = randomWraps();
        const QJsonObject keyring = randomKeyring(1);
        QCOMPARE(setWraps(c, verifiers, wraps, keyring).status, quint8(0));

        // A linked device has the account already: NOT_ALLOWED, nothing spent.
        QCOMPARE(openCode(c, verifiers.at(2)).payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));

        // The unlinked device opens it, and gets the slot's wrap, the keyring and a token.
        f = openCode(d, verifiers.at(2));
        QCOMPARE(f.status, quint8(0));
        const QJsonObject wrap = f.payload.value("codeWrap").toObject();
        QCOMPARE(wrap.value("slot").toInt(), 2);
        QCOMPARE(wrap.value("salt").toString(), wraps.at(2).toObject().value("salt").toString());
        QCOMPARE(wrap.value("blob").toString(), wraps.at(2).toObject().value("blob").toString());
        QCOMPARE(f.payload.value("keyring").toObject().value("blob").toString(), keyring.value("blob").toString());
        QCOMPARE(QByteArray::fromBase64(f.payload.value("admit").toString().toLatin1()).size(), 32);

        // Spent; another code still opens its own slot; a code the account never had opens nothing.
        QCOMPARE(openCode(d, verifiers.at(2)).payload.value("error").toString(), QStringLiteral("INVALID_CODE"));
        QCOMPARE(openCode(d, verifiers.at(5)).payload.value("codeWrap").toObject().value("slot").toInt(), 5);
        QCOMPARE(openCode(d, randomHex64()).payload.value("error").toString(), QStringLiteral("INVALID_CODE"));
    }

    void anAdmitAddsTheRecoveringDeviceOnce() {
        REQUIRE_SERVER();
        QString id, accountId;
        QStringList verifiers;
        QVERIFY(coded(QStringLiteral("cwadm"), &id, &verifiers, &accountId));
        ProtocolClient linked;
        QVERIFY(device(linked, id, 0));
        Frame f;
        QCOMPARE(setWraps(linked, verifiers, randomWraps(), randomKeyring(1)).status, quint8(0));

        // Flow A: the recovery answer carries the code's wrap and a token.
        ProtocolClient recovering;
        QVERIFY(recovering.open(server_.port(), nullptr));
        const QString newCredential = sha256Hex(id + QStringLiteral(" recovered on any device"));
        recovering.send(MAGIC_BACKUP_RECOVERY, { {"accountId", accountId}, {"verifier", verifiers.at(1)},
                                                 {"newPassword", newCredential}, {"newSalt", synapsys::auth::newLoginSalt()} });
        QVERIFY(recovering.await(MAGIC_BACKUP_RECOVERY_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("codeWrap").toObject().value("slot").toInt(), 1);
        QVERIFY(f.payload.contains("keyring"));
        const QString admit = f.payload.value("admit").toString();
        QCOMPARE(QByteArray::fromBase64(admit.toLatin1()).size(), 32);
        DmAccount& a = dmAccount(id);
        a.pass = newCredential;

        // A new device signed in with the new password: unlinked, and not on the list.
        ProtocolClient fresh;
        QVERIFY(login(fresh, a.user, a.pass, &f));
        const QString self = newTestDeviceId();
        QCOMPARE(hello(fresh, self), QStringLiteral("unlinked"));
        quint32 version = 0;
        QStringList stored;
        QVERIFY(listOf(fresh, id, &version, &stored));

        // Not exactly the list on file plus itself, or not the next version: refused, the token kept.
        QStringList extra = stored;
        extra << self << newTestDeviceId();
        QCOMPARE(publishAdmitted(fresh, signedDeviceList(fresh, a, version + 1, extra), admit), QStringLiteral("NOT_ALLOWED"));
        QStringList plusSelf = stored;
        plusSelf << self;
        QCOMPARE(publishAdmitted(fresh, signedDeviceList(fresh, a, version + 2, plusSelf), admit), QStringLiteral("STALE_VERSION"));
        QCOMPARE(publishAdmitted(fresh, signedDeviceList(fresh, a, version + 1, plusSelf), b64(randomBlob(32))),
                 QStringLiteral("INVALID_ADMIT"));

        // A list that is not full makes no room: a removal with the token is NOT_ALLOWED.
        QStringList swapped = stored;
        const QString gone = swapped.takeFirst();
        swapped << self;
        QCOMPARE(publishAdmitted(fresh, signedDeviceList(fresh, a, version + 1, swapped), admit, { gone }), QStringLiteral("NOT_ALLOWED"));

        // Flow A's provision goes from the unlinked device, right after the credential reset (no recovery key yet).
        QStringList provisioned;
        QByteArray rpub(crypto_sign_PUBLICKEYBYTES, '\0'), rpriv(crypto_sign_SECRETKEYBYTES, '\0');
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(rpub.data()), reinterpret_cast<unsigned char*>(rpriv.data()));
        QByteArray rsalt(crypto_pwhash_SALTBYTES, '\0');
        randombytes_buf(rsalt.data(), static_cast<size_t>(rsalt.size()));
        fresh.send(MAGIC_RECOVERY_PROVISION, { {"current", a.pass}, {"recoveryKey", QString::fromLatin1(rpub.toHex())},
                                               {"recoverySalt", QString::fromLatin1(rsalt.toHex())},
                                               {"verifiers", verifierSet(&provisioned)} });
        QVERIFY(fresh.await(MAGIC_RECOVERY_PROVISION_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        // But a fresh set from an unlinked device is not: DEVICE_NOT_LINKED (S1).
        QCOMPARE(regenerate(fresh, a.pass, freshVerifiers(), randomWraps(), randomKeyring(2)).payload.value("error").toString(),
                 QStringLiteral("DEVICE_NOT_LINKED"));

        // Exactly that, once: taken, and the device names itself again to be linked.
        QCOMPARE(publishAdmitted(fresh, signedDeviceList(fresh, a, version + 1, plusSelf), admit), QString());
        Frame h;
        QCOMPARE(hello(fresh, self, &h), QStringLiteral("linked"));
        a.version = version + 1;
        plusSelf.sort();
        a.listed = plusSelf;

        // Used: another new device with the same token gets nothing; a linked caller never does.
        ProtocolClient again;
        QVERIFY(login(again, a.user, a.pass, &f));
        const QString other = newTestDeviceId();
        QCOMPARE(hello(again, other), QStringLiteral("unlinked"));
        QStringList plusOther = a.listed;
        plusOther << other;
        QCOMPARE(publishAdmitted(again, signedDeviceList(again, a, a.version + 1, plusOther), admit), QStringLiteral("INVALID_ADMIT"));
        const QString fromLinked = publishAdmitted(fresh, signedDeviceList(fresh, a, a.version + 1, plusOther), admit);
        QVERIFY2(fromLinked == QLatin1String("NOT_ALLOWED") || fromLinked == QLatin1String("INVALID_ADMIT"), qPrintable(fromLinked));

        // Without a token an unlinked device publishes nothing.
        QJsonObject body = signedDeviceList(again, a, a.version + 1, plusOther);
        again.send(MAGIC_DEVICE_LIST_PUBLISH, body);
        QVERIFY(again.await(MAGIC_DEVICE_LIST_PUBLISH_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DEVICE_NOT_LINKED"));
    }

    void startOverDropsTheWraps() {
        REQUIRE_SERVER();
        QString id;
        QStringList verifiers;
        QVERIFY(coded(QStringLiteral("cwreset"), &id, &verifiers));
        ProtocolClient c;
        QVERIFY(device(c, id, 0));
        Frame f;
        QCOMPARE(setWraps(c, verifiers, randomWraps(), randomKeyring(1)).status, quint8(0));
        c.close();

        // Start over from an unlinked device: the old list, keys, the codes and their wraps go.
        DmAccount& a = dmAccount(id);
        ProtocolClient u;
        QVERIFY(login(u, a.user, a.pass, &f));
        const QString self = newTestDeviceId();
        QCOMPARE(hello(u, self), QStringLiteral("unlinked"));
        a.signPub.resize(crypto_sign_PUBLICKEYBYTES);
        a.signPriv.resize(crypto_sign_SECRETKEYBYTES);
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(a.signPub.data()), reinterpret_cast<unsigned char*>(a.signPriv.data()));
        u.send(MAGIC_DM_KEY_UPLOAD, { {"publicKey", a.dhHex}, {"signPublicKey", QString::fromLatin1(a.signPub.toBase64())}, {"reset", true} });
        QVERIFY(u.await(MAGIC_DEVICE_HELLO_RESPONSE, &f));
        QCOMPARE(f.payload.value("state").toString(), QStringLiteral("first"));
        QCOMPARE(publishList(u, signedDeviceList(u, a, 1, { self })), QString());
        a.keeper = self;
        a.version = 1;
        a.listed = { self };
        a.withSpk.clear();

        // The codes went with it: a code opens nothing, no wraps can be set for them, and the HELLO says so.
        ProtocolClient other;
        QVERIFY(login(other, a.user, a.pass, &f));
        QCOMPARE(hello(other, newTestDeviceId()), QStringLiteral("unlinked"));
        QCOMPARE(openCode(other, verifiers.at(0)).payload.value("error").toString(), QStringLiteral("INVALID_CODE"));
        QCOMPARE(setWraps(u, verifiers, randomWraps(), randomKeyring(1)).payload.value("error").toString(), QStringLiteral("NO_CODES"));
        ProtocolClient h;
        QVERIFY(login(h, a.user, a.pass, &f));
        QCOMPARE(hello(h, self, &f), QStringLiteral("linked"));
        QVERIFY(f.payload.contains("codeWraps"));
        QVERIFY(!f.payload.value("codeWraps").toBool());

        // New codes from the device that started over, with their wraps: as the client makes them then.
        QCOMPARE(regenerate(h, a.pass, freshVerifiers(), randomWraps(), randomKeyring(1)).status, quint8(0));
    }

    void removingTheCodesWriterClearsTheCodes() {
        REQUIRE_SERVER();
        QString id;
        QStringList verifiers;
        QVERIFY(coded(QStringLiteral("cwclr"), &id, &verifiers));
        ProtocolClient writer, other;
        QVERIFY(device(writer, id, 0));
        QVERIFY(device(other, id, 1));
        DmAccount& a = dmAccount(id);

        // Device 0 writes the codes.
        QCOMPARE(regenerate(writer, a.pass, freshVerifiers(), randomWraps(), randomKeyring(a.version)).status, quint8(0));

        // Device 1 goes: the codes stay (no codesCleared).
        quint32 version = 0;
        QStringList stored;
        QVERIFY(listOf(writer, id, &version, &stored));
        QStringList without = stored;
        without.removeAll(a.devices.at(1));
        Frame f = publishFrame(writer, signedDeviceList(writer, a, version + 1, without), { a.devices.at(1) });
        QCOMPARE(f.status, quint8(0));
        QVERIFY(!f.payload.value("codesCleared").toBool());
        a.version = version + 1;
        without.sort();
        a.listed = without;

        // The writer goes (removed by the keeper): its codes go with it.
        ProtocolClient keeper;
        QVERIFY(login(keeper, a.user, a.pass, &f));
        QCOMPARE(hello(keeper, a.keeper), QStringLiteral("linked"));
        QStringList rest = a.listed;
        rest.removeAll(a.devices.at(0));
        f = publishFrame(keeper, signedDeviceList(keeper, a, a.version + 1, rest), { a.devices.at(0) });
        QCOMPARE(f.status, quint8(0));
        QVERIFY(f.payload.value("codesCleared").toBool());
        a.version += 1;
        rest.sort();
        a.listed = rest;
    }

    void anAdmittedPublishMakesRoomOnAFullList() {
        REQUIRE_SERVER();
        QString id;
        QStringList verifiers;
        QVERIFY(coded(QStringLiteral("cwroom"), &id, &verifiers));
        ProtocolClient writer;
        QVERIFY(device(writer, id, 0));
        DmAccount& a = dmAccount(id);

        // Device 0 writes the codes with their wraps; then the list fills up to the most allowed.
        const QStringList codes = freshVerifiers();
        QCOMPARE(regenerate(writer, a.pass, codes, randomWraps(), randomKeyring(a.version)).status, quint8(0));
        Frame h;
        ProtocolClient probe;
        QVERIFY(login(probe, a.user, a.pass, &h));
        const QString self = newTestDeviceId();
        QCOMPARE(hello(probe, self, &h), QStringLiteral("unlinked"));
        const int most = h.payload.value("maxDevices").toInt();
        QVERIFY(most >= 2);
        while (a.listed.size() < most) {
            const QString extra = newTestDeviceId();
            QVERIFY(ensureListed(a, extra));
        }

        // The unlinked HELLO tells the account's own devices' last activity.
        QCOMPARE(hello(probe, self, &h), QStringLiteral("unlinked"));
        QVERIFY(h.payload.value("lastActive").isObject());

        // A code opens its wrap; the list is full: it goes up with the writer taken off to make room.
        Frame f = openCode(probe, codes.at(3));
        QCOMPARE(f.status, quint8(0));
        const QString admit = f.payload.value("admit").toString();
        quint32 version = 0;
        QStringList stored;
        QVERIFY(listOf(probe, id, &version, &stored));
        QCOMPARE(stored.size(), most);

        // Taken off: one device, on the list; two, or none while it is full, are not allowed.
        QStringList full = stored;
        full << self;
        QVERIFY(!publishAdmitted(probe, signedDeviceList(probe, a, version + 1, full), admit).isEmpty());
        QStringList room = stored;
        room.removeAll(a.devices.at(0));
        room << self;
        QCOMPARE(publishAdmitted(probe, signedDeviceList(probe, a, version + 1, room), admit, { a.devices.at(0), a.keeper }),
                 QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(publishAdmitted(probe, signedDeviceList(probe, a, version + 1, room), admit, { a.devices.at(0) }, &f), QString());
        QVERIFY(f.payload.value("codesCleared").toBool());   // the writer of the codes went
        QCOMPARE(hello(probe, self, &h), QStringLiteral("linked"));
        a.version = version + 1;
        room.sort();
        a.listed = room;
    }

    // Last: it fills this server's recovery limiter.
    void openingCodesIsRateLimited() {
        REQUIRE_SERVER();
        QString id;
        QStringList verifiers;
        QVERIFY(coded(QStringLiteral("cwrate"), &id, &verifiers));

        // A list first, so the next device to sign in is one that is not on it.
        ProtocolClient first;
        QVERIFY(device(first, id, 0));

        ProtocolClient c;
        Frame f;
        QVERIFY(login(c, dmAccount(id).user, dmAccount(id).pass, &f));
        QCOMPARE(hello(c, newTestDeviceId()), QStringLiteral("unlinked"));

        bool limited = false;
        // Past the RECOVERY_RATE_LIMIT the protocol parts run with (100, ProtocolCase.h).
        for (int i = 0; i < 120 && !limited; ++i) {
            f = openCode(c, randomHex64());
            limited = f.payload.value("error").toString() == QLatin1String("RATE_LIMITED");
        }
        QVERIFY2(limited, "wrong codes were never rate limited");
        QVERIFY(f.payload.value("retryAfterSeconds").toInt() > 0);
    }
};

QTEST_MAIN(TestProtocolSync)
#include "tst_protocol_sync.moc"
