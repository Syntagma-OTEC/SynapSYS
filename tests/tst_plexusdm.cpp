#include <QtTest>

#include <sodium.h>

#include "src/store/BlockedUsers.h"
#include "src/store/dm/DmConversationState.h"
#include "src/store/dm/DmPeerIdentityStore.h"
#include "src/store/dm/DmSessionStore.h"
#include "src/store/FirstContactStore.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/LocalVault.h"
#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"
#include "src/sync/SyncEntry.h"
#include "src/crypto/DmRatchet.h"

namespace peer = synapsys::network::peer;
using synapsys::network::BlockedUsers;
using synapsys::network::DmConversationState;
using synapsys::network::DmPeerIdentityStore;
using synapsys::network::DmSessionStore;
using synapsys::network::FirstContactStore;
using synapsys::network::AccountFiles;
using synapsys::network::LocalVault;
using synapsys::network::PeerRef;
using synapsys::network::PlexusPeersStore;
namespace SyncKeys = synapsys::network::SyncKeys;

namespace {
    const QString kAccount = QStringLiteral("ACC000000000000000000000000000C3");
    const QByteArray kKey(32, '\x31');

    QByteArray serverKey(unsigned char salt) {
        QByteArray pk(crypto_sign_PUBLICKEYBYTES, 0), sk(crypto_sign_SECRETKEYBYTES, 0);
        unsigned char seed[crypto_sign_SEEDBYTES];
        for (unsigned i = 0; i < sizeof(seed); ++i) seed[i] = static_cast<unsigned char>(i * 3 + salt);
        crypto_sign_seed_keypair(reinterpret_cast<unsigned char*>(pk.data()), reinterpret_cast<unsigned char*>(sk.data()), seed);
        return pk;
    }

    QByteArray random(int n) {
        QByteArray out(n, 0);
        randombytes_buf(out.data(), static_cast<size_t>(n));
        return out;
    }

    QJsonObject peerEntry(const QString& alias, const QByteArray& key, bool colons = false) {
        QString fp = peer::fingerprintOf(key);
        if (colons) {
            QStringList groups;
            for (int i = 0; i < fp.size(); i += 4) groups << fp.mid(i, 4);
            fp = groups.join(QLatin1Char(':'));
        }
        return QJsonObject{ { "alias", alias }, { "fingerprint", fp }, { "serverKey", QString::fromLatin1(key.toBase64()) },
                            { "up", true }, { "dm", true }, { "logForked", false } };
    }
}

/**
 * @brief Plexus DMs on the client (17g-2a): the store key of a person on a linked server, and every store keyed
 *        by peer taking it.
 */
class TestPlexusDm : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_plexusdm"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
        QDir(AccountFiles::dataDir()).removeRecursively();
        QDir().mkpath(AccountFiles::dataDir());
    }

    void cleanupTestCase() {
        FirstContactStore::instance().close();
        PlexusPeersStore::instance().close();
        DmSessionStore::closeAll();
        QDir(AccountFiles::dataDir()).removeRecursively();
    }

    // --- PeerRef ---------------------------------------------------------------------------

    void storeKeyRoundTrip() {
        const QByteArray home = serverKey(1);
        const QByteArray other = serverKey(2);
        const QString tag = peer::tagOfServerKey(other);

        // The tag is the vault's own server tag.
        QCOMPARE(tag, LocalVault::serverTag(other));
        QCOMPARE(tag.size(), 32);

        // Local: the userId alone, exactly as before; on this server whatever the ref says.
        QCOMPARE(peer::keyOf(PeerRef{ {}, 42, {} }, home), QStringLiteral("42"));
        QCOMPARE(peer::keyOf(PeerRef{ home, 42, {} }, home), QStringLiteral("42"));

        // Remote: "r<tag>-<userId>", back to its parts.
        const QString key = peer::keyOf(PeerRef{ other, 42, QStringLiteral("kestrel") }, home);
        QCOMPARE(key, QStringLiteral("r") + tag + QStringLiteral("-42"));
        QVERIFY(peer::isRemote(key));
        QVERIFY(peer::isKey(key));
        QCOMPARE(peer::tagOf(key), tag);
        QCOMPARE(peer::userIdOf(key), QStringLiteral("42"));
        QCOMPARE(peer::userIdOf(QStringLiteral("42")), QStringLiteral("42"));
        QVERIFY(peer::tagOf(QStringLiteral("42")).isEmpty());

        // Starts with a letter, no '_' or '.'.
        QVERIFY(key.at(0).isLetter());
        QVERIFY(!key.contains(QLatin1Char('_')) && !key.contains(QLatin1Char('.')));

        // Nothing else is one.
        for (const QString& bad : { QStringLiteral("0"), QStringLiteral(""), QStringLiteral("r") + tag + QStringLiteral("-0"),
                                    QStringLiteral("r") + tag + QStringLiteral("-"), QStringLiteral("R") + tag + QStringLiteral("-5"),
                                    QStringLiteral("r") + tag.toUpper() + QStringLiteral("-5"),
                                    QStringLiteral("r") + tag.left(31) + QStringLiteral("-5"),
                                    QStringLiteral("r") + tag + QStringLiteral("_5"), QStringLiteral("r") + tag + QStringLiteral("-5x"),
                                    QStringLiteral("x") + tag + QStringLiteral("-5"), QStringLiteral("-5"), QStringLiteral("5 ") })
            QVERIFY2(!peer::isKey(bad), qPrintable(bad));
        QVERIFY(peer::remoteKey(QStringLiteral("abc"), QStringLiteral("5")).isEmpty());
        QVERIFY(peer::remoteKey(tag, QStringLiteral("0")).isEmpty());
    }

    void fingerprintsAndAddresses() {
        const QByteArray key = serverKey(3);
        const QString fp = peer::fingerprintOf(key);
        QCOMPARE(fp.size(), 64);
        QCOMPARE(peer::normalFingerprint(fp.toUpper()), fp);
        QStringList groups;
        for (int i = 0; i < 64; i += 4) groups << fp.mid(i, 4);
        QCOMPARE(peer::normalFingerprint(groups.join(QLatin1Char(':'))), fp);
        QCOMPARE(peer::normalFingerprint(groups.join(QLatin1Char(' '))), fp);
        QVERIFY(peer::normalFingerprint(fp.left(63)).isEmpty());
        QVERIFY(peer::normalFingerprint(fp + QStringLiteral("0")).isEmpty());
        QVERIFY(peer::normalFingerprint(fp.left(63) + QStringLiteral("g")).isEmpty());

        // "name@alias": a username, one '@', an alias; never a leading '@'.
        const auto a = peer::parseAddress(QStringLiteral(" juno@Kestrel "));
        QVERIFY(a);
        QCOMPARE(a->name, QStringLiteral("juno"));
        QCOMPARE(a->alias, QStringLiteral("kestrel"));
        for (const QString& bad : { QStringLiteral("@kestrel"), QStringLiteral("juno@"), QStringLiteral("juno"),
                                    QStringLiteral("ju@no@kestrel"), QStringLiteral("juno@1kestrel"), QStringLiteral("jo@kestrel"),
                                    QStringLiteral("juno smith@kestrel"), QStringLiteral("juno@kes_trel"),
                                    QStringLiteral("juno@") + QString(33, QLatin1Char('a')) })
            QVERIFY2(!peer::parseAddress(bad), qPrintable(bad));

        QCOMPARE(peer::shown(QStringLiteral("juno"), QStringLiteral("7"), QStringLiteral("kestrel")), QStringLiteral("juno@kestrel"));
        QCOMPARE(peer::shown(QString(), QStringLiteral("7"), QStringLiteral("kestrel")), QStringLiteral("#7@kestrel"));
        QCOMPARE(peer::shown(QStringLiteral("juno"), QStringLiteral("7"), QString()), QStringLiteral("juno"));
    }

    void modelNumbers() {
        // Someone here: their userId. Someone on a linked server: the top bit set, the same every time, never 0.
        const QString a = peer::remoteKey(peer::tagOfServerKey(serverKey(12)), QStringLiteral("5"));
        const QString b = peer::remoteKey(peer::tagOfServerKey(serverKey(13)), QStringLiteral("5"));
        QCOMPARE(peer::numericId(QStringLiteral("5")), quint64(5));
        QVERIFY(peer::isRemoteNumber(peer::numericId(a)));
        QVERIFY(!peer::isRemoteNumber(peer::numericId(QStringLiteral("5"))));
        QCOMPARE(peer::numericId(a), peer::numericId(a));
        QVERIFY(peer::numericId(a) != peer::numericId(b));
        QCOMPARE(peer::numericId(QStringLiteral("x")), quint64(0));

        // Read back from the decimal text the history keeps reactions and pins in.
        QCOMPARE(QString::number(peer::numericId(a)).toULongLong(), peer::numericId(a));
    }

    void pendingFirstSurvivesARestart() {
        const QString remote = peer::remoteKey(peer::tagOfServerKey(serverKey(14)), QStringLiteral("66"));
        const QString device(32, QLatin1Char('a'));
        QList<DmSessionStore::FirstPart> parts;
        parts.append({ device, random(32), 7, false, 0 });
        parts.append({ QString(32, QLatin1Char('b')), random(32), 8, true, 9 });
        parts.append({ QStringLiteral("bad"), random(32), 8, false, 0 });   // not a device: not read back

        QVERIFY(!DmSessionStore::pendingFirstExists(kAccount, remote));
        DmSessionStore::storePendingFirst(kAccount, remote, kKey, parts);
        QVERIFY(DmSessionStore::pendingFirstExists(kAccount, remote));
        const QList<DmSessionStore::FirstPart> back = DmSessionStore::loadPendingFirst(kAccount, remote, kKey);
        QCOMPARE(back.size(), 2);
        QCOMPARE(back.at(0).deviceId, device);
        QCOMPARE(back.at(0).ephemeralPublicKey, parts.at(0).ephemeralPublicKey);
        QCOMPARE(back.at(1).opkKeyId, qint64(9));
        QVERIFY(back.at(1).hasOpk);

        // Sealed: another key reads nothing; the file is among the account's sealed files (rotation reseals it).
        QVERIFY(DmSessionStore::loadPendingFirst(kAccount, remote, QByteArray(32, '\x55')).isEmpty());
        QVERIFY(AccountFiles::sealedFilesFor(kAccount).join(QLatin1Char('\n')).contains(QStringLiteral("dm_first_")));

        // Gone with the conversation's sessions, or once the first message went.
        DmSessionStore::removeAll(kAccount, remote);
        QVERIFY(!DmSessionStore::pendingFirstExists(kAccount, remote));
        DmSessionStore::storePendingFirst(kAccount, remote, kKey, parts);
        DmSessionStore::removePendingFirst(kAccount, remote);
        QVERIFY(!DmSessionStore::pendingFirstExists(kAccount, remote));

        // Sent: kept as sent (the accept after a restart completes it), no parts.
        bool sent = false;
        DmSessionStore::storePendingFirst(kAccount, remote, kKey, parts);
        DmSessionStore::loadPendingFirst(kAccount, remote, kKey, &sent);
        QVERIFY(!sent);
        DmSessionStore::storePendingFirst(kAccount, remote, kKey, {}, true);
        QVERIFY(DmSessionStore::pendingFirstExists(kAccount, remote));
        QVERIFY(DmSessionStore::loadPendingFirst(kAccount, remote, kKey, &sent).isEmpty());
        QVERIFY(sent);
        DmSessionStore::removePendingFirst(kAccount, remote);

        // Sent with its device requests kept (17g-2b): a Retry of the first message sends them again.
        DmSessionStore::storePendingFirst(kAccount, remote, kKey, parts);
        const qsizetype kept = DmSessionStore::loadPendingFirst(kAccount, remote, kKey).size();
        QVERIFY(kept > 0);
        DmSessionStore::storePendingFirst(kAccount, remote, kKey, parts, true);
        QCOMPARE(DmSessionStore::loadPendingFirst(kAccount, remote, kKey, &sent).size(), kept);
        QVERIFY(sent);
        DmSessionStore::removePendingFirst(kAccount, remote);

        // A friend request's (17h): marked quiet, through every store (sent, kept parts), so a restart brings no row.
        bool quiet = false;
        DmSessionStore::storePendingFirst(kAccount, remote, kKey, parts, false, true);
        QCOMPARE(DmSessionStore::loadPendingFirst(kAccount, remote, kKey, &sent, &quiet).size(), kept);
        QVERIFY(quiet && !sent);
        DmSessionStore::storePendingFirst(kAccount, remote, kKey, {}, true, true);
        DmSessionStore::loadPendingFirst(kAccount, remote, kKey, &sent, &quiet);
        QVERIFY(quiet && sent);
        DmSessionStore::storePendingFirst(kAccount, remote, kKey, parts, true);
        DmSessionStore::loadPendingFirst(kAccount, remote, kKey, &sent, &quiet);
        QVERIFY(!quiet && sent);
        DmSessionStore::removePendingFirst(kAccount, remote);
        DmSessionStore::loadPendingFirst(kAccount, remote, kKey, &sent, &quiet);
        QVERIFY(!quiet && !sent);

        // An address nobody was found at (17g-2b): a conversation and a waiting first message like a found one's.
        const QString nobody = peer::unansweredKey(peer::tagOfServerKey(serverKey(3)), QStringLiteral("nobody"));
        QVERIFY(AccountFiles::isPeerId(nobody));
        DmConversationState::store(kAccount, nobody, kKey, DmConversationState::State{});
        QVERIFY(DmConversationState::exists(kAccount, nobody));
        DmSessionStore::storePendingFirst(kAccount, nobody, kKey, {});
        QVERIFY(DmSessionStore::pendingFirstExists(kAccount, nobody));
        DmSessionStore::storePendingFirst(kAccount, nobody, kKey, {}, true);
        QVERIFY(DmSessionStore::loadPendingFirst(kAccount, nobody, kKey, &sent).isEmpty());
        QVERIFY(sent);
        DmSessionStore::removeAll(kAccount, nobody);
        DmSessionStore::removePendingFirst(kAccount, nobody);
    }

    void anotherDeviceKeepsWhatTheSenderKeeps() {
        // A (the sender) and A2 (told by "peer-pending:on") side by side, for a found person and for nobody found:
        // the same stored request, marked sent, after the first message; the same after a restart.
        const QString aAccount = QStringLiteral("ACC000000000000000000000000000A1");
        const QString a2Account = QStringLiteral("ACC000000000000000000000000000A2");
        const QString tag = peer::tagOfServerKey(serverKey(5));
        const QString found = peer::remoteKey(tag, QStringLiteral("4021"));
        const QString nobody = peer::unansweredKey(tag, QStringLiteral("nobody"));
        QList<DmSessionStore::FirstPart> parts{ { QString(32, QLatin1Char('d')), QByteArray(32, 'e'), 7, false, 0 } };

        for (const QString& p : { found, nobody }) {
            // A: its device requests (none for nobody) kept beside the sent mark; A2: the sent mark alone.
            DmSessionStore::storePendingFirst(aAccount, p, kKey, p == found ? parts : QList<DmSessionStore::FirstPart>{}, true);
            DmSessionStore::storePendingFirst(a2Account, p, kKey, {}, true);
            bool aSent = false, a2Sent = false;
            DmSessionStore::loadPendingFirst(aAccount, p, kKey, &aSent);
            DmSessionStore::loadPendingFirst(a2Account, p, kKey, &a2Sent);
            QVERIFY(aSent && a2Sent);
            QCOMPARE(DmSessionStore::pendingFirstExists(aAccount, p), DmSessionStore::pendingFirstExists(a2Account, p));
        }

        // The accept reaches every own device for a found person: both clear it. Nobody found: both keep it.
        DmSessionStore::removePendingFirst(aAccount, found);
        DmSessionStore::removePendingFirst(a2Account, found);
        QVERIFY(!DmSessionStore::pendingFirstExists(aAccount, found) && !DmSessionStore::pendingFirstExists(a2Account, found));
        QVERIFY(DmSessionStore::pendingFirstExists(aAccount, nobody) && DmSessionStore::pendingFirstExists(a2Account, nobody));
        DmSessionStore::removePendingFirst(aAccount, nobody);
        DmSessionStore::removePendingFirst(a2Account, nobody);
    }

    void vaultTakesRemoteKeys() {
        const QString remote = peer::remoteKey(peer::tagOfServerKey(serverKey(4)), QStringLiteral("17"));
        QVERIFY(AccountFiles::isPeerId(QStringLiteral("17")));
        QVERIFY(AccountFiles::isPeerId(remote));
        QVERIFY(!AccountFiles::isPeerId(remote + QStringLiteral("_")));
        QVERIFY(!AccountFiles::isPeerId(QStringLiteral("r1-17")));

        // Files per conversation and per device name it.
        const QString device(32, QLatin1Char('d'));
        QVERIFY(AccountFiles::accountFile(QStringLiteral("dm_conv_"), kAccount, remote).endsWith(kAccount + QLatin1Char('_') + remote + QStringLiteral(".json")));
        QVERIFY(!AccountFiles::deviceFile(QStringLiteral("dm_session_"), kAccount, remote, device).isEmpty());
        QVERIFY(AccountFiles::accountFile(QStringLiteral("dm_conv_"), kAccount, QStringLiteral("r..-1")).isEmpty());
    }

    // --- Stores keyed by peer ----------------------------------------------------------------

    void conversationAndSessionStores() {
        const QString remote = peer::remoteKey(peer::tagOfServerKey(serverKey(5)), QStringLiteral("21"));
        const QString device(32, QLatin1Char('e'));

        DmConversationState::store(kAccount, remote, kKey, DmConversationState::State::withHistory(true));
        QVERIFY(DmConversationState::exists(kAccount, remote));
        QVERIFY(DmConversationState::peers(kAccount).contains(remote));
        QVERIFY(DmConversationState::load(kAccount, remote, kKey).keepOutgoing);

        // A local id and a remote one with the same userId are two conversations.
        QVERIFY(!DmConversationState::exists(kAccount, QStringLiteral("21")));

        const auto ratchet = synapsys::crypto::DmRatchet::initiator(random(32), random(32));
        DmSessionStore::store(kAccount, remote, device, kKey, ratchet);
        QVERIFY(DmSessionStore::exists(kAccount, remote, device));
        QVERIFY(DmSessionStore::existsAny(kAccount, remote));
        QCOMPARE(DmSessionStore::devices(kAccount, remote), QStringList{ device });
        QVERIFY(DmSessionStore::peers(kAccount).contains(remote));
        QVERIFY(!DmSessionStore::existsAny(kAccount, QStringLiteral("21")));
        QCOMPARE(DmSessionStore::load(kAccount, remote, device, kKey).ratchet.rootKey, ratchet.rootKey);
        DmSessionStore::removeAll(kAccount, remote);
        QVERIFY(!DmSessionStore::existsAny(kAccount, remote));
        DmConversationState::remove(kAccount, remote);
        QVERIFY(!DmConversationState::exists(kAccount, remote));
    }

    void identityStoreTakesRemoteKeys() {
        const QString remote = peer::remoteKey(peer::tagOfServerKey(serverKey(6)), QStringLiteral("33"));
        const QByteArray dh = random(32), sign = random(32);
        QCOMPARE(DmPeerIdentityStore::check(kAccount, remote, kKey, dh, sign), DmPeerIdentityStore::Trust::FirstContact);
        DmPeerIdentityStore::pin(kAccount, remote, kKey, dh, sign, QStringLiteral("juno@kestrel"));
        QCOMPARE(DmPeerIdentityStore::check(kAccount, remote, kKey, dh, sign), DmPeerIdentityStore::Trust::Match);
        DmPeerIdentityStore::setVerified(kAccount, remote, kKey, true, QStringLiteral("words"));
        QVERIFY(DmPeerIdentityStore::verifiedPeers(kAccount, kKey).contains(remote));
        QVERIFY(!DmPeerIdentityStore::load(kAccount, QStringLiteral("33"), kKey).isValid());
    }

    void firstContactKeepsTheFirstMessage() {
        auto& store = FirstContactStore::instance();
        store.open(kAccount, kKey);
        const QString remote = peer::remoteKey(peer::tagOfServerKey(serverKey(7)), QStringLiteral("44"));

        FirstContactStore::HeldRequest r;
        r.fromUserId = remote;
        r.fromDeviceId = QString(32, QLatin1Char('a'));
        r.ephemeralPublicKey = random(32);
        r.spkKeyId = 9;
        r.receivedMs = 1700000000000;
        r.first = QJsonObject{ { "sendId", QStringLiteral("AAAAAAAAAAAAAAAAAAAAAA==") }, { "timestamp", "1" }, { "keys", QJsonArray() } };
        store.hold(r);
        QVERIFY(store.heldFrom(remote));
        QVERIFY(store.setPreview(remote, QStringLiteral("Hi! Could I join the next one?")));

        // Sealed on disk, and read back as it was.
        store.close();
        store.open(kAccount, kKey);
        const auto held = store.heldFrom(remote);
        QVERIFY(held);
        QCOMPARE(held->first.value("sendId").toString(), QStringLiteral("AAAAAAAAAAAAAAAAAAAAAA=="));
        QCOMPARE(held->preview, QStringLiteral("Hi! Could I join the next one?"));
        QVERIFY(!QFile(FirstContactStore::pathFor(kAccount)).readAll().contains("join the next"));

        // A first message too large is not kept; the request is.
        FirstContactStore::HeldRequest big = r;
        big.fromUserId = peer::remoteKey(peer::tagOfServerKey(serverKey(7)), QStringLiteral("45"));
        big.first = QJsonObject{ { "body", QString(FirstContactStore::kMaxFirstBytes, QLatin1Char('x')) } };
        store.hold(big);
        QVERIFY(store.heldFrom(big.fromUserId));
        QVERIFY(store.heldFrom(big.fromUserId)->first.isEmpty());
        QVERIFY(store.heldFrom(big.fromUserId)->firstTooLarge);
        QVERIFY(!store.setPreview(big.fromUserId, QStringLiteral("x")));

        // An accept that did not go through: marked (in memory) until it goes, or the request is let go.
        store.setAcceptFailed(remote, true);
        QVERIFY(store.acceptFailed(remote));
        store.setAcceptFailed(QStringLiteral("99"), true);          // nothing held from them: nothing marked
        QVERIFY(!store.acceptFailed(QStringLiteral("99")));
        store.drop(remote);
        QVERIFY(!store.acceptFailed(remote));
        store.close();
        store.open(kAccount, kKey);
        QVERIFY(store.heldFrom(big.fromUserId)->firstTooLarge);

        // Dismissed banners by remote key too.
        QVERIFY(store.setHintDismissed(remote, true));
        QVERIFY(store.hintDismissed(remote));
        store.close();
    }

    void blockedAndSyncKeys() {
        const QString remote = peer::remoteKey(peer::tagOfServerKey(serverKey(8)), QStringLiteral("55"));
        BlockedUsers::instance().apply(remote, true, 1);
        QVERIFY(BlockedUsers::instance().isBlocked(remote));
        BlockedUsers::instance().apply(remote, false, 2);
        QVERIFY(!BlockedUsers::instance().isBlocked(remote));

        // The sync log's per-peer families take a remote key; member notes stay on this server.
        for (const QString& key : { SyncKeys::msg(remote, QStringLiteral("m1")), SyncKeys::edit(remote, QStringLiteral("m1")),
                                    SyncKeys::del(remote, QStringLiteral("m1")), SyncKeys::verified(remote),
                                    SyncKeys::agree(remote), SyncKeys::hint(remote) })
            QVERIFY2(SyncKeys::isValid(key), qPrintable(key));
        QVERIFY(!SyncKeys::isValid(QStringLiteral("note:") + remote));
        QVERIFY(SyncKeys::isValid(SyncKeys::msg(QStringLiteral("55"), QStringLiteral("m1"))));
        QVERIFY(!SyncKeys::isValid(SyncKeys::msg(QStringLiteral("r55"), QStringLiteral("m1"))));
    }

    // --- PlexusPeersStore ----------------------------------------------------------------------

    void peersFromTheAnswer() {
        const QByteArray kestrel = serverKey(9), fernhill = serverKey(10), wrong = serverKey(11);

        QJsonObject forged = peerEntry(QStringLiteral("forged"), kestrel);
        forged["serverKey"] = QString::fromLatin1(wrong.toBase64());   // a key the fingerprint does not name
        QJsonObject badAlias = peerEntry(QStringLiteral("Bad_Alias"), fernhill);
        QJsonObject hexKey = peerEntry(QStringLiteral("fernhill"), fernhill, true);
        hexKey["serverKey"] = QString::fromLatin1(fernhill.toHex());

        const QList<PlexusPeersStore::Server> parsed = PlexusPeersStore::parsePeers(QJsonArray{
            peerEntry(QStringLiteral("kestrel"), kestrel), forged, badAlias, hexKey, peerEntry(QStringLiteral("again"), kestrel) });
        QCOMPARE(parsed.size(), 2);
        QCOMPARE(parsed.at(0).alias, QStringLiteral("kestrel"));
        QCOMPARE(parsed.at(1).alias, QStringLiteral("fernhill"));
        QCOMPARE(parsed.at(1).key, fernhill);
        QVERIFY(parsed.at(0).up && parsed.at(0).dm && parsed.at(0).linked);

        auto& store = PlexusPeersStore::instance();
        store.close();

        // Heard before the account opened: kept and merged on open.
        store.applyPeers(parsed);
        store.open(kAccount, kKey);
        QVERIFY(store.fetched());
        QCOMPARE(store.keyOfTag(peer::tagOfServerKey(kestrel)), kestrel);
        QCOMPARE(store.byAlias(QStringLiteral("Kestrel"))->key, kestrel);
        QCOMPARE(store.byFingerprint(peer::fingerprintOf(fernhill).toUpper())->alias, QStringLiteral("fernhill"));
        QCOMPARE(store.linked().size(), 2);

        // Names as their servers said them, shown as name@alias.
        const QString juno = peer::remoteKey(peer::tagOfServerKey(kestrel), QStringLiteral("7"));
        store.noteName(juno, QStringLiteral("juno"));
        store.noteName(juno, QStringLiteral("bad name"));
        QCOMPARE(store.shownName(juno), QStringLiteral("juno@kestrel"));
        QVERIFY(store.shownName(QStringLiteral("7")).isEmpty());

        // A server no longer linked stays known by its key (old conversations verify), not by its alias.
        store.applyPeers({ parsed.at(1) });
        QVERIFY(!store.byAlias(QStringLiteral("kestrel")));
        QCOMPARE(store.keyOfTag(peer::tagOfServerKey(kestrel)), kestrel);
        QCOMPARE(store.shownName(juno), QStringLiteral("juno@kestrel"));

        // Sealed on disk; reopened, linked is false until an answer comes.
        store.close();
        QVERIFY(store.keyOfTag(peer::tagOfServerKey(kestrel)).isEmpty());
        store.open(kAccount, kKey);
        QCOMPARE(store.keyOfTag(peer::tagOfServerKey(kestrel)), kestrel);
        QVERIFY(!store.byTag(peer::tagOfServerKey(fernhill))->linked);
        QVERIFY(!store.fetched());
        QCOMPARE(store.nameOf(juno), QStringLiteral("juno"));
        {
            // Closed again before the next save: Windows does not replace a file another handle holds open.
            QFile file(PlexusPeersStore::pathFor(kAccount));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QVERIFY(!file.readAll().contains("juno"));
        }

        // A linked alias under a new key: said once, for the old key's tag; the old conversations are named apart.
        const QByteArray kestrel2 = serverKey(15);
        QSignalSpy changed(&store, &PlexusPeersStore::serverKeyChanged);
        store.applyPeers(PlexusPeersStore::parsePeers(QJsonArray{ peerEntry(QStringLiteral("kestrel"), kestrel2) }));
        QCOMPARE(changed.size(), 1);
        QCOMPARE(changed.at(0).at(0).toString(), peer::tagOfServerKey(kestrel));
        QCOMPARE(changed.at(0).at(1).toString(), QStringLiteral("kestrel"));
        QVERIFY(store.superseded(peer::tagOfServerKey(kestrel)));
        QVERIFY(store.shownName(juno) != QStringLiteral("juno@kestrel"));
        const QString junoNew = peer::remoteKey(peer::tagOfServerKey(kestrel2), QStringLiteral("7"));
        store.noteName(junoNew, QStringLiteral("juno"));
        QCOMPARE(store.shownName(junoNew), QStringLiteral("juno@kestrel"));
        store.applyPeers(PlexusPeersStore::parsePeers(QJsonArray{ peerEntry(QStringLiteral("kestrel"), kestrel2) }));
        QCOMPARE(changed.size(), 1);
        store.close();
        store.open(kAccount, kKey);
        QVERIFY(store.superseded(peer::tagOfServerKey(kestrel)));

        // Another master key opens to nothing.
        store.close();
        store.open(kAccount, QByteArray(32, '\x77'));
        QVERIFY(store.keyOfTag(peer::tagOfServerKey(kestrel)).isEmpty());
        store.close();
    }
};

QTEST_GUILESS_MAIN(TestPlexusDm)
#include "tst_plexusdm.moc"
