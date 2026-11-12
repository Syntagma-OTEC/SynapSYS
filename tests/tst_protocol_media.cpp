/**
 * @file tst_protocol_media.cpp
 * @brief Attachments, GIF search, input policy, backup codes, recovery and presence.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares.
 */

#include "support/ProtocolCase.h"

/**
 * @class TestProtocolMedia
 * @brief Attachments, GIF search, input policy, backup codes, recovery and presence.
 */
class TestProtocolMedia : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolMedia() : ProtocolCase(Setup::Message) {}

private slots:
    // -----------------------------------------------------------------------
    // Attachments: MAGIC_ATTACH_BEGIN / _CHUNK / _FETCH / _RELEASE, and
    // MAGIC_CHAT_SEND naming them
    // -----------------------------------------------------------------------

    void aChannelFileIsTheUploadersUntilAMessageNamesIt() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        // Three chunks, the last one short.
        const QByteArray blob = randomBlob(2 * 256 * 1024 + 1000);
        QString error;
        const QString id = uploadBlob(a, blob, QString(), &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));
        QCOMPARE(id.size(), 32);

        QCOMPARE(fetchBlob(a, id, &error), blob);
        QVERIFY(fetchBlob(b, id, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));

        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("<img:...>look")}, {"channelId", channelId_},
                                  {"attachments", QJsonArray{ id }} });
        Frame relayed;
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &relayed));
        const QString messageId = relayed.payload.value("message").toObject().value("id").toString();
        QCOMPARE(fetchBlob(b, id, &error), blob);

        // Named once; a second message cannot claim it too, and nobody else ever could.
        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("again")}, {"channelId", channelId_},
                                  {"attachments", QJsonArray{ id }} });
        Frame refused;
        QVERIFY(a.await(MAGIC_ERROR, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("ATTACHMENT_INVALID"));

        // Deleting the message takes the file with it.
        a.send(MAGIC_MSG_DELETE, { {"messageId", messageId}, {"channelId", channelId_} });
        QVERIFY(b.await(MAGIC_MSG_DELETE_BROADCAST, &ignored));
        QVERIFY(fetchBlob(b, id, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));
    }

    void aMessageCannotNameSomebodyElsesUpload() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        QString error;
        const QString id = uploadBlob(a, randomBlob(1000), QString(), &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));

        for (const QJsonArray& named : { QJsonArray{ id }, QJsonArray{ QStringLiteral("not an id") },
                                         QJsonArray{ QString(32, QLatin1Char('0')) } }) {
            b.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("mine now")}, {"channelId", channelId_},
                                      {"attachments", named} });
            Frame f;
            QVERIFY(b.await(MAGIC_ERROR, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ATTACHMENT_INVALID"));
        }

        // Its uploader can still take it back before sending.
        a.send(MAGIC_ATTACH_RELEASE, { {"attachmentId", id} });
        a.collect(200);
        QVERIFY(fetchBlob(a, id, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));
    }

    void uploadsThatBreakTheRulesAreRefused() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();

        // 25 MB unless the .env says otherwise, with room for what encryption adds.
        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "big"}, {"size", 26 * 1024 * 1024}, {"scope", "channel"} });
        Frame f;
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ATTACHMENT_TOO_LARGE"));
        QCOMPARE(f.payload.value("ref").toString(), QStringLiteral("big"));

        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "full"}, {"size", 25 * 1024 * 1024 + 20000}, {"scope", "channel"} });
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        a.send(MAGIC_ATTACH_RELEASE, { {"attachmentId", f.payload.value("attachmentId").toString()} });

        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "odd"}, {"size", 10}, {"scope", "everywhere"} });
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // A chunk of the wrong size ends the upload.
        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "r"}, {"size", 5000}, {"scope", "channel"} });
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        const QString id = f.payload.value("attachmentId").toString();
        a.send(MAGIC_ATTACH_CHUNK, { {"attachmentId", id}, {"index", 0},
                                      {"data", QString::fromLatin1(randomBlob(4000).toBase64())} });
        QVERIFY(a.await(MAGIC_ATTACH_CHUNK_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BAD_CHUNK"));

        a.send(MAGIC_ATTACH_CHUNK, { {"attachmentId", id}, {"index", 0},
                                      {"data", QString::fromLatin1(randomBlob(5000).toBase64())} });
        QVERIFY(a.await(MAGIC_ATTACH_CHUNK_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_FOUND"));

        // A DM file needs an accepted session with its recipient.
        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "dm"}, {"size", 10}, {"scope", "dm"}, {"toUserId", "123456789"} });
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NO_DM_SESSION"));

        a.send(MAGIC_ATTACH_FETCH, { {"attachmentId", "../../etc/passwd"}, {"index", 0} });
        QVERIFY(a.await(MAGIC_ATTACH_FETCH_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_FOUND"));
    }

    void aSealedFileGoesThroughTheServerAndOpensOnTheOtherSide() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        // Sealed the way the client seals a file: segments that do not line
        // up with the server's chunks, which it must not care about.
        const QByteArray file = randomBlob(3 * 256 * 1024 + 12345);
        const QByteArray key = synapsys::crypto::FileCrypto::newKey();

        QBuffer in;
        in.setData(file);
        in.open(QIODevice::ReadOnly);
        QBuffer sealed;
        sealed.open(QIODevice::WriteOnly);

        QVERIFY(synapsys::crypto::FileCrypto::seal(in, file.size(), sealed, key));

        QString error;
        const QString id = uploadBlob(a, sealed.data(), QString(), &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));

        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("a file")}, {"channelId", channelId_},
                                  {"attachments", QJsonArray{ id }} });
        Frame relayed;
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &relayed));

        const QByteArray fetched = fetchBlob(b, id, &error);
        QCOMPARE(fetched, sealed.data());

        QBuffer back;
        back.setData(fetched);
        back.open(QIODevice::ReadOnly);
        QBuffer opened;
        opened.open(QIODevice::WriteOnly);

        QVERIFY(synapsys::crypto::FileCrypto::open(back, opened, key));
        QCOMPARE(opened.data(), file);
    }

    void loginSaysHowLargeAFileMayBe() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        QCOMPARE(f.payload.value("attachmentMaxBytes").toInteger(), qint64(25) * 1024 * 1024);
    }

    void anUploadIsStoredAsItArrivesAndFetchableOnlyWhole() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        a.collect(400); a.forget();

        const QByteArray blob = randomBlob(2 * 256 * 1024 + 77);
        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "s"}, {"size", blob.size()}, {"scope", "channel"} });
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        const QString id = f.payload.value("attachmentId").toString();
        const int chunk = f.payload.value("chunkSize").toInt();

        auto send = [&](int i) {
            a.send(MAGIC_ATTACH_CHUNK, { {"attachmentId", id}, {"index", i},
                                          {"data", QString::fromLatin1(blob.mid(qsizetype(i) * chunk, chunk).toBase64())} });
            return a.await(MAGIC_ATTACH_CHUNK_RESPONSE, &f) && f.status == 0;
        };

        // The first chunk is in the database already, and still nothing can be fetched.
        QVERIFY(send(0));
        const QString chunksOf = QStringLiteral("{attachmentId: '%1'}").arg(id);
        QCOMPARE(server_.mongoCount("attachment_chunks", chunksOf), 1);
        QCOMPARE(server_.mongoCount("attachments", QStringLiteral("{_id: '%1'}").arg(id)), 0);
        QString error;
        QVERIFY(fetchBlob(a, id, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));

        QVERIFY(send(1));
        QVERIFY(send(2));
        QVERIFY(f.payload.value("stored").toBool());
        QCOMPARE(fetchBlob(a, id, &error), blob);

        a.send(MAGIC_ATTACH_RELEASE, { {"attachmentId", id} });
        a.collect(200);
        QCOMPARE(server_.mongoCount("attachment_chunks", chunksOf), 0);

        // An upload given up halfway leaves nothing behind.
        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "t"}, {"size", blob.size()}, {"scope", "channel"} });
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        const QString halfway = f.payload.value("attachmentId").toString();
        a.send(MAGIC_ATTACH_CHUNK, { {"attachmentId", halfway}, {"index", 0},
                                      {"data", QString::fromLatin1(blob.left(chunk).toBase64())} });
        QVERIFY(a.await(MAGIC_ATTACH_CHUNK_RESPONSE, &f));
        const QString halfwayChunks = QStringLiteral("{attachmentId: '%1'}").arg(halfway);
        QCOMPARE(server_.mongoCount("attachment_chunks", halfwayChunks), 1);

        a.send(MAGIC_ATTACH_RELEASE, { {"attachmentId", halfway} });
        a.collect(200);
        QCOMPARE(server_.mongoCount("attachment_chunks", halfwayChunks), 0);

        // And so does one whose connection goes.
        {
            ProtocolClient gone;
            QVERIFY(login(gone, userA_, passA_, &f));
            gone.collect(300); gone.forget();

            gone.send(MAGIC_ATTACH_BEGIN, { {"ref", "u"}, {"size", blob.size()}, {"scope", "channel"} });
            QVERIFY(gone.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
            const QString dropped = f.payload.value("attachmentId").toString();

            gone.send(MAGIC_ATTACH_CHUNK, { {"attachmentId", dropped}, {"index", 0},
                                             {"data", QString::fromLatin1(blob.left(chunk).toBase64())} });
            QVERIFY(gone.await(MAGIC_ATTACH_CHUNK_RESPONSE, &f));

            gone.close();
            const QString droppedChunks = QStringLiteral("{attachmentId: '%1'}").arg(dropped);
            QTRY_COMPARE_WITH_TIMEOUT(server_.mongoCount("attachment_chunks", droppedChunks), 0, 5000);
        }
    }

    void aDmFileIsOnlyForItsRecipientAndGoesOnceCollected() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();
        QVERIFY(establishDmSession(a, b, idA_, idB_));

        const QByteArray blob = randomBlob(300 * 1024);
        QString error;
        const QString id = uploadBlob(a, blob, idB_, &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));

        // Not even its sender can fetch it: it holds its own copy.
        QVERIFY(fetchBlob(a, id, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));
        QCOMPARE(fetchBlob(b, id, &error), blob);

        // A DM file is never named by a channel message.
        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("leak")}, {"channelId", channelId_},
                                  {"attachments", QJsonArray{ id }} });
        Frame refused;
        QVERIFY(a.await(MAGIC_ERROR, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("ATTACHMENT_INVALID"));

        b.send(MAGIC_ATTACH_RELEASE, { {"attachmentId", id} });
        b.collect(200);
        QVERIFY(fetchBlob(b, id, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));
    }

    // -----------------------------------------------------------------------
    // GIF search: MAGIC_GIF_SEARCH / MAGIC_GIF_MEDIA, against FakeKlipy
    // -----------------------------------------------------------------------

    void gifSearchGoesThroughTheServer() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();

        a.send(MAGIC_GIF_SEARCH, { {"ref", "s1"}, {"q", "cat"}, {"page", 1} });
        Frame f;
        QVERIFY(a.await(MAGIC_GIF_SEARCH_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("ref").toString(), QStringLiteral("s1"));
        QVERIFY(f.payload.value("hasNext").toBool());

        // The sponsored item and the one hosted elsewhere are gone.
        const QJsonArray results = f.payload.value("results").toArray();
        QCOMPARE(results.size(), 2);
        QCOMPARE(results[0].toObject().value("id").toString(), QStringLiteral("cat-one"));
        QCOMPARE(results[0].toObject().value("width").toInt(), 320);
        QCOMPARE(results[0].toObject().value("previewWidth").toInt(), 160);

        const QStringList asked = klipy_.requests();
        QVERIFY(std::any_of(asked.begin(), asked.end(), [](const QString& r) {
            return r.contains("/gifs/search") && r.contains("q=cat") && r.contains("content_filter=medium")
                && !r.contains("customer_id");
        }));

        // A second time is served from the server's cache.
        a.send(MAGIC_GIF_SEARCH, { {"ref", "s2"}, {"q", "cat"}, {"page", 1} });
        QVERIFY(a.await(MAGIC_GIF_SEARCH_RESPONSE, &f));
        QCOMPARE(f.payload.value("results").toArray().size(), 2);
        QCOMPARE(klipy_.requests().size(), asked.size());

        a.send(MAGIC_GIF_SEARCH, { {"ref", "t"}, {"q", ""}, {"page", 1} });
        QVERIFY(a.await(MAGIC_GIF_SEARCH_RESPONSE, &f));
        QCOMPARE(f.payload.value("results").toArray()[0].toObject().value("id").toString(), QStringLiteral("trending-one"));
    }

    void gifFilesComeOnlyFromWhatTheProviderListed() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();
        a.send(MAGIC_GIF_SEARCH, { {"ref", "s"}, {"q", "dog"}, {"page", 1} });
        QVERIFY(a.await(MAGIC_GIF_SEARCH_RESPONSE, &ignored));

        a.send(MAGIC_GIF_MEDIA, { {"ids", QJsonArray{ "dog-one", "dog-two", "elsewhere", "https://example.com/x.gif" }}, {"full", false} });
        QHash<QString, Frame> byId;
        for (int i = 0; i < 4; ++i) {
            Frame f;
            QVERIFY(a.await(MAGIC_GIF_MEDIA_RESPONSE, &f));
            byId.insert(f.payload.value("id").toString(), f);
        }

        QCOMPARE(QByteArray::fromBase64(byId["dog-one"].payload.value("data").toString().toLatin1()), FakeKlipy::gif("dog-one-sm.gif"));
        QCOMPARE(QByteArray::fromBase64(byId["dog-two"].payload.value("data").toString().toLatin1()), FakeKlipy::gif("dog-two-sm.gif"));
        QCOMPARE(byId["elsewhere"].payload.value("error").toString(), QStringLiteral("NOT_FOUND"));
        QCOMPARE(byId["https://example.com/x.gif"].payload.value("error").toString(), QStringLiteral("NOT_FOUND"));

        a.send(MAGIC_GIF_MEDIA, { {"ids", QJsonArray{ "dog-one" }}, {"full", true} });
        Frame full;
        QVERIFY(a.await(MAGIC_GIF_MEDIA_RESPONSE, &full));
        QCOMPARE(full.status, quint8(0));
        QCOMPARE(QByteArray::fromBase64(full.payload.value("data").toString().toLatin1()), FakeKlipy::gif("dog-one-md.gif"));

        for (const QString& r : klipy_.requests()) QVERIFY2(!r.contains("elsewhere"), qPrintable(r));
    }

    void aReplayedFrameEndsTheConnection() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userB_, passB_, &ignored));
        client.collect(400); client.forget();

        client.send(MAGIC_TYPING_START, { {"channelId", channelId_.isEmpty() ? QStringLiteral("1") : channelId_} });
        client.collect(200); client.forget();

        // Byte for byte the frame the server just accepted. Its sequence
        // number has been used, so the server must refuse it and hang up.
        client.sendRaw(client.lastSent());
        QVERIFY2(client.awaitDisconnect(), "a replayed frame was tolerated");
    }

    void aTamperedHeaderEndsTheConnection() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userB_, passB_, &ignored));
        client.collect(400); client.forget();

        // A frame the server has not seen yet, with one header byte changed.
        // The sealed body is intact; the header is what the tag has to cover.
        QByteArray frame = client.layerSealForTest(MAGIC_TYPING_STOP,
            QJsonDocument(QJsonObject{ {"channelId", QStringLiteral("1")} }).toJson(QJsonDocument::Compact));
        frame[0] = static_cast<char>(frame[0] ^ 0x10);   // MAGIC_TYPING_STOP -> a different magic
        client.sendRaw(frame);
        QVERIFY2(client.awaitDisconnect(), "a frame with a relabelled header was tolerated");
    }

    void anUnsealedFrameEndsTheConnection() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userB_, passB_, &ignored));
        client.collect(400); client.forget();

        synapsys::network::SecureRequest plain;
        plain.header.magic  = MAGIC_TYPING_START;
        plain.header.status = 0;
        plain.header.flags  = LAYER_NONE;
        plain.body = QByteArrayLiteral("{\"channelId\":\"1\"}");
        client.sendRaw(plain.serialize());
        QVERIFY2(client.awaitDisconnect(), "a frame that was never sealed was tolerated");
    }

    void anImpossibleBodySizeEndsTheConnection() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userB_, passB_, &ignored));
        client.collect(400); client.forget();

        // 0x80000000 is INT_MIN once cast to int, which used to walk the parser
        // backwards off the front of its buffer.
        QByteArray header(synapsys::network::SecureRequest::kHeaderSize, '\0');
        qToBigEndian<quint32>(0x80000000u, reinterpret_cast<uchar*>(header.data()));
        header.append(QByteArray(AEAD_NONCE_SIZE, 0));
        client.sendRaw(header);
        QVERIFY2(client.awaitDisconnect(), "a frame declaring a 2 GiB body was tolerated");
    }

    void junkBeforeTheHandshakeEndsTheConnection() {
        REQUIRE_SERVER();

        // Eight kilobytes of not-a-handshake. The pre-handshake buffer is a few
        // kilobytes, not the ten megabytes the frame buffer allows after login.
        QTcpSocket raw;
        raw.connectToHost(QHostAddress::LocalHost, server_.port());
        QVERIFY(raw.waitForConnected(5000));
        raw.write(QByteArray(8 * 1024, 'x'));
        raw.flush();

        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 5000 && raw.state() == QAbstractSocket::ConnectedState)
            raw.waitForReadyRead(100);
        QVERIFY2(raw.state() != QAbstractSocket::ConnectedState, "junk before the handshake was buffered rather than refused");
    }

    void theOwnerProvisionsRecoveryAfterThePasswordChange() {
        REQUIRE_SERVER();

        // The server made the account without a seed phrase or backup codes;
        // the client supplies both once it holds a password of its own.
        ProtocolClient owner;
        Frame login;
        QVERIFY(loginOwner(owner, &login));
        QCOMPARE(login.status, quint8(0));
        const QString accountId = login.payload.value("user").toObject().value("accountId").toString();
        QVERIFY2(!accountId.isEmpty(), "no account id in the owner's login response");
        owner.collect(300); owner.forget();

        QByteArray pub(crypto_sign_PUBLICKEYBYTES, '\0'), priv(crypto_sign_SECRETKEYBYTES, '\0');
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(priv.data()));
        QByteArray salt(crypto_pwhash_SALTBYTES, '\0');
        randombytes_buf(salt.data(), static_cast<size_t>(salt.size()));
        const QString keyHex  = QString::fromLatin1(pub.toHex());
        const QString saltHex = QString::fromLatin1(salt.toHex());

        // A session alone is not enough: the password has to come with it.
        owner.send(MAGIC_RECOVERY_PROVISION, { {"current", sha256Hex("not it")}, {"recoveryKey", keyHex}, {"recoverySalt", saltHex},
                                               {"verifiers", verifierSet()} });
        Frame refused;
        QVERIFY(owner.await(MAGIC_RECOVERY_PROVISION_RESPONSE, &refused));
        QVERIFY(refused.status != 0);
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("WRONG_PASSWORD"));

        // The phrase and the codes are one set: without the codes' verifiers, neither.
        owner.send(MAGIC_RECOVERY_PROVISION, { {"current", ownerPass_}, {"recoveryKey", keyHex}, {"recoverySalt", saltHex} });
        QVERIFY(owner.await(MAGIC_RECOVERY_PROVISION_RESPONSE, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        owner.send(MAGIC_RECOVERY_PROVISION, { {"current", ownerPass_}, {"recoveryKey", keyHex}, {"recoverySalt", saltHex},
                                               {"verifiers", verifierSet()} });
        Frame issued;
        QVERIFY(owner.await(MAGIC_RECOVERY_PROVISION_RESPONSE, &issued));
        QCOMPARE(issued.status, quint8(0));
        QVERIFY2(!issued.payload.contains("backupCodes"), "the server answered with backup codes it should never have had");

        // The key answers a recovery challenge, and the password it sets logs in.
        ProtocolClient recover;
        QString error;
        QVERIFY2(recover.open(server_.port(), &error), qPrintable(error));

        recover.send(MAGIC_RECOVERY_REQUEST, { {"accountId", accountId} });
        Frame challenge;
        QVERIFY(recover.await(MAGIC_RECOVERY_CHALLENGE, &challenge));
        QCOMPARE(challenge.payload.value("salt").toString(), saltHex);

        auto sign = [&priv](const QByteArray& message) {
            QByteArray signature(crypto_sign_BYTES, '\0');
            crypto_sign_detached(reinterpret_cast<unsigned char*>(signature.data()), nullptr,
                                 reinterpret_cast<const unsigned char*>(message.constData()),
                                 static_cast<unsigned long long>(message.size()),
                                 reinterpret_cast<const unsigned char*>(priv.constData()));
            return QString::fromLatin1(signature.toHex());
        };

        auto freshChallenge = [&recover, &accountId]() {
            recover.send(MAGIC_RECOVERY_REQUEST, { {"accountId", accountId} });
            Frame f;
            if (!recover.await(MAGIC_RECOVERY_CHALLENGE, &f)) return QByteArray();
            return QByteArray::fromHex(f.payload.value("challenge").toString().toLatin1());
        };

        const QString newSalt = synapsys::auth::newLoginSalt();
        const QString newCredential = sha256Hex("owner-recovered");
        Frame recovered;

        // The bare challenge, as it was signed before, is refused: what the
        // key signs names this server, the account and what is being set,
        // so a signature over anything else is good for nothing here.
        const QByteArray bare = QByteArray::fromHex(challenge.payload.value("challenge").toString().toLatin1());
        recover.send(MAGIC_RECOVERY_VERIFY, { {"accountId", accountId}, {"signature", sign(bare)},
                                              {"newPassword", newCredential}, {"newSalt", newSalt} });
        QVERIFY(recover.await(MAGIC_RECOVERY_RESPONSE, &recovered));
        QCOMPARE(recovered.payload.value("error").toString(), QStringLiteral("INVALID_SIGNATURE"));

        // Signed for one credential, sent with another.
        QByteArray c = freshChallenge();
        QCOMPARE(c.size(), 32);

        recover.send(MAGIC_RECOVERY_VERIFY, {
            {"accountId", accountId},
            {"signature", sign(synapsys::auth::recoveryMessage(recover.serverIdentityKey(), accountId, c, newSalt, newCredential))},
            {"newPassword", sha256Hex("somebody else's")}, {"newSalt", newSalt} });
        QVERIFY(recover.await(MAGIC_RECOVERY_RESPONSE, &recovered));
        QCOMPARE(recovered.payload.value("error").toString(), QStringLiteral("INVALID_SIGNATURE"));

        c = freshChallenge();
        recover.send(MAGIC_RECOVERY_VERIFY, {
            {"accountId", accountId},
            {"signature", sign(synapsys::auth::recoveryMessage(recover.serverIdentityKey(), accountId, c, newSalt, newCredential))},
            {"newPassword", newCredential}, {"newSalt", newSalt} });
        QVERIFY(recover.await(MAGIC_RECOVERY_RESPONSE, &recovered));
        QCOMPARE(recovered.status, quint8(0));

        // The salt the client chose is the account's now.
        ProtocolClient again;
        QString err;
        QVERIFY2(again.open(server_.port(), &err), qPrintable(err));
        QCOMPARE(loginSaltOf(again, QStringLiteral("admin")), newSalt);

        ProtocolClient relog;
        Frame relogin;
        QVERIFY(this->login(relog, QStringLiteral("admin"), newCredential, &relogin));
        QCOMPARE(relogin.status, quint8(0));

        ownerPass_ = newCredential;
    }

    void dmMessageWithoutAnAcceptedSessionIsRefused() {
        REQUIRE_SERVER();
        if (idA_.isEmpty()) QSKIP("registration case did not run");

        ProtocolClient b;
        Frame ignored;
        QVERIFY(login(b, userB_, passB_, &ignored));
        QString why;
        QVERIFY2(bindDevice(b, idB_, 0, &why), qPrintable(why));
        b.collect(400); b.forget();

        // Earlier cases left an accepted session behind; end it first.
        b.send(MAGIC_DM_SESSION_END, { {"toUserId", idA_} });
        b.collect(400); b.forget();

        // Nobody asked, nobody accepted: the server must not carry this.
        b.send(MAGIC_DM_MESSAGE_SEND, dmMessage(idB_, b.deviceId, idA_));

        Frame f;
        QVERIFY2(b.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &f), "no answer to a DM outside any session");
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NO_DM_SESSION"));
    }

    void recoveryChallengeCarriesASalt() {
        REQUIRE_SERVER();
        if (accountA_.isEmpty()) QSKIP("registration case did not run");

        static const QRegularExpression hex32(QStringLiteral("\\A[0-9a-f]{32}\\z"));

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_RECOVERY_REQUEST, { {"accountId", accountA_} });
        Frame real;
        QVERIFY(client.await(MAGIC_RECOVERY_CHALLENGE, &real));
        QVERIFY2(hex32.match(real.payload.value("salt").toString()).hasMatch(), "no salt with the challenge");

        // An account that does not exist gets a challenge and a salt too, and
        // the same salt each time, so the endpoint does not say which ids are real.
        const QString nobody = QStringLiteral("00000000000000000000000000000BAD");
        client.send(MAGIC_RECOVERY_REQUEST, { {"accountId", nobody} });
        Frame fake1;
        QVERIFY(client.await(MAGIC_RECOVERY_CHALLENGE, &fake1));

        client.send(MAGIC_RECOVERY_REQUEST, { {"accountId", nobody} });
        Frame fake2;
        QVERIFY(client.await(MAGIC_RECOVERY_CHALLENGE, &fake2));

        QVERIFY(hex32.match(fake1.payload.value("salt").toString()).hasMatch());
        QCOMPARE(fake1.payload.value("salt").toString(), fake2.payload.value("salt").toString());
        QVERIFY(fake1.payload.value("salt").toString() != real.payload.value("salt").toString());
    }

    // --- Input policy ---

    void aMessageTheClientsCannotDecodeIsRefused() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();

        // One code point cannot be a channel ciphertext, and every client that
        // received it used to terminate on it.
        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("a")}, {"channelId", channelId_} });

        Frame f;
        QVERIFY2(a.await(MAGIC_ERROR, &f), "a one-character message was accepted");
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CONTENT_INVALID"));
    }

    void registrationRefusesUsernamesOutsideThePolicy() {
        REQUIRE_SERVER();

        const QStringList bad = {
            QStringLiteral("ab"),                                   // too short
            QStringLiteral("has space"),
            QStringLiteral("trailing."),
            QStringLiteral("0123456789ABCDEF0123456789ABCDEF"),     // the shape of an account id
            QString(33, QLatin1Char('x')),                          // too long
        };

        for (const QString& name : bad) {
            ProtocolClient client;
            QString error;
            QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

            client.send(MAGIC_REGISTER, registration(name, sha256Hex("pw"), server_.inviteCode(20)));
            Frame f;
            QVERIFY(client.await(MAGIC_REGISTER_RESPONSE, &f));
            QVERIFY2(f.status != 0, qPrintable(QStringLiteral("accepted '%1'").arg(name)));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_USERNAME"));
        }
    }

    // --- MAGIC_BACKUP_REGENERATE / _RESPONSE ---

    void backupCodesCanBeRegenerated() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(500); client.forget();

        // On an account with a device list only a device on it makes codes (17d-3): this one is named first.
        if (idA_.isEmpty()) QSKIP("registration case did not run");
        QString why;
        QVERIFY2(bindDevice(client, idA_, 0, &why), qPrintable(why));
        client.collect(300); client.forget();

        // The codes are made by the client; what it sends is their
        // verifiers, a full set of distinct ones, or nothing changes.
        client.send(MAGIC_BACKUP_REGENERATE, {});
        Frame refused;
        QVERIFY(client.await(MAGIC_BACKUP_REGENERATE_RESPONSE, &refused));
        QVERIFY(refused.status != 0);
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        QJsonArray seven = verifierSet();
        seven.removeLast();
        client.send(MAGIC_BACKUP_REGENERATE, { {"current", passA_}, {"verifiers", seven} });
        QVERIFY(client.await(MAGIC_BACKUP_REGENERATE_RESPONSE, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        QJsonArray oneEightTimes;
        const QString one = randomHex64();
        for (int i = 0; i < synapsys::auth::kBackupCodeCount; ++i) oneEightTimes.append(one);
        client.send(MAGIC_BACKUP_REGENERATE, { {"current", passA_}, {"verifiers", oneEightTimes} });
        QVERIFY(client.await(MAGIC_BACKUP_REGENERATE_RESPONSE, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        // A backup code is a password, so a session alone does not get new
        // ones: the current password has to come with the request.
        client.send(MAGIC_BACKUP_REGENERATE, { {"current", sha256Hex("not it either")}, {"verifiers", verifierSet()} });
        QVERIFY(client.await(MAGIC_BACKUP_REGENERATE_RESPONSE, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("WRONG_PASSWORD"));

        // An account with a device list (17d-3): the codes come with their wraps of the code key and
        // the keyring wrap, or nothing changes.
        client.send(MAGIC_BACKUP_REGENERATE, { {"current", passA_}, {"verifiers", verifierSet()} });
        QVERIFY(client.await(MAGIC_BACKUP_REGENERATE_RESPONSE, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("WRAPS_REQUIRED"));

        QJsonArray wraps;
        for (int i = 0; i < synapsys::auth::kBackupCodeCount; ++i)
            wraps.append(QJsonObject{ {"salt", QString::fromLatin1(randomBlob(16).toBase64())},
                                      {"blob", QString::fromLatin1(randomBlob(72).toBase64())} });
        const QJsonObject keyring{ {"version", 1}, {"blob", QString::fromLatin1(randomBlob(300).toBase64())} };

        QStringList fresh;
        client.send(MAGIC_BACKUP_REGENERATE, { {"current", passA_}, {"verifiers", verifierSet(&fresh)},
                                               {"wraps", wraps}, {"keyring", keyring} });

        Frame f;
        QVERIFY(client.await(MAGIC_BACKUP_REGENERATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY2(!f.payload.contains("backupCodes"), "the server answered with backup codes it should never have had");
        verifiersA_ = fresh;
    }

    void regeneratingBackupCodesRequiresALogin() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_BACKUP_REGENERATE, {});

        // Not one of the requests a connection may make before logging in,
        // so the connection ends rather than being answered.
        QVERIFY2(client.awaitDisconnect(3000), "an unauthenticated request kept the connection");
        QVERIFY2(!client.sawAny(MAGIC_BACKUP_REGENERATE_RESPONSE), "an unauthenticated request was answered");
    }

    // --- MAGIC_BACKUP_RECOVERY / MAGIC_RECOVERY_REQUEST / _VERIFY ---

    void backupRecoveryRefusesAWrongCode() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        // A verifier of a code it does not have.
        client.send(MAGIC_BACKUP_RECOVERY, {
            {"accountId", accountA_},
            {"verifier", randomHex64()},
            {"newPassword", sha256Hex("something new")},
            {"newSalt", synapsys::auth::newLoginSalt()}
        });

        Frame f;
        QVERIFY(client.await(MAGIC_BACKUP_RECOVERY_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_CODE"));
    }

    void aBackupCodeIsSpentOnceByItsVerifierAndSetsTheSaltSent() {
        REQUIRE_SERVER();

        QString name, pass, id, accountId;
        QStringList verifiers;
        QVERIFY(registerThrowaway(QStringLiteral("coded"), &name, &pass, &id, &verifiers, nullptr, &accountId));
        QCOMPARE(verifiers.size(), synapsys::auth::kBackupCodeCount);

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));
        const QString newSalt = synapsys::auth::newLoginSalt();
        const QString newCredential = sha256Hex(name + QStringLiteral(" recovered"));
        Frame f;

        // The salt the new credential was derived with comes with it, or nothing changes.
        client.send(MAGIC_BACKUP_RECOVERY, { {"accountId", accountId}, {"verifier", verifiers.at(3)},
                                             {"newPassword", newCredential} });
        QVERIFY(client.await(MAGIC_BACKUP_RECOVERY_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        client.send(MAGIC_BACKUP_RECOVERY, { {"accountId", accountId}, {"verifier", verifiers.at(3)},
                                             {"newPassword", newCredential}, {"newSalt", newSalt} });
        QVERIFY(client.await(MAGIC_BACKUP_RECOVERY_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        // Spent.
        client.send(MAGIC_BACKUP_RECOVERY, { {"accountId", accountId}, {"verifier", verifiers.at(3)},
                                             {"newPassword", sha256Hex("again")}, {"newSalt", newSalt} });
        QVERIFY(client.await(MAGIC_BACKUP_RECOVERY_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_CODE"));

        // What is stored is a hash of each verifier, not the verifier.
        QString why;
        const auto rows = server_.query(QStringLiteral("SELECT backup_codes, login_salt FROM users WHERE user_id = %1").arg(id.toULongLong()), &why);
        QVERIFY2(rows.size() == 1, qPrintable(why));
        const QString stored = rows.first().at(0).toString();
        for (const QString& v : verifiers) QVERIFY2(!stored.contains(v), "a verifier is stored as it was sent");
        // And a recovery voids every other way back in: whoever forced it may have set them up.
        QCOMPARE(QJsonDocument::fromJson(stored.toUtf8()).array().size(), 0);
        QCOMPARE(rows.first().at(1).toString(), newSalt);
        const auto key = server_.query(QStringLiteral("SELECT recovery_public_key IS NULL FROM users WHERE user_id = %1").arg(id.toULongLong()), &why);
        QVERIFY2(key.size() == 1 && key.first().at(0).toInt() == 1, qPrintable(why));

        // The account logs in with what it was given, under the salt it was given.
        ProtocolClient again;
        QVERIFY2(again.open(server_.port(), &error), qPrintable(error));
        QCOMPARE(loginSaltOf(again, name), newSalt);
        ProtocolClient relog;
        QVERIFY(login(relog, name, newCredential, &f));
        QCOMPARE(f.status, quint8(0));

        // Told it has none, so the app makes new ones.
        QVERIFY(f.payload.value("recoveryUnset").toBool());
    }

    void theLoginSaltSaysNothingOfWhetherAnAccountExists() {
        REQUIRE_SERVER();
        QVERIFY2(!saltA_.isEmpty(), "registration case must run first");

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        // An account's own salt, the one it registered with, however the name is spelt.
        QCOMPARE(loginSaltOf(client, userA_), saltA_);
        QCOMPARE(loginSaltOf(client, userA_.toUpper()), saltA_);

        // A name nobody has gets one too, the same each time, and unlike another's.
        const QString nobody = QStringLiteral("nobody%1").arg(QDateTime::currentMSecsSinceEpoch());
        const QString decoy = loginSaltOf(client, nobody);
        QVERIFY(synapsys::auth::isLoginSalt(decoy));
        QCOMPARE(loginSaltOf(client, nobody), decoy);
        QVERIFY(loginSaltOf(client, nobody + QStringLiteral("x")) != decoy);
        QVERIFY(decoy != saltA_);

        // The same shape either way.
        client.send(MAGIC_LOGIN_SALT, { {"username", userA_} });
        Frame real, fake;
        QVERIFY(client.await(MAGIC_LOGIN_SALT_RESPONSE, &real));

        client.send(MAGIC_LOGIN_SALT, { {"username", nobody} });
        QVERIFY(client.await(MAGIC_LOGIN_SALT_RESPONSE, &fake));
        QCOMPARE(real.payload.keys(), fake.payload.keys());
        QCOMPARE(real.status, fake.status);
    }

    // --- MAGIC_PRESENCE_SET / MAGIC_PRESENCE_CHOICE ---

    void aChosenPresenceIsShownToEveryoneAndKept() {
        REQUIRE_SERVER();

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("present"), &name, &pass, &id));
        ProtocolClient watcher, c;
        Frame f;
        QVERIFY(login(watcher, userB_, passB_, &f));
        QVERIFY(login(c, name, pass, &f));
        QCOMPARE(f.payload.value("presence").toString(), QStringLiteral("online"));
        QVERIFY2(awaitRosterShowing(watcher, name, QStringLiteral("online")), "a login without a choice is not shown online");

        // Chosen, and every session of the account is told.
        c.send(MAGIC_PRESENCE_SET, { {"choice", "dnd"} });
        QVERIFY(c.await(MAGIC_PRESENCE_CHOICE, &f));
        QCOMPARE(f.payload.value("choice").toString(), QStringLiteral("dnd"));
        QVERIFY2(awaitRosterShowing(watcher, name, QStringLiteral("dnd")), "Do Not Disturb was not shown");

        // Online, while the only session is away, is shown as idle; back, as online.
        c.send(MAGIC_PRESENCE_SET, { {"choice", "online"}, {"away", true} });
        QVERIFY2(awaitRosterShowing(watcher, name, QStringLiteral("idle")), "an away session was not shown as idle");

        c.send(MAGIC_PRESENCE_SET, { {"away", false} });
        QVERIFY2(awaitRosterShowing(watcher, name, QStringLiteral("online")), "coming back did not show as online");

        // One away session of two is not idle; both are.
        ProtocolClient c2;
        Frame second;
        QVERIFY(login(c2, name, pass, &second));

        c.send(MAGIC_PRESENCE_SET, { {"away", true} });
        watcher.collect(1500);
        c2.send(MAGIC_PRESENCE_SET, { {"away", true} });
        QVERIFY2(awaitRosterShowing(watcher, name, QStringLiteral("idle")), "every session away was not shown as idle");

        Frame roster;
        int entries = 0;
        c2.send(MAGIC_PRESENCE_SET, { {"away", false} });
        QVERIFY(awaitRosterShowing(watcher, name, QStringLiteral("online"), &roster));

        for (const QJsonValue& v : roster.payload.value("activeUsers").toArray())
            if (v.toObject().value("username").toString() == name) ++entries;
        QCOMPARE(entries, 1);

        // A choice made in one session reaches the other.
        c.send(MAGIC_PRESENCE_SET, { {"choice", "idle"} });
        QVERIFY2(c2.await(MAGIC_PRESENCE_CHOICE, &f), "the other session was not told the choice");
        QCOMPARE(f.payload.value("choice").toString(), QStringLiteral("idle"));
        QVERIFY(awaitRosterShowing(watcher, name, QStringLiteral("idle")));

        // Anything that is not a presence changes nothing.
        watcher.collect(1200); c.forget();
        c.send(MAGIC_PRESENCE_SET, { {"choice", "busy"} });
        c.send(MAGIC_PRESENCE_SET, { {"away", "yes"} });
        c.send(MAGIC_PRESENCE_SET, { {"choice", "online"}, {"away", 1} });
        c.send(MAGIC_PRESENCE_SET, {});
        const auto after = watcher.collect(1500);
        for (const Frame& fr : after)
            QVERIFY2(fr.magic != MAGIC_USER_LIST_UPDATE && fr.magic != MAGIC_USER_LIST_DELTA, "a malformed presence sent a roster");
        QVERIFY(!c.sawAny(MAGIC_PRESENCE_CHOICE));

        // Kept for the next login.
        ProtocolClient again;
        QVERIFY(login(again, name, pass, &f));
        QCOMPARE(f.payload.value("presence").toString(), QStringLiteral("idle"));

        // The choice is the account's own: no roster entry carries one.
        QVERIFY(again.await(MAGIC_USER_LIST_UPDATE, &roster));
        for (const QJsonValue& v : roster.payload.value("inactiveUsers").toArray())
            QVERIFY2(!v.toObject().contains("presence"), "an offline entry said something of a presence");
    }

    void invisibleLooksExactlyLikeOffline() {
        REQUIRE_SERVER();

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("unseen"), &name, &pass, &id));
        ProtocolClient watcher;
        Frame f;
        QVERIFY(login(watcher, userB_, passB_, &f));

        {
            ProtocolClient c;
            QVERIFY(login(c, name, pass, &f));
            QVERIFY(awaitRosterShowing(watcher, name, QStringLiteral("online")));

            c.send(MAGIC_PRESENCE_SET, { {"choice", "invisible"} });
            Frame roster;
            QVERIFY2(awaitRosterShowing(watcher, name, QStringLiteral("offline"), &roster), "an invisible account was listed online");

            // Listed the way an account that is not connected is: the same fields, nothing more.
            QJsonObject unseen, offline;
            for (const QJsonValue& v : roster.payload.value("inactiveUsers").toArray()) {
                const QJsonObject u = v.toObject();
                if (u.value("username").toString() == name) unseen = u;
                else if (offline.isEmpty() && u.value("isActive").toBool()) offline = u;
            }
            QVERIFY(!unseen.isEmpty());
            if (!offline.isEmpty()) QCOMPARE(unseen.keys(), offline.keys());
            watcher.collect(1500);
        }

        // Gone without a word, and back without one: nothing said of it at all.
        auto quiet = watcher.collect(2000);
        QVERIFY2(!changeNames(quiet, name), "an invisible account's logout was announced");

        ProtocolClient back;
        QVERIFY(login(back, name, pass, &f));
        QCOMPARE(f.payload.value("presence").toString(), QStringLiteral("invisible"));

        Frame own;
        QVERIFY2(back.await(MAGIC_USER_LIST_UPDATE, &own), "an invisible login got no roster of its own");

        quiet = watcher.collect(2000);
        QVERIFY2(!changeNames(quiet, name), "an invisible account's login was announced");
        for (const Frame& fr : quiet) QVERIFY2(fr.magic != MAGIC_USER_LIST_UPDATE, "an invisible login sent everyone a roster");

        // Shown again the moment it chooses to be.
        back.send(MAGIC_PRESENCE_SET, { {"choice", "online"} });
        QVERIFY(awaitRosterShowing(watcher, name, QStringLiteral("online")));
    }

    void seedPhraseRecoveryIssuesAChallenge() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_RECOVERY_REQUEST, { {"accountId", accountA_} });

        Frame f;
        QVERIFY(client.await(MAGIC_RECOVERY_CHALLENGE, &f));

        // Hex, not base64: 32 random bytes written as 64 characters.
        const QString challenge = f.payload.value("challenge").toString();
        QCOMPARE(challenge.size(), 64);
        QCOMPARE(QByteArray::fromHex(challenge.toLatin1()).size(), 32);
    }

    void seedPhraseRecoveryRefusesAWrongSignature() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_RECOVERY_REQUEST, { {"accountId", accountA_} });
        Frame challenge;
        QVERIFY(client.await(MAGIC_RECOVERY_CHALLENGE, &challenge));

        client.send(MAGIC_RECOVERY_VERIFY, {
            {"accountId", accountA_},
            {"signature", QString::fromLatin1(QByteArray(crypto_sign_BYTES, '\x00').toHex())},
            {"newPassword", sha256Hex("nope")},
            {"newSalt", synapsys::auth::newLoginSalt()}
        });

        Frame f;
        QVERIFY(client.await(MAGIC_RECOVERY_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_SIGNATURE"));
    }
};

QTEST_MAIN(TestProtocolMedia)
#include "tst_protocol_media.moc"
