/**
 * @file tst_cpace.cpp
 * @brief The link exchange: same words agree, other words do not, a changed share fails confirmation.
 */

#include <QtTest>
#include <sodium.h>

#include "src/crypto/CPace.h"

using synapsys::crypto::CPace;

namespace {
    const QByteArray kWords = QByteArrayLiteral("abandon ability able about above absent");
    const QByteArray kSid = QByteArrayLiteral("00112233445566778899aabbccddeeff");

    struct Run {
        QByteArray newIsk, oldIsk;
    };

    Run run(const QByteArray& newWords, const QByteArray& oldWords, const QByteArray& sidNew = kSid,
            const QByteArray& sidOld = kSid) {
        CPace a, b;
        const QByteArray ya = a.start(newWords, sidNew, CPace::Role::NewDevice);
        const QByteArray yb = b.start(oldWords, sidOld, CPace::Role::OldDevice);
        Run r;
        r.newIsk = a.finish(yb);
        r.oldIsk = b.finish(ya);
        return r;
    }
}

class TestCPace : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QVERIFY(sodium_init() >= 0); }

    void bothSidesAgreeOnTheSameWords() {
        const Run r = run(kWords, kWords);
        QCOMPARE(r.newIsk.size(), CPace::kBytes);
        QCOMPARE(r.newIsk, r.oldIsk);

        // And confirm each other.
        QVERIFY(CPace::checkTag(r.oldIsk, CPace::Role::NewDevice, CPace::confirmTag(r.newIsk, CPace::Role::NewDevice)));
        QVERIFY(CPace::checkTag(r.newIsk, CPace::Role::OldDevice, CPace::confirmTag(r.oldIsk, CPace::Role::OldDevice)));

        // A tag of one role does not pass as the other's: a reflected tag fails.
        QVERIFY(!CPace::checkTag(r.newIsk, CPace::Role::OldDevice, CPace::confirmTag(r.newIsk, CPace::Role::NewDevice)));
    }

    void everyRunGivesAnotherKey() {
        QVERIFY(run(kWords, kWords).newIsk != run(kWords, kWords).newIsk);
    }

    void otherWordsDisagree() {
        const Run r = run(kWords, QByteArrayLiteral("abandon ability able about above absorb"));
        QCOMPARE(r.newIsk.size(), CPace::kBytes);
        QVERIFY(r.newIsk != r.oldIsk);
        QVERIFY(!CPace::checkTag(r.oldIsk, CPace::Role::NewDevice, CPace::confirmTag(r.newIsk, CPace::Role::NewDevice)));
    }

    void anotherSessionDisagrees() {
        const Run r = run(kWords, kWords, kSid, QByteArrayLiteral("ffeeddccbbaa99887766554433221100"));
        QVERIFY(r.newIsk != r.oldIsk);
    }

    void aChangedShareFailsConfirmation() {
        CPace a, b;
        const QByteArray ya = a.start(kWords, kSid, CPace::Role::NewDevice);
        const QByteArray yb = b.start(kWords, kSid, CPace::Role::OldDevice);

        // A relay that puts a share of its own in place of the old device's.
        CPace relay;
        const QByteArray forged = relay.start(QByteArrayLiteral("zoo zoo zoo zoo zoo zoo"), kSid, CPace::Role::OldDevice);
        const QByteArray newIsk = a.finish(forged);
        const QByteArray oldIsk = b.finish(ya);
        QVERIFY(!newIsk.isEmpty());
        QVERIFY(!CPace::checkTag(oldIsk, CPace::Role::NewDevice, CPace::confirmTag(newIsk, CPace::Role::NewDevice)));
        QVERIFY(!CPace::checkTag(newIsk, CPace::Role::OldDevice, CPace::confirmTag(oldIsk, CPace::Role::OldDevice)));
        Q_UNUSED(yb);
    }

    void badSharesAreRefused() {
        // The identity, a non-canonical encoding, the wrong length, one's own share back.
        const QByteArray identity(32, '\0');
        QByteArray nonCanonical(32, '\xff');

        for (const QByteArray& bad : { identity, nonCanonical, QByteArray(31, '\x01'), QByteArray() }) {
            CPace a;
            QVERIFY(!a.start(kWords, kSid, CPace::Role::NewDevice).isEmpty());
            QVERIFY(a.finish(bad).isEmpty());
        }

        CPace self;
        const QByteArray own = self.start(kWords, kSid, CPace::Role::NewDevice);
        QVERIFY(self.finish(own).isEmpty());
    }

    void oneRunOnly() {
        CPace a, b;
        QVERIFY(a.start(QByteArray(), kSid, CPace::Role::NewDevice).isEmpty());
        QVERIFY(a.finish(QByteArray(32, '\x01')).isEmpty());   // never started

        const QByteArray ya = b.start(kWords, kSid, CPace::Role::NewDevice);
        QVERIFY(b.start(kWords, kSid, CPace::Role::NewDevice).isEmpty());

        CPace c;
        const QByteArray yc = c.start(kWords, kSid, CPace::Role::OldDevice);
        QVERIFY(!b.finish(yc).isEmpty());
        QVERIFY(b.finish(yc).isEmpty());   // the secret is gone
        Q_UNUSED(ya);
    }

    void tagsNeedAKey() {
        QVERIFY(CPace::confirmTag(QByteArray(16, 'k'), CPace::Role::NewDevice).isEmpty());
        QVERIFY(!CPace::checkTag(QByteArray(32, 'k'), CPace::Role::NewDevice, QByteArray(31, 't')));
    }
};

QTEST_MAIN(TestCPace)
#include "tst_cpace.moc"
