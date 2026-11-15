/**
 * @file tst_hub.cpp
 * @brief Plexus Hub on the client (17g-5): the signing vectors shared with the server (workbench 17G5-VECTORS.md),
 *        card and post checks with the server keys of D5 (own, linked, vouched for by the host, failing), what frames
 *        are read as, the waiting store's round trip and unread counts. 17g-6a: the protocol 65 vectors (17G6A-VECTORS.md),
 *        ranks and what each may do, threads, pins and removed posts as read and held, and the new acts' frames.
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

        Act bad = act(host, home, QStringLiteral("bogus"), text);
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

    // --- 17g-6a ------------------------------------------------------------------------------------------------

    // The protocol 65 acts: payload, its hash, the message bytes for two of them, and the signature of each.
    void vectors65_data() {
        QTest::addColumn<QString>("op");
        QTest::addColumn<QByteArray>("payload");
        QTest::addColumn<QByteArray>("hash");
        QTest::addColumn<QByteArray>("sig");
        QTest::newRow("reply") << "reply" << hex("666564636261393837363534333231306665646362613938373635343332313061207265706c7920c3bc")
            << QByteArray("1b1a5e3b712f858138e3649602e519ca96a12abb74717f212ece1d40719c08f4")
            << QByteArray("7d2bf78792fb5418dfa7051bbaae8c9f06f375aa4883b49e6f5a1e46558a07ad8a5bfdd72feb426a5d2999719a2a0630128a1aadd8f6df55775084619c2dc401");
        QTest::newRow("remove") << "remove" << QByteArray()
            << QByteArray("0e5751c026e543b2e8ab2eb06099daa1d1e5df47778f7787faab45cdf12fe3a8")
            << QByteArray("5fa55e7e6294be27ce73f6735036a036a3f3e6f0bae9eaafd41c30e090c94c9c99aeaf6d1c29579ca42f56358eef306a36e4f5c82036a9c2a4f03dace909b400");
        QTest::newRow("pin") << "pin" << QByteArray()
            << QByteArray("0e5751c026e543b2e8ab2eb06099daa1d1e5df47778f7787faab45cdf12fe3a8")
            << QByteArray("3761543b8c651a78afdc7dfa7d47e58ff0db3c5fb5ceae4f32325f65782b2f5b3a422f0ba761663123531f1b3cfe48e57d66bc3e6de2f2e1fbde7f51edab380f");
        QTest::newRow("unpin") << "unpin" << QByteArray()
            << QByteArray("0e5751c026e543b2e8ab2eb06099daa1d1e5df47778f7787faab45cdf12fe3a8")
            << QByteArray("5138fd61dcbc7b95dc667d0267dd4c152ac50dc9bf8a6e30aae8a6f238371bd0aa056807ca973831e46c75e9d2f78637fae7d31300e695634601481abd6ed302");
        QTest::newRow("role") << "role" << QByteArray("9d24e2eeaf27c2a088a564a32fc03a882dcd9804dbc0d03a119491e54ba0c933:7:moderator")
            << QByteArray("833aec21eb1a962177938e0898625a26e6b458a09027ebd803f40e15dd2c64fb")
            << QByteArray("134542c8dc7835cbabc75e109c52b1b12b01ea8ae9a880c30f40531204f8fa0cc5aa83b87aeeccf500cf27b6aeb2059763faabc3453802dba686a7594565780f");
        QTest::newRow("kick") << "kick" << QByteArray("9d24e2eeaf27c2a088a564a32fc03a882dcd9804dbc0d03a119491e54ba0c933:7")
            << QByteArray("a8d773504842ee608c81988330488cfdd71ddcd7b75f055aac24fef204d3120a")
            << QByteArray("f195b7e19b1c12797794c39aa6f83b837f192e13f3047d7b9763140f6f736156aafdb9d6b611ca48ccaf6fd208272db69a72711fadefcbbd5b04d2af9b2de503");
        QTest::newRow("ban") << "ban" << QByteArray("9d24e2eeaf27c2a088a564a32fc03a882dcd9804dbc0d03a119491e54ba0c933:7:1")
            << QByteArray("de55e31df9d105e4a22336e4df046f850741a8da7176d9bc644302df969fd153")
            << QByteArray("029d4f6ba592a54c244e16804094ef0d1eaab3e2cdffbea1de5a419ae566e74bd1481e3afd3ac4ecc372fd0c1d0e17502c2c5aa2f824d87eaed2b9c90c3be100");
        QTest::newRow("unban") << "unban" << QByteArray("9d24e2eeaf27c2a088a564a32fc03a882dcd9804dbc0d03a119491e54ba0c933:7")
            << QByteArray("a8d773504842ee608c81988330488cfdd71ddcd7b75f055aac24fef204d3120a")
            << QByteArray("3e514d50d4da4d90ce738ec853784b57dcd3ca632033a5b23630efabc75f5d136d1b50f68d9b0bf8e41c30b6a16b2352ac45cbc6748aa45e34e3032c1dd02009");
        QTest::newRow("channel add") << "channel" << QByteArray("add\n\nannouncement\n\nnews")
            << QByteArray("f74cf88b842e5bf7377926f8a0ac4b14b7196aafb3bdf74a04f2e20649cacd8c")
            << QByteArray("4015d138975bcf4d2b7b351468171211a18dca1cf808b2e2eaff440d67b4614298d9695aa31094add4bffc8e3b40821cfeffd4413d64832eea9020795c903a09");
        QTest::newRow("channel rename") << "channel" << QByteArray("rename\n0123456789abcdef0123456789abcdef\n\n\nlobby-2")
            << QByteArray("bd7129f8d64491d1c6d1e299253f271aecd01acd9fef89440bf7a90abc9a0919")
            << QByteArray("afa8f413437fdd9f055ced878af65d0185eb6d0469b4af4c771b3cf77fa4c921397cdaadae67a1261afda28a7bf611831112e29f8603de5f8457bf72cec51109");
    }
    void vectors65() {
        QFETCH(QString, op);
        QFETCH(QByteArray, payload);
        QFETCH(QByteArray, hash);
        QFETCH(QByteArray, sig);
        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const QString opId = QStringLiteral("0f1e2d3c4b5a69788796a5b4c3d2e1f0");
        const QString target = fpOf(host.pub);

        // The waiting act as the client makes it: its payload is the vector's.
        WaitingOp w;
        w.hub = kHub;
        w.op = op;
        w.opId = opId;
        w.timeMs = kTime;
        if (isHubAct(op)) {
            w.channel = kHub;
            w.postId = opId;
        } else {
            w.channel = kChannel;
            w.postId = op == QLatin1String("reply") ? QStringLiteral("aabbccddeeff00112233445566778899") : kPostId;
        }
        if (op == QLatin1String("reply")) {
            w.thread = kPostId;
            w.text = QStringLiteral("a reply ü");
        }
        w.targetFp = target;
        w.targetId = QStringLiteral("7");
        w.role = QStringLiteral("moderator");
        w.removePosts = true;
        if (op == QLatin1String("channel")) {
            const bool add = payload.startsWith("add");
            w.sub = add ? QStringLiteral("add") : QStringLiteral("rename");
            w.targetChannel = add ? QString() : kChannel;
            w.type = add ? QStringLiteral("announcement") : QString();
            w.name = add ? QStringLiteral("news") : QStringLiteral("lobby-2");
        }
        QCOMPARE(payloadFor(w), payload);
        QCOMPARE(payloadHash(payload).toHex(), hash);

        const Act a{ host.pub, kHub, w.channel, home.pub, QStringLiteral("42"), op, w.postId, kTime, payload };
        QCOMPARE(signAct(author.priv, a).toHex(), sig);
        QVERIFY(verifyAct(author.pub, a, hex(sig.constData())));
        if (op == QLatin1String("reply"))
            QCOMPARE(actMessage(a).toHex(), QByteArray("53796e61705359532f706c657875732f6875622f706f73742f76310000002003a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b80000002030303131323233333434353536363737383839396161626263636464656566660000002030313233343536373839616263646566303132333435363738396162636465660000002029acbae141bccaf0b22e1a94d34d0bc7361e526d0bfe12c89794bc9322966dd7000000023432000000057265706c790000002061616262636364646565666630303131323233333434353536363737383839390000000d31373637323235363031303030000000201b1a5e3b712f858138e3649602e519ca96a12abb74717f212ece1d40719c08f4"));
        if (op == QLatin1String("role"))
            QCOMPARE(actMessage(a).toHex(), QByteArray("53796e61705359532f706c657875732f6875622f706f73742f76310000002003a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b80000002030303131323233333434353536363737383839396161626263636464656566660000002030303131323233333434353536363737383839396161626263636464656566660000002029acbae141bccaf0b22e1a94d34d0bc7361e526d0bfe12c89794bc9322966dd700000002343200000004726f6c650000002030663165326433633462356136393738383739366135623463336432653166300000000d3137363732323536303130303000000020833aec21eb1a962177938e0898625a26e6b458a09027ebd803f40e15dd2c64fb"));

        // The frame the act goes in: the wire table's fields, read back the same from the hub file.
        const QJsonObject body = opBody(w);
        QCOMPARE(body.value("op").toString(), op);
        if (op == QLatin1String("reply")) QCOMPARE(body.value("thread").toString(), kPostId);
        if (op == QLatin1String("role")) {
            QCOMPARE(body.value("target").toObject().value("fp").toString(), target);
            QCOMPARE(body.value("target").toObject().value("userId").toString(), QStringLiteral("7"));
            QCOMPARE(body.value("role").toString(), QStringLiteral("moderator"));
        }
        if (op == QLatin1String("ban")) QVERIFY(body.value("removePosts").isBool() && body.value("removePosts").toBool());
        if (op == QLatin1String("channel")) {
            QCOMPARE(body.value("sub").toString(), w.sub);
            QCOMPARE(body.contains("target"), w.sub != QLatin1String("add"));
            if (w.sub == QLatin1String("rename")) QCOMPARE(body.value("target").toString(), kChannel);
            QVERIFY(!body.contains("position"));
        }
        w.hostFp = target;
        w.sig = hex(sig.constData());
        const QVector<WaitingOp> back = waitingFromJson(waitingToJson({ w }));
        QCOMPARE(back.size(), 1);
        QCOMPARE(payloadFor(back.first()), payload);
    }

    // The vectors' failing cases.
    void vectors65Failures() {
        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const QString opId = QStringLiteral("0f1e2d3c4b5a69788796a5b4c3d2e1f0");
        const QString fp = fpOf(host.pub);
        const auto hubAct = [&](const QString& op, const QByteArray& payload, const QString& channel) {
            return Act{ host.pub, kHub, channel, home.pub, QStringLiteral("42"), op, opId, kTime, payload };
        };
        const QByteArray roleSig = hex("134542c8dc7835cbabc75e109c52b1b12b01ea8ae9a880c30f40531204f8fa0cc5aa83b87aeeccf500cf27b6aeb2059763faabc3453802dba686a7594565780f");
        QVERIFY(verifyAct(author.pub, hubAct(QStringLiteral("role"), (fp + QStringLiteral(":7:moderator")).toUtf8(), kHub), roleSig));
        QVERIFY(!verifyAct(author.pub, hubAct(QStringLiteral("role"), (fp + QStringLiteral(":7:admin")).toUtf8(), kHub), roleSig));
        QVERIFY(!verifyAct(author.pub, hubAct(QStringLiteral("role"), (fp + QStringLiteral(":7:moderator")).toUtf8(), kChannel), roleSig));
        const QByteArray banSig = hex("029d4f6ba592a54c244e16804094ef0d1eaab3e2cdffbea1de5a419ae566e74bd1481e3afd3ac4ecc372fd0c1d0e17502c2c5aa2f824d87eaed2b9c90c3be100");
        QVERIFY(!verifyAct(author.pub, hubAct(QStringLiteral("ban"), (fp + QStringLiteral(":7:0")).toUtf8(), kHub), banSig));

        const auto postAct = [&](const QString& op, const QString& postId, const QByteArray& payload) {
            return Act{ host.pub, kHub, kChannel, home.pub, QStringLiteral("42"), op, postId, kTime, payload };
        };
        const QByteArray pinSig = hex("3761543b8c651a78afdc7dfa7d47e58ff0db3c5fb5ceae4f32325f65782b2f5b3a422f0ba761663123531f1b3cfe48e57d66bc3e6de2f2e1fbde7f51edab380f");
        QVERIFY(!verifyAct(author.pub, postAct(QStringLiteral("unpin"), kPostId, QByteArray()), pinSig));
        const QByteArray removeSig = hex("5fa55e7e6294be27ce73f6735036a036a3f3e6f0bae9eaafd41c30e090c94c9c99aeaf6d1c29579ca42f56358eef306a36e4f5c82036a9c2a4f03dace909b400");
        QVERIFY(!verifyAct(author.pub, postAct(QStringLiteral("delete"), kPostId, QByteArray()), removeSig));
        const QString replyId = QStringLiteral("aabbccddeeff00112233445566778899");
        const QByteArray replySig = hex("7d2bf78792fb5418dfa7051bbaae8c9f06f375aa4883b49e6f5a1e46558a07ad8a5bfdd72feb426a5d2999719a2a0630128a1aadd8f6df55775084619c2dc401");
        QVERIFY(!verifyAct(author.pub, postAct(QStringLiteral("reply"), replyId, (replyId + QStringLiteral("a reply ü")).toUtf8()), replySig));

        // A reply post verifies as a reply (op reply, root + text), never as a post.
        const Card card = vectorCard(home, host, author, fpOf(home.pub));
        Post reply;
        reply.seq = 1;
        reply.postId = replyId;
        reply.authorFp = fpOf(home.pub);
        reply.authorId = QStringLiteral("42");
        reply.time = kTime;
        reply.thread = kPostId;
        reply.text = QStringLiteral("a reply ü");
        reply.sig = replySig;
        const ServerKey key{ home.pub, KeySource::Linked };
        QCOMPARE(checkPost(reply, host.pub, kHub, kChannel, &card, key), Check::Valid);
        QCOMPARE(verifyPost(reply, host.pub, kHub, kChannel, { card }, key).check, Check::Valid);
        Post asPost = reply;
        asPost.thread.clear();
        QCOMPARE(checkPost(asPost, host.pub, kHub, kChannel, &card, key), Check::BadSignature);
        Post moved = reply;
        moved.thread = QStringLiteral("11111111111111111111111111111111");
        QCOMPARE(checkPost(moved, host.pub, kHub, kChannel, &card, key), Check::BadSignature);
    }

    // E1, E2: ranks and what each may do on whom; the client offers only these.
    void ranks() {
        QCOMPARE(rankOf(QStringLiteral("owner")), std::optional<Rank>(Rank::Owner));
        QCOMPARE(rankOf(QStringLiteral("moderator")), std::optional<Rank>(Rank::Moderator));
        QVERIFY(!rankOf(QStringLiteral("Admin")));
        QCOMPARE(rankWord(Rank::Admin), QStringLiteral("admin"));

        using R = Rank;
        // Pins: moderators and up.
        QVERIFY(!mayPin(R::Member));
        QVERIFY(mayPin(R::Moderator) && mayPin(R::Owner));
        // Taking posts down and members out: lower ranks only.
        QVERIFY(mayRemovePost(R::Moderator, R::Member));
        QVERIFY(!mayRemovePost(R::Moderator, R::Moderator));
        QVERIFY(!mayRemovePost(R::Moderator, R::Admin));
        QVERIFY(mayRemovePost(R::Admin, R::Moderator));
        QVERIFY(!mayRemovePost(R::Member, R::Member));
        QVERIFY(mayKick(R::Moderator, R::Member) && !mayKick(R::Moderator, R::Moderator) && !mayKick(R::Admin, R::Owner));
        // Bans: admins and up.
        QVERIFY(!mayBan(R::Moderator, R::Member));
        QVERIFY(mayBan(R::Admin, R::Moderator) && !mayBan(R::Admin, R::Admin) && mayBan(R::Owner, R::Admin));
        // Ranks: admins make and unmake moderators; the owner admins too; nobody the owner.
        QVERIFY(maySetRank(R::Admin, R::Member, R::Moderator));
        QVERIFY(maySetRank(R::Admin, R::Moderator, R::Member));
        QVERIFY(!maySetRank(R::Admin, R::Member, R::Admin));
        QVERIFY(!maySetRank(R::Admin, R::Admin, R::Member));
        QVERIFY(maySetRank(R::Owner, R::Member, R::Admin));
        QVERIFY(maySetRank(R::Owner, R::Admin, R::Moderator));
        QVERIFY(!maySetRank(R::Owner, R::Admin, R::Owner));
        QVERIFY(!maySetRank(R::Moderator, R::Member, R::Moderator));
        QVERIFY(!maySetRank(R::Owner, R::Moderator, R::Moderator));
        QVERIFY(mayAdminister(R::Admin) && !mayAdminister(R::Moderator));

        // The members list's roles: one owner believed, members not listed, bounded.
        const QString fp(64, QLatin1Char('a'));
        QJsonArray roles{ QJsonObject{ { "fp", fp }, { "userId", "1" }, { "role", "owner" } },
                          QJsonObject{ { "fp", fp }, { "userId", "2" }, { "role", "owner" } },
                          QJsonObject{ { "fp", fp }, { "userId", "3" }, { "role", "admin" } },
                          QJsonObject{ { "fp", fp }, { "userId", "4" }, { "role", "moderator" } },
                          QJsonObject{ { "fp", fp }, { "userId", "5" }, { "role", "member" } },
                          QJsonObject{ { "fp", "nope" }, { "userId", "6" }, { "role", "admin" } } };
        for (int i = 0; i < 100; ++i) roles.append(QJsonObject{ { "fp", fp }, { "userId", QString::number(100 + i) }, { "role", "moderator" } });
        const auto held = parseRoleList(roles);
        QCOMPARE(held.value(memberKey(fp, "1")), Rank::Owner);
        QVERIFY(!held.contains(memberKey(fp, "2")));
        QCOMPARE(held.value(memberKey(fp, "3")), Rank::Admin);
        QVERIFY(!held.contains(memberKey(fp, "5")));
        QVERIFY(held.size() <= kRoleHoldersMax + 1);

        const Roles r = parseRoles(QJsonObject{ { "roles", QJsonArray{ roles.at(2) } },
            { "bans", QJsonArray{ QJsonObject{ { "fp", fp }, { "userId", "9" }, { "by", QJsonObject{ { "fp", fp }, { "userId", "3" } } }, { "at", 1000 } },
                                  QJsonObject{ { "fp", fp }, { "userId", "9" } }, QJsonObject{ { "fp", "x" }, { "userId", "9" } } } } });
        QCOMPARE(r.bans.size(), 1);
        QCOMPARE(r.bans.first().byId, QStringLiteral("3"));
        QCOMPARE(r.bans.first().at, 1000);
        QCOMPARE(r.bansTotal, 1);
        QCOMPARE(parseRoles(QJsonObject{ { "bansTotal", 812 } }).bansTotal, 812);
    }

    // Threads, pins and removed posts as read: replies name their root, roots their count; a removed post keeps nothing.
    void parsing65() {
        const QString fp(64, QLatin1Char('a'));
        const QJsonObject author{ { "fp", fp }, { "userId", "7" } };
        const QString sig = QString::fromLatin1(QByteArray(64, 's').toBase64());
        QJsonObject root{ { "seq", 3 }, { "postId", kPostId }, { "author", author }, { "time", 1000 }, { "stored", 1001 }, { "text", "root" },
                          { "sig", sig }, { "replies", QJsonObject{ { "count", 4 }, { "last", 5000 } } }, { "pinned", true } };
        auto p = parsePost(root);
        QVERIFY(p && !p->isReply() && p->replies == 4 && p->repliesLast == 5000 && p->pinned);
        root["thread"] = QJsonValue::Null;   // a main post's thread as history writes it
        p = parsePost(root);
        QVERIFY(p && !p->isReply());
        root.remove("thread");

        QJsonObject reply = root;
        reply["postId"] = QStringLiteral("aabbccddeeff00112233445566778899");
        reply["thread"] = kPostId;
        p = parsePost(reply);
        QVERIFY(p && p->isReply() && p->replies == 0 && !p->pinned);   // a reply is never a root nor pinned
        reply["thread"] = reply["postId"];
        QVERIFY(!parsePost(reply));                                      // nor its own root
        reply["thread"] = QStringLiteral("NOTHEX");
        QVERIFY(!parsePost(reply));

        QJsonObject removed{ { "seq", 4 }, { "postId", kPostId }, { "author", author },
                             { "removed", QJsonObject{ { "time", 2000 }, { "by", author } } }, { "pinned", true } };
        p = parsePost(removed);
        QVERIFY(p && p->removed && !p->pinned && p->text.isEmpty() && p->sig.isEmpty());

        // Waiting acts of protocol 65 read back only whole: a reply needs its root, a member act its target.
        WaitingOp w;
        w.hostFp = fp;
        w.hub = kHub;
        w.channel = kHub;
        w.opId = newId();
        w.postId = w.opId;
        w.op = QStringLiteral("kick");
        w.sig = QByteArray(64, 's');
        w.targetFp = fp;
        w.targetId = QStringLiteral("7");
        QCOMPARE(waitingFromJson(waitingToJson({ w })).size(), 1);
        WaitingOp noTarget = w;
        noTarget.targetFp = QStringLiteral("short");
        QCOMPARE(waitingFromJson(waitingToJson({ noTarget })).size(), 0);
        WaitingOp wrongPost = w;
        wrongPost.postId = newId();
        QCOMPARE(waitingFromJson(waitingToJson({ wrongPost })).size(), 0);
        WaitingOp owner = w;
        owner.op = QStringLiteral("role");
        owner.role = QStringLiteral("owner");
        QCOMPARE(waitingFromJson(waitingToJson({ owner })).size(), 0);
        WaitingOp orphan = w;
        orphan.op = QStringLiteral("reply");
        orphan.channel = kChannel;
        orphan.postId = newId();
        orphan.text = QStringLiteral("hi");
        QCOMPARE(waitingFromJson(waitingToJson({ orphan })).size(), 0);
        orphan.thread = kPostId;
        QCOMPARE(waitingFromJson(waitingToJson({ orphan })).size(), 1);
        QVERIFY(orphan.shown() && !w.shown());
    }

    // Through HubController: ranks from the members list and events, what is offered, threads and pins, removed posts
    // gone, replies never moving the channel, HUB_OUT.
    void controller65() {
        const Keys own = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const Keys mod = fromSeed("606162636465666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e7f");
        const QString ownFp = fpOf(own.pub);
        synapsys::controller::HubController hubs;
        QVector<QPair<quint32, QJsonObject>> sent;
        hubs.setSender([&](quint32 magic, const QJsonObject& body) { sent.append({ magic, body }); return true; });
        synapsys::controller::HubController::Identity id;
        id.serverKey = [&] { return own.pub; };
        id.userId = [] { return QStringLiteral("42"); };
        id.username = [] { return QStringLiteral("kestrel"); };
        id.signPrivateKey = [&] { return author.priv; };
        id.signPublicKey = [&] { return author.pub; };
        id.homeName = [] { return QStringLiteral("Syntagma"); };
        hubs.setIdentity(id);
        hubs.onConnected();
        const QString hub = kHub, key = hubKey(QString(), hub);
        const QString news = QStringLiteral("11111111111111111111111111111111");
        const QJsonObject lobby{ { "id", kChannel }, { "name", "lobby" }, { "type", "text" }, { "position", 0 }, { "last", 10 } };
        const QJsonObject announce{ { "id", news }, { "name", "news" }, { "type", "announcement" }, { "position", 1 }, { "last", 0 } };
        hubs.onFrame(MAGIC_HUB_LIST_RESPONSE, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ QJsonObject{
            { "hub", hub }, { "hostFp", "" }, { "name", "Here" }, { "joined", true }, { "channels", QJsonArray{ lobby, announce } } } } } });
        QVERIFY(hubs.open(key, kChannel));

        auto cardJson = [](const Card& c) {
            return QJsonObject{ { "fp", c.fp }, { "userId", c.userId }, { "username", c.username }, { "displayName", c.displayName },
                                { "avatarHash", c.avatarHash }, { "signPub", QString::fromLatin1(c.signPub.toBase64()) },
                                { "issuedAt", double(c.issuedAt) }, { "cardSig", QString::fromLatin1(c.cardSig.toBase64()) } };
        };
        const Card me = makeCard(own, own.pub, hub, author.pub, ownFp, QStringLiteral("42"), QStringLiteral("kestrel"), QString(), QString());
        const Card modCard = makeCard(own, own.pub, hub, mod.pub, ownFp, QStringLiteral("8"), QStringLiteral("mod"), QString(), QString());
        auto members = [&](const QJsonArray& roles) {
            hubs.onFrame(MAGIC_HUB_MEMBERS_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "total", 2 },
                { "roles", roles }, { "members", QJsonArray{ cardJson(me), cardJson(modCard) } } });
        };
        members(QJsonArray{ QJsonObject{ { "fp", ownFp }, { "userId", "8" }, { "role", "moderator" } } });
        QCOMPARE(hubs.myRank(key), Rank::Member);
        QCOMPARE(hubs.rankOf(key, ownFp, QStringLiteral("8")), Rank::Moderator);
        QCOMPARE(hubs.rankOf(key, QString(), QStringLiteral("8")), Rank::Moderator);   // this server's fp read as "this server"
        QVERIFY(!hubs.mayPost(key, news));
        QVERIFY(!hubs.mayEditChannels(key));

        auto postJson = [&](int seq, const Keys& signer, const QString& userId, const QString& text, const QString& thread = QString()) {
            const QString postId = QStringLiteral("%1").arg(seq + (thread.isEmpty() ? 0 : 500), 32, 16, QLatin1Char('0'));
            const Act a{ own.pub, hub, kChannel, own.pub, userId, thread.isEmpty() ? QStringLiteral("post") : QStringLiteral("reply"), postId,
                         kTime + seq, (thread + text).toUtf8() };
            QJsonObject o{ { "seq", seq }, { "postId", postId }, { "author", QJsonObject{ { "fp", ownFp }, { "userId", userId } } },
                           { "time", double(kTime + seq) }, { "stored", double(kTime + seq) }, { "text", text },
                           { "sig", QString::fromLatin1(signAct(signer.priv, a).toBase64()) } };
            if (!thread.isEmpty()) o["thread"] = thread;
            return o;
        };
        QJsonObject root = postJson(9, mod, QStringLiteral("8"), QStringLiteral("a root"));
        root["replies"] = QJsonObject{ { "count", 1 }, { "last", double(kTime + 50) } };
        QJsonObject gone = postJson(10, author, QStringLiteral("42"), QStringLiteral("x"));
        gone["removed"] = QJsonObject{ { "time", double(kTime + 60) } };
        hubs.onFrame(MAGIC_HUB_HISTORY_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ gone, root, postJson(8, author, QStringLiteral("42"), QStringLiteral("mine")) } } });
        QCOMPARE(hubs.checkOf(9), Check::Valid);
        QCOMPARE(hubs.posts().size(), 2);   // the removed one is not held, as a deleted one is not
        const QString rootId = root.value("postId").toString();

        // A member offers nothing on a moderator's post, nor pins; own posts keep Delete.
        QCOMPARE(hubs.removeOther(rootId), synapsys::controller::HubController::ActError::NotAllowed);
        QCOMPARE(hubs.setPinned(rootId, true), synapsys::controller::HubController::ActError::NotAllowed);
        QCOMPARE(hubs.kick(key, ownFp, QStringLiteral("8")), synapsys::controller::HubController::ActError::NotAllowed);

        // Made admin by a role event: the announcement channel opens, the moderator may be taken out, the post down.
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "role" },
                                                   { "target", QJsonObject{ { "fp", ownFp }, { "userId", "42" } } }, { "role", "admin" } });
        QCOMPARE(hubs.myRank(key), Rank::Admin);
        QVERIFY(hubs.mayPost(key, news));
        QVERIFY(hubs.mayEditChannels(key));
        sent.clear();
        QCOMPARE(hubs.removeOther(rootId), synapsys::controller::HubController::ActError::None);
        QCOMPARE(sent.last().second.value("op").toString(), QStringLiteral("remove"));
        QCOMPARE(hubs.setPinned(rootId, true), synapsys::controller::HubController::ActError::None);
        QCOMPARE(hubs.ban(key, QString(), QStringLiteral("8"), true), synapsys::controller::HubController::ActError::None);
        const QJsonObject ban = sent.last().second;
        QCOMPARE(ban.value("channel").toString(), hub);
        QCOMPARE(ban.value("postId").toString(), ban.value("opId").toString());
        QCOMPARE(ban.value("target").toObject().value("fp").toString(), ownFp);   // this server's people by its fingerprint on the wire
        const WaitingOp* banAct = hubs.waitingOp(ban.value("opId").toString());
        QVERIFY(banAct);
        const Act signedBan{ own.pub, hub, hub, own.pub, QStringLiteral("42"), QStringLiteral("ban"), banAct->opId, banAct->timeMs,
                             (ownFp + QStringLiteral(":8:1")).toUtf8() };
        QVERIFY(verifyAct(author.pub, signedBan, banAct->sig));
        // An admin makes moderators, never admins; never acts on itself.
        QCOMPARE(hubs.setRank(key, ownFp, QStringLiteral("8"), Rank::Admin), synapsys::controller::HubController::ActError::NotAllowed);
        QCOMPARE(hubs.setRank(key, ownFp, QStringLiteral("8"), Rank::Member), synapsys::controller::HubController::ActError::None);
        QCOMPARE(hubs.kick(key, QString(), QStringLiteral("42")), synapsys::controller::HubController::ActError::NotAllowed);
        QCOMPARE(hubs.channelAct(key, QStringLiteral("rename"), kChannel, QStringLiteral("lobby\n2"), QString(), -1),
                 synapsys::controller::HubController::ActError::None);
        QCOMPARE(sent.last().second.value("name").toString(), QStringLiteral("lobby 2"));   // cleaned before it is signed

        // A failed member act says so and goes.
        QStringList failed;
        connect(&hubs, &synapsys::controller::HubController::actFailed, this, [&](const QString& op, const QString& error) { failed << op + QLatin1Char(':') + error; });
        hubs.onFrame(MAGIC_HUB_OP_STATE, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "opId", ban.value("opId") }, { "state", "refused" }, { "error", "NOT_ALLOWED" } });
        QCOMPARE(failed, QStringList{ QStringLiteral("ban:NOT_ALLOWED") });
        QVERIFY(!hubs.waitingOp(ban.value("opId").toString()));

        // The thread: its page, a reply event with the root's new count; the channel's newest seq stays.
        QVERIFY(!hubs.openThread(QStringLiteral("ffffffffffffffffffffffffffffffff")));
        QVERIFY(hubs.openThread(rootId));
        QVERIFY(sent.last().first == MAGIC_HUB_HISTORY && sent.last().second.value("thread").toString() == rootId);
        hubs.onFrame(MAGIC_HUB_HISTORY_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "thread", rootId }, { "more", false }, { "posts", QJsonArray{ postJson(1, author, QStringLiteral("42"), QStringLiteral("first"), rootId) } } });
        QCOMPARE(hubs.replies().size(), 1);
        QCOMPARE(hubs.replyCheckOf(1), Check::Valid);
        QCOMPARE(hubs.posts().size(), 2);   // never in the channel's list

        QCOMPARE(hubs.reply(QStringLiteral("second")), synapsys::controller::HubController::ActError::None);
        QCOMPARE(hubs.waitingReplies().size(), 1);
        const QJsonObject replyBody = sent.last().second;
        QCOMPARE(replyBody.value("op").toString(), QStringLiteral("reply"));
        QCOMPARE(replyBody.value("thread").toString(), rootId);
        QJsonObject second = postJson(2, author, QStringLiteral("42"), QStringLiteral("second"), rootId);
        second["postId"] = replyBody.value("postId");
        second["sig"] = replyBody.value("sig");
        second["time"] = replyBody.value("time");
        const int unreadBefore = hubs.hub(key)->channels.first().last;
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "post" }, { "post", second },
            { "root", QJsonObject{ { "postId", rootId }, { "replies", QJsonObject{ { "count", 2 }, { "last", double(kTime + 99) } } } } } });
        QCOMPARE(hubs.replies().size(), 2);
        QCOMPARE(hubs.replyCheckOf(2), Check::Valid);
        QVERIFY(hubs.waitingReplies().isEmpty());                       // settled by its postId
        QCOMPARE(hubs.hub(key)->channels.first().last, unreadBefore);   // E6
        QCOMPARE(hubs.findPost(rootId)->replies, 2);
        QCOMPARE(hubs.threadRootPost()->replies, 2);

        // A removed reply goes from the thread.
        QJsonObject removedReply = second;
        removedReply.remove("text");
        removedReply.remove("sig");
        removedReply["removed"] = QJsonObject{ { "time", double(kTime + 120) } };
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "remove" }, { "post", removedReply } });
        QCOMPARE(hubs.replies().size(), 1);

        // Pins: hidden, nothing is asked, events neither; shown, a page, newest pin first; an unpin event asks again.
        const auto countPins = [&] { return int(std::count_if(sent.begin(), sent.end(), [](const auto& x) { return x.first == MAGIC_HUB_PINS; })); };
        hubs.fetchPins();
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "unpin" }, { "post", root } });
        QCOMPARE(countPins(), 0);
        hubs.setPinsShown(true);
        QCOMPARE(sent.last().first, quint32(MAGIC_HUB_PINS));
        QJsonObject pinned = root;
        pinned["pinned"] = true;
        hubs.onFrame(MAGIC_HUB_PINS_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", true }, { "posts", QJsonArray{ pinned, removedReply } } });
        QCOMPARE(hubs.pins().posts.size(), 1);   // a reply or removed post is never a pin
        QCOMPARE(hubs.pins().checks.value(rootId), Check::Valid);
        hubs.loadMorePins();
        QCOMPARE(sent.last().second.value("offset").toInt(), 2);   // offset + posts.size(), as the host counts
        hubs.onFrame(MAGIC_HUB_PINS_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray() } });
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "unpin" }, { "post", root } });
        QCOMPARE(sent.last().first, quint32(MAGIC_HUB_PINS));

        // Review 1: a burst of events while a page is on its way asks once more, after it; the stale answer is not taken.
        const int pinAsks = countPins();
        for (int i = 0; i < 100; ++i)
            hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "remove" }, { "post", gone } });
        QCOMPARE(countPins(), pinAsks);
        hubs.loadMorePins();   // nothing while one is on its way
        QCOMPARE(countPins(), pinAsks);
        hubs.onFrame(MAGIC_HUB_PINS_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ pinned } } });
        QCOMPARE(countPins(), pinAsks + 1);   // the one more
        // Closed and opened again before the answer: only the newest answer counts.
        hubs.setPinsShown(false);
        hubs.setPinsShown(true);
        QCOMPARE(countPins(), pinAsks + 2);
        hubs.onFrame(MAGIC_HUB_PINS_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ pinned } } });
        QVERIFY(!hubs.pins().loaded);         // the older answer: ignored
        hubs.onFrame(MAGIC_HUB_PINS_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray() } });
        QVERIFY(hubs.pins().loaded && hubs.pins().posts.isEmpty());
        hubs.setPinsShown(false);

        // Threads: roots by newest reply.
        hubs.setThreadsShown(true);
        hubs.onFrame(MAGIC_HUB_THREADS_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", true }, { "roots", QJsonArray{ root } } });
        QCOMPARE(hubs.threads().posts.size(), 1);
        hubs.loadMoreThreads();
        QCOMPARE(qint64(sent.last().second.value("before").toDouble()), qint64(kTime + 50));

        // Review 2: the root edited in a history page reaches the thread's top; NOT_FOUND for the thread closes it;
        // the root deleted in a history page (after a reconnect) closes it too.
        QJsonObject edited = root;
        const Act editAct{ own.pub, hub, kChannel, own.pub, QStringLiteral("8"), QStringLiteral("edit"), rootId, kTime + 70, QByteArray("edited root") };
        edited["edit"] = QJsonObject{ { "time", double(kTime + 70) }, { "text", "edited root" },
                                      { "sig", QString::fromLatin1(signAct(mod.priv, editAct).toBase64()) } };
        hubs.onFrame(MAGIC_HUB_HISTORY_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ edited } } });
        QCOMPARE(hubs.threadRootPost()->shownText(), QStringLiteral("edited root"));
        hubs.onFrame(MAGIC_HUB_HISTORY_RESPONSE, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "thread", rootId },
                                                              { "error", "NOT_FOUND" } });
        QVERIFY(hubs.openThreadRoot().isEmpty());
        QVERIFY(hubs.openThread(rootId));
        const Act delAct{ own.pub, hub, kChannel, own.pub, QStringLiteral("8"), QStringLiteral("delete"), rootId, kTime + 80, QByteArray() };
        const QJsonObject deletedRoot{ { "seq", 9 }, { "postId", rootId }, { "author", root.value("author") },
            { "del", QJsonObject{ { "time", double(kTime + 80) }, { "sig", QString::fromLatin1(signAct(mod.priv, delAct).toBase64()) } } } };
        hubs.onFrame(MAGIC_HUB_HISTORY_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ deletedRoot } } });
        QVERIFY(hubs.openThreadRoot().isEmpty());
        hubs.onFrame(MAGIC_HUB_HISTORY_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ root } } });   // back for what follows
        QVERIFY(hubs.openThread(rootId));

        // Review 3: a members page for another offset (another asker's) is not taken.
        sent.clear();
        hubs.onConnected();   // asks members from offset 0 again
        QVERIFY(std::any_of(sent.begin(), sent.end(), [](const auto& x) { return x.first == MAGIC_HUB_MEMBERS; }));
        hubs.onFrame(MAGIC_HUB_LIST_RESPONSE, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ QJsonObject{
            { "hub", hub }, { "hostFp", "" }, { "name", "Here" }, { "joined", true }, { "channels", QJsonArray{ lobby, announce } } } } } });
        hubs.onFrame(MAGIC_HUB_MEMBERS_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 200 },
            { "total", 2 }, { "roles", QJsonArray() }, { "members", QJsonArray{ cardJson(me), cardJson(modCard) } } });
        QCOMPARE(hubs.myRank(key), Rank::Admin);   // the stranger page (no roles) not taken
        hubs.onFrame(MAGIC_HUB_MEMBERS_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 0 },
            { "total", 2 }, { "roles", QJsonArray{ QJsonObject{ { "fp", ownFp }, { "userId", "42" }, { "role", "admin" } } } },
            { "members", QJsonArray{ cardJson(me), cardJson(modCard) } } });
        QCOMPARE(hubs.myRank(key), Rank::Admin);
        QVERIFY(hubs.members(key).complete);

        // E2E fix: joined, left and members {} events keep the members list live; a card that fails D5 is not listed.
        const Keys newcomer = fromSeed("a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbcbdbebf");
        const Card joinedCard = makeCard(own, own.pub, hub, newcomer.pub, ownFp, QStringLiteral("9"), QStringLiteral("newcomer"), QString(), QString());
        const QJsonObject ownServer{ { "fp", ownFp }, { "alias", "home" }, { "serverKey", QString::fromLatin1(own.pub.toBase64()) }, { "members", 2 } };
        Card forgedCard = joinedCard;
        forgedCard.userId = QStringLiteral("10");
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "joined" }, { "card", cardJson(forgedCard) }, { "server", ownServer } });
        QCOMPARE(hubs.members(key).total, 2);
        QVERIFY(!hubs.members(key).order.contains(memberKey(QString(), "10")));
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "joined" }, { "card", cardJson(joinedCard) }, { "server", ownServer } });
        QCOMPARE(hubs.members(key).total, 3);
        QVERIFY(hubs.members(key).order.contains(memberKey(QString(), "9")));
        QVERIFY(hubs.card(key, QString(), QStringLiteral("9")));
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "joined" }, { "card", cardJson(joinedCard) }, { "server", ownServer } });
        QCOMPARE(hubs.members(key).total, 3);   // a repeated one counts once
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "left" }, { "reason", "left" },
                                                   { "target", QJsonObject{ { "fp", ownFp }, { "userId", "9" } } } });
        QCOMPARE(hubs.members(key).total, 2);
        QVERIFY(!hubs.members(key).order.contains(memberKey(QString(), "9")));
        const auto countMembers = [&] { return int(std::count_if(sent.begin(), sent.end(), [](const auto& x) { return x.first == MAGIC_HUB_MEMBERS; })); };
        sent.clear();
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "members" } });
        QCOMPARE(countMembers(), 0);              // the members page is not shown: stale, asked when it shows
        QVERIFY(hubs.members(key).stale);
        hubs.setMembersShown(true);
        QCOMPARE(countMembers(), 1);
        for (int i = 0; i < 20; ++i) hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "members" } });
        QCOMPARE(countMembers(), 1);              // coalesced while one is on its way
        hubs.onFrame(MAGIC_HUB_MEMBERS_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 0 },
            { "total", 2 }, { "roles", QJsonArray{ QJsonObject{ { "fp", ownFp }, { "userId", "42" }, { "role", "admin" } } } },
            { "members", QJsonArray{ cardJson(me), cardJson(modCard) } } });
        QCOMPARE(countMembers(), 2);              // once more after it
        hubs.onFrame(MAGIC_HUB_MEMBERS_RESPONSE, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 0 },
            { "total", 2 }, { "roles", QJsonArray{ QJsonObject{ { "fp", ownFp }, { "userId", "42" }, { "role", "admin" } } } },
            { "members", QJsonArray{ cardJson(me), cardJson(modCard) } } });
        QCOMPARE(countMembers(), 2);
        QVERIFY(!hubs.members(key).stale && hubs.members(key).complete);
        hubs.setMembersShown(false);

        // The root taken down: the thread closes.
        QJsonObject rootGone = root;
        rootGone["removed"] = QJsonObject{ { "time", double(kTime + 200) } };
        hubs.onFrame(MAGIC_HUB_EVENT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "remove" }, { "post", rootGone } });
        QVERIFY(hubs.openThreadRoot().isEmpty());
        QVERIFY(!hubs.findPost(rootId));

        // HUB_OUT: said once, the hub closes, the list is asked for; what waited for it shows Not sent or goes (review 5).
        QCOMPARE(hubs.post(QStringLiteral("waits")), synapsys::controller::HubController::ActError::None);
        QCOMPARE(hubs.kick(key, ownFp, QStringLiteral("8")), synapsys::controller::HubController::ActError::None);
        const QString kickOp = sent.last().second.value("opId").toString();
        QStringList out;
        connect(&hubs, &synapsys::controller::HubController::outOfHub, this, [&](const QString& name, const QString& reason) { out << name + QLatin1Char(':') + reason; });
        sent.clear();
        hubs.onFrame(MAGIC_HUB_OUT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "reason", "banned" } });
        QCOMPARE(out, QStringList{ QStringLiteral("Here:banned") });
        QVERIFY(!hubs.isOpen());
        QVERIFY(std::any_of(sent.begin(), sent.end(), [](const auto& x) { return x.first == MAGIC_HUB_LIST; }));
        QCOMPARE(hubs.waitingPosts(key, kChannel).size(), 1);
        QCOMPARE(hubs.waitingPosts(key, kChannel).first().state, WaitingOp::State::Refused);
        QCOMPARE(hubs.waitingPosts(key, kChannel).first().error, QStringLiteral("BANNED"));
        QVERIFY(!hubs.waitingOp(kickOp));
        // A late second one (the hub no longer joined): nothing said; nothing sent again after a reconnect.
        hubs.onFrame(MAGIC_HUB_OUT, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "reason", "banned" } });
        QCOMPARE(out.size(), 1);
        sent.clear();
        hubs.onConnected();
        QVERIFY(std::none_of(sent.begin(), sent.end(), [](const auto& x) { return x.first == MAGIC_HUB_OP; }));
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
