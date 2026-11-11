/**
 * @file tst_protocol_dms.cpp
 * @brief DM keys, sessions and messages, blocking, the mailbox and its acknowledgements.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares.
 */

#include "support/ProtocolCase.h"

/**
 * @class TestProtocolDms
 * @brief DM keys, sessions and messages, blocking, the mailbox and its acknowledgements.
 */
class TestProtocolDms : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolDms() : ProtocolCase(Setup::Message) {}

private:
    /** @brief A's DM signing key for these cases: the one its identity upload names. */
    QByteArray signPubA_, signPrivA_;

    void ensureSignerA() {
        if (!signPrivA_.isEmpty()) return;
        signPubA_.resize(crypto_sign_PUBLICKEYBYTES);
        signPrivA_.resize(crypto_sign_SECRETKEYBYTES);
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(signPubA_.data()),
                            reinterpret_cast<unsigned char*>(signPrivA_.data()));
    }

    /** @brief A signed prekey for A, signed as a client signs it: for A, on this server. */
    QJsonObject signedPrekeyForA(const ProtocolClient& on, qint64 keyId, bool tagged = true) {
        ensureSignerA();
        const QByteArray pub = QByteArray::fromBase64(randomB64Key(crypto_scalarmult_BYTES).toLatin1());
        const QByteArray message = tagged
            ? synapsys::network::signedPrekeyMessage(on.serverIdentityKey(), idA_.toUtf8(), keyId, pub)
            : pub;
        QByteArray sig(crypto_sign_BYTES, 0);
        crypto_sign_detached(reinterpret_cast<unsigned char*>(sig.data()), nullptr,
                             reinterpret_cast<const unsigned char*>(message.constData()), message.size(),
                             reinterpret_cast<const unsigned char*>(signPrivA_.constData()));
        return { {"keyId", QString::number(keyId)}, {"publicKey", QString::fromLatin1(pub.toBase64())},
                 {"signature", QString::fromLatin1(sig.toBase64())},
                 {"createdAtMs", QString::number(QDateTime::currentMSecsSinceEpoch())} };
    }

private slots:
    // -----------------------------------------------------------------------
    // DM key material: MAGIC_DM_KEY_UPLOAD, MAGIC_PREKEY_UPLOAD,
    // MAGIC_PREKEY_COUNT, MAGIC_DM_IDENTITY_REQUEST, MAGIC_PREKEY_BUNDLE_REQUEST
    // -----------------------------------------------------------------------

    void prekeyCountArrivesAfterLogin() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));

        Frame f;
        QVERIFY2(client.await(MAGIC_PREKEY_COUNT, &f), "the server never reported the one-time prekey count");
        QVERIFY(f.payload.contains("count"));
    }

    void dmKeysUploadAndComeBack() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        ensureSignerA();
        const QString dhPub   = randomHexKey();
        const QString signPub = QString::fromLatin1(signPubA_.toBase64());

        a.send(MAGIC_DM_KEY_UPLOAD, { {"publicKey", dhPub}, {"signPublicKey", signPub} });

        // Prekeys travel as base64, as SocketManager sends them; the identity
        // key alone is hex, for historical reasons.
        QJsonArray opks;
        for (int i = 1; i <= 5; ++i)
            opks.append(QJsonObject{ {"keyId", QString::number(1000 + i)},
                                      {"publicKey", randomB64Key(crypto_scalarmult_BYTES)} });

        a.send(MAGIC_PREKEY_UPLOAD, {
            {"spk", signedPrekeyForA(a, 42)},
            {"opks", opks}
        });

        // B asks for A's identity, which is what the client does before a DM.
        // The upload went out on A's connection and this goes out on B's, with
        // nothing ordering the two, so a first answer of NO_DM_IDENTITY only
        // means the write has not landed yet.
        Frame f;
        bool got = false;

        for (int attempt = 0; attempt < 10 && !got; ++attempt) {
            b.send(MAGIC_DM_IDENTITY_REQUEST, { {"userId", idA_} });
            QVERIFY(b.await(MAGIC_DM_IDENTITY_RESPONSE, &f));
            if (f.status == 0) { got = true; break; }
            QTest::qWait(200);
        }

        QVERIFY2(got, qPrintable(QStringLiteral("identity never became available: %1")
                                     .arg(f.payload.value("error").toString())));
        QCOMPARE(f.payload.value("dhPublicKey").toString(), dhPub);
        QCOMPARE(f.payload.value("signPublicKey").toString(), signPub);
    }

    void dmIdentityRequestRejectsAJunkUserId() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userB_, passB_, &ignored));
        client.collect(500); client.forget();

        client.send(MAGIC_DM_IDENTITY_REQUEST, { {"userId", QStringLiteral("not-a-number")} });

        Frame f;
        QVERIFY(client.await(MAGIC_DM_IDENTITY_RESPONSE, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_USER_ID"));
    }

    void prekeyBundleIsSignedByTheServer() {
        REQUIRE_SERVER();

        ProtocolClient b;
        Frame ignored;
        QVERIFY(login(b, userB_, passB_, &ignored));
        b.collect(500); b.forget();

        b.send(MAGIC_PREKEY_BUNDLE_REQUEST, { {"userId", idA_} });

        Frame f;
        QVERIFY(b.await(MAGIC_PREKEY_BUNDLE_RESPONSE, &f));
        if (f.status != 0) QSKIP("no bundle available; the key upload case did not run");

        // Without the server's signature over the bundle, a network attacker
        // could substitute keys outright. Its presence is the property.
        QVERIFY(f.payload.contains("serverSignature"));
        QVERIFY(!f.payload.value("serverSignature").toString().isEmpty());

        QVERIFY(f.payload.contains("dhPublicKey"));
        QVERIFY(f.payload.contains("signPublicKey"));

        const QJsonObject spk = f.payload.value("spk").toObject();
        QVERIFY2(!spk.isEmpty(), "the bundle carried no signed prekey");
        QVERIFY(!spk.value("publicKey").toString().isEmpty());
        QVERIFY(!spk.value("signature").toString().isEmpty());
    }

    void replacedPrekeysLeaveNoneBehind() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        const QJsonObject spk = signedPrekeyForA(a, 43);
        const auto upload = [&](int from, int count, bool replace) {
            QJsonArray opks;
            for (int i = 0; i < count; ++i)
                opks.append(QJsonObject{ {"keyId", QString::number(from + i)}, {"publicKey", randomB64Key(crypto_scalarmult_BYTES)} });
            QJsonObject body{ {"spk", spk}, {"opks", opks} };
            if (replace) body["replace"] = true;
            a.send(MAGIC_PREKEY_UPLOAD, body);
        };

        // A device's keys made anew: the ones on file before are dropped, never handed out.
        upload(3001, 3, false);
        upload(4001, 2, true);

        // A's frames are handled in order: once this is answered, both uploads are in.
        a.send(MAGIC_INVITE_PAUSE_GET, {});
        Frame f;
        QVERIFY(a.await(MAGIC_INVITE_PAUSE_GET_RESPONSE, &f));

        QSet<QString> handedOut;
        for (int i = 0; i < 3; ++i) {
            b.send(MAGIC_PREKEY_BUNDLE_REQUEST, { {"userId", idA_} });
            QVERIFY(b.await(MAGIC_PREKEY_BUNDLE_RESPONSE, &f));
            QCOMPARE(f.status, quint8(0));
            const QString opk = f.payload.value("opk").toObject().value("keyId").toString();
            if (!opk.isEmpty()) handedOut.insert(opk);
        }
        QCOMPARE(handedOut, (QSet<QString>{ QStringLiteral("4001"), QStringLiteral("4002") }));
    }

    // A signed prekey whose signature does not bind A on this server is not kept:
    // every client would refuse it, so it would only leave A unreachable.
    void signedPrekeysNotBoundToTheAccountAreNotKept() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        // A's identity as these cases sign with it, so this case stands on its own.
        ensureSignerA();
        a.send(MAGIC_DM_KEY_UPLOAD, { {"publicKey", randomHexKey()}, {"signPublicKey", QString::fromLatin1(signPubA_.toBase64())} });

        // The good one first; then one signed as before protocol 52, one for another
        // account, one for another server and one under a forged signature, each newer than the last.
        a.send(MAGIC_PREKEY_UPLOAD, { {"spk", signedPrekeyForA(a, 50)} });
        a.send(MAGIC_PREKEY_UPLOAD, { {"spk", signedPrekeyForA(a, 51, false)} });
        QJsonObject otherAccount = signedPrekeyForA(a, 52);
        {
            const QByteArray pub = QByteArray::fromBase64(otherAccount.value("publicKey").toString().toLatin1());
            const QByteArray message = synapsys::network::signedPrekeyMessage(a.serverIdentityKey(), idB_.toUtf8(), 52, pub);
            QByteArray sig(crypto_sign_BYTES, 0);
            crypto_sign_detached(reinterpret_cast<unsigned char*>(sig.data()), nullptr,
                                 reinterpret_cast<const unsigned char*>(message.constData()), message.size(),
                                 reinterpret_cast<const unsigned char*>(signPrivA_.constData()));
            otherAccount["signature"] = QString::fromLatin1(sig.toBase64());
        }
        a.send(MAGIC_PREKEY_UPLOAD, { {"spk", otherAccount} });
        QJsonObject otherServer = signedPrekeyForA(a, 54);
        {
            QByteArray elsewhere(crypto_sign_PUBLICKEYBYTES, 0);
            randombytes_buf(elsewhere.data(), elsewhere.size());
            const QByteArray pub = QByteArray::fromBase64(otherServer.value("publicKey").toString().toLatin1());
            const QByteArray message = synapsys::network::signedPrekeyMessage(elsewhere, idA_.toUtf8(), 54, pub);
            QByteArray sig(crypto_sign_BYTES, 0);
            crypto_sign_detached(reinterpret_cast<unsigned char*>(sig.data()), nullptr,
                                 reinterpret_cast<const unsigned char*>(message.constData()), message.size(),
                                 reinterpret_cast<const unsigned char*>(signPrivA_.constData()));
            otherServer["signature"] = QString::fromLatin1(sig.toBase64());
        }
        a.send(MAGIC_PREKEY_UPLOAD, { {"spk", otherServer} });
        QJsonObject forged = signedPrekeyForA(a, 53);
        forged["signature"] = randomB64Key(crypto_sign_BYTES);
        a.send(MAGIC_PREKEY_UPLOAD, { {"spk", forged} });

        // A's frames are handled in order: once this is answered, all of them are in.
        a.send(MAGIC_INVITE_PAUSE_GET, {});
        Frame f;
        QVERIFY(a.await(MAGIC_INVITE_PAUSE_GET_RESPONSE, &f));

        b.send(MAGIC_PREKEY_BUNDLE_REQUEST, { {"userId", idA_} });
        QVERIFY(b.await(MAGIC_PREKEY_BUNDLE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("spk").toObject().value("keyId").toString(), QStringLiteral("50"));
    }

    // -----------------------------------------------------------------------
    // DM session and messages: MAGIC_DM_REQUEST, _ACCEPT, _REJECT,
    // _SESSION_END, MAGIC_DM_MESSAGE_SEND / _RECEIVE / _EDIT / _DELETE
    // -----------------------------------------------------------------------

    void dmRequestAndAcceptAreRelayed() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        a.send(MAGIC_DM_REQUEST, {
            {"toUserId", idB_},
            {"ephemeralPublicKey", randomB64Key(crypto_scalarmult_BYTES)},
            {"spkKeyId", QStringLiteral("42")},
            {"ephemeral", false}
        });

        Frame req;
        QVERIFY2(b.await(MAGIC_DM_REQUEST, &req), "the DM request never reached the other side");
        QCOMPARE(req.payload.value("fromUserId").toString(), idA_);

        b.send(MAGIC_DM_REQUEST_ACCEPT, { {"toUserId", idA_} });

        Frame accept;
        QVERIFY2(a.await(MAGIC_DM_REQUEST_ACCEPT, &accept), "the acceptance never came back");
        QCOMPARE(accept.payload.value("fromUserId").toString(), idB_);
    }

    void dmMessageCarriesTheRatchetHeaderThrough() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        const QString ratchetKey = randomB64Key(crypto_scalarmult_BYTES);
        const QString timestamp  = QString::number(QDateTime::currentMSecsSinceEpoch());

        a.send(MAGIC_DM_MESSAGE_SEND, {
            {"toUserId", idB_},
            {"ciphertext", QStringLiteral("bm90IHJlYWxseSBlbmNyeXB0ZWQ=")},
            {"nonce", randomB64Key(24)},
            {"timestamp", timestamp},
            {"ratchetKey", ratchetKey},
            {"prevChain", QStringLiteral("3")},
            {"msgNum", QStringLiteral("7")}
        });

        Frame f;
        QVERIFY2(b.await(MAGIC_DM_MESSAGE_RECEIVE, &f), "the direct message was never relayed");

        // The server cannot read the message, but it has to hand every header
        // field back unchanged or the recipient cannot decrypt it.
        QCOMPARE(f.payload.value("fromUserId").toString(), idA_);
        QCOMPARE(f.payload.value("ratchetKey").toString(), ratchetKey);
        QCOMPARE(f.payload.value("prevChain").toString(), QStringLiteral("3"));
        QCOMPARE(f.payload.value("msgNum").toString(), QStringLiteral("7"));
        QCOMPARE(f.payload.value("timestamp").toString(), timestamp);
    }

    void dmReachesEverySessionOfItsRecipient() {
        REQUIRE_SERVER();

        ProtocolClient a, b1, b2;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b1, userB_, passB_, &ignored));
        QVERIFY(login(b2, userB_, passB_, &ignored));
        for (ProtocolClient* c : { &a, &b1, &b2 }) { c->collect(500); c->forget(); }

        // A request, which is held for nobody, and a message.
        a.send(MAGIC_DM_REQUEST, {
            {"toUserId", idB_},
            {"ephemeralPublicKey", randomB64Key(crypto_scalarmult_BYTES)},
            {"spkKeyId", QStringLiteral("42")},
            {"ephemeral", false}
        });
        Frame f;
        QVERIFY2(b1.await(MAGIC_DM_REQUEST, &f), "the request missed the first session");
        QVERIFY2(b2.await(MAGIC_DM_REQUEST, &f), "the request missed the second session");

        b1.send(MAGIC_DM_REQUEST_ACCEPT, { {"toUserId", idA_} });
        QVERIFY(a.await(MAGIC_DM_REQUEST_ACCEPT, &f));
        for (ProtocolClient* c : { &a, &b1, &b2 }) { c->collect(300); c->forget(); }

        a.send(MAGIC_DM_MESSAGE_SEND, {
            {"toUserId", idB_},
            {"ciphertext", QStringLiteral("bm90IHJlYWxseSBlbmNyeXB0ZWQ=")},
            {"nonce", randomB64Key(24)},
            {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
            {"ratchetKey", randomB64Key(crypto_scalarmult_BYTES)},
            {"prevChain", QStringLiteral("0")},
            {"msgNum", QStringLiteral("1")}
        });
        QVERIFY2(b1.await(MAGIC_DM_MESSAGE_RECEIVE, &f), "the message missed the first session");
        QVERIFY2(b2.await(MAGIC_DM_MESSAGE_RECEIVE, &f), "the message missed the second session");

        // Once each.
        int copies = 0;
        for (const Frame& fr : b2.collect(700)) copies += fr.magic == MAGIC_DM_MESSAGE_RECEIVE;
        QCOMPARE(copies, 0);
    }

    void dmMessageWithoutARatchetHeaderIsDropped() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        a.send(MAGIC_DM_MESSAGE_SEND, {
            {"toUserId", idB_},
            {"ciphertext", QStringLiteral("c29tZXRoaW5n")},
            {"nonce", randomB64Key(24)},
            {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())}
        });

        b.collect(600);
        QVERIFY2(!b.sawAny(MAGIC_DM_MESSAGE_RECEIVE),
                 "a message with no ratchet header was relayed; the recipient could never decrypt it");
    }

    void dmEditIsRelayed() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        a.send(MAGIC_DM_MESSAGE_EDIT, {
            {"toUserId", idB_},
            {"messageId", QStringLiteral("12345")},
            {"ciphertext", QStringLiteral("ZWRpdGVk")},
            {"nonce", randomB64Key(24)},
            {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
            {"ratchetKey", randomB64Key(crypto_scalarmult_BYTES)},
            {"prevChain", QStringLiteral("0")},
            {"msgNum", QStringLiteral("1")}
        });

        Frame edit;
        QVERIFY2(b.await(MAGIC_DM_MESSAGE_EDIT_RECEIVE, &edit), "the DM edit was never relayed");
        QCOMPARE(edit.payload.value("messageId").toString(), QStringLiteral("12345"));
        QVERIFY(!edit.payload.value("ratchetKey").toString().isEmpty());
    }

    void dmSessionEndAndRejectAreRelayed() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        // Nothing is pending, so there is nothing to reject and nothing is relayed.
        b.send(MAGIC_DM_REQUEST_REJECT, { {"toUserId", idA_} });
        Frame stray;
        QVERIFY2(!a.await(MAGIC_DM_REQUEST_REJECT, &stray, 1500), "a rejection with no request was relayed");

        a.send(MAGIC_DM_REQUEST, {
            {"toUserId", idB_},
            {"ephemeralPublicKey", randomB64Key(crypto_scalarmult_BYTES)},
            {"spkKeyId", QStringLiteral("42")},
            {"ephemeral", false}
        });
        Frame req;
        QVERIFY(b.await(MAGIC_DM_REQUEST, &req));

        b.send(MAGIC_DM_REQUEST_REJECT, { {"toUserId", idA_} });
        Frame reject;
        QVERIFY2(a.await(MAGIC_DM_REQUEST_REJECT, &reject), "rejection was never relayed");
        QCOMPARE(reject.payload.value("fromUserId").toString(), idB_);

        QVERIFY(establishDmSession(a, b, idA_, idB_));

        a.send(MAGIC_DM_SESSION_END, { {"toUserId", idB_} });
        Frame end;
        QVERIFY2(b.await(MAGIC_DM_SESSION_END, &end), "session end was never relayed");
        QCOMPARE(end.payload.value("fromUserId").toString(), idA_);
    }

    // -----------------------------------------------------------------------
    // Blocking: MAGIC_BLOCK_SET, MAGIC_BLOCKS_CHANGED, the login's "blocks",
    // and the DM guard both ways
    // -----------------------------------------------------------------------

    void blockingGuardsDirectMessagesBothWays() {
        REQUIRE_SERVER();

        ProtocolClient a1, a2, b;
        Frame f;
        QVERIFY(login(a1, userA_, passA_, &f));
        QVERIFY(login(a2, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        QVERIFY(establishDmSession(a1, b, idA_, idB_));
        a1.collect(500); a1.forget();
        a2.collect(300); a2.forget();
        b.collect(300); b.forget();

        // Lifted however the test ends, so the DM tests after it are not refused.
        struct Unblock {
            TestProtocolDms& t;
            ~Unblock() {
                ProtocolClient c;
                Frame g;
                if (!t.login(c, t.userA_, t.passA_, &g)) return;
                c.send(MAGIC_BLOCK_SET, { {"userId", t.idB_}, {"blocked", false} });
                c.await(MAGIC_BLOCK_SET_RESPONSE, &g);
            }
        } unblock{ *this };

        a1.send(MAGIC_BLOCK_SET, { {"userId", idB_}, {"blocked", true} });
        QVERIFY(a1.await(MAGIC_BLOCK_SET_RESPONSE, &f));
        QCOMPARE(f.status, 0);
        QCOMPARE(f.payload.value("userId").toString(), idB_);

        // Every session of the blocker hears of it; the blocked person does not.
        for (ProtocolClient* c : { &a1, &a2 }) {
            QVERIFY2(c->await(MAGIC_BLOCKS_CHANGED, &f), "a session of the blocker was not told");
            QCOMPARE(f.payload.value("userId").toString(), idB_);
            QVERIFY(f.payload.value("blocked").toBool());
            QVERIFY(f.payload.value("at").toString().toLongLong() > 0);
        }
        b.collect(300);
        QVERIFY2(!b.sawAny(MAGIC_BLOCKS_CHANGED), "the blocked person was told of the block");

        const auto dm = [](const QString& to) {
            return QJsonObject{ {"toUserId", to}, {"ciphertext", QStringLiteral("c29tZXRoaW5n")},
                                {"nonce", randomB64Key(24)}, {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
                                {"ratchetKey", randomB64Key(crypto_scalarmult_BYTES)},
                                {"prevChain", QStringLiteral("0")}, {"msgNum", QStringLiteral("0")} };
        };

        // The blocked person is told why; the blocker is reminded.
        b.send(MAGIC_DM_MESSAGE_SEND, dm(idA_));
        QVERIFY(b.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED"));
        a1.send(MAGIC_DM_MESSAGE_SEND, dm(idB_));
        QVERIFY(a1.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED_BY_YOU"));

        // Nor can either start a conversation again, or spend the other's keys.
        b.send(MAGIC_DM_REQUEST, { {"toUserId", idA_}, {"ephemeralPublicKey", randomB64Key(crypto_scalarmult_BYTES)},
                                   {"spkKeyId", QStringLiteral("42")}, {"ephemeral", false} });
        QVERIFY(b.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED"));
        b.send(MAGIC_PREKEY_BUNDLE_REQUEST, { {"userId", idA_} });
        QVERIFY(b.await(MAGIC_PREKEY_BUNDLE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED"));

        a1.collect(400);
        QVERIFY2(!a1.sawAny(MAGIC_DM_MESSAGE_RECEIVE) && !a1.sawAny(MAGIC_DM_REQUEST),
                 "something from the blocked person reached the blocker");

        // A new login carries the list before anything else is shown.
        ProtocolClient a3;
        QVERIFY(login(a3, userA_, passA_, &f));
        const QJsonArray blocks = f.payload.value("blocks").toArray();
        QVERIFY2(std::any_of(blocks.begin(), blocks.end(), [&](const QJsonValue& v) {
                     return v.toObject().value("userId").toString() == idB_;
                 }), "the login did not carry the block");

        // Unblocked, messages flow again.
        a1.forget(); a2.forget();
        a1.send(MAGIC_BLOCK_SET, { {"userId", idB_}, {"blocked", false} });
        QVERIFY(a1.await(MAGIC_BLOCK_SET_RESPONSE, &f));
        QCOMPARE(f.status, 0);
        QVERIFY(a2.await(MAGIC_BLOCKS_CHANGED, &f));
        QVERIFY(!f.payload.value("blocked").toBool(true));

        b.send(MAGIC_DM_MESSAGE_SEND, dm(idA_));
        QVERIFY2(a1.await(MAGIC_DM_MESSAGE_RECEIVE, &f), "a message after the unblock was not relayed");
    }

    void blockingRefusesWhatItShould() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        a.collect(400); a.forget();

        const auto refusal = [&](const QJsonObject& body) {
            a.send(MAGIC_BLOCK_SET, body);
            return a.await(MAGIC_BLOCK_SET_RESPONSE, &f) && f.status != 0 ? f.payload.value("error").toString() : QString();
        };

        QCOMPARE(refusal({ {"userId", idA_}, {"blocked", true} }), QStringLiteral("CANNOT_BLOCK_SELF"));
        QCOMPARE(refusal({ {"userId", "0"}, {"blocked", true} }), QStringLiteral("INVALID_USER_ID"));
        QCOMPARE(refusal({ {"userId", "not a number"}, {"blocked", true} }), QStringLiteral("INVALID_USER_ID"));
        QCOMPARE(refusal({ {"userId", "18446744073709551615"}, {"blocked", true} }), QStringLiteral("INVALID_USER_ID"));
        QCOMPARE(refusal({ {"userId", idB_}, {"blocked", "yes"} }), QStringLiteral("INVALID_JSON"));
        QCOMPARE(refusal({ {"userId", idB_} }), QStringLiteral("INVALID_JSON"));

        // Unblocking someone never blocked is no error and tells no session anything.
        a.forget();
        a.send(MAGIC_BLOCK_SET, { {"userId", "123456789"}, {"blocked", false} });
        QVERIFY(a.await(MAGIC_BLOCK_SET_RESPONSE, &f));
        QCOMPARE(f.status, 0);
    }

    // --- The Phase 12 frames under hostile input: blocks, the inbox, forwards ---

    void newFramesSurviveHostileInput() {
        REQUIRE_SERVER();

        // Seeded, so a failure can be run again: SYNAPSYS_FUZZ_SEED and SYNAPSYS_FUZZ_ROUNDS.
        const quint32 seed = qEnvironmentVariableIsSet("SYNAPSYS_FUZZ_SEED") ? qEnvironmentVariableIntValue("SYNAPSYS_FUZZ_SEED") : 1212;
        const int rounds = qEnvironmentVariableIsSet("SYNAPSYS_FUZZ_ROUNDS") ? qEnvironmentVariableIntValue("SYNAPSYS_FUZZ_ROUNDS") : 150;
        QRandomGenerator random(seed);

        // Any JSON value, of any type and size, nested a few levels.
        std::function<QJsonValue(int)> value = [&](int depth) -> QJsonValue {
            switch (random.bounded(depth > 3 ? 6 : 8)) {
                case 0: return QJsonValue();
                case 1: return random.bounded(2) == 0;
                case 2: {
                    static const qint64 edges[] = { 0, -1, 1, INT_MAX, INT_MIN, std::numeric_limits<qint64>::max(), -999999999999LL };
                    return double(edges[random.bounded(7)]);
                }
                case 3: return random.generateDouble() * 1e18 - 5e17;
                case 4: return QString(random.bounded(2) ? random.bounded(20000) : random.bounded(40), QChar(0x20 + random.bounded(0x2000)));
                case 5: return QString::number(random.generate64());
                case 6: {
                    QJsonArray list;
                    for (int i = random.bounded(60); i > 0; --i) list.append(value(depth + 1));
                    return list;
                }
                default: {
                    QJsonObject object;
                    for (int i = random.bounded(6); i > 0; --i) object[QString::number(random.bounded(5))] = value(depth + 1);
                    if (random.bounded(2)) object["messageId"] = value(depth + 1);
                    return object;
                }
            }
        };
        static const char* keys[] = { "userId", "blocked", "requestId", "pings", "skipChannelIds", "olderThan", "channelId",
                                      "forward", "content", "messageId", "attachments", "query", "limit", "x" };

        ProtocolClient a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        a.collect(400); a.forget();

        // Each new way in, over and over, with whatever: never more than an error back.
        for (const quint32 magic : { quint32(MAGIC_BLOCK_SET), quint32(MAGIC_INBOX), quint32(MAGIC_CHAT_SEND) }) {
            for (int round = 0; round < rounds; ++round) {
                QJsonObject body;
                for (int i = random.bounded(8); i > 0; --i) body[QLatin1String(keys[random.bounded(14)])] = value(0);

                // Past a frame's limit the test client itself refuses to send it; the server never sees those.
                if (QJsonDocument(body).toJson(QJsonDocument::Compact).size() > 4 * 1024 * 1024) continue;
                a.send(magic, body);
                if (round % 10 == 9) a.collect(30);
            }
            a.collect(300);
            a.forget();
        }

        // The server is still there and still right: a new session logs in and is answered.
        ProtocolClient b;
        QVERIFY(login(b, userB_, passB_, &f));
        b.collect(300); b.forget();
        b.send(MAGIC_BLOCK_SET, { {"userId", "123456789"}, {"blocked", false} });
        QVERIFY(b.await(MAGIC_BLOCK_SET_RESPONSE, &f));
        QCOMPARE(f.status, 0);
    }

    // --- MAGIC_DM_MAILBOX_PREF_UPDATE, and offline delivery through the mailbox ---

    void mailboxHoldsAMessageForAnOfflineUser() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        // The mailbox only holds messages for an accepted session.
        QVERIFY(establishDmSession(a, b, idA_, idB_));

        b.send(MAGIC_DM_MAILBOX_PREF_UPDATE, { {"enabled", true} });
        b.collect(300);
        b.close();

        const QString ratchetKey = randomB64Key(crypto_scalarmult_BYTES);
        a.send(MAGIC_DM_MESSAGE_SEND, {
            {"toUserId", idB_},
            {"ciphertext", QStringLiteral("bWFpbGJveGVk")},
            {"nonce", randomB64Key(24)},
            {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
            {"ratchetKey", ratchetKey},
            {"prevChain", QStringLiteral("0")},
            {"msgNum", QStringLiteral("0")}
        });
        a.collect(400);

        // B comes back and the message is delivered on login, header intact.
        ProtocolClient bAgain;
        QVERIFY(login(bAgain, userB_, passB_, &ignored));

        Frame f;
        QVERIFY2(bAgain.await(MAGIC_DM_MESSAGE_RECEIVE, &f), "the mailboxed message was never delivered");
        QCOMPARE(f.payload.value("ratchetKey").toString(), ratchetKey);
    }

    // --- DM mailbox acknowledgements (protocol 24) ---

    /**
     * @brief Signs @p user in and acknowledges what the mailbox delivers, until it delivers nothing more.
     * @return false if the sign-in failed.
     */
    bool emptyMailboxOf(const QString& user, const QString& pass) {
        ProtocolClient c;
        c.setMailboxAcks(false);
        Frame f;
        if (!login(c, user, pass, &f)) return false;

        for (int step = 0; step < 60; ++step) {
            quint64 messages = 0, controls = 0;
            for (const Frame& fr : c.collect(500)) {
                const quint64 id = fr.payload.value("mailboxId").toString().toULongLong();
                if (id == 0) continue;
                quint64& highest = fr.payload.value("mailbox").toString() == QLatin1String("controls") ? controls : messages;
                highest = qMax(highest, id);
            }
            if (messages == 0 && controls == 0) return true;

            QJsonObject ack;
            if (messages) ack["messages"] = QString::number(messages);
            if (controls) ack["controls"] = QString::number(controls);
            c.send(MAGIC_DM_MAILBOX_ACK, ack);
        }
        return false;
    }

    /** @brief A message to @p toUserId in the shape the server relays; @p ciphertext tells it apart. */
    QJsonObject mailboxedDm(const QString& toUserId, const QString& ciphertext) {
        return { {"toUserId", toUserId}, {"ciphertext", ciphertext}, {"nonce", randomB64Key(24)},
                 {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
                 {"ratchetKey", randomB64Key(crypto_scalarmult_BYTES)},
                 {"prevChain", QStringLiteral("0")}, {"msgNum", QStringLiteral("0")} };
    }

    void aMailboxRowOutlivesALoginThatDoesNotAcknowledgeIt() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        a.collect(500); a.forget();
        b.collect(500); b.forget();
        QVERIFY(establishDmSession(a, b, idA_, idB_));

        b.send(MAGIC_DM_MAILBOX_PREF_UPDATE, { {"enabled", true} });
        b.collect(300);
        b.close();
        QVERIFY(emptyMailboxOf(userB_, passB_));

        const QString ciphertext = QString::fromLatin1(randomBlob(24).toBase64());
        a.send(MAGIC_DM_MESSAGE_SEND, mailboxedDm(idB_, ciphertext));
        a.collect(400);

        // Somebody else's acknowledgement, of any id at all, deletes nothing of B's.
        a.send(MAGIC_DM_MAILBOX_ACK, { {"messages", QStringLiteral("999999999999")}, {"controls", QStringLiteral("999999999999")} });
        a.collect(300);

        const auto mine = [&](const QVector<Frame>& frames) {
            for (const Frame& fr : frames)
                if (fr.magic == MAGIC_DM_MESSAGE_RECEIVE && fr.payload.value("ciphertext").toString() == ciphertext) return fr;
            return Frame();
        };

        // A login that does not acknowledge: the message is delivered, and stays.
        ProtocolClient first;
        first.setMailboxAcks(false);
        QVERIFY(login(first, userB_, passB_, &f));
        const Frame one = mine(first.collect(700));
        QVERIFY2(one.magic == MAGIC_DM_MESSAGE_RECEIVE, "the mailboxed message was not delivered");
        QCOMPARE(one.payload.value("mailbox").toString(), QStringLiteral("messages"));
        const QString rowId = one.payload.value("mailboxId").toString();
        QVERIFY(rowId.toULongLong() > 0);
        first.close();

        // The next login gets it again, the same row.
        ProtocolClient second;
        second.setMailboxAcks(false);
        QVERIFY(login(second, userB_, passB_, &f));
        const Frame two = mine(second.collect(700));
        QVERIFY2(two.magic == MAGIC_DM_MESSAGE_RECEIVE, "an unacknowledged message was not delivered again");
        QCOMPARE(two.payload.value("mailboxId").toString(), rowId);

        // Acknowledgements that are not ids are dropped, and delete nothing.
        for (const QJsonValue& bad : { QJsonValue(5), QJsonValue(QStringLiteral("0")), QJsonValue(QStringLiteral("-1")),
                                       QJsonValue(QStringLiteral("12abc")), QJsonValue(QStringLiteral("")),
                                       QJsonValue(QStringLiteral("99999999999999999999999")), QJsonValue(true) })
            second.send(MAGIC_DM_MAILBOX_ACK, { {"messages", bad} });
        second.send(MAGIC_DM_MAILBOX_ACK, {});
        second.collect(400);
        second.close();

        ProtocolClient third;
        third.setMailboxAcks(false);
        QVERIFY(login(third, userB_, passB_, &f));
        QVERIFY2(mine(third.collect(700)).magic == MAGIC_DM_MESSAGE_RECEIVE, "a malformed acknowledgement deleted a row");

        // Acknowledged, it is gone for good.
        third.send(MAGIC_DM_MAILBOX_ACK, { {"messages", rowId} });
        third.collect(400);
        third.close();

        ProtocolClient fourth;
        QVERIFY(login(fourth, userB_, passB_, &f));
        for (const Frame& fr : fourth.collect(700))
            QVERIFY2(fr.magic != MAGIC_DM_MESSAGE_RECEIVE, "an acknowledged message was delivered again");
    }

    void theWholeMailboxIsDeliveredAndOnlyWhatIsAcknowledgedGoes() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        a.collect(500); a.forget();
        b.collect(500); b.forget();
        QVERIFY(establishDmSession(a, b, idA_, idB_));

        b.send(MAGIC_DM_MAILBOX_PREF_UPDATE, { {"enabled", true} });
        b.collect(300);
        b.close();
        QVERIFY(emptyMailboxOf(userB_, passB_));

        // More than a page, and a control frame nobody will acknowledge: an end
        // of the session, sent last but delivered first, as controls always are.
        constexpr int kHeld = 70;
        for (int i = 0; i < kHeld; ++i) {
            a.send(MAGIC_DM_MESSAGE_SEND, mailboxedDm(idB_, QString::fromLatin1(randomBlob(24).toBase64())));
            if (i % 10 == 9) a.collect(100);
        }
        a.send(MAGIC_DM_SESSION_END, { {"toUserId", idB_} });
        a.collect(500);

        const auto messageIds = [](const QVector<Frame>& frames) {
            QVector<quint64> ids;
            for (const Frame& fr : frames)
                if (fr.magic == MAGIC_DM_MESSAGE_RECEIVE) ids << fr.payload.value("mailboxId").toString().toULongLong();
            return ids;
        };

        // Not acknowledged: all of it, every page, and all of it again next time.
        ProtocolClient never;
        never.setMailboxAcks(false);
        QVERIFY(login(never, userB_, passB_, &f));
        const QVector<quint64> all = messageIds(never.collect(2000));
        QCOMPARE(all.size(), kHeld);
        never.close();

        ProtocolClient again;
        again.setMailboxAcks(false);
        QVERIFY(login(again, userB_, passB_, &f));
        QCOMPARE(messageIds(again.collect(2000)), all);

        // Part acknowledged: only the rest comes back.
        again.send(MAGIC_DM_MAILBOX_ACK, { {"messages", QString::number(all.at(63))} });
        again.collect(300);
        again.close();

        ProtocolClient part;
        part.setMailboxAcks(false);
        QVERIFY(login(part, userB_, passB_, &f));
        QCOMPARE(messageIds(part.collect(1500)), all.mid(64));
        part.send(MAGIC_DM_MAILBOX_ACK, { {"messages", QString::number(all.constLast())} });
        part.collect(300);
        part.close();

        ProtocolClient last;
        last.setMailboxAcks(false);
        QVERIFY(login(last, userB_, passB_, &f));
        QVERIFY(messageIds(last.collect(700)).isEmpty());
    }

    void anInvisibleRecipientWithoutAMailboxLooksOfflineToADmUpload() {
        REQUIRE_SERVER();

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("hidden"), &name, &pass, &id));

        ProtocolClient a, c;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(c, name, pass, &f));
        a.collect(500); a.forget();
        c.collect(500); c.forget();
        QVERIFY(establishDmSession(a, c, idA_, id));

        c.send(MAGIC_DM_MAILBOX_PREF_UPDATE, { {"enabled", false} });
        c.send(MAGIC_PRESENCE_SET, { {"choice", "invisible"} });
        QVERIFY(c.await(MAGIC_PRESENCE_CHOICE, &f));

        const auto beginUpload = [&] {
            a.send(MAGIC_ATTACH_BEGIN, { {"ref", "dm"}, {"size", 10}, {"scope", "dm"}, {"toUserId", id} });
            Frame answer;
            return a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &answer) ? answer : Frame();
        };

        // Invisible, it is answered as for somebody who is not there.
        const Frame hidden = beginUpload();
        QVERIFY(hidden.magic == MAGIC_ATTACH_BEGIN_RESPONSE);
        QCOMPARE(hidden.payload.value("error").toString(), QStringLiteral("RECIPIENT_OFFLINE_NO_MAILBOX"));

        // Shown again, the same upload is taken.
        c.send(MAGIC_PRESENCE_SET, { {"choice", "online"} });
        QVERIFY(c.await(MAGIC_PRESENCE_CHOICE, &f));
        const Frame shown = beginUpload();
        QVERIFY(shown.magic == MAGIC_ATTACH_BEGIN_RESPONSE);
        QCOMPARE(shown.status, quint8(0));
        QVERIFY(!shown.payload.value("attachmentId").toString().isEmpty());
    }

    void oneMemberFloodingAWordDoesNotPauseTheReflexForOthers() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("pong-room"), &category, &key);
        QVERIFY(!room.isEmpty() && key != 0);

        const QJsonObject pong{
            {"name", "Pong"}, {"persona", "Pong"},
            {"trigger", QJsonObject{ {"kind", "message"}, {"channels", QJsonArray{ room }}, {"words", QJsonArray{ "pingpong" }}, {"match", "word"} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "none"}, {"text", "pong {user.name}"} } }} };
        const QString id = saveReflex(owner, pong).value("id").toString();
        QVERIFY(!id.isEmpty());

        QString aName, aPass, aId, bName, bPass, bId;
        QVERIFY(registerThrowaway(QStringLiteral("flooder"), &aName, &aPass, &aId));
        QVERIFY(registerThrowaway(QStringLiteral("bystander"), &bName, &bPass, &bId));
        ProtocolClient a, b;
        QVERIFY(loginAs(a, aName, aPass));
        QVERIFY(loginAs(b, bName, bPass));
        const auto say = [&](ProtocolClient& c, const QString& words) {
            c.forget();
            c.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString()))}, {"channelId", room} });
            Frame sent;
            return c.await(MAGIC_CHAT_MESSAGE, &sent);
        };

        // Forty in a row, well past the thirty a minute that pause a reflex: one member's own excess is dropped,
        // a few answered, and nothing is paused.
        for (int i = 0; i < 40; ++i) QVERIFY(say(a, QStringLiteral("pingpong %1").arg(i)));

        int answered = 0;
        for (const Frame& fr : owner.collect(4000)) {
            if (fr.magic != MAGIC_CHAT_MESSAGE) continue;
            const QJsonObject msg = fr.payload.value("message").toObject();
            if (msg.value("channelId").toString() == room && msg.contains("reflex")) ++answered;
        }
        QVERIFY2(answered > 0, "the reflex never answered the flooder");
        QVERIFY2(answered < 30, qPrintable(QStringLiteral("a member got %1 answers in a minute").arg(answered)));
        owner.forget();

        const QJsonObject listed = reflexIn(reflexAsk(owner, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {}).value("reflexes").toArray(), id);
        QVERIFY2(!listed.contains("pause"), "one member's flood paused the reflex for everyone");

        // Someone else saying it is still answered.
        owner.forget();
        QVERIFY(say(b, QStringLiteral("pingpong")));
        QCOMPARE(reflexWordsIn(owner, room, key, 5000), QStringLiteral("pong %1").arg(bName));

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
    }

    void aTimedRoleGivenTwiceLastsFromTheSecondGrant() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        const QString room = makeRoom(owner, QStringLiteral("pass-room"), &category);
        const QString pass = makeRole(owner, QStringLiteral("DayPass"), 0);
        QVERIFY(!room.isEmpty() && !pass.isEmpty());

        // A command anyone may use: the role for a minute, as often as they ask.
        const QJsonObject give{
            {"name", "Day pass"}, {"persona", "Door"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "daypass"}, {"description", "A pass for a minute"},
                                     {"roles", QJsonArray{ QString::number(kEveryoneRoleId) }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "give_role"}, {"role", pass}, {"target", "user"}, {"seconds", 60} } }} };
        const QJsonObject saved = reflexAsk(owner, MAGIC_REFLEX_SAVE, MAGIC_REFLEX_SAVE_RESPONSE,
                                            { {"definition", give}, {"enabled", true}, {"confirmEveryone", true} });
        QVERIFY2(!saved.value("id").toString().isEmpty(), qPrintable(saved.value("error").toString() + " " + saved.value("where").toString()));

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("passholder"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        const auto holds = [&] { return rosterEntryOf(owner, mId).value("roles").toArray().contains(QJsonValue(pass)); };

        quint8 status = 1;
        useCommand(m, room, QStringLiteral("daypass"), {}, &status);
        QCOMPARE(status, quint8(0));
        QVERIFY2(rosterUntil(owner, holds), "the role was never given");

        // Asked again forty seconds in: the minute starts over, so at a minute and a bit it is still held, which
        // the first grant's own timer would not allow.
        QTest::qWait(40000);
        m.forget();
        useCommand(m, room, QStringLiteral("daypass"), {}, &status);
        QCOMPARE(status, quint8(0));
        QVERIFY2(!rosterUntil(owner, [&] { return !holds(); }, 35000), "the first grant took the renewed role back early");

        // And at the end of the second minute it goes.
        QVERIFY2(rosterUntil(owner, [&] { return !holds(); }, 40000), "the role was never taken back");

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
        dropRoles(owner, { pass });
    }

    void aReflexChangedInTheDatabaseIsRefusedAndARealSwitchSurvivesARestart() {
        if (!usable_) QSKIP(qPrintable(skipReason_));
        using namespace synapsys::model;

        // A server of its own, so its database can be written to and the server started again on it.
        ServerFixture fx;
        QString why;
        if (!fx.start(&why)) QSKIP(qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        struct Stop { ServerFixture& server; ~Stop() { server.stop(); } } stop{ fx };

        static const QRegularExpression pattern(QStringLiteral("one-time password: ([A-Z2-7-]+)"));
        QTRY_VERIFY_WITH_TIMEOUT(pattern.match(fx.operatorSecrets()).hasMatch(), 10000);
        const QRegularExpressionMatch m = pattern.match(fx.operatorSecrets());

        ProtocolClient owner;
        QVERIFY2(owner.open(fx.port(), &why), qPrintable(why));
        const QString salt = loginSaltOf(owner, QStringLiteral("admin"));
        const QString credential = synapsys::auth::loginCredential(m.captured(1), salt, owner.serverIdentityKey());
        owner.send(MAGIC_LOGIN, { {"username", QStringLiteral("admin")}, {"password", credential} });
        Frame login;
        QVERIFY(owner.await(MAGIC_LOGIN_RESPONSE, &login));
        QCOMPARE(login.status, quint8(0));
        const QString ownerId = login.payload.value("user").toObject().value("userId").toVariant().toString();
        const QString chosen = sha256Hex("reflex-owner");
        owner.send(MAGIC_UPDATE, { {"current", credential}, {"new", chosen} });
        Frame f;
        QVERIFY(owner.await(MAGIC_UPDATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        // The first channel of the first category: the tree's top level holds categories.
        const QString room = login.payload.value("channels").toArray().first().toObject()
                                 .value("channels").toArray().first().toObject().value("id").toString();
        QVERIFY(!room.isEmpty());
        owner.collect(400); owner.forget();

        // Four reflexes: one saved off, one on, one switched on afterwards, one that stays as it is.
        const QString off = saveReflex(owner, greeting(QStringLiteral("Off"), room, QStringLiteral("off")), false).value("id").toString();
        const QString on = saveReflex(owner, greeting(QStringLiteral("On"), room, QStringLiteral("on")), true).value("id").toString();
        const QString later = saveReflex(owner, greeting(QStringLiteral("Later"), room, QStringLiteral("later")), false).value("id").toString();
        const QString steady = saveReflex(owner, greeting(QStringLiteral("Steady"), room, QStringLiteral("steady")), true).value("id").toString();
        QVERIFY(!off.isEmpty() && !on.isEmpty() && !later.isEmpty() && !steady.isEmpty());
        QVERIFY(!reflexAsk(owner, MAGIC_REFLEX_ENABLE, MAGIC_REFLEX_ENABLE_RESPONSE, { {"id", later}, {"enabled", true} }).contains("error"));

        // Someone with the database and no key: the switched-off one switched on, the other one handed to
        // another account.
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "d.reflexes.updateOne({_id: NumberLong('%1')}, {$set: {enabled: true}});"
            "d.reflexes.updateOne({_id: NumberLong('%2')}, {$set: {saver: NumberLong('1')}}); print('ok')").arg(off, on)),
            QStringLiteral("ok"));

        QVERIFY2(fx.restart(&why), qPrintable(why));
        ProtocolClient again;
        QVERIFY2(again.open(fx.port(), &why), qPrintable(why));
        again.send(MAGIC_LOGIN, { {"username", QStringLiteral("admin")}, {"password", chosen} });
        QVERIFY(again.await(MAGIC_LOGIN_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        again.collect(400); again.forget();

        const QJsonArray listed = reflexAsk(again, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {}).value("reflexes").toArray();
        // Changed without the key, they no longer carry their seal: not there at all, so neither runs.
        QVERIFY2(reflexIn(listed, off).isEmpty(), "a reflex switched on from outside is still listed");
        QVERIFY2(reflexIn(listed, on).isEmpty(), "a reflex handed to another saver from outside is still listed");

        // What the server itself changed is kept: a switch, and a reflex nobody touched.
        QVERIFY2(reflexIn(listed, later).value("enabled").toBool(), "a reflex switched on by a manager was refused after a restart");
        QCOMPARE(reflexIn(listed, later).value("saver").toString(), ownerId);
        QVERIFY(reflexIn(listed, steady).value("enabled").toBool());
        QCOMPARE(reflexIn(listed, steady).value("saver").toString(), ownerId);
    }

    void aRestoreWithoutTheNoteKeepsATrueMarkerAndWritesTheNoteAgain() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);

        // A restore without the note beside the key, the database's own marker still there and nothing sealed
        // the first way under it: the marker is believed, nothing is sealed again, and the note is written once
        // more. (A marker over values sealed the first way is not believed; that needs such values, which only
        // the key can make, so tst_contentcipher and the migration's own cases cover the values.)
        QVERIFY(QFile::remove(fx.workingDirectory() + "/sealed-text-v2"));
        QVERIFY2(fx.restart(&why), qPrintable(why));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);
        QVERIFY(!fx.serverOutput().contains("written from outside the server"));
        QVERIFY(!fx.serverOutput().contains("Stored text sealed to its documents"));
        QCOMPARE(fx.mongoCount("meta", "{_id: 'sealed-text-v2'}"), qint64(1));
    }

    void aGuardScopedToAChannelAlsoHoldsItsThreads() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("thread-guard-room"), &category, &key);
        QVERIFY(!room.isEmpty());

        const QJsonObject mentions{
            {"name", "Thread mentions"}, {"persona", "Guard"},
            {"trigger", QJsonObject{ {"kind", "mentions"}, {"count", 3}, {"channels", QJsonArray{ room }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "delete"}, {"what", "message"} } }} };
        QVERIFY(!saveReflex(owner, mentions).value("id").toString().isEmpty());

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("threader"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();

        // A thread of the room: what is said there is the room's, for the guard too.
        m.send(MAGIC_THREAD_CREATE, { {"channelId", room}, {"name", "side talk"} });
        Frame made;
        QVERIFY(m.await(MAGIC_THREAD_CREATE_RESPONSE, &made));
        const QString thread = made.payload.value("thread").toObject().value("id").toString();
        QVERIFY2(!thread.isEmpty(), qPrintable(made.payload.value("error").toString()));
        m.collect(300); m.forget();

        m.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(
                                       QStringLiteral("<@1> <@2> <@3> <@%1> look").arg(mId).toStdString()))},
                                  {"channelId", thread} });
        Frame sent;
        QVERIFY(m.await(MAGIC_CHAT_MESSAGE, &sent));
        const QString pinged = sent.payload.value("message").toObject().value("id").toString();
        QVERIFY(!pinged.isEmpty());
        Frame gone1;
        QVERIFY2(m.await(MAGIC_MSG_DELETE_BROADCAST, &gone1), "four mentions in a thread stayed");
        QCOMPARE(gone1.payload.value("messageId").toString(), pinged);
    }

    void theIdentitySeedMovesIntoItsSealedFile() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        // The fixture's .env carries the seed in the clear, as an older server's did.
        ServerFixture fx;
        fx.setExtraEnv({ {"SERVER_IDENTITY_SEED_B64", QString::fromLatin1(QByteArray(32, '\x2a').toBase64())} });
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        QVERIFY2(fx.serverOutput().contains("moved from the .env into"), qPrintable(fx.serverOutput()));

        // Sealed beside the key file, and out of the .env once the server was up.
        const QFileInfo sealed(fx.workingDirectory() + "/server.identity");
        QVERIFY(sealed.exists());
        QCOMPARE(sealed.size(), qint64(80));
        QVERIFY(!(sealed.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther)));
        QFile env(fx.workingDirectory() + "/.env");
        QVERIFY(env.open(QIODevice::ReadOnly));
        QVERIFY(!env.readAll().contains("SERVER_IDENTITY_SEED_B64"));
        env.close();

        // The same identity from the sealed file on the next start.
        static const QRegularExpression fingerprint(QStringLiteral("identity fingerprint: (\\S+)"));
        QVERIFY2(fx.restart(&why), qPrintable(why));
        QVERIFY(!fx.serverOutput().contains("made and sealed in"));
        QStringList seen;
        for (auto it = fingerprint.globalMatch(fx.serverOutput()); it.hasNext();) seen << it.next().captured(1);
        QVERIFY(!seen.isEmpty());
        seen.removeDuplicates();
        QCOMPARE(seen.size(), 1);
    }

    void protectionCountsAndModerationEnds() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("guard-room"), &category, &key);
        QVERIFY(!room.isEmpty());

        // Three messages in ten seconds: they go, slow mode comes, and the channel is told why.
        const QJsonObject flood{
            {"name", "Flood"}, {"persona", "Guard"},
            {"trigger", QJsonObject{ {"kind", "flood"}, {"count", 3}, {"seconds", 10}, {"scope", "channel"}, {"channels", QJsonArray{ room }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "delete"}, {"what", "recent"}, {"target", "member"}, {"count", 10} },
                QJsonObject{ {"kind", "slow_mode"}, {"seconds", 5}, {"channels", QJsonArray{ room }}, {"minutes", 1} },
                QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "none"}, {"text", "{user.name}, slow down: {trigger.count}"} } }} };
        QVERIFY(!saveReflex(owner, flood).value("id").toString().isEmpty());

        // More than three mentions in one message: it goes.
        const QJsonObject mentions{
            {"name", "Mentions"}, {"persona", "Guard"},
            {"trigger", QJsonObject{ {"kind", "mentions"}, {"count", 3}, {"channels", QJsonArray{ room }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "delete"}, {"what", "message"} } }} };
        QVERIFY(!saveReflex(owner, mentions).value("id").toString().isEmpty());

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("flooder"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();
        const auto say = [&](const QString& words) {
            m.forget();
            m.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString()))}, {"channelId", room} });
            Frame sent;
            return m.await(MAGIC_CHAT_MESSAGE, &sent) ? sent.payload.value("message").toObject().value("id").toString() : QString();
        };

        const QString pinged = say(QStringLiteral("<@1> <@2> <@3> <@%1> look").arg(mId));
        QVERIFY(!pinged.isEmpty());
        Frame gone1;
        QVERIFY2(m.await(MAGIC_MSG_DELETE_BROADCAST, &gone1), "four mentions stayed");
        QCOMPARE(gone1.payload.value("messageId").toString(), pinged);

        owner.forget();
        QVERIFY(!say(QStringLiteral("one")).isEmpty());
        QVERIFY(!say(QStringLiteral("two")).isEmpty());
        m.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt("three"))}, {"channelId", room} });
        int deleted = 0;
        bool slowed = false;
        QString told;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 6000 && (told.isEmpty() || !slowed || deleted < 3)) {
            for (const Frame& fr : owner.collect(200)) {
                deleted += fr.magic == MAGIC_MSG_DELETE_BROADCAST ? 1 : 0;
                if (fr.magic == MAGIC_CHANNEL_STRUCTURE) slowed |= channelIn(fr, room).value("slowSeconds").toInt() == 5;
                const QJsonObject msg = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && msg.contains("reflex"))
                    told = QString::fromStdString(NCCrypt(key).msgDecrypt(msg.value("content").toString().toStdString()));
            }
        }
        QCOMPARE(told, QStringLiteral("%1, slow down: 3").arg(mName));
        QVERIFY2(deleted >= 3, qPrintable(QStringLiteral("%1 deleted").arg(deleted)));
        QVERIFY(slowed);

        // The owner, a moderator, is never counted.
        dropReflexes(owner);
        QVERIFY(saveReflex(owner, flood).value("id").toString().size() > 0);
        owner.forget();
        for (const char* words : { "a", "b", "c" })
            owner.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(words))}, {"channelId", room} });
        QVERIFY2(reflexWordsIn(owner, room, key, 2000).isEmpty(), "a moderator set the flood guard off");

        // Slow mode back off by hand, for whoever comes next.
        channelBatch(owner, { QJsonObject{ {"type", "set_slowmode"}, {"id", room}, {"seconds", 0} } }, &f);
    }

    void aJoinWaveLocksAndAButtonUnlocks() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("raid-room"), &category, &key);
        QVERIFY(!room.isEmpty());

        // Three joins within a minute: the room is locked, and a post asks whether to end it.
        const QJsonObject raid{
            {"name", "Raid"}, {"persona", "Alarm"},
            {"trigger", QJsonObject{ {"kind", "join_wave"}, {"count", 3}, {"seconds", 60}, {"cooldown", QJsonObject{ {"per", "all"}, {"seconds", 600} }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "lock"}, {"locked", true}, {"channels", QJsonArray{ room }}, {"minutes", 5} },
                QJsonObject{ {"kind", "post"}, {"channel", room}, {"pings", "none"}, {"text", "{trigger.count} joined: {trigger.joined}"},
                             {"buttons", QJsonArray{ QJsonObject{ {"label", "End it"}, {"roles", QJsonArray{ makeRole(owner, QStringLiteral("Wardens"), 0) }},
                                 {"steps", QJsonArray{ QJsonObject{ {"kind", "lock"}, {"locked", false}, {"channels", QJsonArray{ room }} } }} } }} } }} };
        QVERIFY(!saveReflex(owner, raid).value("id").toString().isEmpty());

        // Links from accounts under a day old are answered privately.
        const QJsonObject links{
            {"name", "Links"}, {"persona", "Guard"},
            {"trigger", QJsonObject{ {"kind", "new_links"}, {"seconds", 86400}, {"channels", QJsonArray{ room }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"text", "Not yet, {user.name}."} } }} };
        QVERIFY(!saveReflex(owner, links).value("id").toString().isEmpty());

        owner.forget();
        QStringList names;
        for (int i = 0; i < 3; ++i) {
            QString n, p, id;
            QVERIFY(registerThrowaway(QStringLiteral("wave%1").arg(i), &n, &p, &id));
            names << n;
        }
        bool locked = false;
        QString said, postId;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 6000 && (!locked || said.isEmpty())) {
            for (const Frame& fr : owner.collect(200)) {
                if (fr.magic == MAGIC_CHANNEL_STRUCTURE) locked |= channelIn(fr, room).contains("lock");
                const QJsonObject msg = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && msg.contains("reflex") && msg.value("channelId").toString() == room) {
                    postId = msg.value("id").toString();
                    said = QJsonDocument::fromJson(QByteArray::fromStdString(
                        NCCrypt(key).msgDecrypt(msg.value("content").toString().toStdString()))).object().value("text").toString();
                }
            }
        }
        QVERIFY(locked);
        QVERIFY2(said.startsWith(QStringLiteral("3 joined: ")) && said.contains(names.last()), qPrintable(said));

        // The owner ends it: unlocked for everyone.
        owner.forget();
        quint8 status = 1;
        reflexAsk(owner, MAGIC_REFLEX_BUTTON, MAGIC_REFLEX_BUTTON_RESPONSE, { {"messageId", postId}, {"button", 0} }, &status);
        QCOMPARE(status, quint8(0));
        bool unlocked = false;
        clock.restart();
        while (clock.elapsed() < 5000 && !unlocked)
            for (const Frame& fr : owner.collect(200))
                if (fr.magic == MAGIC_CHANNEL_STRUCTURE && !channelIn(fr, room).isEmpty()) unlocked = !channelIn(fr, room).contains("lock");
        QVERIFY(unlocked);

        // A new account's link.
        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("linker"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();
        m.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt("see https://example.org/free"))}, {"channelId", room} });
        Frame answer;
        QVERIFY2(m.await(MAGIC_REFLEX_EPHEMERAL, &answer), "a new account's link went unanswered");
        QCOMPARE(answer.payload.value("text").toString(), QStringLiteral("Not yet, %1.").arg(mName));
    }

    void channelKindsAndTheCalendar() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("plan-room"), &category, &key);
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "create_channel"}, {"name", "plans"}, {"client_id", "temp-cal"},
                                                   {"category_id", category}, {"channel_type", "calendar"} } }, &f));
        const QString calendar = f.payload.value("mappings").toObject().value("temp-cal").toString();
        QVERIFY(!room.isEmpty() && !calendar.isEmpty());
        owner.collect(500); owner.forget();

        // Before an event starts, an hour ahead: it is posted with its title.
        const QJsonObject soon{
            {"name", "Countdown"}, {"persona", "Calendar"},
            {"trigger", QJsonObject{ {"kind", "event_soon"}, {"channels", QJsonArray{ calendar }}, {"minutes", 60} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"pings", "none"}, {"text", "Soon: {event.title}"} } }} };
        QVERIFY(!saveReflex(owner, soon).value("id").toString().isEmpty());

        // /plan makes a poll, a thread and an event: the event, starting within the hour, sets the countdown off.
        const QJsonObject plan{
            {"name", "Plan"}, {"persona", "Planner"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "plan"}, {"description", "Plan"}, {"roles", QJsonArray{ "1" }},
                                     {"options", QJsonArray{ QJsonObject{ {"name", "what"}, {"type", "text"}, {"required", true} } }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "create_poll"}, {"channel", room}, {"title", "Coming to {option.what}?"},
                             {"choices", QJsonArray{ "Yes", "No" }}, {"multiple", false}, {"closesIn", 3600} },
                QJsonObject{ {"kind", "create_thread"}, {"channel", room}, {"title", "{option.what}"}, {"text", "Talk about it here."} },
                QJsonObject{ {"kind", "create_event"}, {"channel", calendar}, {"title", "{option.what}"}, {"minutes", 0}, {"duration", 60} } }} };
        QVERIFY(!saveReflex(owner, plan).value("id").toString().isEmpty());

        quint8 status = 1;
        useCommand(owner, room, QStringLiteral("plan"), QJsonObject{ {"what", "Movie night"} }, &status);
        QCOMPARE(status, quint8(0));
        bool poll = false, thread = false, event = false;
        QString countdown;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 8000 && (!poll || !thread || !event || countdown.isEmpty())) {
            for (const Frame& fr : owner.collect(200)) {
                const QJsonObject msg = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && msg.value("kind").toString() == QLatin1String("poll")) {
                    const QJsonObject words = QJsonDocument::fromJson(QByteArray::fromStdString(
                        NCCrypt(key).msgDecrypt(msg.value("content").toString().toStdString()))).object();
                    poll = words.value("question").toString() == QLatin1String("Coming to Movie night?") && msg.contains("reflex");
                }
                if (fr.magic == MAGIC_CHAT_MESSAGE && msg.value("channelId").toString() == room && msg.contains("reflex")
                    && msg.value("kind").toString().isEmpty())
                    countdown = QString::fromStdString(NCCrypt(key).msgDecrypt(msg.value("content").toString().toStdString()));
                if (fr.magic == MAGIC_THREAD_UPDATE && fr.payload.value("op").toString() == QLatin1String("created")) thread = true;
                if (fr.magic == MAGIC_EVENT_UPDATE && fr.payload.value("change").toString() == QLatin1String("event")) event = true;
            }
        }
        QVERIFY(poll);
        QVERIFY(thread);
        QVERIFY(event);
        QCOMPARE(countdown, QStringLiteral("Soon: Movie night"));
    }

    void reflexEventPicker() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("pick-room"), &category, &key);
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "create_channel"}, {"name", "picks"}, {"client_id", "temp-cal"},
                                                   {"category_id", category}, {"channel_type", "calendar"} } }, &f));
        const QString calendar = f.payload.value("mappings").toObject().value("temp-cal").toString();
        QVERIFY(!room.isEmpty() && !calendar.isEmpty());
        owner.collect(500); owner.forget();

        // Two events, one repeating, both a day or more away so that no reminder is due.
        const qint64 day = 24ll * 3600 * 1000;
        const qint64 start = QDateTime::currentMSecsSinceEpoch() + 3 * day;
        QStringList eventIds;
        for (const char* repeat : { "weekly", "none" }) {
            owner.send(MAGIC_EVENT_CREATE, QJsonObject{ {"channelId", calendar}, {"title", "sealed-title"}, {"content", "sealed-words"},
                                                        {"start", start}, {"end", start + 3600 * 1000}, {"allDay", false},
                                                        {"repeat", repeat}, {"zone", "Europe/Berlin"}, {"colour", 1} });
            QVERIFY(owner.await(MAGIC_EVENT_CREATE_RESPONSE, &f));
            QCOMPARE(f.status, quint8(0));
            eventIds << f.payload.value("eventId").toString();
        }
        owner.collect(300); owner.forget();

        // Listed: both, nothing else, no more to come.
        quint8 status = 1;
        QJsonObject answer = reflexAsk(owner, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE, { {"channelId", calendar} }, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(answer.value("events").toArray().size(), 2);
        QVERIFY(!answer.value("more").toBool());
        QVERIFY(!answer.value("events").toArray().at(0).toObject().contains("spec"));

        // By id: the one asked after, and the ones that are not here as missing.
        answer = reflexAsk(owner, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE,
                           { {"channelId", calendar}, {"ids", QJsonArray{ eventIds.at(1), "4242424242" }} }, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(answer.value("events").toArray().size(), 1);
        QCOMPARE(answer.value("events").toArray().at(0).toObject().value("id").toString(), eventIds.at(1));
        QCOMPARE(answer.value("missing").toArray().size(), 1);

        // Refused: a channel that is no calendar, ids that are not ids, too many of them.
        answer = reflexAsk(owner, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE, { {"channelId", room} }, &status);
        QCOMPARE(status, quint8(1));
        QCOMPARE(answer.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        answer = reflexAsk(owner, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE,
                           { {"channelId", calendar}, {"ids", QJsonArray{ "abc" }} }, &status);
        QCOMPARE(answer.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QJsonArray many;
        for (int i = 1; i <= 26; ++i) many.append(QString::number(i));
        answer = reflexAsk(owner, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE, { {"channelId", calendar}, {"ids", many} }, &status);
        QCOMPARE(answer.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        answer = reflexAsk(owner, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE, { {"channelId", calendar}, {"ids", "7"} }, &status);
        QCOMPARE(answer.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // A reflex may name events; it keeps them, and is refused on bad ones.
        auto countdown = [&](const QJsonValue& events) {
            QJsonObject trigger{ {"kind", "event_soon"}, {"channels", QJsonArray{ calendar }}, {"minutes", 60} };
            if (!events.isUndefined()) trigger["events"] = events;
            return QJsonObject{ {"name", "Picked countdown"}, {"persona", "Calendar"}, {"trigger", trigger},
                                {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"pings", "none"},
                                                                    {"text", "Soon: {event.title}"} } }} };
        };
        const QJsonObject saved = saveReflex(owner, countdown(QJsonArray{ eventIds.at(0) }));
        QVERIFY2(!saved.value("id").toString().isEmpty(), qPrintable(QString::fromUtf8(QJsonDocument(saved).toJson())));
        answer = reflexAsk(owner, MAGIC_REFLEX_GET, MAGIC_REFLEX_GET_RESPONSE, { {"id", saved.value("id").toString()} });
        QCOMPARE(answer.value("definition").toObject().value("trigger").toObject().value("events").toArray(), QJsonArray{ eventIds.at(0) });

        for (const QJsonValue& bad : { QJsonValue(QJsonArray{ "abc" }), QJsonValue(QJsonArray{ "0" }), QJsonValue(many), QJsonValue("5") }) {
            answer = saveReflex(owner, countdown(bad), true, saved.value("id").toString());
            QCOMPARE(answer.value("error").toString(), QStringLiteral("INVALID_EVENT"));
        }

        // A member who may not manage reflexes is told no.
        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("picker"), &name, &pass, &id));
        ProtocolClient plain;
        QVERIFY(loginAs(plain, name, pass));
        plain.collect(300); plain.forget();
        answer = reflexAsk(plain, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE, { {"channelId", calendar} }, &status);
        QCOMPARE(status, quint8(1));
        QCOMPARE(answer.value("error").toString(), QStringLiteral("FORBIDDEN"));
    }
};

QTEST_MAIN(TestProtocolDms)
#include "tst_protocol_dms.moc"
