/**
 * @file tst_linktransfer.cpp
 * @brief The link transfer: what is exported, a round trip resealed under the new device's key,
 *        and everything a relay could do to the stream refused.
 */

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QtEndian>
#include <sodium.h>

#include "src/controllers/friends/DmFriendsController.h"
#include "src/store/DmUnreadStore.h"
#include "src/store/FavouriteChannels.h"
#include "src/store/FirstContactStore.h"
#include "src/store/GifFavorites.h"
#include "src/store/KeyLogStore.h"
#include "src/store/LocalBlocks.h"
#include "src/store/MemberNotes.h"
#include "src/store/NotifySettings.h"
#include "src/store/PlexusPeersStore.h"
#include "src/store/ReadStateStore.h"
#include "src/store/SavedMessages.h"
#include "src/store/SealedAccountStore.h"
#include "src/store/dm/DmPeerIdentityStore.h"
#include "src/sync/LinkTransfer.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/LocalVault.h"
#include "src/vault/SealedFiles.h"

using synapsys::network::LinkTransfer;
using synapsys::network::AccountFiles;
using synapsys::network::LocalVault;
using synapsys::network::SealedFiles;
using Kind = LinkTransfer::Kind;
using Status = LinkTransfer::Reader::Status;

namespace {
    const QString kAccount = QStringLiteral("A1B2C3D4E5F60718293A4B5C6D7E8F93");
    const QString kOther = QStringLiteral("B1B2C3D4E5F60718293A4B5C6D7E8F93");
    const quint64 kUser = 4242;
    const QString kTag = QStringLiteral("0123456789abcdef0123456789abcdef");
    const QString kDevice = QString(32, QLatin1Char('d'));

    QByteArray randomBytes(int n) {
        QByteArray k(n, '\0');
        randombytes_buf(k.data(), static_cast<size_t>(n));
        return k;
    }

    QString path(const QString& name) { return AccountFiles::dataDir() + QLatin1Char('/') + name; }

    void writeSealed(const QString& name, const QByteArray& key, const QByteArray& plain, const QJsonObject& extra = {}) {
        QJsonObject obj = SealedFiles::seal(key, plain);
        for (auto it = extra.begin(); it != extra.end(); ++it) obj.insert(it.key(), it.value());
        QDir().mkpath(QFileInfo(path(name)).absolutePath());
        SealedFiles::writeJsonAtomically(path(name), obj);
    }

    QByteArray openFile(const QString& name, const QByteArray& key) {
        return SealedFiles::open(key, SealedFiles::readJson(path(name)));
    }

    LinkTransfer::Header header(const QString& account = kAccount) { return { account, kUser, kTag, {}, {} }; }

    /** @brief Hand-made streams, for what a correct writer never sends. */
    struct Forger {
        crypto_secretstream_xchacha20poly1305_state st{};
        QByteArray head = QByteArray(crypto_secretstream_xchacha20poly1305_HEADERBYTES, 0);
        bool first = true;

        explicit Forger(const QByteArray& isk) {
            const QByteArray key = LinkTransfer::streamKey(isk);
            crypto_secretstream_xchacha20poly1305_init_push(&st, reinterpret_cast<unsigned char*>(head.data()),
                                                            reinterpret_cast<const unsigned char*>(key.constData()));
        }

        static void record(QByteArray& out, char type, const QByteArray& bytes) {
            out += type;
            const quint32 len = qToBigEndian(static_cast<quint32>(bytes.size()));
            out.append(reinterpret_cast<const char*>(&len), 4);
            out += bytes;
        }

        QByteArray payload(const QByteArray& plain, bool final = false) {
            QByteArray out = first ? head : QByteArray();
            first = false;
            const int off = static_cast<int>(out.size());
            out.resize(off + plain.size() + crypto_secretstream_xchacha20poly1305_ABYTES);
            unsigned long long len = 0;
            crypto_secretstream_xchacha20poly1305_push(&st, reinterpret_cast<unsigned char*>(out.data() + off), &len,
                reinterpret_cast<const unsigned char*>(plain.constData()), plain.size(), nullptr, 0,
                final ? crypto_secretstream_xchacha20poly1305_TAG_FINAL : crypto_secretstream_xchacha20poly1305_TAG_MESSAGE);
            out.resize(off + static_cast<int>(len));
            return out;
        }

        static QByteArray json(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

        static QByteArray headerRecord(const QString& account = kAccount, const QString& deviceId = QString()) {
            QByteArray out;
            QJsonObject h{ { "v", 1 }, { "accountId", account }, { "userId", QString::number(kUser) }, { "serverTag", kTag }, { "total", 10 } };
            if (!deviceId.isEmpty()) h["deviceId"] = deviceId;
            record(out, 'H', json(h));
            return out;
        }

        /** @brief One whole item: its 'I' record and its bytes; counts it. */
        static void item(QByteArray& out, const QString& kind, const QString& name, const QJsonObject& body,
                         int& items, qint64& bytes) {
            const QByteArray data = json(body);
            record(out, 'I', json({ { "kind", kind }, { "name", name }, { "size", data.size() } }));
            record(out, 'D', data);
            ++items;
            bytes += data.size();
        }

        /** @brief The identity and the account keys, without which no transfer ends. */
        static void required(QByteArray& out, int& items, qint64& bytes) {
            item(out, "identity", QStringLiteral("dm_identity_%1.json").arg(kAccount), { { "dh", "x" } }, items, bytes);
            item(out, "accountKeys", QStringLiteral("dm_account_keys_%1.json").arg(kAccount), { { "sk", "a" } }, items, bytes);
        }
    };

    Status feed(LinkTransfer::Reader& r, const QList<QByteArray>& payloads) {
        for (const QByteArray& p : payloads) r.consume(p);
        return r.status();
    }
}

class TestLinkTransfer : public QObject {
    Q_OBJECT

    QByteArray oldKey_, isk_;

    /** @brief The old device's files, and some that must never leave it. */
    void makeStores() {
        writeSealed(QStringLiteral("dm_identity_%1.json").arg(kAccount), oldKey_, R"({"dh":"x","sign":"y"})");
        writeSealed(QStringLiteral("dm_account_keys_%1.json").arg(kAccount), oldKey_, R"({"sk":"a","ck":"b","version":1})");
        writeSealed(QStringLiteral("dm_peers_%1.json").arg(kAccount), oldKey_, R"({"7":{"name":"p"}})");
        writeSealed(QStringLiteral("dm_conv_%1_7.json").arg(kAccount), oldKey_, R"({"keepOut":false,"keepIn":true})",
                    { { "v", 1 } });

        // A history with envelopes nested inside, and big enough to span payloads.
        QJsonArray messages;
        for (int i = 0; i < 6; ++i) {
            QJsonObject m;
            m["id"] = i;
            m["sealed"] = SealedFiles::seal(oldKey_, randomBytes(64 * 1024).toHex());
            messages.append(m);
        }
        QJsonObject history;
        history["v"] = 3;
        history["messages"] = messages;
        SealedFiles::writeJsonAtomically(path(QStringLiteral("dm_history_%1_7.json").arg(kAccount)), history);

        writeSealed(QStringLiteral("gifs/%1/index.json").arg(kAccount), oldKey_, R"([{"hash":"h"}])");
        writeSealed(QStringLiteral("gifs/%1/%2.json").arg(kAccount, QString(64, QLatin1Char('a'))), oldKey_, randomBytes(3000));

        // Never exported.
        writeSealed(QStringLiteral("dm_prekeys_%1.json").arg(kAccount), oldKey_, "{}");
        writeSealed(QStringLiteral("dm_session_%1_7_%2.json").arg(kAccount, kDevice), oldKey_, "{}");
        writeSealed(QStringLiteral("dm_device_%1.json").arg(kAccount), oldKey_, "{}");
        writeSealed(QStringLiteral("dm_vault_%1.json").arg(kAccount), oldKey_, "{}");
        writeSealed(QStringLiteral("dm_identity_%1.json").arg(kOther), oldKey_, "{}");
    }

    QList<QByteArray> writeAll(const QByteArray& isk, QMap<QString, QString> names = {}) {
        LinkTransfer::Writer w(isk, header(), LinkTransfer::exportableFiles(kAccount),
                               [this](const QString& name) { return LinkTransfer::readStore(kAccount, name, oldKey_); },
                               names);
        QList<QByteArray> out;
        while (!w.finished()) {
            const QByteArray p = w.next();
            if (p.isEmpty()) break;
            out << p;
        }
        if (!w.finished() || w.failed()) qWarning() << "writer:" << w.error();
        return out;
    }

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_linktransfer"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() {
        LocalVault::eraseAccount(kAccount);
        LocalVault::eraseAccount(kOther);
        QDir(AccountFiles::dataDir() + QStringLiteral("/gifs")).removeRecursively();
        oldKey_ = randomBytes(32);
        isk_ = randomBytes(32);
        makeStores();
    }

    void cleanupTestCase() {
        LocalVault::eraseAccount(kAccount);
        LocalVault::eraseAccount(kOther);
    }

    // Opt-in per store: of every per-account file on the registry, a link carries exactly these.
    void theLinkCarriesExactlyTheseStores() {
        using namespace synapsys::network;
        for (auto pathFor : { &DmPeerIdentityStore::pathFor, &DmUnreadStore::pathFor, &SavedMessages::pathFor,
                              &MemberNotes::pathFor, &FavouriteChannels::pathFor, &NotifySettings::pathFor,
                              &ReadStateStore::pathFor, &PlexusPeersStore::pathFor, &synapsys::controller::DmFriendsController::pathFor,
                              &FirstContactStore::pathFor, &KeyLogStore::pathFor, &LocalBlocks::pathFor, &GifFavorites::pathFor })
            QVERIFY(!pathFor(kAccount).isEmpty());

        QSet<QString> expected;
        for (const char* stem : { "dm_peers", "dm_unread", "saved_messages", "member_notes", "favourite_channels",
                                  "notify_settings", "read_state", "plexus_peers", "friends" })
            expected.insert(QStringLiteral("%1_%2.json").arg(QLatin1String(stem), kAccount));
        QCOMPARE(SealedStores::linkFiles(kAccount), expected);
    }

    void onlyTheAllowedFilesAreExported() {
        QStringList names;
        QList<Kind> kinds;
        for (const LinkTransfer::Entry& e : LinkTransfer::exportableFiles(kAccount)) {
            names << e.name;
            kinds << e.kind;
            QVERIFY(e.sizeHint > 0);
        }
        QCOMPARE(names.size(), 7);
        QCOMPARE(kinds.first(), Kind::Identity);
        QCOMPARE(kinds.at(1), Kind::AccountKeys);
        QCOMPARE(kinds.last(), Kind::Gif);
        QVERIFY(names.contains(QStringLiteral("dm_conv_%1_7.json").arg(kAccount)));
        QVERIFY(names.contains(QStringLiteral("dm_history_%1_7.json").arg(kAccount)));
        for (const QString& n : names) {
            QVERIFY2(!n.startsWith(QLatin1String("dm_prekeys_")) && !n.startsWith(QLatin1String("dm_session_"))
                     && !n.startsWith(QLatin1String("dm_device_")) && !n.startsWith(QLatin1String("dm_vault_"))
                     && !n.contains(kOther), qPrintable(n));
        }

        QVERIFY(!LinkTransfer::kindOf(QStringLiteral("../dm_peers_%1.json").arg(kAccount), kAccount));
        QVERIFY(!LinkTransfer::kindOf(QStringLiteral("gifs/%1/../x.json").arg(kAccount), kAccount));
        QVERIFY(!LinkTransfer::kindOf(QStringLiteral("dm_history_%1_7x.json").arg(kAccount), kAccount));
        QVERIFY(!LinkTransfer::kindOf(QStringLiteral("dm_peers_%1.json").arg(kAccount), QStringLiteral("*")));

        // Read only as opened copies, and only with the key that opens every envelope.
        const QString peers = QStringLiteral("dm_peers_%1.json").arg(kAccount);
        const std::optional<QJsonObject> opened = LinkTransfer::readStore(kAccount, peers, oldKey_);
        QVERIFY(opened && opened->contains("$plain") && !opened->contains("cipher"));
        QVERIFY(!LinkTransfer::readStore(kAccount, peers, randomBytes(32)));
        QVERIFY(!LinkTransfer::readStore(kAccount, QStringLiteral("dm_prekeys_%1.json").arg(kAccount), oldKey_));
    }

    void roundTripResealedUnderTheNewKey() {
        QMap<QString, QString> names{ { kDevice, QStringLiteral("Desk") } };
        const QList<QByteArray> payloads = writeAll(isk_, names);
        QVERIFY(payloads.size() >= 3);   // the history spans payloads
        for (const QByteArray& p : payloads) QVERIFY(p.size() <= LinkTransfer::kMaxPayloadBytes);

        QList<LinkTransfer::Item> items;
        qint64 lastDone = -1, lastTotal = 0;
        LinkTransfer::Reader r(isk_, header(), [&](const LinkTransfer::Item& item) { items << item; return true; },
                               [&](qint64 done, qint64 total) { QVERIFY(done >= lastDone); lastDone = done; lastTotal = total; });
        QCOMPARE(feed(r, payloads), Status::Finished);
        QCOMPARE(items.size(), 8);
        QCOMPARE(items.last().kind, Kind::Devices);
        QCOMPARE(r.deviceNames().value(kDevice), QStringLiteral("Desk"));
        QCOMPARE(lastDone, lastTotal);

        // On the new device: everything the old one had goes, sealed under its own key.
        const QByteArray newKey = randomBytes(32);
        const QByteArray identityBefore = openFile(QStringLiteral("dm_identity_%1.json").arg(kAccount), oldKey_);
        const QByteArray gifBefore = openFile(QStringLiteral("gifs/%1/%2.json").arg(kAccount, QString(64, QLatin1Char('a'))), oldKey_);
        LocalVault::eraseAccount(kAccount);
        QDir(AccountFiles::dataDir() + QStringLiteral("/gifs")).removeRecursively();

        for (const LinkTransfer::Item& item : items) {
            if (item.kind == Kind::Devices) continue;
            QVERIFY(LinkTransfer::writeStore(kAccount, item.name, item.json, newKey));
        }
        QCOMPARE(openFile(QStringLiteral("dm_identity_%1.json").arg(kAccount), newKey), identityBefore);
        QCOMPARE(openFile(QStringLiteral("gifs/%1/%2.json").arg(kAccount, QString(64, QLatin1Char('a'))), newKey), gifBefore);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, openFile(QStringLiteral("dm_identity_%1.json").arg(kAccount), oldKey_));

        // Fields beside a seal stay, nested envelopes are resealed too.
        const QJsonObject conv = SealedFiles::readJson(path(QStringLiteral("dm_conv_%1_7.json").arg(kAccount)));
        QCOMPARE(conv.value("v").toInt(), 1);
        const QJsonObject history = SealedFiles::readJson(path(QStringLiteral("dm_history_%1_7.json").arg(kAccount)));
        QCOMPARE(history.value("v").toInt(), 3);
        const QJsonObject firstSealed = history.value("messages").toArray().first().toObject().value("sealed").toObject();
        QCOMPARE(SealedFiles::open(newKey, firstSealed).size(), 128 * 1024);

        // A devices item is not a file; a name off the list is not written.
        QVERIFY(!LinkTransfer::writeStore(kAccount, QStringLiteral("devices"), {}, newKey));
        QVERIFY(!LinkTransfer::writeStore(kAccount, QStringLiteral("dm_prekeys_%1.json").arg(kAccount), {}, newKey));
    }

    void tamperingIsDetected() {
        QList<QByteArray> payloads = writeAll(isk_);
        payloads[1][100] = static_cast<char>(payloads[1][100] ^ 0x01);
        LinkTransfer::Reader r(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(feed(r, payloads), Status::Failed);
    }

    void anotherKeyOpensNothing() {
        const QList<QByteArray> payloads = writeAll(isk_);
        int seen = 0;
        LinkTransfer::Reader r(randomBytes(32), header(), [&](const LinkTransfer::Item&) { ++seen; return true; });
        QCOMPARE(r.consume(payloads.first()), Status::Failed);
        QCOMPARE(seen, 0);
    }

    void truncationIsNotAFinish() {
        QList<QByteArray> payloads = writeAll(isk_);

        // The last one missing: never finished.
        LinkTransfer::Reader cut(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(feed(cut, payloads.mid(0, payloads.size() - 1)), Status::InProgress);

        // One missing in the middle, or two swapped: refused.
        QList<QByteArray> gap = payloads;
        gap.removeAt(1);
        LinkTransfer::Reader r1(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(feed(r1, gap), Status::Failed);

        QList<QByteArray> swapped = payloads;
        swapped.swapItemsAt(1, 2);
        LinkTransfer::Reader r2(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(feed(r2, swapped), Status::Failed);

        // Anything after the end.
        LinkTransfer::Reader r3(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(feed(r3, payloads), Status::Finished);
        QCOMPARE(r3.consume(payloads.last()), Status::Failed);
    }

    void aTransferForAnotherAccountIsRefused() {
        const QList<QByteArray> payloads = writeAll(isk_);
        LinkTransfer::Reader r(isk_, header(kOther), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(feed(r, payloads), Status::Failed);
    }

    void aSinkThatCannotWriteStopsIt() {
        const QList<QByteArray> payloads = writeAll(isk_);
        LinkTransfer::Reader r(isk_, header(), [](const LinkTransfer::Item&) { return false; });
        QCOMPARE(feed(r, payloads), Status::Failed);
    }

    void oversizeIsRefused() {
        Forger f(isk_);
        QByteArray plain = Forger::headerRecord();
        Forger::record(plain, 'I', Forger::json({ { "kind", "store" },
                                                  { "name", QStringLiteral("dm_peers_%1.json").arg(kAccount) },
                                                  { "size", static_cast<double>(LinkTransfer::kMaxItemBytes + 1) } }));
        LinkTransfer::Reader r(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r.consume(f.payload(plain)), Status::Failed);

        // An item longer than it said.
        Forger g(isk_);
        plain = Forger::headerRecord();
        Forger::record(plain, 'I', Forger::json({ { "kind", "store" },
                                                  { "name", QStringLiteral("dm_peers_%1.json").arg(kAccount) },
                                                  { "size", 2 } }));
        Forger::record(plain, 'D', "{}x");
        LinkTransfer::Reader r2(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r2.consume(g.payload(plain)), Status::Failed);

        // A payload over the cap.
        LinkTransfer::Reader r3(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r3.consume(QByteArray(LinkTransfer::kMaxPayloadBytes + 1, 'x')), Status::Failed);
    }

    void badNamesAreRefused() {
        const QList<QPair<QString, QString>> bad = {
            { "store", QStringLiteral("dm_prekeys_%1.json").arg(kAccount) },
            { "store", QStringLiteral("dm_session_%1_7_%2.json").arg(kAccount, kDevice) },
            { "store", QStringLiteral("dm_device_%1.json").arg(kAccount) },
            { "store", QStringLiteral("dm_vault_%1.json").arg(kAccount) },
            { "store", QStringLiteral("dm_peers_%1.json").arg(kOther) },
            { "store", QStringLiteral("../dm_peers_%1.json").arg(kAccount) },
            { "identity", QStringLiteral("dm_peers_%1.json").arg(kAccount) },    // not what it claims
            { "store", QStringLiteral("dm_identity_%1.json").arg(kAccount) },
            { "devices", QStringLiteral("names") },
            { "unknown", QStringLiteral("dm_peers_%1.json").arg(kAccount) },
        };
        for (const auto& [kind, name] : bad) {
            Forger f(isk_);
            QByteArray plain = Forger::headerRecord();
            Forger::record(plain, 'I', Forger::json({ { "kind", kind }, { "name", name }, { "size", 2 } }));
            Forger::record(plain, 'D', "{}");
            int seen = 0;
            LinkTransfer::Reader r(isk_, header(), [&](const LinkTransfer::Item&) { ++seen; return true; });
            QCOMPARE(r.consume(f.payload(plain)), Status::Failed);
            QCOMPARE(seen, 0);
        }

        // The same name twice.
        Forger f(isk_);
        QByteArray plain = Forger::headerRecord();
        for (int i = 0; i < 2; ++i) {
            Forger::record(plain, 'I', Forger::json({ { "kind", "store" }, { "name", QStringLiteral("dm_peers_%1.json").arg(kAccount) }, { "size", 2 } }));
            Forger::record(plain, 'D', "{}");
        }
        LinkTransfer::Reader r(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r.consume(f.payload(plain)), Status::Failed);
    }

    void theEndMustMatchAndComeLast() {
        // An end that counts other than what came.
        Forger f(isk_);
        QByteArray plain = Forger::headerRecord();
        Forger::record(plain, 'F', Forger::json({ { "items", 1 }, { "bytes", 0 } }));
        LinkTransfer::Reader r(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r.consume(f.payload(plain, true)), Status::Failed);

        // An end outside the final message.
        Forger g(isk_);
        plain = Forger::headerRecord();
        Forger::record(plain, 'F', Forger::json({ { "items", 0 }, { "bytes", 0 } }));
        LinkTransfer::Reader r2(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r2.consume(g.payload(plain, false)), Status::Failed);

        // A final message without one.
        Forger h(isk_);
        LinkTransfer::Reader r3(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r3.consume(h.payload(Forger::headerRecord(), true)), Status::Failed);

        // The right one finishes.
        Forger k(isk_);
        plain = Forger::headerRecord();
        int items = 0;
        qint64 bytes = 0;
        Forger::required(plain, items, bytes);
        Forger::record(plain, 'F', Forger::json({ { "items", items }, { "bytes", static_cast<double>(bytes) } }));
        LinkTransfer::Reader r4(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r4.consume(k.payload(plain, true)), Status::Finished);
    }

    void anEndWithoutTheIdentityOrTheKeysIsRefused() {
        // Counted right, but neither came.
        Forger f(isk_);
        QByteArray plain = Forger::headerRecord();
        int items = 0;
        qint64 bytes = 0;
        Forger::item(plain, "store", QStringLiteral("dm_peers_%1.json").arg(kAccount), { { "p", 1 } }, items, bytes);
        Forger::record(plain, 'F', Forger::json({ { "items", items }, { "bytes", static_cast<double>(bytes) } }));
        LinkTransfer::Reader r(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r.consume(f.payload(plain, true)), Status::Failed);
        QVERIFY(r.error().contains(QLatin1String("identity")));

        // The identity alone is not enough either.
        Forger g(isk_);
        plain = Forger::headerRecord();
        items = 0;
        bytes = 0;
        Forger::item(plain, "identity", QStringLiteral("dm_identity_%1.json").arg(kAccount), { { "dh", "x" } }, items, bytes);
        Forger::record(plain, 'F', Forger::json({ { "items", items }, { "bytes", static_cast<double>(bytes) } }));
        LinkTransfer::Reader r2(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r2.consume(g.payload(plain, true)), Status::Failed);
    }

    void theWriterNeedsTheIdentityAndTheKeys() {
        // The keys file gone: nothing is sent past the stores, and the writer says why.
        QFile::remove(path(QStringLiteral("dm_account_keys_%1.json").arg(kAccount)));
        LinkTransfer::Writer w(isk_, header(), LinkTransfer::exportableFiles(kAccount),
                               [this](const QString& name) { return LinkTransfer::readStore(kAccount, name, oldKey_); }, {});
        while (!w.finished() && !w.failed() && !w.next().isEmpty()) {}
        QVERIFY(w.failed());
        QVERIFY(!w.finished());

        // Listed, but unreadable (another key): the same.
        makeStores();
        LinkTransfer::Writer w2(isk_, header(), LinkTransfer::exportableFiles(kAccount),
                                [this](const QString& name) {
                                    return name.startsWith(QLatin1String("dm_identity_")) ? std::nullopt
                                                                                          : LinkTransfer::readStore(kAccount, name, oldKey_);
                                }, {});
        while (!w2.finished() && !w2.failed() && !w2.next().isEmpty()) {}
        QVERIFY(w2.failed());
    }

    void theHeaderNamesTheNewDevice() {
        // Written for one device, refused by another.
        LinkTransfer::Header forNew = header();
        forNew.deviceId = kDevice;
        forNew.platform = QStringLiteral("linux");
        LinkTransfer::Writer w(isk_, forNew, LinkTransfer::exportableFiles(kAccount),
                               [this](const QString& name) { return LinkTransfer::readStore(kAccount, name, oldKey_); }, {});
        QList<QByteArray> payloads;
        while (!w.finished()) {
            const QByteArray p = w.next();
            if (p.isEmpty()) break;
            payloads << p;
        }
        QVERIFY(w.finished());

        LinkTransfer::Header other = header();
        other.deviceId = QString(32, QLatin1Char('b'));
        LinkTransfer::Reader wrong(isk_, other, [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(feed(wrong, payloads), Status::Failed);

        LinkTransfer::Header self = header();
        self.deviceId = kDevice;
        LinkTransfer::Reader right(isk_, self, [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(feed(right, payloads), Status::Finished);
    }

    void platformsTravelWithTheNames() {
        const QString other = QString(32, QLatin1Char('b'));
        LinkTransfer::Writer w(isk_, header(), LinkTransfer::exportableFiles(kAccount),
                               [this](const QString& name) { return LinkTransfer::readStore(kAccount, name, oldKey_); },
                               { { kDevice, QStringLiteral("Desk") }, { other, QStringLiteral("Phone") } });
        w.setDevicePlatforms({ { kDevice, QStringLiteral("windows") }, { other, QStringLiteral("nonsense") } });
        QList<QByteArray> payloads;
        while (!w.finished()) {
            const QByteArray p = w.next();
            if (p.isEmpty()) break;
            payloads << p;
        }

        QJsonObject devices;
        LinkTransfer::Reader r(isk_, header(), [&](const LinkTransfer::Item& item) {
            if (item.kind == Kind::Devices) devices = item.json;
            return true;
        });
        QCOMPARE(feed(r, payloads), Status::Finished);
        QCOMPARE(r.devicePlatforms().value(kDevice), QStringLiteral("windows"));
        QVERIFY(!r.devicePlatforms().contains(other));   // only the four platform words go
        QCOMPARE(devices.value("platforms").toObject().value(kDevice).toString(), QStringLiteral("windows"));

        // A platform that is not one of them is refused on the way in.
        Forger f(isk_);
        QByteArray plain = Forger::headerRecord();
        const QByteArray bad = Forger::json({ { "names", QJsonObject{ { kDevice, "x" } } },
                                              { "platforms", QJsonObject{ { kDevice, "toaster" } } } });
        Forger::record(plain, 'I', Forger::json({ { "kind", "devices" }, { "name", "devices" }, { "size", bad.size() } }));
        Forger::record(plain, 'D', bad);
        LinkTransfer::Reader r2(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r2.consume(f.payload(plain)), Status::Failed);
    }

    void theTagsBindTheLink() {
        const QByteArray mac = LinkTransfer::macKey(isk_);
        QCOMPARE(mac.size(), 32);
        QVERIFY(LinkTransfer::macKey(QByteArray(31, 'x')).isEmpty());

        const QString sid = QString(32, QLatin1Char('d'));
        const QByteArray tag = LinkTransfer::deviceTag(mac, sid, kDevice, QStringLiteral("linux"));
        QCOMPARE(tag.size(), 32);
        QCOMPARE(LinkTransfer::deviceTag(mac, sid, kDevice, QStringLiteral("linux")), tag);
        QVERIFY(LinkTransfer::deviceTag(mac, sid, kDevice, QStringLiteral("windows")) != tag);
        QVERIFY(LinkTransfer::deviceTag(mac, sid, QString(32, QLatin1Char('b')), QStringLiteral("linux")) != tag);
        QVERIFY(LinkTransfer::deviceTag(LinkTransfer::macKey(randomBytes(32)), sid, kDevice, QStringLiteral("linux")) != tag);

        const QByteArray done = LinkTransfer::doneTag(mac, sid, kDevice);
        QCOMPARE(done.size(), 32);
        QVERIFY(done != tag);
        QVERIFY(LinkTransfer::doneTag(mac, QString(32, QLatin1Char('e')), kDevice) != done);
    }

    void theWriterGateTravelsLast() {
        // 17d-3: who wrote to the sync log, after the names, handed to the sink as it is.
        const QJsonObject gate{ { "listed", QJsonArray{ QString(32, QLatin1Char('a')), kDevice } },
                                { "removed", QJsonObject{ { QString(32, QLatin1Char('a')), 30 } } } };
        LinkTransfer::Writer w(isk_, header(), LinkTransfer::exportableFiles(kAccount),
                               [this](const QString& name) { return LinkTransfer::readStore(kAccount, name, oldKey_); },
                               { { kDevice, QStringLiteral("Desk") } });
        w.setGate(gate);
        QList<QByteArray> payloads;
        while (!w.finished()) {
            const QByteArray p = w.next();
            if (p.isEmpty()) break;
            payloads << p;
        }
        QList<Kind> kinds;
        QJsonObject got;
        LinkTransfer::Reader r(isk_, header(), [&](const LinkTransfer::Item& item) {
            kinds << item.kind;
            if (item.kind == Kind::Gate) got = item.json;
            return true;
        });
        QCOMPARE(feed(r, payloads), Status::Finished);
        QCOMPARE(kinds.last(), Kind::Gate);
        QCOMPARE(got, gate);
        QVERIFY(!LinkTransfer::writeStore(kAccount, QStringLiteral("gate"), gate, oldKey_));

        // A malformed one is refused on the way in, and never written by a writer.
        Forger f(isk_);
        QByteArray plain = Forger::headerRecord();
        const QByteArray bad = Forger::json({ { "listed", QJsonArray{ QStringLiteral("NOTANID") } }, { "removed", QJsonObject() } });
        Forger::record(plain, 'I', Forger::json({ { "kind", "gate" }, { "name", "gate" }, { "size", bad.size() } }));
        Forger::record(plain, 'D', bad);
        LinkTransfer::Reader r2(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r2.consume(f.payload(plain)), Status::Failed);

        Forger f3(isk_);
        QByteArray plain3 = Forger::headerRecord();
        const QByteArray ok = Forger::json(gate);
        Forger::record(plain3, 'I', Forger::json({ { "kind", "gate" }, { "name", "dm_peers_x.json" }, { "size", ok.size() } }));
        LinkTransfer::Reader r3(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r3.consume(f3.payload(plain3)), Status::Failed);
    }

    void badDeviceNamesAreRefused() {
        Forger f(isk_);
        QByteArray plain = Forger::headerRecord();
        const QByteArray names = Forger::json({ { "names", QJsonObject{ { QStringLiteral("NOTANID"), QStringLiteral("x") } } } });
        Forger::record(plain, 'I', Forger::json({ { "kind", "devices" }, { "name", "devices" }, { "size", names.size() } }));
        Forger::record(plain, 'D', names);
        LinkTransfer::Reader r(isk_, header(), [](const LinkTransfer::Item&) { return true; });
        QCOMPARE(r.consume(f.payload(plain)), Status::Failed);
    }
};

QTEST_MAIN(TestLinkTransfer)
#include "tst_linktransfer.moc"
