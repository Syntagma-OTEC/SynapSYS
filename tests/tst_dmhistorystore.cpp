/**
 * @file tst_dmhistorystore.cpp
 * @brief The saved half of a direct conversation keeps the order it was seen in.
 *
 * Every message carries its sender's clock, which can be off by any amount.
 * The history is kept, and read back, in the order its records reached this
 * device, each noting when, so that a reload shows what was shown live.
 */

#include <QtTest>
#include <QJsonObject>

#include <sodium.h>

#include "src/store/dm/DmHistoryStore.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"
#include "src/vault/SealedFiles.h"

using synapsys::network::DmHistoryStore;
using synapsys::network::AccountFiles;
using synapsys::network::SealedFiles;

namespace {
    const QString kAccount = QStringLiteral("0123456789ABCDEF0123456789ABCDEF");
    const QString kPeer    = QStringLiteral("7512758584732555081");

    DmHistoryStore::MessageRecord record(const QString& from, const QString& text, qint64 senderClock) {
        DmHistoryStore::MessageRecord r{ from, from == kPeer ? QStringLiteral("1") : kPeer, text, senderClock };
        r.id = text;
        return r;
    }
}

class TestDmHistoryStore : public QObject {
    Q_OBJECT
    QByteArray key_;

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_dmhistorystore"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
        key_ = QByteArray(crypto_secretbox_KEYBYTES, '\x5a');
    }

    void init() { DmHistoryStore::remove(kAccount, kPeer); }
    void cleanupTestCase() { DmHistoryStore::remove(kAccount, kPeer); }

    // A later client's file, or one whose root is not a conversation: neither read nor written over.
    void aConversationThatDoesNotReadIsLeftAsItIs() {
        DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(QStringLiteral("1"), QStringLiteral("kept"), 1));
        DmHistoryStore::flushWrites();
        DmHistoryStore::closeAll();
        const QString path = AccountFiles::dataDir() + QStringLiteral("/dm_history_%1_%2.json").arg(kAccount, kPeer);
        QJsonObject later = SealedFiles::readJson(path);
        later[QStringLiteral("format")] = SealedFiles::kSealedFormat + 1;
        const QJsonObject notAList = SealedFiles::seal(key_, QByteArrayLiteral("{\"m\":[]}"));

        for (const QJsonObject& file : { later, notAList }) {
            QFile::remove(path);
            SealedFiles::writeJsonAtomically(path, file);
            QVERIFY_THROWS_EXCEPTION(std::exception, DmHistoryStore::load(kAccount, kPeer, key_));
            QVERIFY_THROWS_EXCEPTION(std::exception, DmHistoryStore::appendMessage(kAccount, kPeer, key_,
                                                                                   record(kPeer, QStringLiteral("lost"), 2)));
            DmHistoryStore::flushWrites();
            DmHistoryStore::closeAll();
            QCOMPARE(SealedFiles::readJson(path), file);
        }
    }

    void aRecordIsStampedWithWhenItCame() {
        const qint64 before = QDateTime::currentMSecsSinceEpoch();
        DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(QStringLiteral("1"), QStringLiteral("hello"), 42));

        const auto saved = DmHistoryStore::load(kAccount, kPeer, key_);
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().timestampMs, qint64(42));      // the sender's clock, kept as it was
        QVERIFY(saved.first().arrivedAtMs >= before);
        QVERIFY(saved.first().arrivedAtMs <= QDateTime::currentMSecsSinceEpoch());
    }

    void aGivenArrivalIsKept() {
        auto r = record(QStringLiteral("1"), QStringLiteral("hello"), 42);
        r.arrivedAtMs = 1234;
        DmHistoryStore::appendMessage(kAccount, kPeer, key_, r);
        QCOMPARE(DmHistoryStore::load(kAccount, kPeer, key_).first().arrivedAtMs, qint64(1234));
    }

    void theOrderIsTheOrderTheyCameInWhateverTheClocksSaid() {
        // The peer's clock is ten minutes slow: its reply carries an earlier time.
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(QStringLiteral("1"), QStringLiteral("question"), now));
        DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(kPeer, QStringLiteral("answer"), now - 600000));
        DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(QStringLiteral("1"), QStringLiteral("thanks"), now + 1));

        const auto saved = DmHistoryStore::load(kAccount, kPeer, key_);
        QCOMPARE(saved.size(), 3);
        QCOMPARE(saved[0].plaintext, QStringLiteral("question"));
        QCOMPARE(saved[1].plaintext, QStringLiteral("answer"));
        QCOMPARE(saved[2].plaintext, QStringLiteral("thanks"));
        QVERIFY(saved[0].arrivedAtMs <= saved[1].arrivedAtMs && saved[1].arrivedAtMs <= saved[2].arrivedAtMs);
    }

    void editsAndDeletionsKeepTheArrivals() {
        DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(kPeer, QStringLiteral("a"), 1));
        DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(kPeer, QStringLiteral("b"), 2));
        const qint64 b = DmHistoryStore::load(kAccount, kPeer, key_)[1].arrivedAtMs;

        QVERIFY(DmHistoryStore::editMessage(kAccount, kPeer, key_, kPeer, QStringLiteral("b"), QStringLiteral("b, edited")));
        QVERIFY(DmHistoryStore::deleteMessageRecord(kAccount, kPeer, key_, kPeer, QStringLiteral("a")));

        const auto saved = DmHistoryStore::load(kAccount, kPeer, key_);
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().plaintext, QStringLiteral("b, edited"));
        QCOMPARE(saved.first().arrivedAtMs, b);
    }

    void aPinIsKeptWithItsMessageEitherSides() {
        DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(kPeer, QStringLiteral("theirs"), 1));
        DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(QStringLiteral("1"), QStringLiteral("mine"), 2));

        // Either side's, by whoever pinned it.
        QVERIFY(DmHistoryStore::setPinned(kAccount, kPeer, key_, QStringLiteral("theirs"), 1000, QStringLiteral("1")));
        QVERIFY(DmHistoryStore::setPinned(kAccount, kPeer, key_, QStringLiteral("mine"), 2000, kPeer));
        // Already pinned, or not there: nothing to do.
        QVERIFY(!DmHistoryStore::setPinned(kAccount, kPeer, key_, QStringLiteral("mine"), 3000, kPeer));
        QVERIFY(!DmHistoryStore::setPinned(kAccount, kPeer, key_, QStringLiteral("nowhere"), 3000, kPeer));

        auto saved = DmHistoryStore::load(kAccount, kPeer, key_);
        QCOMPARE(saved[0].pinnedAtMs, qint64(1000));
        QCOMPARE(saved[0].pinnedBy, QStringLiteral("1"));
        QCOMPARE(saved[1].pinnedAtMs, qint64(2000));
        QCOMPARE(saved[1].pinnedBy, kPeer);

        QVERIFY(DmHistoryStore::setPinned(kAccount, kPeer, key_, QStringLiteral("theirs"), 0, QString()));
        saved = DmHistoryStore::load(kAccount, kPeer, key_);
        QCOMPARE(saved[0].pinnedAtMs, qint64(0));
        QVERIFY(saved[0].pinnedBy.isEmpty());

        // An edit keeps the pin.
        QVERIFY(DmHistoryStore::editMessage(kAccount, kPeer, key_, QStringLiteral("1"), QStringLiteral("mine"), QStringLiteral("mine, edited")));
        QCOMPARE(DmHistoryStore::load(kAccount, kPeer, key_)[1].pinnedAtMs, qint64(2000));
    }

    void reactionsAreKeptWithTheirMessage() {
        DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(kPeer, QStringLiteral("theirs"), 1));

        bool found = false;
        QVERIFY(DmHistoryStore::setReaction(kAccount, kPeer, key_, QStringLiteral("theirs"), QStringLiteral("👍"), 1, true, 20, &found));
        QVERIFY(found);
        QVERIFY(DmHistoryStore::setReaction(kAccount, kPeer, key_, QStringLiteral("theirs"), QStringLiteral("👍"), 2, true, 20));
        QVERIFY(DmHistoryStore::setReaction(kAccount, kPeer, key_, QStringLiteral("theirs"), QStringLiteral("c:7"), 2, true, 20));

        // Again is nothing; somewhere else is not there.
        QVERIFY(!DmHistoryStore::setReaction(kAccount, kPeer, key_, QStringLiteral("theirs"), QStringLiteral("👍"), 2, true, 20));
        QVERIFY(!DmHistoryStore::setReaction(kAccount, kPeer, key_, QStringLiteral("nowhere"), QStringLiteral("👍"), 2, true, 20, &found));
        QVERIFY(!found);

        // One kind too many is refused.
        QVERIFY(!DmHistoryStore::setReaction(kAccount, kPeer, key_, QStringLiteral("theirs"), QStringLiteral("🎉"), 2, true, 2));

        auto saved = DmHistoryStore::load(kAccount, kPeer, key_);
        QCOMPARE(saved[0].reactions.size(), 2);
        QCOMPARE(saved[0].reactions[0].key, QStringLiteral("👍"));
        QCOMPARE(saved[0].reactions[0].users, (QVector<quint64>{ 1, 2 }));

        // The last one out takes the kind with it; an edit keeps the rest.
        QVERIFY(DmHistoryStore::setReaction(kAccount, kPeer, key_, QStringLiteral("theirs"), QStringLiteral("c:7"), 2, false, 20));
        QVERIFY(DmHistoryStore::editMessage(kAccount, kPeer, key_, kPeer, QStringLiteral("theirs"), QStringLiteral("edited")));
        saved = DmHistoryStore::load(kAccount, kPeer, key_);
        QCOMPARE(saved[0].reactions.size(), 1);
    }

    void whatIsKeptOpenReachesTheDiskAndReadsBack() {
        for (int i = 0; i < 3; ++i)
            DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(kPeer, QStringLiteral("m%1").arg(i), i));
        QVERIFY(DmHistoryStore::containsId(kAccount, kPeer, key_, QStringLiteral("m1")));
        QVERIFY(!DmHistoryStore::containsId(kAccount, kPeer, key_, QStringLiteral("m9")));

        // Written out and dropped from memory, as at a logout: read from the file again.
        DmHistoryStore::closeAll();
        const auto saved = DmHistoryStore::load(kAccount, kPeer, key_);
        QCOMPARE(saved.size(), 3);
        QCOMPARE(saved.last().plaintext, QStringLiteral("m2"));

        // Opened with another key it is not handed out: the file does not open.
        QVERIFY_THROWS_EXCEPTION(std::exception, DmHistoryStore::load(kAccount, kPeer, QByteArray(crypto_secretbox_KEYBYTES, '\x11')));

        // Removed, nothing waiting brings it back.
        DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(kPeer, QStringLiteral("m3"), 3));
        DmHistoryStore::remove(kAccount, kPeer);
        DmHistoryStore::flushWrites();
        QVERIFY(!QFile::exists(AccountFiles::accountFile(QStringLiteral("dm_history_"), kAccount, kPeer)));
        QVERIFY(DmHistoryStore::load(kAccount, kPeer, key_).isEmpty());
    }

    void aConversationKeepsItsNewestWithinTheLimit() {
        // Past the character limit, the oldest go first.
        const QString big(DmHistoryStore::kMaxChars / 3 + 1, QLatin1Char('x'));
        for (int i = 0; i < 4; ++i) {
            auto r = record(kPeer, QStringLiteral("big%1").arg(i), i);
            r.plaintext = big;
            DmHistoryStore::appendMessage(kAccount, kPeer, key_, r);
        }

        auto saved = DmHistoryStore::load(kAccount, kPeer, key_);
        QCOMPARE(saved.size(), 2);
        QCOMPARE(saved.first().id, QStringLiteral("big2"));
        QVERIFY(!DmHistoryStore::containsId(kAccount, kPeer, key_, QStringLiteral("big0")));

        DmHistoryStore::closeAll();
        QCOMPARE(DmHistoryStore::load(kAccount, kPeer, key_).size(), 2);
    }

    void aRecordWithoutAnArrivalReadsAsUnnoted() {
        // A record with no "at" at all.
        const QByteArray plain = R"([{"from":"7512758584732555081","to":"1","text":"old","ts":"7","edited":false,"id":"old"}])";
        SealedFiles::writeJsonAtomically(AccountFiles::accountFile(QStringLiteral("dm_history_"), kAccount, kPeer),
                                        SealedFiles::seal(key_, plain));

        const auto saved = DmHistoryStore::load(kAccount, kPeer, key_);
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().arrivedAtMs, qint64(0));
    }

    void aConversationReadAheadIsOpenWhenItIsWanted() {
        for (int i = 0; i < 5; ++i)
            DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(kPeer, QStringLiteral("p%1").arg(i), i));
        DmHistoryStore::closeAll();

        // Read on another thread; load() finds it there and returns it whole.
        DmHistoryStore::prefetch(kAccount, kPeer, key_);
        const auto saved = DmHistoryStore::load(kAccount, kPeer, key_);
        QCOMPARE(saved.size(), 5);
        QVERIFY(DmHistoryStore::containsId(kAccount, kPeer, key_, QStringLiteral("p3")));

        // Read ahead with the wrong key it is not handed out: the file does not open.
        DmHistoryStore::closeAll();
        DmHistoryStore::prefetch(kAccount, kPeer, QByteArray(crypto_secretbox_KEYBYTES, '\x22'));
        QVERIFY_THROWS_EXCEPTION(std::exception, DmHistoryStore::load(kAccount, kPeer, QByteArray(crypto_secretbox_KEYBYTES, '\x22')));
        QCOMPARE(DmHistoryStore::load(kAccount, kPeer, key_).size(), 5);
    }

    void changesAreMadeInPlaceAndReachTheDisk() {
        for (int i = 0; i < 4; ++i)
            DmHistoryStore::appendMessage(kAccount, kPeer, key_, record(kPeer, QStringLiteral("c%1").arg(i), i));

        QVERIFY(DmHistoryStore::editMessage(kAccount, kPeer, key_, kPeer, QStringLiteral("c1"), QStringLiteral("changed")));
        QVERIFY(DmHistoryStore::setPinned(kAccount, kPeer, key_, QStringLiteral("c2"), 99, kPeer));
        QVERIFY(DmHistoryStore::deleteMessageRecord(kAccount, kPeer, key_, kPeer, QStringLiteral("c0")));
        QVERIFY(!DmHistoryStore::deleteMessageRecord(kAccount, kPeer, key_, kPeer, QStringLiteral("c0")));
        QVERIFY(!DmHistoryStore::containsId(kAccount, kPeer, key_, QStringLiteral("c0")));

        // The wait is for a burst, not for ever: once asked, it is on disk.
        bool called = false, ok = false;
        DmHistoryStore::whenDurable(this, [&](bool good) { called = true; ok = good; });
        QTRY_VERIFY_WITH_TIMEOUT(called, 5000);
        QVERIFY(ok);

        DmHistoryStore::closeAll();
        const auto saved = DmHistoryStore::load(kAccount, kPeer, key_);
        QCOMPARE(saved.size(), 3);
        QCOMPARE(saved.at(0).plaintext, QStringLiteral("changed"));
        QVERIFY(saved.at(0).edited);
        QCOMPARE(saved.at(1).pinnedAtMs, qint64(99));
    }

    // 17g-2a: a conversation with someone on a linked server is kept under their store key, apart from a local
    // conversation with the same userId.
    void aRemotePeerHasItsOwnHistory() {
        const QString remote = QStringLiteral("r") + QString(32, QLatin1Char('c')) + QStringLiteral("-7512758584732555081");
        DmHistoryStore::remove(kAccount, remote);
        DmHistoryStore::appendMessage(kAccount, remote, key_, record(remote, QStringLiteral("from far"), 42));
        const auto saved = DmHistoryStore::load(kAccount, remote, key_);
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().plaintext, QStringLiteral("from far"));
        QVERIFY(DmHistoryStore::load(kAccount, kPeer, key_).isEmpty());
        DmHistoryStore::remove(kAccount, remote);
        QVERIFY(DmHistoryStore::load(kAccount, remote, key_).isEmpty());
    }
};

QTEST_MAIN(TestDmHistoryStore)
#include "tst_dmhistorystore.moc"
