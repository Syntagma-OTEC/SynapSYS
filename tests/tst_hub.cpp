/**
 * @file tst_hub.cpp
 * @brief Plexus Hub on the client (17g-5): the signing vectors shared with the server (workbench 17G5-VECTORS.md),
 *        card and post checks with the server keys of D5 (own, linked, vouched for by the host, failing), what frames
 *        are read as, the waiting store's round trip and unread counts.
 * @author SashexSRB
 */

#include "src/controllers/hub/HubController.h"
#include "src/controllers/hub/HubStore.h"
#include "src/model/Message.h"
#include "src/controllers/hub/HubWire.h"
#include "src/network/LocalVault.h"
#include "src/network/PlexusPeersStore.h"
#include "src/network/SecureProtocol.h"

#include <QJsonDocument>
#include <QStandardPaths>
#include <QtTest>

#include <sodium.h>

using namespace synapsys::controller::hubwire;

namespace {
    QByteArray hex(const char* h) { return QByteArray::fromHex(QByteArray(h)); }

    struct Keys {
        QByteArray pub;
        QByteArray priv;
    };

    Keys fromSeed(const char* seedHex) {
        const QByteArray seed = hex(seedHex);
        Keys k{ QByteArray(32, 0), QByteArray(64, 0) };
        crypto_sign_seed_keypair(reinterpret_cast<unsigned char*>(k.pub.data()), reinterpret_cast<unsigned char*>(k.priv.data()),
                                 reinterpret_cast<const unsigned char*>(seed.constData()));
        return k;
    }

    QString fpOf(const QByteArray& key) {
        unsigned char h[32];
        crypto_generichash(h, 32, reinterpret_cast<const unsigned char*>(key.constData()), 32, nullptr, 0);
        return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(h), 32).toHex());
    }

    const char* kHostSeed = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    const char* kHomeSeed = "202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f";
    const char* kAuthorSeed = "404142434445464748494a4b4c4d4e4f505152535455565758595a5b5c5d5e5f";
    const QString kHub = QStringLiteral("00112233445566778899aabbccddeeff");
    const QString kChannel = QStringLiteral("0123456789abcdef0123456789abcdef");
    const QString kPostId = QStringLiteral("fedcba9876543210fedcba9876543210");
    constexpr qint64 kIssued = 1767225600000LL;
    constexpr qint64 kTime = 1767225601000LL;

    const QString kAvatar = QStringLiteral("5f3c2a1b0e9d8c7b6a5f4e3d2c1b0a99887766554433221100ffeeddccbbaa99");

    /** @return A card signed by @p home for this hub (the vector's by default: "kestrel", "Kestrel Ä", kAvatar). */
    Card makeCard(const Keys& home, const QByteArray& hostKey, const QString& hub, const QByteArray& signPub, const QString& fp,
                  const QString& userId = QStringLiteral("42"), const QString& username = QStringLiteral("kestrel"),
                  const QString& displayName = QStringLiteral("Kestrel \u00c4"), const QString& avatar = kAvatar, qint64 issued = kIssued) {
        Card c;
        c.fp = fp;
        c.userId = userId;
        c.username = username;
        c.displayName = displayName;
        c.avatarHash = avatar;
        c.signPub = signPub;
        c.issuedAt = issued;
        const QByteArray msg = synapsys::network::hubMemberMessage(hostKey, hub.toLatin1(), home.pub, userId.toULongLong(), username.toUtf8(),
                                                                    displayName.toUtf8(), avatar.toLatin1(), signPub, issued);
        c.cardSig = QByteArray(64, 0);
        crypto_sign_detached(reinterpret_cast<unsigned char*>(c.cardSig.data()), nullptr, reinterpret_cast<const unsigned char*>(msg.constData()),
                             msg.size(), reinterpret_cast<const unsigned char*>(home.priv.constData()));
        return c;
    }

    Card vectorCard(const Keys& home, const Keys& host, const Keys& author, const QString& fp) {
        return makeCard(home, host.pub, kHub, author.pub, fp);
    }

    Act act(const Keys& host, const Keys& home, const QString& op, const QByteArray& payload, qint64 time = kTime) {
        return Act{ host.pub, kHub, kChannel, home.pub, QStringLiteral("42"), op, kPostId, time, payload };
    }
}

class TestHub : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_hub"));
        QVERIFY(synapsys::network::LocalVault::dataDir().contains(QStringLiteral("qttest")));
        QDir(synapsys::network::LocalVault::dataDir()).removeRecursively();
        QDir().mkpath(synapsys::network::LocalVault::dataDir());
    }

    // The fixed keys of the vectors file.
    void vectorKeys() {
        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        QCOMPARE(host.pub.toHex(), QByteArray("03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8"));
        QCOMPARE(fpOf(host.pub), QStringLiteral("9d24e2eeaf27c2a088a564a32fc03a882dcd9804dbc0d03a119491e54ba0c933"));
        QCOMPARE(home.pub.toHex(), QByteArray("29acbae141bccaf0b22e1a94d34d0bc7361e526d0bfe12c89794bc9322966dd7"));
        QCOMPARE(fpOf(home.pub), QStringLiteral("25843b3a196efcefbf5b1390d78db52babc290f100cb8455508ebcfb9923ba58"));
        QCOMPARE(author.pub.toHex(), QByteArray("2543b92ff1095511476adc8369db6ddc933665a11978dda1404ee1066ca9559d"));
    }

    // The member card: its signature as the vectors have it, checked under the home server's key and no other.
    void cardVector() {
        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const Card card = vectorCard(home, host, author, fpOf(home.pub));
        const QByteArray msg = synapsys::network::hubMemberMessage(host.pub, kHub.toLatin1(), home.pub, 42, "kestrel",
                                                                    QStringLiteral("Kestrel \u00c4").toUtf8(), kAvatar.toLatin1(), author.pub, kIssued);
        QCOMPARE(msg.toHex(), QByteArray("53796e61705359532f706c657875732f6875622f6d656d6265722f76310000002003a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b80000002030303131323233333434353536363737383839396161626263636464656566660000002029acbae141bccaf0b22e1a94d34d0bc7361e526d0bfe12c89794bc9322966dd7000000023432000000076b65737472656c0000000a4b65737472656c20c3840000004035663363326131623065396438633762366135663465336432633162306139393838373736363535343433333232313130306666656564646363626261613939000000202543b92ff1095511476adc8369db6ddc933665a11978dda1404ee1066ca9559d0000000d31373637323235363030303030"));
        QCOMPARE(card.cardSig.toHex(), QByteArray("1236f0d70b1c65fc917356030e9021faf41a0eddf201a33a0c611b1558bb1845951772d3ad96b7a13830700b2a7d346f3cec38cfc3fea61d6dc8a1717cdb300e"));
        // The display name and picture are signed (the vectors' failing case).
        Card plain = card;
        plain.displayName = QStringLiteral("Kestrel");
        QVERIFY(!verifyCard(home.pub, host.pub, kHub, plain));
        Card picture = card;
        picture.avatarHash = QString(64, QLatin1Char('a'));
        QVERIFY(!verifyCard(home.pub, host.pub, kHub, picture));
        QVERIFY(verifyCard(home.pub, host.pub, kHub, card));
        QVERIFY(!verifyCard(host.pub, host.pub, kHub, card));     // the host is not the signer
        Card renamed = card;
        renamed.username = QStringLiteral("kestrel2");
        QVERIFY(!verifyCard(home.pub, host.pub, kHub, renamed));
        Card otherHub = card;
        QVERIFY(!verifyCard(home.pub, host.pub, QStringLiteral("ffffffffffffffffffffffffffffffff"), otherHub));
    }

    // Each act signed by the author's key reproduces the vectors' signature (Ed25519 is deterministic) and verifies.
    void actVectors_data() {
        QTest::addColumn<QString>("op");
        QTest::addColumn<QByteArray>("payload");
        QTest::addColumn<QByteArray>("hash");
        QTest::addColumn<QByteArray>("sig");
        QTest::newRow("post") << "post" << hex("68656c6c6f2068756220c3a4")
            << QByteArray("0b4d31108e46fc5144c7a915cfeaeb0a541fdeba5ede7baf609c4a6897f1e496")
            << QByteArray("f0662ff95ed7dde8f6530d1f5576fc2c9114cbc09f9e640b09ae7f85e7f6b5885d2d1ecd7991ad191c1184174831e7dc1352274efde92d765be9f64bf2ac1e00");
        QTest::newRow("edit") << "edit" << QByteArray("edited")
            << QByteArray("8da47deb2c31403440edf4e9426d3ed4eb9dc88fd3de027edd25bd1fa976f92f")
            << QByteArray("5bb4af8d0c8ce8100551eda4988eb19039dbd8084c826d58a42a4385ac47493dd010765803628477e2ec30302fb6a80faf53ea333a8f93dfa0a8aef17580c305");
        QTest::newRow("delete") << "delete" << QByteArray()
            << QByteArray("0e5751c026e543b2e8ab2eb06099daa1d1e5df47778f7787faab45cdf12fe3a8")
            << QByteArray("356324ea0bcaf64f3f7731048ade8753c2d31e8cc34645aa9d30b7da7353c228d6b35346d99077f61be6529ad2ac549d771608f391e366c46d6f436bdf779406");
        QTest::newRow("react") << "react" << hex("f09f918d")
            << QByteArray("e338a8b257972826322af4b211ffc3efff1faab55e720138b0d4058f22f65b65")
            << QByteArray("4fdb25644e35585fd1281b52b426680cff676248ede65f55c346e4a148dca1de3cc3ee99e5aac29e9494e59336c25d3bccca12fff57d62cba76f592e11d7bf0f");
        QTest::newRow("unreact") << "unreact" << hex("f09f918d")
            << QByteArray("e338a8b257972826322af4b211ffc3efff1faab55e720138b0d4058f22f65b65")
            << QByteArray("07184bf0e33b20d8ecde8a4f9467b899fa2d6179013aaad93e680411d6dbc6e68ca35469be11c5184977cbe4159492a38ea86221fb3cf7a0f29d0112d932130b");
    }
    void actVectors() {
        QFETCH(QString, op);
        QFETCH(QByteArray, payload);
        QFETCH(QByteArray, hash);
        QFETCH(QByteArray, sig);
        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        QCOMPARE(payloadHash(payload).toHex(), hash);
        const QString text = QString::fromUtf8(payload);
        QCOMPARE(payloadOf(op, text, text), payload);
        const Act a = act(host, home, op, payload);
        QCOMPARE(signAct(author.priv, a).toHex(), sig);
        QVERIFY(verifyAct(author.pub, a, hex(sig.constData())));
    }

    // The vectors' failing cases, and the shapes an act refuses.
    void actFailures() {
        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const QByteArray postSig = hex("f0662ff95ed7dde8f6530d1f5576fc2c9114cbc09f9e640b09ae7f85e7f6b5885d2d1ecd7991ad191c1184174831e7dc1352274efde92d765be9f64bf2ac1e00");
        const QByteArray text = hex("68656c6c6f2068756220c3a4");
        QVERIFY(!verifyAct(author.pub, act(host, home, QStringLiteral("post"), text, kTime + 1), postSig));
        QVERIFY(!verifyAct(home.pub, act(host, home, QStringLiteral("post"), text), postSig));
        QVERIFY(!verifyAct(author.pub, act(host, home, QStringLiteral("edit"), text), postSig));
        QVERIFY(!verifyAct(author.pub, act(host, home, QStringLiteral("post"), QByteArray("hello hub")), postSig));

        Act bad = act(host, home, QStringLiteral("pin"), text);
        QVERIFY(signAct(author.priv, bad).isEmpty());
        bad = act(host, home, QStringLiteral("post"), text);
        bad.postId = QStringLiteral("FEDCBA9876543210FEDCBA9876543210");
        QVERIFY(signAct(author.priv, bad).isEmpty());
        bad = act(host, home, QStringLiteral("post"), text);
        bad.authorUserId = QStringLiteral("042");
        QVERIFY(signAct(author.priv, bad).isEmpty());
        QVERIFY(signAct(author.pub, act(host, home, QStringLiteral("post"), text)).isEmpty());
    }

    // D5: whose key a card is checked against.
    void serverKeys() {
        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const QString ownFp = fpOf(host.pub);
        const QString linkedFp = fpOf(home.pub);
        const QString farFp = fpOf(author.pub);   // a third key: a server only the host knows
        const auto linked = [&](const QString& fp) { return fp == linkedFp ? home.pub : QByteArray(); };

        auto k = keyForServer(QString(), ownFp, host.pub, linked, {});
        QCOMPARE(k.source, KeySource::Own);
        QCOMPARE(k.key, host.pub);
        QCOMPARE(keyForServer(ownFp, ownFp, host.pub, linked, {}).source, KeySource::Own);

        // A linked server: PEERS' key, even when the host reports another for it.
        ServerEntry lying;
        lying.fp = linkedFp;
        lying.serverKey = author.pub;
        lying.viaHost = true;
        k = keyForServer(linkedFp, ownFp, host.pub, linked, { lying });
        QCOMPARE(k.source, KeySource::Linked);
        QCOMPARE(k.key, home.pub);

        // A server this one does not know: the host's word, only when vouched for and matching the fingerprint.
        ServerEntry far;
        far.fp = farFp;
        far.serverKey = author.pub;
        far.viaHost = true;
        k = keyForServer(farFp, ownFp, host.pub, linked, { far });
        QCOMPARE(k.source, KeySource::ViaHost);
        QCOMPARE(k.key, author.pub);
        far.viaHost = false;
        QCOMPARE(keyForServer(farFp, ownFp, host.pub, linked, { far }).source, KeySource::Unknown);
        far.viaHost = true;
        far.serverKey = home.pub;   // a key whose fingerprint is another's
        QCOMPARE(keyForServer(farFp, ownFp, host.pub, linked, { far }).source, KeySource::Unknown);
        QCOMPARE(keyForServer(farFp, ownFp, host.pub, linked, {}).source, KeySource::Unknown);
    }

    // A post's verdict: valid, edited, deleted, and each way it fails.
    void postChecks() {
        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const QString homeFp = fpOf(home.pub);
        const Card card = vectorCard(home, host, author, homeFp);
        const ServerKey key{ home.pub, KeySource::Linked };

        Post p;
        p.seq = 7;
        p.postId = kPostId;
        p.authorFp = homeFp;
        p.authorId = QStringLiteral("42");
        p.time = kTime;
        p.text = QStringLiteral("hello hub ä");
        p.sig = signAct(author.priv, act(host, home, QStringLiteral("post"), p.text.toUtf8()));
        QCOMPARE(checkPost(p, host.pub, kHub, kChannel, &card, key), Check::Valid);
        QCOMPARE(checkPost(p, host.pub, kHub, kChannel, nullptr, key), Check::NoCard);
        QCOMPARE(checkPost(p, host.pub, kHub, kChannel, &card, ServerKey{}), Check::NoKey);
        QCOMPARE(checkPost(p, host.pub, kHub, kChannel, &card, ServerKey{ host.pub, KeySource::ViaHost }), Check::BadCard);
        QCOMPARE(checkPost(p, host.pub, kHub, QStringLiteral("11111111111111111111111111111111"), &card, key), Check::BadSignature);

        // Another member's card for this author's post: refused before any signature.
        Card other = card;
        other.userId = QStringLiteral("43");
        QCOMPARE(checkPost(p, host.pub, kHub, kChannel, &other, key), Check::BadCard);

        // The words changed by the host.
        Post forged = p;
        forged.text = QStringLiteral("hello hub");
        QCOMPARE(checkPost(forged, host.pub, kHub, kChannel, &card, key), Check::BadSignature);

        // Edited: both signatures count.
        Post edited = p;
        edited.edited = true;
        edited.editTime = kTime + 5;
        edited.editText = QStringLiteral("edited");
        edited.editSig = signAct(author.priv, act(host, home, QStringLiteral("edit"), QByteArray("edited"), kTime + 5));
        QCOMPARE(checkPost(edited, host.pub, kHub, kChannel, &card, key), Check::Valid);
        edited.editText = QStringLiteral("edited!");
        QCOMPARE(checkPost(edited, host.pub, kHub, kChannel, &card, key), Check::BadSignature);

        // Deleted: only the delete's signature is left to check.
        Post gone;
        gone.seq = 7;
        gone.postId = kPostId;
        gone.authorFp = homeFp;
        gone.authorId = QStringLiteral("42");
        gone.deleted = true;
        gone.delTime = kTime + 9;
        gone.delSig = signAct(author.priv, act(host, home, QStringLiteral("delete"), QByteArray(), kTime + 9));
        QCOMPARE(checkPost(gone, host.pub, kHub, kChannel, &card, key), Check::Valid);
        gone.delTime += 1;
        QCOMPARE(checkPost(gone, host.pub, kHub, kChannel, &card, key), Check::BadSignature);
    }

    // What frames are read as: good ones whole, malformed ones left out.
    void parsing() {
        const QString fp(64, QLatin1Char('a'));
        const QJsonObject channel{ { "id", kChannel }, { "name", "lobby" }, { "type", "text" }, { "position", 1 }, { "last", 12 } };
        QJsonObject news = channel;
        news["id"] = QStringLiteral("11111111111111111111111111111111");
        news["name"] = QStringLiteral("news");
        news["type"] = QStringLiteral("announcement");
        news["position"] = 0;
        const QJsonArray hubs{
            QJsonObject{ { "hub", kHub }, { "hostFp", fp }, { "hostAlias", "basalt" }, { "name", "Open\nWorkshop" }, { "servers", 3 },
                         { "members", 214 }, { "joined", true }, { "up", false }, { "since", 1000 },
                         { "channels", QJsonArray{ channel, news, QJsonObject{ { "id", "x" } } } } },
            QJsonObject{ { "hub", kHub }, { "hostFp", fp }, { "name", "Twice" } },
            QJsonObject{ { "hub", "nothex" }, { "hostFp", fp }, { "name", "Bad" } },
            QJsonObject{ { "hub", QStringLiteral("22222222222222222222222222222222") }, { "hostFp", "" }, { "name", "Here" }, { "up", false } } };
        const QVector<Hub> list = parseHubList(hubs);
        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].name, QStringLiteral("Open Workshop"));
        QVERIFY(!list[0].up);
        QCOMPARE(list[0].channels.size(), 2);
        QCOMPARE(list[0].channels[0].name, QStringLiteral("news"));
        QVERIFY(list[0].channels[0].announcement);
        QCOMPARE(list[0].channels[1].last, 12);
        QVERIFY(list[1].hostFp.isEmpty());
        QVERIFY(list[1].up);   // a hub hosted here is always up

        const QString sig = QString::fromLatin1(QByteArray(64, 's').toBase64());
        QJsonObject post{ { "seq", 3 }, { "postId", kPostId }, { "author", QJsonObject{ { "fp", fp }, { "userId", "42" } } },
                          { "time", 5 }, { "stored", 6 }, { "text", "hi" }, { "sig", sig },
                          { "reactions", QJsonArray{ QJsonObject{ { "emoji", QStringLiteral("\U0001F44D") }, { "count", 4 }, { "mine", true } },
                                                     QJsonObject{ { "emoji", "c:12" }, { "count", 1 } },
                                                     QJsonObject{ { "emoji", QStringLiteral("\U0001F44D") }, { "count", 1 } } } } };
        auto parsed = parsePost(post);
        QVERIFY(parsed);
        QCOMPARE(parsed->reactions.size(), 1);
        QVERIFY(parsed->reactions[0].mine);
        QJsonObject noSig = post;
        noSig["sig"] = QStringLiteral("AAAA");
        QVERIFY(!parsePost(noSig));
        QJsonObject badAuthor = post;
        badAuthor["author"] = QJsonObject{ { "fp", "zz" }, { "userId", "42" } };
        QVERIFY(!parsePost(badAuthor));
        const QJsonObject deleted{ { "seq", 4 }, { "postId", kPostId }, { "author", QJsonObject{ { "fp", "" }, { "userId", 9 } } },
                                   { "del", QJsonObject{ { "time", 7 }, { "sig", sig } } }, { "text", "left over" } };
        parsed = parsePost(deleted);
        QVERIFY(parsed && parsed->deleted && parsed->text.isEmpty());
        QCOMPARE(parsed->authorId, QStringLiteral("9"));

        const QJsonObject card{ { "fp", fp }, { "userId", "42" }, { "username", "juno" }, { "displayName", "Juno" },
                                { "avatarHash", QString(64, QLatin1Char('b')) }, { "signPub", QString::fromLatin1(QByteArray(32, 'p').toBase64()) },
                                { "issuedAt", 5 }, { "cardSig", sig } };
        QVERIFY(parseCard(card));
        QJsonObject badName = card;
        badName["username"] = QStringLiteral("ju\nno");
        QVERIFY(!parseCard(badName));
        // Signed fields are taken only as they must be: a display name not clean, a hash not 64 lower hex.
        QJsonObject dirty = card;
        dirty["displayName"] = QStringLiteral("Juno\t");
        QVERIFY(!parseCard(dirty));
        QJsonObject badHash = card;
        badHash["avatarHash"] = QStringLiteral("ABC");
        QVERIFY(!parseCard(badHash));

        QCOMPARE(userIdOf(QJsonValue(QStringLiteral("0"))), QString());
        QCOMPARE(userIdOf(QJsonValue(12.5)), QString());
        QCOMPARE(userIdOf(QJsonValue(12)), QStringLiteral("12"));
        QCOMPARE(errorWord(QJsonValue(QStringLiteral("HOST_OFFLINE"))), QStringLiteral("HOST_OFFLINE"));
        QCOMPARE(errorWord(QJsonValue(QStringLiteral("bad word"))), QString());
        QVERIFY(isEmoji(QStringLiteral("\U0001F44D")));
        QVERIFY(!isEmoji(QStringLiteral("c:1")));
        QVERIFY(!isEmoji(QStringLiteral("abc")));
        QVERIFY(isHexId(newId()));
        QVERIFY(newId() != newId());
    }

    // The members panel's order: this server, the host, then the rest by alias.
    void groups() {
        ServerEntry own{ QString(), QStringLiteral("syntagma"), {}, {}, {}, 62, false, false };
        ServerEntry host{ QString(64, QLatin1Char('b')), QStringLiteral("basalt"), {}, {}, {}, 120, true, false };
        ServerEntry k{ QString(64, QLatin1Char('c')), QStringLiteral("kestrel"), {}, {}, {}, 32, false, false };
        ServerEntry f{ QString(64, QLatin1Char('d')), QStringLiteral("Fernhill"), {}, {}, {}, 1, false, true };
        const auto order = groupOrder({ k, host, f, own }, QString(64, QLatin1Char('e')));
        QCOMPARE(order.size(), 4);
        QCOMPARE(order[0].alias, QStringLiteral("syntagma"));
        QCOMPARE(order[1].alias, QStringLiteral("basalt"));
        QCOMPARE(order[2].alias, QStringLiteral("Fernhill"));
        QCOMPARE(order[3].alias, QStringLiteral("kestrel"));
    }

    // D10 and D11: unread counts, and the badge's palette index the same for one key everywhere.
    void unreadAndBadges() {
        QCOMPARE(unreadCount(12, 9), 3);
        QCOMPARE(unreadCount(9, 12), 0);
        QCOMPARE(unreadCount(0, 0), 0);
        QCOMPARE(unreadCount(100000, 0), 9999);
        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed);
        QCOMPARE(badgePaletteIndex(host.pub), badgePaletteIndex(host.pub));
        QVERIFY(badgePaletteIndex(home.pub) >= 0 && badgePaletteIndex(home.pub) < 8);
        unsigned char h[32];
        crypto_generichash(h, 32, reinterpret_cast<const unsigned char*>(host.pub.constData()), 32, nullptr, 0);
        QCOMPARE(badgePaletteIndex(host.pub), int(h[0] % 8));
    }

    // Review 1, 5, 6, 10 (pure): a count carried apart; a vouched name never passes for a known one; text in UTF-16
    // units; a forged edit or delete is not applied.
    void reviewPure() {
        synapsys::model::Reaction r;
        r.key = QStringLiteral("x");
        r.users = { 1 };
        r.count = 5000;
        QCOMPARE(r.total(), 5000);
        QCOMPARE(r.users.size(), 1);
        r.count = 0;
        QCOMPARE(r.total(), 1);

        const QString fp = QStringLiteral("3f2a") + QString(60, QLatin1Char('0'));
        QCOMPARE(vouchedName(QStringLiteral("quarry"), fp, { QStringLiteral("Syntagma"), QStringLiteral("basalt") }), QStringLiteral("quarry"));
        QCOMPARE(vouchedName(QStringLiteral("Basalt"), fp, { QStringLiteral("Syntagma"), QStringLiteral("basalt") }),
                 QStringLiteral("Basalt (3f2a\u2026)"));
        QCOMPARE(vouchedName(QString(), fp, {}), fp.left(8));

        QVERIFY(textFits(QString(4000, QLatin1Char('a'))));
        QVERIFY(!textFits(QString(4001, QLatin1Char('a'))));
        QString emoji;
        for (int i = 0; i < 2001; ++i) emoji += QStringLiteral("\U0001F600");   // 4002 units, 2001 code points
        QVERIFY(!textFits(emoji));
        QVERIFY(!textFits(QString()));

        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const QString homeFp = fpOf(home.pub);
        const ServerKey key{ home.pub, KeySource::Linked };
        const Card card = vectorCard(home, host, author, homeFp);
        Post p;
        p.seq = 3;
        p.postId = kPostId;
        p.authorFp = homeFp;
        p.authorId = QStringLiteral("42");
        p.time = kTime;
        p.text = QStringLiteral("first");
        p.sig = signAct(author.priv, act(host, home, QStringLiteral("post"), p.text.toUtf8()));
        Verdict v = verifyPost(p, host.pub, kHub, kChannel, { card }, key);
        QCOMPARE(v.check, Check::Valid);
        auto held = merge(std::nullopt, p, v);
        QVERIFY(held && held->second == Check::Valid);

        // A forged edit: the verified words stay.
        Post forgedEdit = p;
        forgedEdit.edited = true;
        forgedEdit.editTime = kTime + 1;
        forgedEdit.editText = QStringLiteral("changed by the host");
        forgedEdit.editSig = QByteArray(64, 'f');
        v = verifyPost(forgedEdit, host.pub, kHub, kChannel, { card }, key);
        QCOMPARE(v.check, Check::Valid);
        QVERIFY(!v.editValid);
        auto after = merge(held, forgedEdit, v);
        QVERIFY(after && after->second == Check::Valid && !after->first.edited && after->first.shownText() == QStringLiteral("first"));

        // A real edit is applied; a forged one after it keeps the real one.
        Post realEdit = p;
        realEdit.edited = true;
        realEdit.editTime = kTime + 2;
        realEdit.editText = QStringLiteral("second");
        realEdit.editSig = signAct(author.priv, act(host, home, QStringLiteral("edit"), QByteArray("second"), kTime + 2));
        held = merge(held, realEdit, verifyPost(realEdit, host.pub, kHub, kChannel, { card }, key));
        QCOMPARE(held->first.shownText(), QStringLiteral("second"));
        after = merge(held, forgedEdit, verifyPost(forgedEdit, host.pub, kHub, kChannel, { card }, key));
        QCOMPARE(after->first.shownText(), QStringLiteral("second"));

        // A forged delete leaves it; a real one takes it away.
        Post del;
        del.seq = 3;
        del.postId = kPostId;
        del.authorFp = homeFp;
        del.authorId = QStringLiteral("42");
        del.deleted = true;
        del.delTime = kTime + 3;
        del.delSig = QByteArray(64, 'd');
        after = merge(held, del, verifyPost(del, host.pub, kHub, kChannel, { card }, key));
        QVERIFY(after && after->first.shownText() == QStringLiteral("second"));
        del.delSig = signAct(author.priv, act(host, home, QStringLiteral("delete"), QByteArray(), kTime + 3));
        QVERIFY(!merge(held, del, verifyPost(del, host.pub, kHub, kChannel, { card }, key)));

        // A post signed by a superseded key verifies against its own card among several (finding 3).
        const Keys older = fromSeed("606162636465666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e7f");
        const Card oldCard = makeCard(home, host.pub, kHub, older.pub, homeFp, QStringLiteral("42"), QStringLiteral("kestrel"),
                                      QStringLiteral("Kestrel"), QString(), kIssued - 1000);
        Post byOld = p;
        byOld.sig = signAct(older.priv, act(host, home, QStringLiteral("post"), p.text.toUtf8()));
        QCOMPARE(verifyPost(byOld, host.pub, kHub, kChannel, { card, oldCard }, key).check, Check::Valid);
        QCOMPARE(verifyPost(byOld, host.pub, kHub, kChannel, { card }, key).check, Check::BadSignature);
    }

    // Review 2, 3, 4a, 4b, 4c, 5, 10 through HubController: a hub hosted here, frames fed in, frames sent recorded.
    void reviewController() {
        const Keys own = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const Keys older = fromSeed("606162636465666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e7f");
        const Keys far = fromSeed("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
        const QString ownFp = fpOf(own.pub), farFp = fpOf(far.pub);
        synapsys::controller::HubController hubs;
        QVector<QPair<quint32, QJsonObject>> sent;
        hubs.setSender([&](quint32 magic, const QJsonObject& body) { sent.append({ magic, body }); return true; });
        QString localName = QStringLiteral("kestrel");
        synapsys::controller::HubController::Identity id;
        id.serverKey = [&] { return own.pub; };
        id.userId = [] { return QStringLiteral("42"); };
        id.username = [] { return QStringLiteral("kestrel"); };
        id.signPrivateKey = [&] { return author.priv; };
        id.signPublicKey = [&] { return author.pub; };
        id.homeName = [] { return QStringLiteral("Syntagma"); };
        id.localMember = [&](const QString& userId) -> std::optional<QPair<QString, QString>> {
            if (userId != QLatin1String("42")) return std::nullopt;
            return qMakePair(localName, QString());
        };
        hubs.setIdentity(id);
        hubs.onConnected();
        QVERIFY(!sent.isEmpty() && sent.last().first == MAGIC_HUB_LIST);
        const QString hub = kHub;
        const QString key = hubKey(QString(), hub);
        const QString other = QStringLiteral("11111111111111111111111111111111");
        const QJsonObject lobby{ { "id", kChannel }, { "name", "lobby" }, { "type", "text" }, { "position", 0 }, { "last", 0 } };
        const QJsonObject side{ { "id", other }, { "name", "side" }, { "type", "text" }, { "position", 1 }, { "last", 0 } };
        hubs.onFrame(MAGIC_HUB_LIST_RESPONSE, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ QJsonObject{
            { "hub", hub }, { "hostFp", "" }, { "name", "Here" }, { "joined", true }, { "channels", QJsonArray{ lobby, side } } } } } });
        QVERIFY(hubs.open(key, kChannel));

        auto cardJson = [](const Card& c) {
            return QJsonObject{ { "fp", c.fp }, { "userId", c.userId }, { "username", c.username }, { "displayName", c.displayName },
                                { "avatarHash", c.avatarHash }, { "signPub", QString::fromLatin1(c.signPub.toBase64()) },
                                { "issuedAt", double(c.issuedAt) }, { "cardSig", QString::fromLatin1(c.cardSig.toBase64()) } };
        };
        auto postJson = [&](int seq, const Keys& signer, const QString& text, const QString& fp = QString(), const QByteArray& serverKey = QByteArray(),
                            const QString& userId = QStringLiteral("42")) {
            const QString postId = QStringLiteral("%1").arg(seq, 32, 16, QLatin1Char('0'));
            const Act a{ own.pub, hub, kChannel, serverKey.isEmpty() ? own.pub : serverKey, userId, QStringLiteral("post"), postId, kTime + seq, text.toUtf8() };
            return QJsonObject{ { "seq", seq }, { "postId", postId }, { "author", QJsonObject{ { "fp", fp.isEmpty() ? ownFp : fp }, { "userId", userId } } },
                                { "time", double(kTime + seq) }, { "stored", double(kTime + seq) }, { "text", text },
                                { "sig", QString::fromLatin1(signAct(signer.priv, a).toBase64()) } };
        };

        // 3: two cards of one member (two signing keys); posts by each verify; the newest card is the one shown.
        const Card newer = makeCard(own, own.pub, hub, author.pub, ownFp, QStringLiteral("42"), QStringLiteral("kestrel"), QString(), QString(), kIssued);
        const Card old = makeCard(own, own.pub, hub, older.pub, ownFp, QStringLiteral("42"), QStringLiteral("kestrel"), QString(), QString(), kIssued - 5000);
        // 5: a server only the host knows, whose reported key is another's: its people never verify, no key shown.
        const Card farCard = makeCard(far, own.pub, hub, far.pub, farFp, QStringLiteral("7"), QStringLiteral("ari"), QString(), QString());
        hubs.onFrame(MAGIC_HUB_MEMBERS_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "total", 2 },
            { "servers", QJsonArray{ QJsonObject{ { "fp", farFp }, { "alias", "Syntagma" }, { "serverKey", QString::fromLatin1(own.pub.toBase64()) },
                                                  { "viaHost", true }, { "iconHash", QString(64, QLatin1Char('c')) } } } },
            { "members", QJsonArray{ cardJson(newer) } } });
        hubs.onFrame(MAGIC_HUB_HISTORY_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "cards", QJsonArray{ cardJson(old), cardJson(farCard) } },
            { "posts", QJsonArray{ postJson(1, older, QStringLiteral("by the old key")), postJson(2, author, QStringLiteral("by the new key")),
                                   postJson(3, far, QStringLiteral("from far"), farFp, far.pub, QStringLiteral("7")) } } });
        QCOMPARE(hubs.checkOf(1), Check::Valid);
        QCOMPARE(hubs.checkOf(2), Check::Valid);
        QVERIFY(hubs.checkOf(3) != Check::Valid);
        const Card* shown = hubs.card(key, ownFp, QStringLiteral("42"));
        QVERIFY(shown && shown->signPub == author.pub);
        QVERIFY(hubs.serverKeyOf(key, farFp).isEmpty());
        QVERIFY(hubs.serverIconOf(key, farFp).isEmpty());
        QCOMPARE(hubs.serverName(key, farFp), QStringLiteral("Syntagma (%1\u2026)").arg(farFp.left(4)));

        // 10: a forged edit event: the verified words stay.
        QJsonObject forged = postJson(2, author, QStringLiteral("by the new key"));
        forged["edit"] = QJsonObject{ { "time", double(kTime + 50) }, { "text", "forged" }, { "sig", QString::fromLatin1(QByteArray(64, 'e').toBase64()) } };
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "edit" }, { "post", forged } });
        for (const Post& p : hubs.posts())
            if (p.seq == 2) QCOMPARE(p.shownText(), QStringLiteral("by the new key"));

        // 4a: a waiting post settled by its postId in an event of another channel.
        QCOMPARE(hubs.post(QStringLiteral("hello")), synapsys::controller::HubController::ActError::None);
        QCOMPARE(hubs.waitingPosts(key, kChannel).size(), 1);
        const QString waitedPostId = hubs.waitingPosts(key, kChannel).first().postId;
        QJsonObject elsewhere = postJson(9, author, QStringLiteral("hello"));
        elsewhere["postId"] = waitedPostId;
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", other }, { "kind", "post" }, { "post", elsewhere } });
        QVERIFY(hubs.waitingPosts(key, kChannel).isEmpty());

        // 4b: a retried post refused NOT_ALLOWED was stored before: gone, history asked again.
        QCOMPARE(hubs.post(QStringLiteral("again")), synapsys::controller::HubController::ActError::None);
        QString opId = hubs.waitingPosts(key, kChannel).first().opId;
        hubs.onFrame(MAGIC_HUB_OP_STATE, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "opId", opId }, { "state", "expired" } });
        QCOMPARE(hubs.waitingPosts(key, kChannel).first().state, WaitingOp::State::Expired);
        hubs.retry(opId);
        opId = hubs.waitingPosts(key, kChannel).first().opId;
        QVERIFY(hubs.waitingPosts(key, kChannel).first().retried);
        const int before = sent.size();
        hubs.onFrame(MAGIC_HUB_OP_RESPONSE, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "opId", opId }, { "error", "NOT_ALLOWED" } });
        QVERIFY(hubs.waitingPosts(key, kChannel).isEmpty());
        QVERIFY(std::any_of(sent.begin() + before, sent.end(), [](const auto& x) { return x.first == MAGIC_HUB_HISTORY; }));

        // 4c, 12: a reaction that expires goes and says so; its mark is taken back.
        QStringList failed;
        connect(&hubs, &synapsys::controller::HubController::actFailed, this, [&](const QString& op, const QString& error) { failed << op + QLatin1Char(':') + error; });
        QCOMPARE(hubs.react(QStringLiteral("%1").arg(1, 32, 16, QLatin1Char('0')), QStringLiteral("\U0001F44D"), true),
                 synapsys::controller::HubController::ActError::None);
        const QString reactOp = sent.last().second.value("opId").toString();
        hubs.onFrame(MAGIC_HUB_OP_STATE, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "opId", reactOp }, { "state", "expired" } });
        QCOMPARE(failed, QStringList{ QStringLiteral("react:EXPIRED") });
        QVERIFY(!hubs.waitingOp(reactOp));

        // 12: taken back while offline: gone here, HUB_UNSEND once connected.
        QCOMPARE(hubs.post(QStringLiteral("offline")), synapsys::controller::HubController::ActError::None);
        opId = hubs.waitingPosts(key, kChannel).first().opId;
        hubs.onDisconnected();
        hubs.unsend(opId);
        QVERIFY(hubs.waitingPosts(key, kChannel).isEmpty());
        sent.clear();
        hubs.onConnected();
        QVERIFY(std::any_of(sent.begin(), sent.end(), [&](const auto& x) { return x.first == MAGIC_HUB_UNSEND && x.second.value("opId").toString() == opId; }));

        // 6: posts counted in UTF-16 units.
        QCOMPARE(hubs.post(QString(4001, QLatin1Char('a'))), synapsys::controller::HubController::ActError::TooLong);

        // 2: this server's member in a hub hosted elsewhere must match the roster, else the card is refused.
        const Keys basalt = fromSeed("a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbcbdbebf");
        const QString basaltFp = fpOf(basalt.pub);
        auto& peers = synapsys::network::PlexusPeersStore::instance();
        peers.open(QString(32, QLatin1Char('B')), QByteArray(32, 'm'));
        peers.applyPeers(synapsys::network::PlexusPeersStore::parsePeers(QJsonArray{ QJsonObject{
            { "alias", "basalt" }, { "fingerprint", basaltFp }, { "serverKey", QString::fromLatin1(basalt.pub.toBase64()) }, { "up", true },
            { "dm", true }, { "logForked", false }, { "maxFileMb", 0 }, { "name", "basalt" } } }));
        const QString away = QStringLiteral("22222222222222222222222222222222");
        hubs.onFrame(MAGIC_HUB_LIST_RESPONSE, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{
            QJsonObject{ { "hub", hub }, { "hostFp", "" }, { "name", "Here" }, { "joined", true }, { "channels", QJsonArray{ lobby, side } } },
            QJsonObject{ { "hub", away }, { "hostFp", basaltFp }, { "name", "Away" }, { "joined", true }, { "up", true },
                         { "channels", QJsonArray{ lobby } } } } } });
        const QString awayKey = hubKey(basaltFp, away);
        QVERIFY(hubs.open(awayKey, kChannel));
        const Card mine = makeCard(own, basalt.pub, away, author.pub, ownFp, QStringLiteral("42"), QStringLiteral("kestrel"), QString(), QString());
        hubs.onFrame(MAGIC_HUB_HISTORY_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", basaltFp }, { "hub", away }, { "channel", kChannel },
            { "more", false }, { "cards", QJsonArray{ cardJson(mine) } }, { "posts", QJsonArray() } });
        localName = QStringLiteral("kestrel");
        QVERIFY(hubs.card(awayKey, ownFp, QStringLiteral("42")));
        localName = QStringLiteral("someone-else");
        hubs.peersChanged();   // checks again
        QVERIFY(!hubs.card(awayKey, ownFp, QStringLiteral("42")));
        QVERIFY(hubs.card(key, ownFp, QStringLiteral("42")));   // a hub hosted here: the roster check does not apply
        peers.close();
    }

    // D12: waiting acts and read positions through the sealed file and back; a wrong key opens nothing.
    void storeRoundTrip() {
        const QString account(32, QLatin1Char('A'));
        const QByteArray key(32, 'k');
        synapsys::controller::hub::HubStore::Contents c;
        c.reads.insert(channelKey(QString(), kHub, kChannel), 12);
        c.reads.insert(channelKey(QString(64, QLatin1Char('f')), kHub, kChannel), 3);
        c.reads.insert(QStringLiteral("bad/key"), 1);
        WaitingOp op;
        op.hostFp = QString(64, QLatin1Char('f'));
        op.hub = kHub;
        op.channel = kChannel;
        op.opId = newId();
        op.op = QStringLiteral("post");
        op.postId = newId();
        op.timeMs = kTime;
        op.text = QStringLiteral("Saturday is fine for me.");
        op.sig = QByteArray(64, 's');
        op.state = WaitingOp::State::Queued;
        op.queuedMs = kTime;
        WaitingOp expired = op;
        expired.opId = newId();
        expired.state = WaitingOp::State::Expired;
        WaitingOp broken = op;
        broken.opId = QStringLiteral("nope");
        c.waiting = { op, expired, broken };

        QVERIFY(synapsys::controller::hub::HubStore::save(account, key, c));
        const auto back = synapsys::controller::hub::HubStore::load(account, key);
        QCOMPARE(back.reads.size(), 2);
        QCOMPARE(back.reads.value(channelKey(QString(), kHub, kChannel)), 12);
        QCOMPARE(back.waiting.size(), 2);
        QCOMPARE(back.waiting[0].text, op.text);
        QCOMPARE(back.waiting[0].state, WaitingOp::State::Queued);
        QCOMPARE(back.waiting[1].state, WaitingOp::State::Expired);
        QCOMPARE(back.waiting[0].sig, op.sig);

        // Sealed: the words are nowhere in the file, and another key opens nothing.
        QFile file(synapsys::controller::hub::HubStore::pathFor(account));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("Saturday"));
        file.close();
        QVERIFY(synapsys::controller::hub::HubStore::load(account, QByteArray(32, 'x')).waiting.isEmpty());

        // Nothing to keep: no file.
        QVERIFY(synapsys::controller::hub::HubStore::save(account, key, {}));
        QVERIFY(!QFile::exists(synapsys::controller::hub::HubStore::pathFor(account)));

        // The op's frame body.
        const QJsonObject body = opBody(op);
        QCOMPARE(body.value("text").toString(), op.text);
        QVERIFY(!body.contains("emoji"));
        QCOMPARE(QByteArray::fromBase64(body.value("sig").toString().toLatin1()), op.sig);
    }
};

QTEST_GUILESS_MAIN(TestHub)
#include "tst_hub.moc"
