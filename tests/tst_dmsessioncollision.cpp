/**
 * @file tst_dmsessioncollision.cpp
 * @brief Two devices setting up a session with each other at once (17d-1 review C1): the
 *        tie-break, the receive-only alternate, and messages both ways afterwards; a request
 *        that replaces a dropped session (review round 2, R1); the alternate dropped once the
 *        active session hears a new ratchet key (R8).
 */

#include <QtTest>
#include <sodium.h>

#include "src/store/dm/DmSessionStore.h"
#include "src/vault/AccountFiles.h"
#include "src/crypto/DmRatchet.h"

using synapsys::crypto::DmRatchet;
using synapsys::network::DmSessionStore;
using synapsys::network::AccountFiles;

namespace {
    const QString kAccount = QStringLiteral("C1C2C3C4C5C6C7C8C9CACBCCCDCECFD0");
    const QString kUserA = QStringLiteral("17");
    const QString kUserB = QStringLiteral("230");
    const QString kDeviceA = QString(32, QLatin1Char('e'));
    const QString kDeviceB = QString(32, QLatin1Char('1'));

    QByteArray randomBytes(int n) {
        QByteArray out(n, '\0');
        randombytes_buf(out.data(), static_cast<size_t>(n));
        return out;
    }

    /** @brief A signed prekey pair as the ratchet uses it: X25519. */
    struct Spk {
        QByteArray pub = QByteArray(crypto_box_PUBLICKEYBYTES, '\0');
        QByteArray priv = QByteArray(crypto_box_SECRETKEYBYTES, '\0');
        Spk() {
            crypto_box_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(priv.data()));
        }
    };

    /** @brief One message on the wire: its ratchet header and its text sealed under the message key. */
    struct Wire {
        DmRatchet::Header header;
        QByteArray nonce;
        QByteArray box;
    };

    /** @brief Seals @p text with the next sending key of @p state. */
    Wire seal(DmRatchet::State& state, const QByteArray& text) {
        Wire w;
        QByteArray key = DmRatchet::nextSendingKey(state, w.header);
        w.nonce = randomBytes(crypto_secretbox_NONCEBYTES);
        w.box = QByteArray(text.size() + crypto_secretbox_MACBYTES, '\0');
        crypto_secretbox_easy(reinterpret_cast<unsigned char*>(w.box.data()),
                              reinterpret_cast<const unsigned char*>(text.constData()), static_cast<unsigned long long>(text.size()),
                              reinterpret_cast<const unsigned char*>(w.nonce.constData()),
                              reinterpret_cast<const unsigned char*>(key.constData()));
        sodium_memzero(key.data(), static_cast<size_t>(key.size()));
        return w;
    }

    /** @brief Seals with what the app sends with: the active ratchet, or the alternate initiator when the active cannot send yet. */
    Wire send(DmSessionStore::Session& s, const QByteArray& text) {
        const bool viaAlternate = s.ratchet.sendChainKey.isEmpty() && s.alternate.isValid() && !s.alternate.sendChainKey.isEmpty();
        return seal(viaAlternate ? s.alternate : s.ratchet, text);
    }

    /** @brief Opens @p w with the session as the app does; the text, or empty when nothing opened it. */
    QByteArray open(DmSessionStore::Session& s, const Wire& w, DmSessionStore::Opened* how = nullptr, qint64 nowMs = 0) {
        QByteArray text;
        const auto opener = [&](const QByteArray& key) {
            QByteArray plain(w.box.size() - crypto_secretbox_MACBYTES, '\0');
            if (crypto_secretbox_open_easy(reinterpret_cast<unsigned char*>(plain.data()),
                                           reinterpret_cast<const unsigned char*>(w.box.constData()),
                                           static_cast<unsigned long long>(w.box.size()),
                                           reinterpret_cast<const unsigned char*>(w.nonce.constData()),
                                           reinterpret_cast<const unsigned char*>(key.constData())) != 0)
                return false;
            text = plain;
            return true;
        };
        const DmSessionStore::Opened opened = DmSessionStore::receive(s, w.header, opener,
                                                                      nowMs ? nowMs : QDateTime::currentMSecsSinceEpoch());
        if (how) *how = opened;
        return text;
    }
}

class TestDmSessionCollision : public QObject {
    Q_OBJECT

    Spk spkA_, spkB_;

    /** @brief The four states of a crossing: A's initiator and B's responder to it, and the other way round. */
    struct Crossing {
        DmRatchet::State initA, respB;   // A asked B
        DmRatchet::State initB, respA;   // B asked A
    };

    Crossing cross() {
        const QByteArray ab = randomBytes(32), ba = randomBytes(32);
        Crossing c;
        c.initA = DmRatchet::initiator(ab, spkB_.pub);
        c.respB = DmRatchet::responder(ab, spkB_.priv);
        c.initB = DmRatchet::initiator(ba, spkA_.pub);
        c.respA = DmRatchet::responder(ba, spkA_.priv);
        return c;
    }

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_dmsessioncollision"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
    }

    void exactlyOneSideKeepsItsInitiator() {
        QVERIFY(DmSessionStore::keepsInitiator(kUserA, kDeviceA, kUserB, kDeviceB));
        QVERIFY(!DmSessionStore::keepsInitiator(kUserB, kDeviceB, kUserA, kDeviceA));

        // User ids as numbers, not as text ("230" is above "17").
        QVERIFY(DmSessionStore::keepsInitiator(QStringLiteral("9"), kDeviceA, QStringLiteral("10"), kDeviceB));

        // One's own devices: by device id.
        QVERIFY(DmSessionStore::keepsInitiator(kUserA, kDeviceB, kUserA, kDeviceA));
        QVERIFY(!DmSessionStore::keepsInitiator(kUserA, kDeviceA, kUserA, kDeviceB));
    }

    void onlyAnUnansweredInitiatorCollides() {
        Crossing c = cross();
        QVERIFY(DmSessionStore::unansweredInitiator(c.initA));
        QVERIFY(!DmSessionStore::unansweredInitiator(c.respB));
        QVERIFY(!DmSessionStore::unansweredInitiator(DmRatchet::State()));

        // Once it has heard back, it is a session in use, not a collision.
        DmSessionStore::Session b;
        b.ratchet = c.respB;
        DmSessionStore::Session a;
        a.ratchet = c.initA;
        QCOMPARE(open(b, seal(a.ratchet, "hello")), QByteArray("hello"));
        QCOMPARE(open(a, seal(b.ratchet, "back")), QByteArray("back"));
        QVERIFY(!DmSessionStore::unansweredInitiator(a.ratchet));
    }

    void bothSidesCollideAndEveryMessageDecrypts() {
        Crossing c = cross();

        // Each side sent before it heard of the other's request.
        DmRatchet::State initA = c.initA, initB = c.initB;
        const Wire early1 = seal(initA, "a-before");
        const Wire early2 = seal(initB, "b-before");

        // The requests cross: A (lower) keeps its own, B takes A's.
        DmSessionStore::Session a = DmSessionStore::collide(initA, c.respA,
            DmSessionStore::keepsInitiator(kUserA, kDeviceA, kUserB, kDeviceB));
        DmSessionStore::Session b = DmSessionStore::collide(initB, c.respB,
            DmSessionStore::keepsInitiator(kUserB, kDeviceB, kUserA, kDeviceA));
        QVERIFY(a.alternate.isValid());
        QVERIFY(b.alternate.isValid());

        // What each sent before still opens: A's on B's active session, B's on A's alternate.
        DmSessionStore::Opened how = DmSessionStore::Opened::None;
        QCOMPARE(open(b, early1, &how), QByteArray("a-before"));
        QCOMPARE(how, DmSessionStore::Opened::Active);
        QCOMPARE(open(a, early2, &how), QByteArray("b-before"));
        QCOMPARE(how, DmSessionStore::Opened::Alternate);
        QVERIFY(a.alternateOpenedAtMs > 0);

        // Then five each way, every one read.
        for (int i = 0; i < 5; ++i) {
            const QByteArray text = "a-" + QByteArray::number(i);
            QCOMPARE(open(b, send(a, text)), text);
        }
        for (int i = 0; i < 5; ++i) {
            const QByteArray text = "b-" + QByteArray::number(i);
            QCOMPARE(open(a, send(b, text), &how), text);
            QCOMPARE(how, DmSessionStore::Opened::Active);
        }

        // And interleaved.
        for (int i = 0; i < 5; ++i) {
            QCOMPARE(open(b, send(a, "x" + QByteArray::number(i))), "x" + QByteArray::number(i));
            QCOMPARE(open(a, send(b, "y" + QByteArray::number(i))), "y" + QByteArray::number(i));
        }
    }

    void theHigherSideMaySendFirst() {
        Crossing c = cross();
        DmSessionStore::Session a = DmSessionStore::collide(c.initA, c.respA, true);
        DmSessionStore::Session b = DmSessionStore::collide(c.initB, c.respB, false);

        // B's responder has heard nothing yet and cannot send; its initiator kept aside can, and A reads it.
        QVERIFY(b.ratchet.sendChainKey.isEmpty());
        for (int i = 0; i < 5; ++i) {
            const QByteArray text = "b-first-" + QByteArray::number(i);
            QCOMPARE(open(a, send(b, text)), text);
        }
        for (int i = 0; i < 5; ++i) {
            const QByteArray text = "a-" + QByteArray::number(i);
            QCOMPARE(open(b, send(a, text)), text);
        }
        for (int i = 0; i < 5; ++i) {
            const QByteArray text = "b-" + QByteArray::number(i);
            QCOMPARE(open(a, send(b, text)), text);
        }
    }

    void aMessageNeitherOpensChangesNothing() {
        Crossing c = cross();
        DmSessionStore::Session a = DmSessionStore::collide(c.initA, c.respA, true);
        DmSessionStore::Session b = DmSessionStore::collide(c.initB, c.respB, false);

        Wire w = send(a, "real");
        Wire forged = w;
        forged.box[0] = char(forged.box[0] ^ 1);

        const QByteArray rootBefore = b.ratchet.rootKey;
        DmSessionStore::Opened how = DmSessionStore::Opened::Active;
        QVERIFY(open(b, forged, &how).isEmpty());
        QCOMPARE(how, DmSessionStore::Opened::None);
        QCOMPARE(b.ratchet.rootKey, rootBefore);
        QCOMPARE(open(b, w), QByteArray("real"));
    }

    void theAlternateGoesTenMinutesAfterItFirstOpened() {
        Crossing c = cross();
        DmRatchet::State initB = c.initB;
        const Wire first = seal(initB, "one");
        const Wire later = seal(initB, "two");
        DmSessionStore::Session a = DmSessionStore::collide(c.initA, c.respA, true);

        const qint64 t0 = 1'000'000'000'000;
        QCOMPARE(open(a, first, nullptr, t0), QByteArray("one"));
        QCOMPARE(a.alternateOpenedAtMs, t0);

        // Past its time it is dropped before anything is tried with it.
        DmSessionStore::Opened how = DmSessionStore::Opened::Active;
        QVERIFY(open(a, later, &how, t0 + DmSessionStore::kAlternateLifetimeMs).isEmpty());
        QCOMPARE(how, DmSessionStore::Opened::None);
        QVERIFY(!a.alternate.isValid());
    }

    // R1: only a first setup from the other side crosses an unanswered initiator.
    void aCrossingIsAFirstDeviceSetupOnly() {
        Crossing c = cross();
        DmSessionStore::Session held;
        held.ratchet = c.initA;

        QVERIFY(DmSessionStore::crosses(held.ratchet, true, false));
        QVERIFY(!DmSessionStore::crosses(held.ratchet, true, true));     // it replaces a session its sender dropped
        QVERIFY(!DmSessionStore::crosses(held.ratchet, false, false));   // a person's request
        QVERIFY(!DmSessionStore::crosses(DmRatchet::State(), true, false));

        // Crossing: both kept.
        const DmSessionStore::Session crossed = DmSessionStore::afterRequest(held, c.respA, true, false, true);
        QCOMPARE(crossed.ratchet.rootKey, c.initA.rootKey);
        QCOMPARE(crossed.alternate.rootKey, c.respA.rootKey);

        // Replacing: the responder alone, the initiator held before not kept.
        const DmSessionStore::Session replaced = DmSessionStore::afterRequest(held, c.respA, true, true, true);
        QCOMPARE(replaced.ratchet.rootKey, c.respA.rootKey);
        QVERIFY(!replaced.alternate.isValid());

        // A session in use is replaced by any request.
        DmSessionStore::Session a;
        a.ratchet = c.initA;
        DmSessionStore::Session b;
        b.ratchet = c.respB;
        QCOMPARE(open(b, seal(a.ratchet, "hi")), QByteArray("hi"));
        QCOMPARE(open(a, seal(b.ratchet, "back")), QByteArray("back"));
        QVERIFY(!DmSessionStore::crosses(a.ratchet, true, false));
        QVERIFY(!DmSessionStore::afterRequest(a, c.respA, true, false, true).alternate.isValid());
    }

    // R1: the dropped side's new session works both ways once the other side took it over.
    void aReplacingRequestWorksBothWays() {
        Crossing c = cross();

        // B dropped its session with A and set up a new one (initB); A still holds an unanswered initiator.
        DmSessionStore::Session a;
        a.ratchet = c.initA;
        a = DmSessionStore::afterRequest(a, c.respA, true, true, true);

        DmSessionStore::Session b;
        b.ratchet = c.initB;
        QCOMPARE(open(a, send(b, "new")), QByteArray("new"));
        QCOMPARE(open(b, send(a, "reply")), QByteArray("reply"));
    }

    // R8: the alternate goes as soon as the active session hears the other side's new ratchet key.
    void theAlternateGoesWithANewRatchetKey() {
        Crossing c = cross();
        DmRatchet::State initB = c.initB;
        const Wire early = seal(initB, "early");
        const Wire late = seal(initB, "late");
        DmSessionStore::Session a = DmSessionStore::collide(c.initA, c.respA, true);
        DmSessionStore::Session b = DmSessionStore::collide(initB, c.respB, false);

        // B's first message, through its alternate: read with A's alternate, which stays.
        QCOMPARE(open(a, early), QByteArray("early"));
        QVERIFY(a.alternate.isValid());

        // A's messages on its active session: the same ratchet key each time, the alternate stays.
        QCOMPARE(open(b, send(a, "a-1")), QByteArray("a-1"));
        QCOMPARE(open(b, send(a, "a-2")), QByteArray("a-2"));
        QVERIFY(a.alternate.isValid());

        // B answers on its active session, under a ratchet key A has not heard: A's alternate goes.
        DmSessionStore::Opened how = DmSessionStore::Opened::None;
        QCOMPARE(open(a, send(b, "b-active"), &how), QByteArray("b-active"));
        QCOMPARE(how, DmSessionStore::Opened::Active);
        QVERIFY(!a.alternate.isValid());
        QCOMPARE(a.alternateOpenedAtMs, qint64(0));

        // What came under the other session after that is not read any more.
        QVERIFY(open(a, late, &how).isEmpty());
        QCOMPARE(how, DmSessionStore::Opened::None);
    }

    void theAlternateIsKeptOnDiskAndDroppedByTheNextSetup() {
        const QByteArray master = randomBytes(32);
        Crossing c = cross();
        DmSessionStore::Session a = DmSessionStore::collide(c.initA, c.respA, true);
        a.alternateOpenedAtMs = 42;

        DmSessionStore::store(kAccount, kUserB, kDeviceB, master, a);
        DmSessionStore::closeAll();
        DmSessionStore::Session back = DmSessionStore::load(kAccount, kUserB, kDeviceB, master);
        QVERIFY(back.alternate.isValid());
        QCOMPARE(back.alternate.rootKey, a.alternate.rootKey);
        QCOMPARE(back.alternateOpenedAtMs, qint64(42));

        // A setup stores a bare ratchet: no alternate after it.
        DmSessionStore::store(kAccount, kUserB, kDeviceB, master, c.initA);
        DmSessionStore::closeAll();
        QVERIFY(!DmSessionStore::load(kAccount, kUserB, kDeviceB, master).alternate.isValid());

        DmSessionStore::removeAll(kAccount, kUserB);
    }
};

QTEST_GUILESS_MAIN(TestDmSessionCollision)
#include "tst_dmsessioncollision.moc"
