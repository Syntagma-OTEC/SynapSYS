#include <QtTest>
#include <QJsonArray>

#include "src/crypto/DmRatchet.h"

#include <sodium.h>

using synapsys::crypto::DmRatchet;

namespace {
    /** @brief A conversation, driven the way the controllers will drive it. */
    struct Party {
        DmRatchet::State state;

        QByteArray send(DmRatchet::Header& header) {
            return DmRatchet::nextSendingKey(state, header);
        }
        QByteArray receive(const DmRatchet::Header& header) {
            QByteArray key = DmRatchet::receivingKey(state, header);
            DmRatchet::consumeSkipped(state, header);
            return key;
        }
    };

    struct Wire {
        DmRatchet::Header header;
        QByteArray        messageKey;   // what the sender used
    };
}

class TestDmRatchet : public QObject {
    Q_OBJECT

private:
    QByteArray secret_;
    QByteArray spkPriv_, spkPub_;

    void freshPair(Party& alice, Party& bob) {
        secret_.resize(32);
        randombytes_buf(secret_.data(), secret_.size());

        spkPriv_.resize(crypto_scalarmult_SCALARBYTES);
        spkPub_.resize(crypto_scalarmult_BYTES);
        crypto_box_keypair(reinterpret_cast<unsigned char*>(spkPub_.data()),
                           reinterpret_cast<unsigned char*>(spkPriv_.data()));

        alice.state = DmRatchet::initiator(secret_, spkPub_);
        bob.state   = DmRatchet::responder(secret_, spkPriv_);
    }

private slots:

    void initiatorCanSendImmediately() {
        Party alice, bob;
        freshPair(alice, bob);

        DmRatchet::Header h;
        const QByteArray sent = alice.send(h);

        QCOMPARE(sent.size(), 32);
        QCOMPARE(h.messageNumber, 0u);
        QCOMPARE(h.ratchetPublicKey.size(), 32);
        QCOMPARE(bob.receive(h), sent);
    }

    void responderCannotSendBeforeHearing() {
        Party alice, bob;
        freshPair(alice, bob);

        DmRatchet::Header h;
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, bob.send(h));
    }

    void anInitiatorTakesNothingBeforeTheFirstReply() {
        // The initiator holds the peer's signed prekey as the key it would
        // receive on, and no chain for it. A message naming that key, which
        // anyone who saw the bundle can do, has nothing to be read with.
        Party alice, bob;
        freshPair(alice, bob);

        DmRatchet::Header forged;
        forged.ratchetPublicKey = spkPub_;
        forged.messageNumber = 0;
        forged.previousChainLength = 0;
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, alice.receive(forged));
        forged.messageNumber = 5;
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, alice.receive(forged));

        // And the conversation is untouched: Bob's real first reply still reads.
        DmRatchet::Header first;
        const QByteArray opened = alice.send(first);
        QCOMPARE(bob.receive(first), opened);

        DmRatchet::Header reply;
        const QByteArray answer = bob.send(reply);
        QCOMPARE(alice.receive(reply), answer);
    }

    // 17g-7 (limits 2b.4): a request to a linked server's person is sent again as it went (the same ephemeral key, so the
    // same X3DH secret) with its first message sealed anew under the next step of the sending chain (reopenFirst). It
    // opens on a receiver who never had the first copy, on one who opens the request afresh after having had it, and the
    // conversation goes on both ways; the old copy, should it come late, opens once and its key is never given twice.
    void aResentFirstUnderTheNextStepOpens() {
        Party alice, bob;
        freshPair(alice, bob);
        DmRatchet::Header lostHeader, againHeader;
        const QByteArray lostKey = alice.send(lostHeader);
        const QByteArray againKey = alice.send(againHeader);
        QCOMPARE(againHeader.messageNumber, lostHeader.messageNumber + 1);
        QCOMPARE(againHeader.ratchetPublicKey, lostHeader.ratchetPublicKey);
        QVERIFY(againKey != lostKey);

        // Never had the first copy: the re-sent one opens from the same request.
        QCOMPARE(bob.receive(againHeader), againKey);

        // A late copy of the first opens from the skipped key, once: again, its key is gone (a copy of the state is asked,
        // as a receiver commits the state only once a message decrypted).
        QCOMPARE(bob.receive(lostHeader), lostKey);
        Party replay = bob;
        QVERIFY(replay.receive(lostHeader) != lostKey);

        // The conversation goes on both ways.
        DmRatchet::Header replyHeader;
        const QByteArray replyKey = bob.send(replyHeader);
        QCOMPARE(alice.receive(replyHeader), replyKey);
        DmRatchet::Header nextHeader;
        const QByteArray nextKey = alice.send(nextHeader);
        QCOMPARE(bob.receive(nextHeader), nextKey);

        // Had the first copy, and opens the request afresh (the same secret, its own prekey): the re-sent one opens too.
        Party again;
        again.state = DmRatchet::responder(secret_, spkPriv_);
        QCOMPARE(again.receive(lostHeader), lostKey);
        Party fresh;
        fresh.state = DmRatchet::responder(secret_, spkPriv_);
        QCOMPARE(fresh.receive(againHeader), againKey);

        // Another secret (a request with another ephemeral key) opens nothing of it.
        QByteArray other(32, 0);
        randombytes_buf(other.data(), other.size());
        Party stranger;
        stranger.state = DmRatchet::responder(other, spkPriv_);
        QVERIFY(stranger.receive(againHeader) != againKey);
    }

    void everyMessageGetsADifferentKey() {
        Party alice, bob;
        freshPair(alice, bob);

        QSet<QByteArray> seen;
        for (int i = 0; i < 50; ++i) {
            DmRatchet::Header h;
            const QByteArray k = alice.send(h);
            QVERIFY(!seen.contains(k));
            seen.insert(k);
            QCOMPARE(bob.receive(h), k);
        }
        QCOMPARE(seen.size(), 50);
    }

    void alternatingRepliesKeepWorking() {
        Party alice, bob;
        freshPair(alice, bob);

        for (int turn = 0; turn < 30; ++turn) {
            Party& from = (turn % 2 == 0) ? alice : bob;
            Party& to   = (turn % 2 == 0) ? bob   : alice;

            DmRatchet::Header h;
            const QByteArray k = from.send(h);
            QCOMPARE(to.receive(h), k);
        }
    }

    void theDhRatchetActuallyTurns() {
        Party alice, bob;
        freshPair(alice, bob);

        DmRatchet::Header first;
        alice.send(first);
        bob.receive(first);

        DmRatchet::Header reply;
        bob.send(reply);
        alice.receive(reply);

        // Bob answered with a key he generated on receiving, not his prekey.
        QVERIFY(reply.ratchetPublicKey != spkPub_);
        QVERIFY(reply.ratchetPublicKey != first.ratchetPublicKey);

        DmRatchet::Header second;
        alice.send(second);
        QVERIFY(second.ratchetPublicKey != first.ratchetPublicKey);
    }

    void outOfOrderWithinOneChain() {
        Party alice, bob;
        freshPair(alice, bob);

        QVector<Wire> sent;
        for (int i = 0; i < 10; ++i) {
            Wire w;
            w.messageKey = alice.send(w.header);
            sent.append(w);
        }

        // Delivered backwards, which is the worst case for skipped keys.
        for (int i = sent.size() - 1; i >= 0; --i)
            QCOMPARE(bob.receive(sent[i].header), sent[i].messageKey);

        QVERIFY(bob.state.skipped.isEmpty());   // every one claimed
    }

    void aMessageLostForeverCostsOneHeldKey() {
        Party alice, bob;
        freshPair(alice, bob);

        QVector<Wire> sent;
        for (int i = 0; i < 5; ++i) {
            Wire w;
            w.messageKey = alice.send(w.header);
            sent.append(w);
        }

        // Number 2 never arrives.
        for (int i = 0; i < 5; ++i) {
            if (i == 2) continue;
            QCOMPARE(bob.receive(sent[i].header), sent[i].messageKey);
        }

        QCOMPARE(bob.state.skipped.size(), 1);

        // ...and still decrypts if it turns up late.
        QCOMPARE(bob.receive(sent[2].header), sent[2].messageKey);
        QVERIFY(bob.state.skipped.isEmpty());
    }

    void messagesStraddlingARatchetStep() {
        Party alice, bob;
        freshPair(alice, bob);

        // Alice sends three, only the first arrives.
        QVector<Wire> firstChain;
        for (int i = 0; i < 3; ++i) {
            Wire w;
            w.messageKey = alice.send(w.header);
            firstChain.append(w);
        }

        QCOMPARE(bob.receive(firstChain[0].header), firstChain[0].messageKey);

        // Bob replies, Alice receives and ratchets, then sends on a new chain.
        Wire reply;
        reply.messageKey = bob.send(reply.header);
        QCOMPARE(alice.receive(reply.header), reply.messageKey);

        Wire afterRatchet;
        afterRatchet.messageKey = alice.send(afterRatchet.header);
        QCOMPARE(bob.receive(afterRatchet.header), afterRatchet.messageKey);

        // The two stragglers from the old chain arrive last of all.
        QCOMPARE(bob.receive(firstChain[1].header), firstChain[1].messageKey);
        QCOMPARE(bob.receive(firstChain[2].header), firstChain[2].messageKey);
    }

    void forwardSecrecy() {
        Party alice, bob;
        freshPair(alice, bob);

        // Five messages read and done with.
        QVector<QByteArray> past;
        for (int i = 0; i < 5; ++i) {
            DmRatchet::Header h;
            const QByteArray k = alice.send(h);
            QCOMPARE(bob.receive(h), k);
            past.append(k);
        }

        // Bob's device is taken at this point, with nothing skipped.
        QVERIFY(bob.state.skipped.isEmpty());
        DmRatchet::State captured = bob.state;

        // Nothing already-read is sitting in the state to be lifted out.
        for (const QByteArray& k : past) {
            QVERIFY(captured.rootKey          != k);
            QVERIFY(captured.receiveChainKey  != k);
            QVERIFY(captured.sendChainKey     != k);
        }

        // Running the captured chain forward - all an attacker can do, since
        // the chain step is one-way - produces the future and never the past.
        for (int i = 0; i < 20; ++i) {
            DmRatchet::Header h;
            const QByteArray k = alice.send(h);
            QCOMPARE(DmRatchet::receivingKey(captured, h), k);
            QVERIFY(!past.contains(k));
        }
    }

    void postCompromiseRecovery() {
        Party alice, bob;
        freshPair(alice, bob);

        DmRatchet::Header m1;
        alice.send(m1);
        bob.receive(m1);

        // Bob's whole state is copied here, including the ratchet key pair he
        // generated on receiving m1 and has not used yet.
        Party thief;
        thief.state = bob.state;

        // One round trip. Alice ratchets against Bob's reply, then sends again.
        DmRatchet::Header r1;
        bob.send(r1);
        alice.receive(r1);

        DmRatchet::Header m2;
        const QByteArray k2 = alice.send(m2);
        QCOMPARE(bob.receive(m2), k2);

        // The thief still reads this one, and that is the honest shape of the
        // guarantee: recovery is not instant. m2 is addressed to the key pair
        // the thief copied, so it can take the same DH step Bob does.
        QCOMPARE(DmRatchet::receivingKey(thief.state, m2), k2);

        // Second round trip. Bob replies with the key pair he generated while
        // reading m2 - a different random pair from the one the thief made for
        // itself - and Alice ratchets against that.
        DmRatchet::Header r2;
        bob.send(r2);
        alice.receive(r2);

        DmRatchet::Header m3;
        const QByteArray k3 = alice.send(m3);
        QCOMPARE(bob.receive(m3), k3);

        // Now the thief is locked out: the DH step m3 requires uses a private
        // half that was generated after the theft and never left Bob's device.
        bool thiefLockedOut = false;
        try {
            if (DmRatchet::receivingKey(thief.state, m3) != k3) thiefLockedOut = true;
        } catch (const std::exception&) {
            thiefLockedOut = true;
        }
        QVERIFY(thiefLockedOut);
    }

    void refusesToSkipUnboundedly() {
        Party alice, bob;
        freshPair(alice, bob);

        DmRatchet::Header h;
        alice.send(h);
        bob.receive(h);

        DmRatchet::Header absurd;
        absurd.ratchetPublicKey    = h.ratchetPublicKey;
        absurd.previousChainLength = h.previousChainLength;
        absurd.messageNumber       = DmRatchet::kMaxSkip + 5000;

        QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmRatchet::receivingKey(bob.state, absurd));
    }

    void aFullStoreOfSkippedKeysMakesRoomRatherThanBreaking() {
        Party alice, bob;
        freshPair(alice, bob);

        // Gap after gap, as a server withholding messages would make them,
        // until the store is full.
        QVector<Wire> withheld;
        auto gap = [&](int lost) {
            for (int i = 0; i < lost; ++i) {
                Wire w;
                w.messageKey = alice.send(w.header);
                withheld.append(w);
            }

            Wire delivered;
            delivered.messageKey = alice.send(delivered.header);
            QCOMPARE(bob.receive(delivered.header), delivered.messageKey);
        };

        gap(DmRatchet::kMaxSkip);
        gap(DmRatchet::kMaxSkip);
        QCOMPARE(bob.state.skipped.size(), DmRatchet::kMaxSkippedKeys);

        // One more gap still goes through: the oldest keys make room.
        gap(10);
        QCOMPARE(bob.state.skipped.size(), DmRatchet::kMaxSkippedKeys);
        QCOMPARE(bob.state.skippedOrder.size(), DmRatchet::kMaxSkippedKeys);

        // The oldest withheld messages can no longer be read; the newest can.
        DmRatchet::State before = bob.state;
        QVERIFY(DmRatchet::receivingKey(before, withheld.first().header) != withheld.first().messageKey);
        QCOMPARE(bob.receive(withheld.last().header), withheld.last().messageKey);
        QCOMPARE(bob.receive(withheld[10].header), withheld[10].messageKey);

        // And the order they go in survives a restart.
        const DmRatchet::State reloaded = DmRatchet::fromJson(DmRatchet::toJson(bob.state));
        QCOMPARE(reloaded.skippedOrder, bob.state.skippedOrder);
    }

    void rejectsAnUnusableRatchetKey() {
        Party alice, bob;
        freshPair(alice, bob);

        DmRatchet::Header h;
        alice.send(h);
        h.ratchetPublicKey = QByteArray(32, '\0');   // low order: shared secret would be fixed

        QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmRatchet::receivingKey(bob.state, h));
    }

    void survivesBeingWrittenToDiskAndBack() {
        Party alice, bob;
        freshPair(alice, bob);

        QVector<Wire> sent;
        for (int i = 0; i < 4; ++i) {
            Wire w;
            w.messageKey = alice.send(w.header);
            sent.append(w);
        }
        QCOMPARE(bob.receive(sent[3].header), sent[3].messageKey);   // leaves 3 skipped
        QCOMPARE(bob.state.skipped.size(), 3);

        const QJsonObject json = DmRatchet::toJson(bob.state);
        Party restored;
        restored.state = DmRatchet::fromJson(json);

        QCOMPARE(restored.state.rootKey,           bob.state.rootKey);
        QCOMPARE(restored.state.sendPrivateKey,    bob.state.sendPrivateKey);
        QCOMPARE(restored.state.receivePublicKey,  bob.state.receivePublicKey);
        QCOMPARE(restored.state.receiveChainKey,   bob.state.receiveChainKey);
        QCOMPARE(restored.state.receiveCount,      bob.state.receiveCount);
        QCOMPARE(restored.state.skipped.size(),    bob.state.skipped.size());

        // The restored side really can carry the conversation on.
        for (int i = 0; i < 3; ++i)
            QCOMPARE(restored.receive(sent[i].header), sent[i].messageKey);

        DmRatchet::Header reply;
        const QByteArray k = restored.send(reply);
        QCOMPARE(alice.receive(reply), k);
    }

    void skippedKeysExpireAfterAWeek() {
        Party alice, bob;
        freshPair(alice, bob);

        QVector<Wire> sent;
        for (int i = 0; i < 3; ++i) {
            Wire w;
            w.messageKey = alice.send(w.header);
            sent.append(w);
        }
        QCOMPARE(bob.receive(sent[2].header), sent[2].messageKey);   // leaves 2 skipped
        QCOMPARE(bob.state.skipped.size(), 2);

        // Still held a moment short of a week, and gone after it.
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        DmRatchet::expireSkipped(bob.state, now + DmRatchet::kSkippedKeyLifetimeMs - 60000);
        QCOMPARE(bob.state.skipped.size(), 2);

        DmRatchet::expireSkipped(bob.state, now + DmRatchet::kSkippedKeyLifetimeMs + 60000);
        QVERIFY(bob.state.skipped.isEmpty());
        QVERIFY(bob.state.skippedOrder.isEmpty());
        QVERIFY(bob.state.skippedAtMs.isEmpty());
    }

    void skippedKeysStoredWithoutATimeCountFromWhenTheyAreRead() {
        Party alice, bob;
        freshPair(alice, bob);

        QVector<Wire> sent;
        for (int i = 0; i < 3; ++i) {
            Wire w;
            w.messageKey = alice.send(w.header);
            sent.append(w);
        }
        QCOMPARE(bob.receive(sent[2].header), sent[2].messageKey);

        // As a store from before the time was kept: no "at" on any entry.
        QJsonObject json = DmRatchet::toJson(bob.state);
        QJsonArray skipped = json["skipped"].toArray();
        for (int i = 0; i < skipped.size(); ++i) {
            QJsonObject entry = skipped[i].toObject();
            QVERIFY(entry.contains("at"));
            entry.remove("at");
            skipped[i] = entry;
        }
        json["skipped"] = skipped;

        Party restored;
        restored.state = DmRatchet::fromJson(json);
        QCOMPARE(restored.state.skipped.size(), 2);
        QCOMPARE(restored.state.skippedAtMs.size(), 2);

        // Read now, so still good, and the late messages still open.
        QCOMPARE(restored.receive(sent[0].header), sent[0].messageKey);
        QCOMPARE(restored.receive(sent[1].header), sent[1].messageKey);
    }

    void twoConversationsNeverAgree() {
        Party a1, b1, a2, b2;
        freshPair(a1, b1);
        freshPair(a2, b2);

        DmRatchet::Header h1, h2;
        const QByteArray k1 = a1.send(h1);
        const QByteArray k2 = a2.send(h2);
        QVERIFY(k1 != k2);
    }

    void aLongOneSidedRun() {
        Party alice, bob;
        freshPair(alice, bob);

        for (int i = 0; i < 500; ++i) {
            DmRatchet::Header h;
            const QByteArray k = alice.send(h);
            QCOMPARE(h.messageNumber, static_cast<quint32>(i));
            QCOMPARE(bob.receive(h), k);
        }
        QVERIFY(bob.state.skipped.isEmpty());
    }
};

QTEST_MAIN(TestDmRatchet)
#include "tst_dmratchet.moc"
