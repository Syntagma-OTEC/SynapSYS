/**
 * @file tst_keylog.cpp
 * @brief The key log as the client checks it (17b-2): the tree, proofs, signed heads, gossip, contradictions.
 *
 * The tree's vectors are the server's own (server tests/tst_keylog.cpp, worked
 * out apart from either side by a transcription of RFC 6962 over BLAKE2b-256):
 * the same roots, proofs and leaf bytes here prove both sides hash and prove
 * alike. Then what only the client does: reading a frame's `log` and checking
 * it against the served keys or list, the signed head, the "log-head:" control,
 * the gossip decisions, and what KeyLogStore keeps.
 */

#include <QtTest>

#include "src/crypto/KeyLog.h"
#include "src/store/KeyLogStore.h"
#include "src/vault/AccountFiles.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/wire/DmControl.h"

#include <sodium.h>

#include <map>

namespace keylog = synapsys::network::keylog;
using synapsys::network::KeyLogStore;
using synapsys::network::AccountFiles;
using synapsys::network::DeviceList;

namespace {
    QByteArray leafBytes(int i) { return QByteArrayLiteral("leaf-") + QByteArray::number(i); }

    /** @brief A tree in memory, as the server's keylog_nodes holds it. */
    struct Store {
        keylog::Frontier frontier;
        std::map<std::pair<int, uint64_t>, QByteArray> nodes;

        void appendHash(const QByteArray& leaf) {
            QList<QPair<keylog::NodeRef, QByteArray>> made;
            frontier.append(leaf, &made);
            for (const auto& [ref, hash] : made) nodes[{ ref.level, ref.index }] = hash;
        }
        void append(const QByteArray& bytes) { appendHash(keylog::leafHash(bytes)); }

        keylog::NodeSource source() const {
            return [this](int level, uint64_t index) -> std::optional<QByteArray> {
                const auto it = nodes.find({ level, index });
                if (it == nodes.end()) return std::nullopt;
                return it->second;
            };
        }
    };

    Store storeOf(int n) {
        Store s;
        for (int i = 0; i < n; ++i) s.append(leafBytes(i));
        return s;
    }

    QByteArray hex(const char* text) { return QByteArray::fromHex(text); }

    QList<QByteArray> hexList(std::initializer_list<const char*> items) {
        QList<QByteArray> out;
        for (const char* i : items) out << hex(i);
        return out;
    }

    int ceilLog2(uint64_t n) {
        int l = 0;
        while ((uint64_t(1) << l) < n) ++l;
        return l;
    }

    QJsonArray b64(const QList<QByteArray>& hashes) {
        QJsonArray out;
        for (const QByteArray& h : hashes) out.append(QString::fromLatin1(h.toBase64()));
        return out;
    }

    /** @brief A server identity made from a fixed seed, as the harness's throwaway server's. */
    struct Server {
        QByteArray pk = QByteArray(crypto_sign_PUBLICKEYBYTES, 0);
        QByteArray sk = QByteArray(crypto_sign_SECRETKEYBYTES, 0);

        explicit Server(unsigned char salt) {
            unsigned char seed[crypto_sign_SEEDBYTES];
            for (unsigned i = 0; i < sizeof(seed); ++i) seed[i] = static_cast<unsigned char>(i * 7 + salt);
            crypto_sign_seed_keypair(reinterpret_cast<unsigned char*>(pk.data()), reinterpret_cast<unsigned char*>(sk.data()), seed);
        }

        keylog::SignedHead sign(uint64_t size, const QByteArray& root, qint64 ts) const {
            keylog::SignedHead h;
            h.size = size;
            h.root = root;
            h.timestampMs = ts;
            const QByteArray message = synapsys::network::keyLogHeadMessage(pk, size, root, ts);
            h.signature = QByteArray(crypto_sign_BYTES, 0);
            crypto_sign_detached(reinterpret_cast<unsigned char*>(h.signature.data()), nullptr,
                                 reinterpret_cast<const unsigned char*>(message.constData()),
                                 static_cast<unsigned long long>(message.size()), reinterpret_cast<const unsigned char*>(sk.constData()));
            return h;
        }
    };

    const QString kAccount = QStringLiteral("ACC000000000000000000000000000B2");
    const QByteArray kKey(32, '\x21');
}

class TestKeyLog : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_keylog"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
        QDir(AccountFiles::dataDir()).removeRecursively();
        QDir().mkpath(AccountFiles::dataDir());
    }

    void cleanupTestCase() {
        KeyLogStore::instance().close();
        QDir(AccountFiles::dataDir()).removeRecursively();
    }

    // --- The server's vectors -------------------------------------------------------------

    void hashesAreTheServers() {
        QCOMPARE(keylog::leafHash(QByteArray()).toHex(),
                 QByteArray("03170a2e7597b7b7e3d84c05391d139a62b157e78786d8c082f29dcf4c111314"));
        const QByteArray a(32, 'a'), b(32, 'b');
        QVERIFY(keylog::nodeHash(a, b) != keylog::leafHash(a + b));
        QVERIFY(keylog::nodeHash(a, b) != keylog::nodeHash(b, a));
    }

    void rootsMatchTheServersVectors() {
        const std::map<int, const char*> roots{
            { 1, "a5cb1c72689aab7acbf03cc4d7a3ae52a770ef186014d84433eb9c321b7e8761" },
            { 2, "e10d915faab406689186e0251e9bd5cc53b2b9525c1ea544c86e5fe57ece8bf6" },
            { 3, "55d054ebeb3152b0ccc9ee37e2bf2565344fc079e77b61dc0509c7c1d91dd9f5" },
            { 4, "9b67219ecc791ef35c029c4436abd0d1c503594645413284119a3472eca180a1" },
            { 5, "9c479a1682024f7632444814bfd09270da9b382047184a2ece72fb3ca875fc7b" },
            { 7, "94503b729fb0bc5d2da8a069ed93325165b5f4d827e7dbdb2326b406c223a5c2" },
            { 8, "3652fddd513cb064cdb413d7150a25c002d3a9cae4a707e1db2e3738f9efdc0e" },
            { 33, "72691cfd06bc0f7e215438759a377739db3f225e202a32b24c723a1d93d70cf7" },
        };
        const Store s = storeOf(33);
        for (const auto& [n, root] : roots) {
            QCOMPARE(keylog::rootOf(uint64_t(n), s.source())->toHex(), QByteArray(root));
            QCOMPARE(storeOf(n).frontier.root().toHex(), QByteArray(root));
        }
    }

    void proofsMatchTheServersVectors() {
        const Store s = storeOf(7);
        QCOMPARE(*keylog::inclusionProof(5, 7, s.source()),
                 hexList({ "b72fae58de8300ed518470e34c6ae5f0a50a5a5b5e87427d89745275055140c1",
                           "3224d19bc5022df21801c70e3251020930f02b9ffcb6aa5f214dd22626db0226",
                           "9b67219ecc791ef35c029c4436abd0d1c503594645413284119a3472eca180a1" }));
        QCOMPARE(*keylog::consistencyProof(3, 7, s.source()),
                 hexList({ "277bbdc3998670f097757b59f628efc73ea0fe4a4295e1eabe598971b3549599",
                           "402526e3c32fba77e9a003811a4aa67c84e93df216cf6beaaab7604c5f66e9aa",
                           "e10d915faab406689186e0251e9bd5cc53b2b9525c1ea544c86e5fe57ece8bf6",
                           "287189aa6f5816bf1fb665286f6350521a548bab741dd09027c945e7aa6cbb37" }));
        QCOMPARE(*keylog::consistencyProof(4, 7, s.source()),
                 hexList({ "287189aa6f5816bf1fb665286f6350521a548bab741dd09027c945e7aa6cbb37" }));

        // The vectors verify as the client verifies them.
        QVERIFY(keylog::verifyInclusion(5, 7, keylog::leafHash(leafBytes(5)), *keylog::inclusionProof(5, 7, s.source()),
                                        *keylog::rootOf(7, s.source())));
        QVERIFY(keylog::verifyConsistency(3, 7, *keylog::rootOf(3, s.source()), *keylog::rootOf(7, s.source()),
                                          *keylog::consistencyProof(3, 7, s.source())));
    }

    void everySizeProvesBothWays() {
        // Every size from 1 to 33, odd ones and powers of two among them; tampering refused.
        const Store s = storeOf(33);
        for (uint64_t n = 1; n <= 33; ++n) {
            const QByteArray root = *keylog::rootOf(n, s.source());
            for (uint64_t m = 0; m < n; ++m) {
                const QByteArray leaf = keylog::leafHash(leafBytes(int(m)));
                const auto proof = keylog::inclusionProof(m, n, s.source());
                QVERIFY(proof && proof->size() <= ceilLog2(n));
                QVERIFY(keylog::verifyInclusion(m, n, leaf, *proof, root));
                QVERIFY(!keylog::verifyInclusion(m, n, keylog::leafHash("other"), *proof, root));
                if (n > 1) QVERIFY(!keylog::verifyInclusion((m + 1) % n, n, leaf, *proof, root));
                for (qsizetype i = 0; i < proof->size(); ++i) {
                    QList<QByteArray> bad = *proof;
                    bad[i][0] = char(bad[i][0] ^ 1);
                    QVERIFY(!keylog::verifyInclusion(m, n, leaf, bad, root));
                }
            }
            for (uint64_t m = 1; m < n; ++m) {
                const QByteArray oldRoot = *keylog::rootOf(m, s.source());
                const auto proof = keylog::consistencyProof(m, n, s.source());
                QVERIFY(proof);
                QVERIFY(keylog::verifyConsistency(m, n, oldRoot, root, *proof));
                QVERIFY(!keylog::verifyConsistency(m, n, keylog::leafHash("fork"), root, *proof));
                QVERIFY(!keylog::verifyConsistency(m, n, oldRoot, keylog::leafHash("fork"), *proof));
                QVERIFY(!keylog::verifyConsistency(m, n, oldRoot, root, {}));
            }
        }
    }

    void leafBytesMatchTheServersVectors() {
        QByteArray dh, sign;
        for (int i = 0; i < 32; ++i) dh.append(char(i));
        for (int i = 32; i < 64; ++i) sign.append(char(i));
        const QByteArray identity = keylog::identityLeaf(42, dh, sign, 1700000000000);
        QCOMPARE(identity.toHex(),
                 QByteArray("53796e61705359532f6b65796c6f672f6c6561662f7631000000010100000002343200000020000102030405060708090a0b0c0d0e0f"
                            "101112131415161718191a1b1c1d1e1f00000020202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f"
                            "0000000d31373030303030303030303030"));
        QCOMPARE(keylog::leafHash(identity).toHex(), QByteArray("1acc277e49286d1d1c13dc0fbda324aec10e97589fdc17afc83fab27f302d61a"));

        QByteArray listSig;
        for (int i = 0; i < 64; ++i) listSig.append(char(i));
        const QByteArray list = keylog::deviceListLeaf(42, 3, { "0123456789abcdef0123456789abcdef", "fedcba9876543210fedcba9876543210" },
                                                       listSig, 1700000000001);
        QCOMPARE(keylog::leafHash(list).toHex(), QByteArray("00acd5867cbfd8645be6dbd16ed7bc866f6d4a9e300d10738504535cf86d3736"));
    }

    // --- Signed heads ---------------------------------------------------------------------

    void headsAreReadStrictlyAndVerified() {
        const Server server(0);
        const Server other(1);
        const keylog::SignedHead h = server.sign(5, storeOf(5).frontier.root(), 1700000000123);

        // The server's head (the server test's own seed and sizes), back from its JSON as itself.
        const auto back = keylog::SignedHead::fromJson(h.toJson());
        QVERIFY(back && *back == h);
        QVERIFY(back->verify(server.pk));
        QVERIFY(!back->verify(other.pk));
        QVERIFY(!back->verify(QByteArray(31, 'x')));

        // Another size, root or time under the same signature: not this head.
        keylog::SignedHead changed = h;
        changed.size = 6;
        QVERIFY(!changed.verify(server.pk));
        changed = h;
        changed.timestampMs += 1;
        QVERIFY(!changed.verify(server.pk));
        changed = h;
        changed.root = storeOf(4).frontier.root();
        QVERIFY(!changed.verify(server.pk));

        // Shapes: size a JSON integer from 1, root 32 bytes, time decimal, signature 64 bytes of strict base64.
        auto with = [&](const char* key, const QJsonValue& v) {
            QJsonObject o = h.toJson();
            o[QLatin1String(key)] = v;
            return keylog::SignedHead::fromJson(o);
        };
        QVERIFY(!with("size", QStringLiteral("5")));
        QVERIFY(!with("size", 0));
        QVERIFY(!with("size", -1));
        QVERIFY(!with("size", 5.5));
        QVERIFY(!with("root", QString::fromLatin1(QByteArray(31, 'r').toBase64())));
        QVERIFY(!with("root", QStringLiteral("not base64!")));
        QVERIFY(!with("timestamp", 1700000000123.0));
        QVERIFY(!with("timestamp", QStringLiteral("17e11")));
        QVERIFY(!with("signature", QString::fromLatin1(QByteArray(63, 's').toBase64())));
        QVERIFY(!keylog::SignedHead::fromJson(QJsonValue(QStringLiteral("{}"))));
    }

    void aFramesLogProvesTheServedKeysAndList() {
        const Server server(0);
        QByteArray dh(32, '\x11'), sign(32, '\x22'), listSig(64, '\x33');
        DeviceList list;
        list.version = 3;
        list.ids = { QStringLiteral("0123456789abcdef0123456789abcdef"), QStringLiteral("fedcba9876543210fedcba9876543210") };
        list.signature = listSig;

        // Seven leaves: the identity at 3, the list at 4, others around them.
        Store s;
        for (int i = 0; i < 3; ++i) s.append(leafBytes(i));
        s.append(keylog::identityLeaf(42, dh, sign, 1000));
        s.append(keylog::deviceListLeaf(42, 3, list.ids, listSig, 1001));
        s.append(leafBytes(5));
        s.append(leafBytes(6));
        const keylog::SignedHead head = server.sign(7, s.frontier.root(), 2000);
        auto logOf = [&](uint64_t index, const char* ts, const keylog::SignedHead& h) {
            return QJsonObject{ { "index", static_cast<double>(index) }, { "leafTimestamp", QString::fromLatin1(ts) },
                                { "sth", h.toJson() }, { "proof", b64(*keylog::inclusionProof(index, h.size, s.source())) } };
        };
        const QJsonObject identityLog = logOf(3, "1000", head);
        const QJsonObject listLog = logOf(4, "1001", head);

        QCOMPARE(*keylog::verifyIdentity(identityLog, QStringLiteral("42"), dh, sign, server.pk), head);
        QCOMPARE(*keylog::verifyDeviceList(listLog, QStringLiteral("42"), list, server.pk), head);

        // Another account, key, time, place or list; another proof; none at all; a head not the server's.
        QVERIFY(!keylog::verifyIdentity(identityLog, QStringLiteral("43"), dh, sign, server.pk));
        QVERIFY(!keylog::verifyIdentity(identityLog, QStringLiteral("42"), sign, dh, server.pk));
        QVERIFY(!keylog::verifyIdentity(logOf(3, "1001", head), QStringLiteral("42"), dh, sign, server.pk));
        QVERIFY(!keylog::verifyIdentity(logOf(2, "1000", head), QStringLiteral("42"), dh, sign, server.pk));
        QVERIFY(!keylog::verifyIdentity(listLog, QStringLiteral("42"), dh, sign, server.pk));
        QVERIFY(!keylog::verifyIdentity(QJsonObject(), QStringLiteral("42"), dh, sign, server.pk));
        QVERIFY(!keylog::verifyIdentity(identityLog, QStringLiteral("42"), dh, sign, Server(1).pk));
        DeviceList fewer = list;
        fewer.ids.removeLast();
        QVERIFY(!keylog::verifyDeviceList(listLog, QStringLiteral("42"), fewer, server.pk));
        DeviceList newer = list;
        newer.version = 4;
        QVERIFY(!keylog::verifyDeviceList(listLog, QStringLiteral("42"), newer, server.pk));

        // An index at or past the head's size, a hash not 32 bytes, a path too long: not a proof at all.
        QJsonObject bad = identityLog;
        bad["index"] = 7;
        QVERIFY(!keylog::LogProof::fromJson(bad));
        bad = identityLog;
        bad["proof"] = QJsonArray{ QString::fromLatin1(QByteArray(31, 'h').toBase64()) };
        QVERIFY(!keylog::LogProof::fromJson(bad));
        QJsonArray tooLong;
        for (int i = 0; i <= keylog::kMaxProofHashes; ++i) tooLong.append(QString::fromLatin1(QByteArray(32, 'h').toBase64()));
        bad["proof"] = tooLong;
        QVERIFY(!keylog::LogProof::fromJson(bad));
        bad = identityLog;
        bad["leafTimestamp"] = 1000;
        QVERIFY(!keylog::LogProof::fromJson(bad));

        // The same path under a head of another tree (a sixth leaf changed): it leads to the other root.
        Store changed;
        for (int i = 0; i < 3; ++i) changed.append(leafBytes(i));
        changed.append(keylog::identityLeaf(42, dh, sign, 1000));
        changed.append(keylog::deviceListLeaf(42, 3, list.ids, listSig, 1001));
        changed.append("changed");
        changed.append(leafBytes(6));
        QJsonObject otherTree = identityLog;
        otherTree["sth"] = server.sign(7, changed.frontier.root(), 2000).toJson();
        QVERIFY(!keylog::verifyIdentity(otherTree, QStringLiteral("42"), dh, sign, server.pk));
    }

    void consistencyAnswersAreChecked() {
        const Server server(0);
        const Store s = storeOf(9);
        const keylog::SignedHead h5 = server.sign(5, *keylog::rootOf(5, s.source()), 10);
        const keylog::SignedHead h9 = server.sign(9, *keylog::rootOf(9, s.source()), 20);
        const QJsonArray proof = b64(*keylog::consistencyProof(5, 9, s.source()));
        QVERIFY(keylog::consistent(h5, h9, proof));
        QVERIFY(!keylog::consistent(h9, h5, proof));
        QVERIFY(!keylog::consistent(h5, h9, QJsonArray()));
        QVERIFY(!keylog::consistent(h5, h9, QJsonValue(QStringLiteral("x"))));

        // A fork at 5 (another fifth leaf) is not the start of this 9.
        Store fork = storeOf(4);
        fork.append("forked");
        const keylog::SignedHead f5 = server.sign(5, fork.frontier.root(), 11);
        QVERIFY(!keylog::consistent(f5, h9, proof));
        QCOMPARE(keylog::relate(h5, f5), keylog::Relation::Fork);
        QCOMPARE(keylog::relate(h5, server.sign(5, h5.root, 99)), keylog::Relation::Same);
        QCOMPARE(keylog::relate(h5, h9), keylog::Relation::NeedProof);
    }

    // --- Gossip ---------------------------------------------------------------------------

    void theControlCarriesOneHeadCapped() {
        const Server server(0);
        const keylog::SignedHead h = server.sign(12, storeOf(12).frontier.root(), 1700000000000);
        const QString payload = keylog::gossipPayload(h);
        QVERIFY(payload.size() < keylog::kMaxGossipChars);
        const QString marker = synapsys::utils::DmControl::encodeLogHead(payload);
        QCOMPARE(synapsys::utils::DmControl::parse(marker), synapsys::utils::DmControl::Kind::LogHead);
        QString read;
        QVERIFY(synapsys::utils::DmControl::parseLogHead(marker, read));
        QCOMPARE(*keylog::parseGossipPayload(read), h);

        // Typed text never passes for it; an empty, oversized or non-base64 payload is no head marker.
        QCOMPARE(synapsys::utils::DmControl::parse(QStringLiteral("log-head:") + payload), synapsys::utils::DmControl::Kind::None);
        QVERIFY(!synapsys::utils::DmControl::parseLogHead(synapsys::utils::DmControl::encodeLogHead(QString()), read));
        QVERIFY(!synapsys::utils::DmControl::parseLogHead(
            synapsys::utils::DmControl::encodeLogHead(QString(synapsys::utils::DmControl::kMaxLogHead + 1, QLatin1Char('A'))), read));
        QVERIFY(!synapsys::utils::DmControl::parseLogHead(synapsys::utils::DmControl::encodeLogHead(QStringLiteral("ab cd")), read));

        // What the payload holds must be one well-formed head.
        QVERIFY(!keylog::parseGossipPayload(QString::fromLatin1(QByteArray("[1,2]").toBase64())));
        QVERIFY(!keylog::parseGossipPayload(QString::fromLatin1(QByteArray("{\"size\":1}").toBase64())));
        QVERIFY(!keylog::parseGossipPayload(QStringLiteral("!!!!")));
        QVERIFY(!keylog::parseGossipPayload(QString(keylog::kMaxGossipChars + 4, QLatin1Char('A'))));
    }

    void gossipDecisionTable() {
        const Server server(0);
        const Store s = storeOf(9);
        const keylog::SignedHead held = server.sign(5, *keylog::rootOf(5, s.source()), 10);
        const keylog::SignedHead same = server.sign(5, held.root, 11);
        const keylog::SignedHead larger = server.sign(9, *keylog::rootOf(9, s.source()), 20);
        Store forkStore = storeOf(4);
        forkStore.append("forked");
        const keylog::SignedHead fork = server.sign(5, forkStore.frontier.root(), 12);

        using H = keylog::Heard;
        //                verified  own    heard   signed held
        QCOMPARE(keylog::onHeard(false, false, same, true, held), H::Ignore);     // not verified
        QCOMPARE(keylog::onHeard(true, true, same, true, held), H::Ignore);       // one's own device
        QCOMPARE(keylog::onHeard(true, false, std::nullopt, true, held), H::Ignore);  // malformed
        QCOMPARE(keylog::onHeard(true, false, fork, false, held), H::Ignore);     // not the server's signature
        QCOMPARE(keylog::onHeard(true, false, same, true, std::nullopt), H::Keep);
        QCOMPARE(keylog::onHeard(true, false, same, true, held), H::Agree);
        QCOMPARE(keylog::onHeard(true, false, held, true, held), H::Agree);
        QCOMPARE(keylog::onHeard(true, false, fork, true, held), H::Fork);
        QCOMPARE(keylog::onHeard(true, false, larger, true, held), H::AskProof);
        QCOMPARE(keylog::onHeard(true, false, held, true, larger), H::AskProof);

        // Told once per head, at most once a day; a clock set back counts the day as over.
        const qint64 day = keylog::kGossipIntervalMs;
        QVERIFY(keylog::gossipDue(held, std::nullopt, 1000));
        QVERIFY(!keylog::gossipDue(held, keylog::GossipSent{ 5, held.root, 1000, 0, {} }, 1000 + 2 * day));
        QVERIFY(!keylog::gossipDue(larger, keylog::GossipSent{ 5, held.root, 1000, 0, {} }, 1000 + day - 1));
        QVERIFY(keylog::gossipDue(larger, keylog::GossipSent{ 5, held.root, 1000, 0, {} }, 1000 + day));
        QVERIFY(keylog::gossipDue(larger, keylog::GossipSent{ 5, held.root, 10 * day, 0, {} }, 2 * day));
        QVERIFY(!keylog::gossipDue(keylog::SignedHead{}, std::nullopt, 1000));
    }

    // --- What the store keeps -------------------------------------------------------------

    void contradictionsAreKeptOnceAndSealed() {
        const Server server(0);
        const Server other(1);
        const Store s = storeOf(9);
        const keylog::SignedHead held = server.sign(5, *keylog::rootOf(5, s.source()), 10);
        Store forkStore = storeOf(4);
        forkStore.append("forked");
        const keylog::SignedHead fork = server.sign(5, forkStore.frontier.root(), 12);
        const keylog::SignedHead larger = server.sign(9, *keylog::rootOf(9, s.source()), 20);

        KeyLogStore& store = KeyLogStore::instance();
        store.open(kAccount, kKey);
        QVERIFY(store.isOpen());
        QVERIFY(!store.head(server.pk));
        store.setHead(server.pk, held);
        QCOMPARE(*store.head(server.pk), held);
        QVERIFY(!store.head(other.pk));

        KeyLogStore::Contradiction c;
        c.serverKey = server.pk;
        c.held = held;
        c.other = fork;
        c.reason = KeyLogStore::Reason::Fork;
        c.viaUserId = QStringLiteral("7");
        c.foundMs = 1234;
        QVERIFY(store.addContradiction(c));

        // Once per pair, whichever way round.
        KeyLogStore::Contradiction swapped = c;
        swapped.held = fork;
        swapped.other = held;
        QVERIFY(!store.addContradiction(swapped));
        QCOMPARE(keylog::contradictionId(held, fork), keylog::contradictionId(fork, held));
        QCOMPARE(store.standing(server.pk).size(), 1);
        QVERIFY(store.standing(other.pk).isEmpty());

        KeyLogStore::Contradiction refused;
        refused.serverKey = server.pk;
        refused.held = held;
        refused.other = larger;
        refused.reason = KeyLogStore::Reason::Proof;
        refused.proof = { QByteArray(32, '\x01'), QByteArray(32, '\x02') };
        refused.foundMs = 1300;
        QVERIFY(store.addContradiction(refused));
        store.noteGossip({ QStringLiteral("7"), QStringLiteral("not a peer") }, held, 5000);

        // Sealed on disk: nothing readable in the file; back as it was on the next open.
        const QByteArray onDisk = [] {
            QFile f(KeyLogStore::pathFor(kAccount));
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        }();
        QVERIFY(!onDisk.isEmpty());
        QVERIFY(!onDisk.contains(held.root.toBase64()));
        store.close();
        QVERIFY(!store.head(server.pk));
        store.open(kAccount, kKey);
        QCOMPARE(*store.head(server.pk), held);
        QCOMPARE(store.contradictions().size(), 2);
        QCOMPARE(store.contradictions().at(0).other, fork);
        QCOMPARE(store.contradictions().at(0).viaUserId, QStringLiteral("7"));
        QCOMPARE(store.contradictions().at(1).proof.size(), 2);
        QCOMPARE(store.gossipSent(QStringLiteral("7"))->size, quint64(5));
        QVERIFY(!store.gossipSent(QStringLiteral("not a peer")));

        // The evidence "Copy proof" hands out: the server's key, both heads, the proof when there is one.
        const QJsonObject evidence = store.contradictions().at(1).toEvidence();
        QCOMPARE(evidence.value("serverKey").toString(), QString::fromLatin1(server.pk.toBase64()));
        QCOMPARE(evidence.value("heads").toArray().size(), 2);
        QCOMPARE(*keylog::SignedHead::fromJson(evidence.value("heads").toArray().at(1)), larger);
        QCOMPARE(evidence.value("from").toInt(), 5);
        QCOMPARE(evidence.value("to").toInt(), 9);
        QCOMPARE(evidence.value("proof").toArray().size(), 2);
        QVERIFY(!store.contradictions().at(0).toEvidence().contains("proof"));

        // Under another master key the file opens to nothing: no head, no alarm made up.
        store.close();
        store.open(kAccount, QByteArray(32, '\x22'));
        QVERIFY(!store.head(server.pk));
        QVERIFY(store.contradictions().isEmpty());
        store.close();

        // A valid proof between the two heads of a refused proof clears it; a fork never clears by itself.
        store.open(kAccount, kKey);
        QVERIFY(store.resolve(store.contradictions().at(1).id));
        QCOMPARE(store.standing(server.pk).size(), 1);
        QVERIFY(!store.resolve(QStringLiteral("00")));

        // A head of another server key starts over: what conversations were told counts for nothing.
        store.setHead(other.pk, other.sign(3, storeOf(3).frontier.root(), 1));
        QVERIFY(!store.head(server.pk));
        QVERIFY(!store.gossipSent(QStringLiteral("7")));

        // Bounded: the newest kMaxContradictions stay.
        for (int i = 0; i < KeyLogStore::kMaxContradictions + 3; ++i) {
            KeyLogStore::Contradiction more = c;
            more.other = server.sign(5, keylog::leafHash(QByteArray::number(i)), 100 + i);
            QVERIFY(store.addContradiction(more));
        }
        QCOMPARE(store.contradictions().size(), KeyLogStore::kMaxContradictions);
        store.close();
        QFile::remove(KeyLogStore::pathFor(kAccount));
    }

    // --- Heads waiting for their proof (review fixes) ----------------------------------------

    void unprovenHeadsAreNeverEvicted() {
        const Server server(0);
        const Server other(1);
        const Store s = storeOf(9);
        const keylog::SignedHead held = server.sign(5, *keylog::rootOf(5, s.source()), 10);
        auto waiting = [&](int i) { return server.sign(100 + i, keylog::leafHash(QByteArray::number(i)), 1000 + i); };

        KeyLogStore& store = KeyLogStore::instance();
        QFile::remove(KeyLogStore::pathFor(kAccount));
        store.open(kAccount, kKey);

        // Nothing waits without a head held, and nothing of another server key.
        QVERIFY(!store.addUnproven(server.pk, waiting(0), 50));
        store.setHead(server.pk, held);
        QVERIFY(!store.addUnproven(other.pk, waiting(0), 50));
        QVERIFY(store.addUnproven(server.pk, held, 50));            // the head held: nothing to wait for
        QVERIFY(store.unproven(server.pk).isEmpty());

        // Up to the cap; then refused, never by dropping one. The same tree again is kept already.
        for (int i = 0; i < KeyLogStore::kMaxUnproven; ++i) QVERIFY(store.addUnproven(server.pk, waiting(i), 100 + i));
        QVERIFY(store.addUnproven(server.pk, server.sign(100, waiting(0).root, 9999), 200));
        QVERIFY(!store.addUnproven(server.pk, waiting(KeyLogStore::kMaxUnproven), 300));
        QCOMPARE(store.unproven(server.pk).size(), KeyLogStore::kMaxUnproven);
        QCOMPARE(store.unproven(server.pk).first().head, waiting(0));
        QVERIFY(store.unproven(other.pk).isEmpty());

        // Heads keys were taken under before the store opened go past it, to kMaxUnprovenKept.
        const int extra = KeyLogStore::kMaxUnprovenKept - KeyLogStore::kMaxUnproven;
        for (int i = 0; i < extra; ++i) QVERIFY(store.addUnproven(server.pk, waiting(KeyLogStore::kMaxUnproven + i), 400, true));
        QVERIFY(!store.addUnproven(server.pk, waiting(500), 400, true));
        QCOMPARE(store.unproven(server.pk).size(), KeyLogStore::kMaxUnprovenKept);

        // Sealed and kept across a close: when each came, every one of them.
        store.noteFailure(waiting(3), 10'000);
        store.close();
        QVERIFY(store.unproven(server.pk).isEmpty());
        store.open(kAccount, kKey);
        const QList<KeyLogStore::Unproven> back = store.unproven(server.pk);
        QCOMPARE(back.size(), KeyLogStore::kMaxUnprovenKept);
        QCOMPARE(back.at(0).head, waiting(0));
        QCOMPARE(back.at(0).firstMs, qint64(100));
        QCOMPARE(back.at(3).failures, 1);
        QCOMPARE(back.at(3).nextMs, 10'000 + keylog::kRetry.first);

        // Cleared by its proof, or by becoming the head held; one more fits again then.
        QVERIFY(store.settle(waiting(1)));
        QVERIFY(!store.settle(waiting(1)));
        store.setHead(server.pk, waiting(2));
        QCOMPARE(store.unproven(server.pk).size(), KeyLogStore::kMaxUnprovenKept - 2);
        const QList<KeyLogStore::Unproven> left = store.unproven(server.pk);
        QVERIFY(std::none_of(left.cbegin(), left.cend(),
                             [&](const KeyLogStore::Unproven& u) { return u.head == waiting(2) || u.head == waiting(1); }));

        // Every one due at once on a new connection.
        store.makeDue();
        QCOMPARE(store.unproven(server.pk).at(1).nextMs, qint64(0));

        // Another server key (one the user accepted): the old log's heads can never be proven; they go.
        store.setHead(other.pk, other.sign(3, storeOf(3).frontier.root(), 1));
        QVERIFY(store.unproven(server.pk).isEmpty());
        QVERIFY(store.unproven(other.pk).isEmpty());
        store.close();
        QFile::remove(KeyLogStore::pathFor(kAccount));
    }

    void unprovenBackoffAndCannotVerify() {
        // 1 min after the first failure, doubling, 1 h at most.
        QCOMPARE(keylog::kRetry.after(0), qint64(0));
        QCOMPARE(keylog::kRetry.after(1), 60'000LL);
        QCOMPARE(keylog::kRetry.after(2), 120'000LL);
        QCOMPARE(keylog::kRetry.after(3), 240'000LL);
        QCOMPARE(keylog::kRetry.after(6), 1'920'000LL);
        QCOMPARE(keylog::kRetry.after(7), 3'600'000LL);
        QCOMPARE(keylog::kRetry.after(1000), 3'600'000LL);

        // A day unproven, or 12 failed checks: cannot verify. A clock set back counts no time.
        const qint64 first = 1'000'000;
        const qint64 day = keylog::kUnprovenTooLongMs;
        QVERIFY(!keylog::cannotVerify(first, 0, first));
        QVERIFY(!keylog::cannotVerify(first, 11, first + day - 1));
        QVERIFY(keylog::cannotVerify(first, 12, first + 1));
        QVERIFY(keylog::cannotVerify(first, 0, first + day));
        QVERIFY(!keylog::cannotVerify(first, 3, first - 5 * day));

        // Each failure counted in the store moves the next ask out by the schedule.
        const Server server(0);
        const keylog::SignedHead held = server.sign(5, keylog::leafHash("held"), 10);
        const keylog::SignedHead waiting = server.sign(8, keylog::leafHash("waiting"), 20);
        KeyLogStore& store = KeyLogStore::instance();
        QFile::remove(KeyLogStore::pathFor(kAccount));
        store.open(kAccount, kKey);
        store.setHead(server.pk, held);
        QVERIFY(store.addUnproven(server.pk, waiting, first));
        qint64 now = first;
        for (int i = 1; i <= keylog::kUnprovenTooManyFailures; ++i) {
            store.noteFailure(waiting, now);
            const KeyLogStore::Unproven u = store.unproven(server.pk).first();
            QCOMPARE(u.failures, i);
            QCOMPARE(u.nextMs, now + keylog::kRetry.after(i));
            QCOMPARE(keylog::cannotVerify(u.firstMs, u.failures, u.nextMs), i >= keylog::kUnprovenTooManyFailures);
            now = u.nextMs;
        }

        // Proven: nothing waits, nothing to warn about.
        QVERIFY(store.settle(waiting));
        QVERIFY(store.unproven(server.pk).isEmpty());
        store.close();
        QFile::remove(KeyLogStore::pathFor(kAccount));
    }

    void resolvedContradictionsStayResolved() {
        const Server server(0);
        const keylog::SignedHead held = server.sign(5, keylog::leafHash("a"), 10);
        const keylog::SignedHead fork = server.sign(5, keylog::leafHash("b"), 11);
        const keylog::SignedHead another = server.sign(5, keylog::leafHash("c"), 12);
        KeyLogStore& store = KeyLogStore::instance();
        QFile::remove(KeyLogStore::pathFor(kAccount));
        store.open(kAccount, kKey);

        KeyLogStore::Contradiction c;
        c.serverKey = server.pk;
        c.held = held;
        c.other = fork;
        QVERIFY(store.addContradiction(c));
        const QString id = store.contradictions().first().id;
        QVERIFY(store.acknowledge(id));
        QVERIFY(!store.acknowledge(id));
        QVERIFY(store.standing(server.pk).isEmpty());
        QVERIFY(store.acknowledged(id));

        // The same two heads (either way round) raise nothing again, also after a close; any other pair does.
        KeyLogStore::Contradiction swapped = c;
        swapped.held = fork;
        swapped.other = held;
        QVERIFY(!store.addContradiction(swapped));
        store.close();
        store.open(kAccount, kKey);
        QVERIFY(store.acknowledged(id));
        QVERIFY(!store.addContradiction(c));
        KeyLogStore::Contradiction fresh = c;
        fresh.other = another;
        QVERIFY(store.addContradiction(fresh));
        QCOMPARE(store.standing(server.pk).size(), 1);
        store.close();
        QFile::remove(KeyLogStore::pathFor(kAccount));
    }

    void gossipTellsTheNewestUnprovenToo() {
        const Server server(0);
        const keylog::SignedHead held = server.sign(5, keylog::leafHash("held"), 10);
        const keylog::SignedHead waiting = server.sign(9, keylog::leafHash("waiting"), 20);
        const qint64 day = keylog::kGossipIntervalMs;

        // Told the head held only: due again (a day on) once a head waits; told both: not again.
        const keylog::GossipSent heldOnly{ 5, held.root, 1000, 0, {} };
        QVERIFY(!keylog::gossipDue(held, heldOnly, 1000 + day));
        QVERIFY(keylog::gossipDue(held, heldOnly, 1000 + day, waiting));
        QVERIFY(!keylog::gossipDue(held, heldOnly, 1000 + day - 1, waiting));
        const keylog::GossipSent both{ 5, held.root, 1000, 9, waiting.root };
        QVERIFY(!keylog::gossipDue(held, both, 1000 + 2 * day, waiting));
        QVERIFY(!keylog::gossipDue(held, both, 1000 + 2 * day));

        // Kept with the conversation, sealed.
        KeyLogStore& store = KeyLogStore::instance();
        QFile::remove(KeyLogStore::pathFor(kAccount));
        store.open(kAccount, kKey);
        store.setHead(server.pk, held);
        store.noteGossip({ QStringLiteral("7") }, held, 1000, waiting);
        store.close();
        store.open(kAccount, kKey);
        QCOMPARE(store.gossipSent(QStringLiteral("7"))->extraSize, quint64(9));
        QCOMPARE(store.gossipSent(QStringLiteral("7"))->extraRoot, waiting.root);
        store.close();
        QFile::remove(KeyLogStore::pathFor(kAccount));
    }
    // --- A linked server's answers (17g-2a decision 9) ----------------------------------------

    void remoteAnswersAreCheckedAgainstHeldAndWitness() {
        using R = keylog::RemoteCheck::Result;
        const Server b(0x51), other(0x52);
        const qint64 ts = 1700000000000;

        // B's log: ten leaves, user 7's identity at 10, its list at 11, three more.
        Store s = storeOf(10);
        const QByteArray dh(32, '\x01'), sign(32, '\x02');
        DeviceList list;
        list.version = 1;
        list.ids = QStringList{ QString(32, QLatin1Char('a')) };
        list.signature = QByteArray(64, '\x03');
        s.appendHash(keylog::leafHash(keylog::identityLeaf(7, dh, sign, ts)));
        s.appendHash(keylog::leafHash(keylog::deviceListLeaf(7, 1, list.ids, list.signature, ts)));
        for (int i = 12; i < 15; ++i) s.append(leafBytes(i));
        const auto rootAt = [&](uint64_t n) { return *keylog::rootOf(n, s.source()); };
        const keylog::SignedHead head = b.sign(15, rootAt(15), ts);

        QJsonObject listJson = list.toJson();
        listJson["log"] = QJsonObject{ { "index", 11 }, { "leafTimestamp", QString::number(ts) }, { "sth", head.toJson() },
                                       { "proof", b64(*keylog::inclusionProof(11, 15, s.source())) } };
        const QJsonObject base{ { "log", QJsonObject{ { "index", 10 }, { "leafTimestamp", QString::number(ts) }, { "sth", head.toJson() },
                                                      { "proof", b64(*keylog::inclusionProof(10, 15, s.source())) } } },
                                { "list", listJson } };

        // Its proofs hold under B's key (the store key's userId is what the leaf names).
        QVERIFY(keylog::verifyIdentity(base["log"], QStringLiteral("7"), dh, sign, b.pk));
        QVERIFY(keylog::verifyDeviceList(listJson["log"], QStringLiteral("7"), list, b.pk));

        // Nothing held, no witness yet: taken.
        keylog::RemoteCheck c = keylog::checkRemote(b.pk, base, std::nullopt);
        QCOMPARE(c.result, R::Ok);
        QCOMPARE(c.head, head);

        // Under another server's key: refused like a wrong key.
        QCOMPARE(keylog::checkRemote(other.pk, base, std::nullopt).result, R::Refused);

        // Held 8: the consistency proof from 8 must come and verify.
        const keylog::SignedHead held = b.sign(8, rootAt(8), ts - 5);
        QJsonObject withProof = base;
        withProof["consistency"] = QJsonObject{ { "from", 8 }, { "to", 15 }, { "proof", b64(*keylog::consistencyProof(8, 15, s.source())) } };
        QCOMPARE(keylog::checkRemote(b.pk, withProof, held).result, R::Ok);
        QCOMPARE(keylog::checkRemote(b.pk, base, held).result, R::Refused);

        QJsonObject wrongFrom = withProof;
        wrongFrom["consistency"] = QJsonObject{ { "from", 7 }, { "to", 15 }, { "proof", b64(*keylog::consistencyProof(7, 15, s.source())) } };
        QCOMPARE(keylog::checkRemote(b.pk, wrongFrom, held).result, R::Refused);

        QList<QByteArray> tampered = *keylog::consistencyProof(8, 15, s.source());
        tampered[0][0] = char(tampered[0][0] ^ 1);
        QJsonObject badProof = base;
        badProof["consistency"] = QJsonObject{ { "from", 8 }, { "to", 15 }, { "proof", b64(tampered) } };
        c = keylog::checkRemote(b.pk, badProof, held);
        QCOMPARE(c.result, R::BadProof);
        QCOMPARE(c.against, held);
        QVERIFY(!c.viaWitness);

        // The same size with another root: a fork. Older than held: refused (a rollback).
        const keylog::SignedHead forked = b.sign(15, QByteArray(32, '\x09'), ts);
        c = keylog::checkRemote(b.pk, base, forked);
        QCOMPARE(c.result, R::Fork);
        QCOMPARE(c.head, head);
        QCOMPARE(keylog::checkRemote(b.pk, base, b.sign(20, QByteArray(32, '\x08'), ts)).result, R::Refused);
        QCOMPARE(keylog::checkRemote(b.pk, base, head).result, R::Ok);

        // Two fetches at once: both asked from 8; the first answer held 15 meanwhile. The second, under 14 with a
        // proof from 8, still verifies against the heads held (8 is among them); one from a size never held does not.
        const keylog::SignedHead h14 = b.sign(14, rootAt(14), ts);
        QJsonObject at14 = QJsonObject{ { "log", QJsonObject{ { "index", 10 }, { "leafTimestamp", QString::number(ts) }, { "sth", h14.toJson() },
                                                              { "proof", b64(*keylog::inclusionProof(10, 14, s.source())) } } },
                                        { "consistency", QJsonObject{ { "from", 8 }, { "to", 14 },
                                                                      { "proof", b64(*keylog::consistencyProof(8, 14, s.source())) } } } };
        QCOMPARE(keylog::checkRemote(b.pk, at14, QList<keylog::SignedHead>{ held, head }).result, R::Ok);
        QCOMPARE(keylog::checkRemote(b.pk, at14, QList<keylog::SignedHead>{ head }).result, R::Refused);

        // The home server's view: B's head 12 as it verified it, with the proof from it.
        const keylog::SignedHead witness = b.sign(12, rootAt(12), ts - 1);
        QJsonObject withWitness = base;
        withWitness["witness"] = QJsonObject{ { "sth", witness.toJson() } };
        withWitness["witnessConsistency"] = QJsonObject{ { "proof", b64(*keylog::consistencyProof(12, 15, s.source())) } };
        QCOMPARE(keylog::checkRemote(b.pk, withWitness, std::nullopt).result, R::Ok);

        // Without its proof (that server did not prove from this witness): the witness cannot be compared, taken.
        QJsonObject noWitnessProof = withWitness;
        noWitnessProof.remove("witnessConsistency");
        QCOMPARE(keylog::checkRemote(b.pk, noWitnessProof, std::nullopt).result, R::Ok);
        QJsonObject brokenWitnessProof = withWitness;
        brokenWitnessProof["witnessConsistency"] = QJsonObject{ { "proof", "x" } };
        QCOMPARE(keylog::checkRemote(b.pk, brokenWitnessProof, std::nullopt).result, R::Refused);

        QList<QByteArray> tamperedWitness = *keylog::consistencyProof(12, 15, s.source());
        tamperedWitness.last()[3] = char(tamperedWitness.last()[3] ^ 4);
        QJsonObject badWitness = withWitness;
        badWitness["witnessConsistency"] = QJsonObject{ { "proof", b64(tamperedWitness) } };
        c = keylog::checkRemote(b.pk, badWitness, std::nullopt);
        QCOMPARE(c.result, R::BadProof);
        QVERIFY(c.viaWitness);

        QJsonObject forkedWitness = base;
        forkedWitness["witness"] = QJsonObject{ { "sth", forked.toJson() } };
        c = keylog::checkRemote(b.pk, forkedWitness, std::nullopt);
        QCOMPARE(c.result, R::Fork);
        QVERIFY(c.viaWitness);

        // A witness newer than the answer, or signed by someone else: refused.
        QJsonObject newerWitness = base;
        newerWitness["witness"] = QJsonObject{ { "sth", b.sign(16, QByteArray(32, '\x07'), ts).toJson() } };
        QCOMPARE(keylog::checkRemote(b.pk, newerWitness, std::nullopt).result, R::Refused);
        QJsonObject strangerWitness = withWitness;
        strangerWitness["witness"] = QJsonObject{ { "sth", other.sign(12, rootAt(12), ts).toJson() } };
        QCOMPARE(keylog::checkRemote(b.pk, strangerWitness, std::nullopt).result, R::Refused);

        // One head for the whole answer; none at all is nothing.
        QJsonObject twoHeads = base;
        QJsonObject otherList = listJson;
        QJsonObject otherLog = otherList["log"].toObject();
        otherLog["sth"] = b.sign(15, rootAt(15), ts + 1).toJson();
        otherList["log"] = otherLog;
        twoHeads["list"] = otherList;
        QCOMPARE(keylog::checkRemote(b.pk, twoHeads, std::nullopt).result, R::Refused);
        QCOMPARE(keylog::checkRemote(b.pk, QJsonObject{ { "userId", "7" } }, std::nullopt).result, R::Refused);
    }

    void storeHoldsAHeadPerLinkedServer() {
        KeyLogStore& store = KeyLogStore::instance();
        QFile::remove(KeyLogStore::pathFor(kAccount));
        store.open(kAccount, kKey);
        const Server home(0x61), b(0x62), c(0x63);
        const keylog::SignedHead homeHead = home.sign(3, QByteArray(32, '\x01'), 1);
        const keylog::SignedHead b8 = b.sign(8, QByteArray(32, '\x02'), 2);
        const keylog::SignedHead b12 = b.sign(12, QByteArray(32, '\x03'), 3);
        const keylog::SignedHead c5 = c.sign(5, QByteArray(32, '\x04'), 4);

        store.setHead(home.pk, homeHead);
        store.setRemoteHead(b.pk, b8);
        store.setRemoteHead(c.pk, c5);
        QCOMPARE(*store.remoteHead(b.pk), b8);
        QCOMPARE(*store.remoteHead(c.pk), c5);
        QCOMPARE(*store.head(home.pk), homeHead);

        // Each server's apart from the home server's; only ever larger.
        QVERIFY(!store.head(b.pk));
        QVERIFY(!store.remoteHead(home.pk));
        store.setRemoteHead(b.pk, b12);
        store.setRemoteHead(b.pk, b8);
        QCOMPARE(*store.remoteHead(b.pk), b12);

        // Sealed, read back; one not signed by its key is not.
        store.close();
        store.open(kAccount, kKey);
        QCOMPARE(*store.remoteHead(b.pk), b12);
        QCOMPARE(*store.remoteHead(c.pk), c5);
        QCOMPARE(*store.head(home.pk), homeHead);
        store.setRemoteHead(c.pk, b.sign(9, QByteArray(32, '\x05'), 5));
        store.close();
        store.open(kAccount, kKey);
        QCOMPARE(store.remoteHead(c.pk)->size, quint64(5));   // the head signed by another key is not read back
        QCOMPARE(*store.remoteHead(b.pk), b12);
        QCOMPARE(store.remoteHeads(b.pk).size(), 2);

        // Marked as resolved against the head held: followed from the head it showed, smaller or not.
        store.rebaseRemoteHead(b.pk, b8);
        QCOMPARE(*store.remoteHead(b.pk), b8);
        QCOMPARE(store.remoteHeads(b.pk).size(), 1);
        const Server d(0x64);
        store.rebaseRemoteHead(d.pk, d.sign(5, QByteArray(32, '\x06'), 6));   // none held for it: nothing to follow
        QVERIFY(!store.remoteHead(d.pk));

        // The last few kept, the largest never dropped.
        for (quint64 n = 20; n < 20 + KeyLogStore::kMaxRemoteHeads + 3; ++n) store.setRemoteHead(b.pk, b.sign(n, QByteArray(32, char(n)), 7));
        store.setRemoteHead(b.pk, b.sign(9, QByteArray(32, '\x09'), 8));
        QCOMPARE(store.remoteHeads(b.pk).size(), KeyLogStore::kMaxRemoteHeads);
        QCOMPARE(store.remoteHead(b.pk)->size, quint64(20 + KeyLogStore::kMaxRemoteHeads + 2));
        store.close();
        QFile::remove(KeyLogStore::pathFor(kAccount));
    }
};

QTEST_GUILESS_MAIN(TestKeyLog)
#include "tst_keylog.moc"
