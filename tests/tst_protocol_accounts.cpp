/**
 * @file tst_protocol_accounts.cpp
 * @brief Handshake, invites, login, the message of the day, avatars, profiles, the bootstrapped owner.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares.
 */

#include "support/ProtocolCase.h"

/**
 * @class TestProtocolAccounts
 * @brief Handshake, invites, login, the message of the day, avatars, profiles, the bootstrapped owner.
 */
class TestProtocolAccounts : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolAccounts() : ProtocolCase(Setup::Accounts) {}

private slots:
    // --- Handshake, before any magic applies ---

    void handshakeSignsItsIdentity() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        QCOMPARE(client.serverName(), QStringLiteral("TestServer"));
        QCOMPARE(client.serverIdentityKey().size(), crypto_sign_PUBLICKEYBYTES);
    }

    void handshakeRejectsAnUnsignedImpostor() {
        REQUIRE_SERVER();

        // The client verifies the signature over its own nonce, so a replayed
        // HANDSHAKE_OK from a previous connection must not verify against a new
        // one. Two handshakes, and the identity key is the same but the
        // signature is not.
        ProtocolClient first, second;
        QString error;
        QVERIFY2(first.open(server_.port(), &error), qPrintable(error));
        QVERIFY2(second.open(server_.port(), &error), qPrintable(error));
        QCOMPARE(first.serverIdentityKey(), second.serverIdentityKey());
        QVERIFY(first.serverSignature() != second.serverSignature());
    }

    void theLineSaysNeitherWhichServerNorWhatIsAsked() {
        REQUIRE_SERVER();

        // In clear, the handshake's answer is the version and an ephemeral
        // key: no identity key, no name, no icon, nothing that tells one
        // server from another.
        QTcpSocket raw;
        raw.connectToHost(QHostAddress::LocalHost, server_.port());
        QVERIFY(raw.waitForConnected(5000));

        QByteArray nonce(32, '\0'), pub(crypto_box_PUBLICKEYBYTES, '\0'), priv(crypto_box_SECRETKEYBYTES, '\0');
        randombytes_buf(nonce.data(), static_cast<size_t>(nonce.size()));
        crypto_box_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(priv.data()));
        raw.write(QJsonDocument(QJsonObject{ {"type", "HANDSHAKE"}, {"pubkey", QString::fromLatin1(pub.toBase64())},
                                             {"nonce", QString::fromLatin1(nonce.toBase64())} }).toJson(QJsonDocument::Compact));

        QByteArray answer;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 5000 && !QJsonDocument::fromJson(answer).isObject()) {
            raw.waitForReadyRead(200);
            answer += raw.readAll();
        }

        const QJsonObject ok = QJsonDocument::fromJson(answer).object();
        QCOMPARE(ok.value("type").toString(), QStringLiteral("HANDSHAKE_OK"));
        QStringList keys = ok.keys();
        keys.sort();
        QCOMPARE(keys, (QStringList{ "proto", "protoMin", "pubkey", "type" }));
        QVERIFY(!answer.contains("TestServer"));
        raw.abort();

        // Frames carry no kind and no status in clear, and are padded: two
        // short requests of different kinds and lengths look the same.
        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        const QByteArray typing = client.layerSealForTest(Magic::TypingStart, QByteArrayLiteral("{}"));
        const QByteArray salt = client.layerSealForTest(Magic::LoginSalt, QJsonDocument(QJsonObject{
            {"username", QString(40, u'x')} }).toJson(QJsonDocument::Compact));
        QCOMPARE(typing.size(), salt.size());
        QCOMPARE(typing.size(), 4 + AEAD_NONCE_SIZE + 256 + 16);

        // Nowhere in the frame is the magic of what it is.
        QByteArray magic(4, '\0');
        qToBigEndian<quint32>(quint32(Magic::TypingStart), reinterpret_cast<uchar*>(magic.data()));
        QVERIFY(!typing.left(4 + AEAD_NONCE_SIZE).contains(magic));

        // A larger body goes to the next size up, not to its own length.
        const QByteArray longer = client.layerSealForTest(Magic::ChatSend, QByteArray(300, 'a'));
        QCOMPARE(longer.size(), 4 + AEAD_NONCE_SIZE + 512 + 16);
    }

    // --- Magic::Register / Magic::RegisterResponse ---

    void registerRejectsABadInviteCode() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(Magic::Register, registration(QStringLiteral("nobody%1").arg(QDateTime::currentMSecsSinceEpoch()),
                                                 sha256Hex("whatever"), QStringLiteral("NOT-A-REAL-CODE")));

        Frame f;
        QVERIFY(client.await(Magic::RegisterResponse, &f));
        QVERIFY(f.status != 0);
        QVERIFY(!f.payload.value("error").toString().isEmpty());
    }

    // --- Magic::Login / Magic::LoginResponse ---

    void loginRejectsAWrongPassword() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(Magic::Login, { {"username", userA_}, {"password", sha256Hex("not it")} });

        Frame f;
        QVERIFY(client.await(Magic::LoginResponse, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
    }

    void loginRejectsAnUnknownUser() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(Magic::Login, { {"username", QStringLiteral("nosuchuser")}, {"password", sha256Hex("x")} });

        // The same answer as a wrong password: telling the two apart is what
        // an attacker enumerating usernames is after.
        Frame f;
        QVERIFY(client.await(Magic::LoginResponse, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
    }

    void loginSucceedsAndCarriesTheChannelTree() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame f;
        QVERIFY(login(client, userA_, passA_, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(f.payload.contains("channels"));

        // The fixture points the server at FakeKlipy, so search is on.
        QCOMPARE(f.payload.value("gifSearch").toBool(), true);

        const QJsonObject user = f.payload.value("user").toObject();
        QCOMPARE(user.value("username").toString(), userA_);

        // Own record, so the image comes inline as well as the hash.
        QVERIFY(user.contains("profilePicture"));
        QVERIFY(user.contains("avatarHash"));
    }

    // --- The message of the day, Magic::UserListUpdate, Magic::UserListDelta ---

    void loginCarriesTheMotdAndIsFollowedByTheRoster() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame session;
        QVERIFY(login(client, userA_, passA_, &session));

        // In the login answer, as written: the client shows it under the
        // server's name, which says where it is from.
        const QString motd = session.payload.value("motd").toString();
        QVERIFY(motd.contains(QStringLiteral("test server")));
        QVERIFY(!motd.startsWith(QStringLiteral("[SERVER]")));

        Frame roster;
        QVERIFY(client.await(Magic::UserListUpdate, &roster));
        QVERIFY(roster.payload.contains("activeUsers"));
        QVERIFY(roster.payload.contains("inactiveUsers"));

        // Names the avatar rather than shipping it. This is the property the
        // whole of #6 rests on, and nothing else asserts it against a server.
        bool sawSelf = false;
        for (const QJsonValue& v : roster.payload.value("activeUsers").toArray()) {
            const QJsonObject u = v.toObject();
            QVERIFY2(!u.contains("profilePicture"),
                     "roster carried a full avatar; it is supposed to carry a hash");
            QVERIFY(u.contains("avatarHash"));
            if (u.value("username").toString() == userA_) sawSelf = true;
        }
        QVERIFY2(sawSelf, "the roster did not list the user who just logged in");
    }

    void aSecondLoginReachesTheFirstAsAChange() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(a.awaitRosterChange());
        a.collect(1500);
        a.forget();

        ProtocolClient b;
        QVERIFY(login(b, userB_, passB_, &ignored));

        // Not a whole roster, and not an announcement of its own: the one
        // entry that changed, listed among the connected.
        Frame change;
        QVERIFY2(a.await(Magic::UserListDelta, &change), "the first client was never told about the second");
        bool online = false;
        for (const QJsonValue& v : change.payload.value("changed").toArray())
            if (v.toObject().value("username").toString() == userB_) online = v.toObject().value("online").toBool();
        QVERIFY2(online, "the change did not list the second account among the connected");
        QVERIFY(!a.sawAny(Magic::UserListUpdate));
        QVERIFY(!a.sawAny(Magic::UserStatusUpdate));
        QVERIFY(awaitRosterShowing(a, userB_, QStringLiteral("online")));

        // And the way back.
        b.close();
        QVERIFY2(awaitRosterShowing(a, userB_, QStringLiteral("offline")), "the second account's leaving never reached the first");
    }

    // --- Magic::AvatarRequest / Magic::AvatarResponse ---

    void avatarsAreFetchedByHash() {
        REQUIRE_SERVER();

        ProtocolClient client, other;
        Frame session;
        QVERIFY(login(client, userA_, passA_, &session));
        QVERIFY(login(other, userB_, passB_, &session));

        // Nobody is given a picture: one of their own, then fetched by its hash.
        client.collect(200); client.forget();
        const QString png = QStringLiteral(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8DwHwAFBQIAX8jx0gAAAABJRU5ErkJggg==");
        client.send(Magic::Update, { {"avatar", png} });
        Frame updated;
        QVERIFY(client.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.status, quint8(0));
        const QString hash = updated.payload.value("user").toObject().value("avatarHash").toString();
        QVERIFY(!hash.isEmpty());

        other.collect(300); other.forget();
        other.send(Magic::AvatarRequest, { {"hashes", QJsonArray{ hash }} });
        Frame f;
        QVERIFY(other.await(Magic::AvatarResponse, &f));
        QCOMPARE(f.status, quint8(0));

        const QJsonObject avatars = f.payload.value("avatars").toObject();
        QVERIFY2(avatars.contains(hash), "the server did not return the avatar it had just named");

        // Content addressed: what came back must hash to what was asked for.
        const QString image = avatars.value(hash).toString();
        QCOMPARE(QString::fromLatin1(
                     QCryptographicHash::hash(image.toUtf8(), QCryptographicHash::Sha256).toHex()),
                 hash);

        // As it was: no picture.
        client.collect(200); client.forget();
        client.send(Magic::Update, { {"clearAvatar", true} });
        QVERIFY(client.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.status, quint8(0));
    }

    void aPictureRemovedLeavesNone() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame updated;
        QVERIFY(login(a, userA_, passA_, &updated));
        a.collect(200); a.forget();

        // A picture of their own, a one-pixel PNG, then none: the client makes one of the initial.
        const QString png = QStringLiteral(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8DwHwAFBQIAX8jx0gAAAABJRU5ErkJggg==");

        a.send(Magic::Update, { {"avatar", png} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.status, quint8(0));
        QVERIFY(!updated.payload.value("user").toObject().value("avatarHash").toString().isEmpty());
        a.collect(200); a.forget();

        a.send(Magic::Update, { {"clearAvatar", true} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.status, quint8(0));
        QVERIFY(updated.payload.value("user").toObject().value("avatarHash").toString().isEmpty());
        QVERIFY(updated.payload.value("user").toObject().value("profilePicture").toString().isEmpty());
    }

    void unknownAvatarHashesAreSimplyAbsent() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame session;
        QVERIFY(login(client, userA_, passA_, &session));

        const QString nobodys = QString(64, QLatin1Char('a'));
        client.send(Magic::AvatarRequest, { {"hashes", QJsonArray{ nobodys }} });

        Frame f;
        QVERIFY(client.await(Magic::AvatarResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY2(!f.payload.value("avatars").toObject().contains(nobodys),
                 "the server invented an avatar for a hash nobody has");
    }

    void malformedAvatarHashesAreIgnored() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame session;
        QVERIFY(login(client, userA_, passA_, &session));

        client.send(Magic::AvatarRequest, {
            {"hashes", QJsonArray{ QStringLiteral("../../etc/passwd"), QStringLiteral("' OR 1=1 --"), QString() }}
        });

        Frame f;
        QVERIFY(client.await(Magic::AvatarResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(f.payload.value("avatars").toObject().isEmpty());
    }

    // --- Magic::Update / Magic::UpdateResponse ---

    void profileUpdateRenamesAndIsBroadcast() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        const QString renamed = userA_ + QStringLiteral("_renamed");
        a.send(Magic::Update, { {"username", renamed} });

        Frame f;
        QVERIFY(a.await(Magic::UpdateResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("user").toObject().value("username").toString(), renamed);

        // Everyone else's copy has to catch up without a reconnect.
        Frame roster;
        QVERIFY2(awaitRosterWhere(b, [&](const QJsonObject& r) {
                     for (const QJsonValue& v : r.value("activeUsers").toArray())
                         if (v.toObject().value("username").toString() == renamed) return true;
                     return false;
                 }, &roster),
                 "the other client was never sent a roster with the new username");

        userA_ = renamed;
    }

    void profileUpdateCarriesABioAndABanner() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        // A one-pixel PNG: the server re-encodes it, so only the shape matters.
        static const QString png = QStringLiteral(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==");

        a.send(Magic::Update, { {"bio", QStringLiteral("  hello\x01 there  ")}, {"banner", png} });
        Frame updated;
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.status, quint8(0));
        const QJsonObject me = updated.payload.value("user").toObject();

        // Trimmed and stripped of control characters.
        QCOMPARE(me.value("bio").toString(), QStringLiteral("hello there"));
        const QString bannerHash = me.value("bannerHash").toString();
        QCOMPARE(bannerHash.size(), 64);

        // The roster carries both to everyone, and the banner comes through
        // the avatar fetch like any other picture.
        Frame roster;
        QVERIFY2(awaitRosterWhere(b, [&](const QJsonObject& r) {
                     return activeEntry(r, idA_).value("bio").toString() == QLatin1String("hello there");
                 }, &roster), "Bob was never sent a roster with Alice's bio");
        QCOMPARE(activeEntry(roster.payload, idA_).value("bannerHash").toString(), bannerHash);

        b.collect(200); b.forget();
        b.send(Magic::AvatarRequest, { {"hashes", QJsonArray{ bannerHash }} });
        Frame pictures;
        QVERIFY(b.await(Magic::AvatarResponse, &pictures));
        QVERIFY2(!pictures.payload.value("avatars").toObject().value(bannerHash).toString().isEmpty(),
                 "the banner did not come back by its hash");

        // Too long is refused; junk is not a banner; removal empties the hash.
        a.send(Magic::Update, { {"bio", QString(synapsys::model::User::kBioMaxLength + 1, QLatin1Char('x'))} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("BIO_TOO_LONG"));

        a.send(Magic::Update, { {"banner", QStringLiteral("bm90IGEgcG5n")} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("BANNER_INVALID"));

        a.send(Magic::Update, { {"clearBanner", true}, {"bio", QString()} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.status, quint8(0));
        QVERIFY(updated.payload.value("user").toObject().value("bannerHash").toString().isEmpty());
        QVERIFY(updated.payload.value("user").toObject().value("bio").toString().isEmpty());
    }

    void profileUpdateCarriesACustomStatus() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        // One line: breaks and other control characters become spaces, runs of them one.
        a.send(Magic::Update, { {"customStatus", QStringLiteral("  out\n\tfor \x01 lunch  ")} });
        Frame updated;
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.status, quint8(0));
        QCOMPARE(updated.payload.value("user").toObject().value("customStatus").toString(), QStringLiteral("out for lunch"));

        Frame roster;
        QVERIFY2(awaitRosterWhere(b, [&](const QJsonObject& r) {
                     return activeEntry(r, idA_).value("customStatus").toString() == QLatin1String("out for lunch");
                 }, &roster), "Bob was never sent a roster with Alice's status");

        // An update without the key leaves it; too long is refused; empty clears it.
        a.send(Magic::Update, { {"bio", QStringLiteral("unrelated")} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.payload.value("user").toObject().value("customStatus").toString(), QStringLiteral("out for lunch"));

        a.send(Magic::Update, { {"customStatus", QString(synapsys::model::User::kStatusMaxLength + 1, QLatin1Char('x'))} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("STATUS_TOO_LONG"));

        a.send(Magic::Update, { {"customStatus", QString()}, {"bio", QString()} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.status, quint8(0));
        QVERIFY(updated.payload.value("user").toObject().value("customStatus").toString().isEmpty());
    }

    void profileUpdateCarriesADisplayName() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame updated;
        QVERIFY(login(a, userA_, passA_, &updated));
        QVERIFY(login(b, userB_, passB_, &updated));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        // One line, nothing invisible: breaks become spaces, a zero-width space goes.
        a.send(Magic::Update, { {"displayName", QStringLiteral("  Alice \n of  the\u200B Lab  ")} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.status, quint8(0));
        QCOMPARE(updated.payload.value("user").toObject().value("displayName").toString(), QStringLiteral("Alice of the Lab"));

        Frame roster;
        QVERIFY2(awaitRosterWhere(b, [&](const QJsonObject& r) {
                     return activeEntry(r, idA_).value("displayName").toString() == QLatin1String("Alice of the Lab");
                 }, &roster), "Bob was never sent a roster with Alice's display name");

        // Kept sealed, like the username beside it.
        QString why;
        const auto rows = server_.query(QStringLiteral("SELECT display_name FROM users WHERE user_id = %1").arg(idA_.toULongLong()), &why);
        QVERIFY2(!rows.isEmpty(), qPrintable(why));
        const QString stored = rows.first().value(0).toString();
        QVERIFY(!stored.isEmpty());
        QVERIFY2(!stored.contains(QStringLiteral("Alice")), "the display name is stored in the clear");

        // Never another member's username, whatever the case, spacing or look-alike letters; one's own is fine.
        const QString lookAlike = QString::fromUcs4(U"\u0299\u1D0F\u0299 ") + userB_.mid(3);
        a.send(Magic::Update, { {"displayName", lookAlike} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("DISPLAY_NAME_TAKEN"));

        // Nor a name mixing Latin letters with another script's look-alikes.
        a.send(Magic::Update, { {"displayName", QStringLiteral("B\u041EB ") + userB_.mid(3)} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("DISPLAY_NAME_INVALID"));

        a.send(Magic::Update, { {"displayName", userA_.toUpper()} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.status, quint8(0));

        // Never what a mention of everyone reads as; never too long; always text.
        for (const QString& name : { QStringLiteral("@everyone"), QStringLiteral("H E R E"), QStringLiteral("...") }) {
            a.send(Magic::Update, { {"displayName", name} });
            QVERIFY(a.await(Magic::UpdateResponse, &updated));
            QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("DISPLAY_NAME_INVALID"));
        }

        a.send(Magic::Update, { {"displayName", QString(synapsys::model::User::kDisplayNameMaxLength + 1, QLatin1Char('x'))} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("DISPLAY_NAME_TOO_LONG"));

        a.send(Magic::Update, { {"displayName", 42} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // Without the key it stays; empty clears it.
        a.send(Magic::Update, { {"bio", QStringLiteral("unrelated")} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.payload.value("user").toObject().value("displayName").toString(), userA_.toUpper());

        a.send(Magic::Update, { {"displayName", QString()}, {"bio", QString()} });
        QVERIFY(a.await(Magic::UpdateResponse, &updated));
        QCOMPARE(updated.status, quint8(0));
        QVERIFY(updated.payload.value("user").toObject().value("displayName").toString().isEmpty());
        QVERIFY(server_.query(QStringLiteral("SELECT 1 FROM users WHERE user_id = %1 AND display_name IS NULL").arg(idA_.toULongLong()), &why).size() == 1);
    }

    void profileUpdateRefusesAnOversizedAvatar() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(300); client.forget();

        client.send(Magic::Update, { {"avatar", QString(300 * 1024, QLatin1Char('A'))} });

        Frame f;
        QVERIFY(client.await(Magic::UpdateResponse, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("AVATAR_TOO_LARGE"));
    }

    void profileUpdateRefusesAWrongCurrentPassword() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(300); client.forget();

        client.send(Magic::Update, {
            {"current", sha256Hex("definitely not the password")},
            {"new", sha256Hex("a new one")}
        });

        Frame f;
        QVERIFY(client.await(Magic::UpdateResponse, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("WRONG_PASSWORD"));
    }

    // --- The bootstrapped owner, before anything needs a role granted ---

    void theBootstrappedOwnerMustSetAPasswordFirst() { ProtocolCase::theBootstrappedOwnerMustSetAPasswordFirst(); }
};

QTEST_MAIN(TestProtocolAccounts)
#include "tst_protocol_accounts.moc"
