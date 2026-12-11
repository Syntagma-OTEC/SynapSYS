/**
 * @file tst_hub.cpp
 * @brief Plexus Hub on the client (17g-5): the signing vectors shared with the server (workbench 17G5-VECTORS.md),
 *        card and post checks with the server keys of D5 (own, linked, vouched for by the host, failing), what frames
 *        are read as, the waiting store's round trip and unread counts. 17g-6a: the protocol 65 vectors (17G6A-VECTORS.md),
 *        ranks and what each may do, threads, pins and removed posts as read and held, and the new acts' frames. 17g-6d:
 *        the former hosts' chain (a broken link, a wrong fingerprint, a chain not ending at the host), posts and cards
 *        signed for a former host, the owner's move acts, and everything held for a hub re-keyed when it moves.
 * @author SashexSRB
 */

#include "src/controllers/sources/ChannelSources.h"
#include "src/controllers/sources/HubChannelSource.h"
#include "src/controllers/sources/HubMessageSource.h"
#include "src/session/ClientSession.h"
#include "src/controllers/hub/HubController.h"
#include "src/store/HubStore.h"
#include "src/model/Message.h"
#include "src/network/wire/HubWire.h"
#include "src/vault/AccountFiles.h"
#include "src/model/PeerRef.h"
#include "src/content/MessageMarkup.h"
#include "src/store/PlexusPeersStore.h"
#include "src/shared/SecureProtocol.h"
#include "src/voice/call/CallPeers.h"

#include <QJsonDocument>
#include <QSignalSpy>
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

    const char* kThirdSeed = "606162636465666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e7f";

    /** @return @p from's link handing @p hub to @p nextKey at @p time (protocol 68). */
    FormerHost moveLink(const Keys& from, const QByteArray& nextKey, const QString& hub, qint64 time) {
        FormerHost h;
        h.fp = fpOf(from.pub);
        h.key = from.pub;
        h.next = fpOf(nextKey);
        h.time = time;
        const QByteArray msg = synapsys::network::hubMovedMessage(from.pub, hub.toLatin1(), nextKey, time);
        h.sig = QByteArray(64, 0);
        crypto_sign_detached(reinterpret_cast<unsigned char*>(h.sig.data()), nullptr, reinterpret_cast<const unsigned char*>(msg.constData()),
                             msg.size(), reinterpret_cast<const unsigned char*>(from.priv.constData()));
        return h;
    }

    QJsonObject hostJson(const FormerHost& h) {
        return QJsonObject{ { "fp", h.fp }, { "key", QString::fromLatin1(h.key.toBase64()) }, { "next", h.next }, { "time", double(h.time) },
                            { "sig", QString::fromLatin1(h.sig.toBase64()) } };
    }

    QJsonObject cardToJson(const Card& c) {
        QJsonObject o{ { "fp", c.fp }, { "userId", c.userId }, { "username", c.username }, { "displayName", c.displayName },
                       { "avatarHash", c.avatarHash }, { "signPub", QString::fromLatin1(c.signPub.toBase64()) },
                       { "issuedAt", double(c.issuedAt) }, { "cardSig", QString::fromLatin1(c.cardSig.toBase64()) } };
        if (!c.host.isEmpty()) o["host"] = c.host;
        return o;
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
        QVERIFY(synapsys::network::AccountFiles::dataDir().contains(QStringLiteral("qttest")));
        QDir(synapsys::network::AccountFiles::dataDir()).removeRecursively();
        QDir().mkpath(synapsys::network::AccountFiles::dataDir());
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
        ServerEntry distant;
        distant.fp = farFp;
        distant.serverKey = author.pub;
        distant.viaHost = true;
        k = keyForServer(farFp, ownFp, host.pub, linked, { distant });
        QCOMPARE(k.source, KeySource::ViaHost);
        QCOMPARE(k.key, author.pub);
        distant.viaHost = false;
        QCOMPARE(keyForServer(farFp, ownFp, host.pub, linked, { distant }).source, KeySource::Unknown);
        distant.viaHost = true;
        distant.serverKey = home.pub;   // a key whose fingerprint is another's
        QCOMPARE(keyForServer(farFp, ownFp, host.pub, linked, { distant }).source, KeySource::Unknown);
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
        QVERIFY(synapsys::model::ids::isHexId(newId()));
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
        const Keys distant = fromSeed("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
        const QString ownFp = fpOf(own.pub), farFp = fpOf(distant.pub);
        synapsys::controller::HubController hubs;
        QVector<QPair<Magic, QJsonObject>> sent;
        hubs.setSender([&](Magic magic, const QJsonObject& body) { sent.append({ magic, body }); return true; });
        QString localName = QStringLiteral("kestrel");
        synapsys::controller::HubController::Identity id;
        id.serverKey = [&] { return own.pub; };
        id.userId = [] { return QStringLiteral("42"); };
        id.username = [] { return QStringLiteral("kestrel"); };
        id.signPrivateKey = [&] { return author.priv; };
        id.signPublicKey = [&] { return author.pub; };
        id.homeName = [] { return QStringLiteral("Syntagma"); };
        id.localMember = [&](quint64 userId) -> std::optional<QPair<QString, QString>> {
            if (userId != 42) return std::nullopt;
            return qMakePair(localName, QString());
        };
        hubs.setIdentity(id);
        hubs.onConnected();
        QVERIFY(!sent.isEmpty() && sent.last().first == Magic::HubList);
        const QString hub = kHub;
        const QString key = hubKey(QString(), hub);
        const QString other = QStringLiteral("11111111111111111111111111111111");
        const QJsonObject lobby{ { "id", kChannel }, { "name", "lobby" }, { "type", "text" }, { "position", 0 }, { "last", 0 } };
        const QJsonObject side{ { "id", other }, { "name", "side" }, { "type", "text" }, { "position", 1 }, { "last", 0 } };
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ QJsonObject{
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
        const Card farCard = makeCard(distant, own.pub, hub, distant.pub, farFp, QStringLiteral("7"), QStringLiteral("ari"), QString(), QString());
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "total", 2 },
            { "servers", QJsonArray{ QJsonObject{ { "fp", farFp }, { "alias", "Syntagma" }, { "serverKey", QString::fromLatin1(own.pub.toBase64()) },
                                                  { "viaHost", true }, { "iconHash", QString(64, QLatin1Char('c')) } } } },
            { "members", QJsonArray{ cardJson(newer) } } });
        hubs.onFrame(Magic::HubHistoryResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "cards", QJsonArray{ cardJson(old), cardJson(farCard) } },
            { "posts", QJsonArray{ postJson(1, older, QStringLiteral("by the old key")), postJson(2, author, QStringLiteral("by the new key")),
                                   postJson(3, distant, QStringLiteral("from distant"), farFp, distant.pub, QStringLiteral("7")) } } });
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
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "edit" }, { "post", forged } });
        for (const Post& p : hubs.posts())
            if (p.seq == 2) QCOMPARE(p.shownText(), QStringLiteral("by the new key"));

        // 4a: a waiting post settled by its postId in an event of another channel.
        QCOMPARE(hubs.post(QStringLiteral("hello")), synapsys::controller::HubController::ActError::None);
        QCOMPARE(hubs.waitingPosts(key, kChannel).size(), 1);
        const QString waitedPostId = hubs.waitingPosts(key, kChannel).first().postId;
        QJsonObject elsewhere = postJson(9, author, QStringLiteral("hello"));
        elsewhere["postId"] = waitedPostId;
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", other }, { "kind", "post" }, { "post", elsewhere } });
        QVERIFY(hubs.waitingPosts(key, kChannel).isEmpty());

        // 4b: a retried post refused NOT_ALLOWED was stored before: gone, history asked again.
        QCOMPARE(hubs.post(QStringLiteral("again")), synapsys::controller::HubController::ActError::None);
        QString opId = hubs.waitingPosts(key, kChannel).first().opId;
        hubs.onFrame(Magic::HubOpState, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "opId", opId }, { "state", "expired" } });
        QCOMPARE(hubs.waitingPosts(key, kChannel).first().state, WaitingOp::State::Expired);
        hubs.retry(opId);
        opId = hubs.waitingPosts(key, kChannel).first().opId;
        QVERIFY(hubs.waitingPosts(key, kChannel).first().retried);
        const int before = sent.size();
        hubs.onFrame(Magic::HubOpResponse, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "opId", opId }, { "error", "NOT_ALLOWED" } });
        QVERIFY(hubs.waitingPosts(key, kChannel).isEmpty());
        QVERIFY(std::any_of(sent.begin() + before, sent.end(), [](const auto& x) { return x.first == Magic::HubHistory; }));

        // 4c, 12: a reaction that expires goes and says so; its mark is taken back.
        QStringList failed;
        connect(&hubs, &synapsys::controller::HubController::actFailed, this, [&](const QString& op, const QString& error) { failed << op + QLatin1Char(':') + error; });
        QCOMPARE(hubs.react(QStringLiteral("%1").arg(1, 32, 16, QLatin1Char('0')), QStringLiteral("\U0001F44D"), true),
                 synapsys::controller::HubController::ActError::None);
        const QString reactOp = sent.last().second.value("opId").toString();
        hubs.onFrame(Magic::HubOpState, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "opId", reactOp }, { "state", "expired" } });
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
        QVERIFY(std::any_of(sent.begin(), sent.end(), [&](const auto& x) { return x.first == Magic::HubUnsend && x.second.value("opId").toString() == opId; }));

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
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{
            QJsonObject{ { "hub", hub }, { "hostFp", "" }, { "name", "Here" }, { "joined", true }, { "channels", QJsonArray{ lobby, side } } },
            QJsonObject{ { "hub", away }, { "hostFp", basaltFp }, { "name", "Away" }, { "joined", true }, { "up", true },
                         { "channels", QJsonArray{ lobby } } } } } });
        const QString awayKey = hubKey(basaltFp, away);
        QVERIFY(hubs.open(awayKey, kChannel));
        const Card mine = makeCard(own, basalt.pub, away, author.pub, ownFp, QStringLiteral("42"), QStringLiteral("kestrel"), QString(), QString());
        hubs.onFrame(Magic::HubHistoryResponse, QJsonObject{ { "status", "success" }, { "hostFp", basaltFp }, { "hub", away }, { "channel", kChannel },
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
    // A hub channel's messages as the views use them (HubMessageSource): the open channel only, a signed act each.
    void messageSource() {
        const Keys own = fromSeed("404142434445464748494a4b4c4d4e4f505152535455565758595a5b5c5d5e5f");
        const Keys author = fromSeed("202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f");
        synapsys::controller::HubController hubs;
        QVector<QPair<Magic, QJsonObject>> sent;
        hubs.setSender([&](Magic magic, const QJsonObject& body) { sent.append({ magic, body }); return true; });
        synapsys::controller::HubController::Identity id;
        id.serverKey = [&] { return own.pub; };
        id.userId = [] { return QStringLiteral("42"); };
        id.username = [] { return QStringLiteral("kestrel"); };
        id.signPrivateKey = [&] { return author.priv; };
        id.signPublicKey = [&] { return author.pub; };
        hubs.setIdentity(id);
        hubs.onConnected();
        const QString news = QStringLiteral("11111111111111111111111111111111");
        const QJsonObject lobby{ { "id", kChannel }, { "name", "lobby" }, { "type", "text" }, { "position", 0 }, { "last", 0 } };
        const QJsonObject announce{ { "id", news }, { "name", "news" }, { "type", "announcement" }, { "position", 1 }, { "last", 0 } };
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ QJsonObject{
            { "hub", kHub }, { "hostFp", "" }, { "name", "Here" }, { "joined", true }, { "channels", QJsonArray{ lobby, announce } } } } } });
        QVERIFY(hubs.open(hubKey(QString(), kHub), kChannel));

        synapsys::controller::HubMessageSource messages(&hubs, nullptr);
        QVERIFY(!messages.send(news, QStringLiteral("elsewhere"), {}).done);
        sent.clear();
        QVERIFY(messages.send(kChannel, QStringLiteral("from the source"), {}).done);
        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent.last().second.value("op").toString(), QStringLiteral("post"));
        const QString postOp = sent.last().second.value("opId").toString();

        const auto refused = messages.edit(QStringLiteral("ffffffffffffffffffffffffffffffff"), kChannel, QStringLiteral("x"));
        QVERIFY(!refused.done && !refused.title.isEmpty());

        // A post still waiting for its answer is taken back from the host.
        sent.clear();
        QVERIFY(messages.remove(QStringLiteral("hubwait-") + postOp, kChannel).done);
        QVERIFY(std::any_of(sent.cbegin(), sent.cend(), [&](const auto& f) {
            return f.first == Magic::HubUnsend && f.second.value("opId").toString() == postOp;
        }));

        QVERIFY(synapsys::controller::HubMessageSource::outcomeOf(synapsys::controller::HubController::ActError::Empty).done);
        QVERIFY(!synapsys::controller::HubMessageSource::outcomeOf(synapsys::controller::HubController::ActError::Full).done);
        QCOMPARE(synapsys::controller::HubMessageSource::keepTokens(QStringLiteral("old words"), QStringLiteral("new")), QStringLiteral("new"));
    }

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
        QVector<QPair<Magic, QJsonObject>> sent;
        hubs.setSender([&](Magic magic, const QJsonObject& body) { sent.append({ magic, body }); return true; });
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
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ QJsonObject{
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
            hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "total", 2 },
                { "roles", roles }, { "members", QJsonArray{ cardJson(me), cardJson(modCard) } } });
        };
        members(QJsonArray{ QJsonObject{ { "fp", ownFp }, { "userId", "8" }, { "role", "moderator" } } });
        QCOMPARE(hubs.myRank(key), Rank::Member);
        QCOMPARE(hubs.rankOf(key, ownFp, QStringLiteral("8")), Rank::Moderator);
        QCOMPARE(hubs.rankOf(key, QString(), QStringLiteral("8")), Rank::Moderator);   // this server's fp read as "this server"
        QVERIFY(!hubs.mayPost(key, news));
        QVERIFY(!hubs.mayEditChannels(key));

        // The hub's channel sources answer from the same ranks: a member writes in the lobby, not in the announcements.
        using synapsys::controller::ChannelAction;
        synapsys::controller::HubChannelSource lobbySource(&hubs, key, kChannel);
        synapsys::controller::HubChannelSource newsSource(&hubs, key, news);
        QSignalSpy rights(&newsSource, &synapsys::controller::ChannelSource::rightsChanged);
        QCOMPARE(lobbySource.place(), synapsys::model::Place::hubChannel(key, kChannel));
        QVERIFY(lobbySource.can(ChannelAction::Post));
        QVERIFY(!newsSource.can(ChannelAction::Post));
        QVERIFY(!newsSource.can(ChannelAction::CreateAnnouncements));
        QVERIFY(!lobbySource.can(ChannelAction::Pin));
        QVERIFY(!lobbySource.can(ChannelAction::ManageMessages));
        QVERIFY(!lobbySource.can(ChannelAction::ManageChannel));
        QVERIFY(!lobbySource.can(ChannelAction::Join));   // a text channel holds no call
        QVERIFY(!lobbySource.can(ChannelAction::ManageItems));

        // With the hub channel open the channel views get its source; a channel of this server opened takes over.
        synapsys::session::ClientSession session;
        synapsys::controller::ChannelSources sources(&session, &hubs);
        session.setCurrentHubChannel(key, kChannel);
        QCOMPARE(sources.current()->place(), synapsys::model::Place::hubChannel(key, kChannel));
        QVERIFY(sources.can(ChannelAction::Post));
        session.setCurrentChannelId(7);
        QCOMPARE(sources.current()->place(), synapsys::model::Place::channel(7));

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
        hubs.onFrame(Magic::HubHistoryResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ gone, root, postJson(8, author, QStringLiteral("42"), QStringLiteral("mine")) } } });
        QCOMPARE(hubs.checkOf(9), Check::Valid);
        QCOMPARE(hubs.posts().size(), 2);   // the removed one is not held, as a deleted one is not
        const QString rootId = root.value("postId").toString();


        // A member offers nothing on a moderator's post, nor pins; own posts keep Delete.
        QCOMPARE(hubs.removeOther(rootId), synapsys::controller::HubController::ActError::NotAllowed);
        QCOMPARE(hubs.setPinned(rootId, true), synapsys::controller::HubController::ActError::NotAllowed);
        QCOMPARE(hubs.kick(key, ownFp, QStringLiteral("8")), synapsys::controller::HubController::ActError::NotAllowed);

        // Made admin by a role event: the announcement channel opens, the moderator may be taken out, the post down.
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "role" },
                                                   { "target", QJsonObject{ { "fp", ownFp }, { "userId", "42" } } }, { "role", "admin" } });
        QCOMPARE(hubs.myRank(key), Rank::Admin);
        QVERIFY(hubs.mayPost(key, news));
        QVERIFY(hubs.mayEditChannels(key));
        QVERIFY(!rights.isEmpty());
        QVERIFY(newsSource.can(ChannelAction::Post));
        QVERIFY(newsSource.can(ChannelAction::CreateAnnouncements));
        QVERIFY(lobbySource.can(ChannelAction::Pin));
        QVERIFY(lobbySource.can(ChannelAction::ManageMessages));
        QVERIFY(lobbySource.can(ChannelAction::ManageChannel));
        QVERIFY(!lobbySource.can(ChannelAction::CreateAnnouncements));   // not an announcement channel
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
        hubs.onFrame(Magic::HubOpState, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "opId", ban.value("opId") }, { "state", "refused" }, { "error", "NOT_ALLOWED" } });
        QCOMPARE(failed, QStringList{ QStringLiteral("ban:NOT_ALLOWED") });
        QVERIFY(!hubs.waitingOp(ban.value("opId").toString()));

        // The thread: its page, a reply event with the root's new count; the channel's newest seq stays.
        QVERIFY(!hubs.openThread(QStringLiteral("ffffffffffffffffffffffffffffffff")));
        QVERIFY(hubs.openThread(rootId));
        QVERIFY(sent.last().first == Magic::HubHistory && sent.last().second.value("thread").toString() == rootId);
        hubs.onFrame(Magic::HubHistoryResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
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
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "post" }, { "post", second },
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
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "remove" }, { "post", removedReply } });
        QCOMPARE(hubs.replies().size(), 1);

        // Pins: hidden, nothing is asked, events neither; shown, a page, newest pin first; an unpin event asks again.
        const auto countPins = [&] { return int(std::count_if(sent.begin(), sent.end(), [](const auto& x) { return x.first == Magic::HubPins; })); };
        hubs.fetchPins();
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "unpin" }, { "post", root } });
        QCOMPARE(countPins(), 0);
        hubs.setPinsShown(true);
        QCOMPARE(sent.last().first, Magic::HubPins);
        QJsonObject pinned = root;
        pinned["pinned"] = true;
        hubs.onFrame(Magic::HubPinsResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", true }, { "posts", QJsonArray{ pinned, removedReply } } });
        QCOMPARE(hubs.pins().posts.size(), 1);   // a reply or removed post is never a pin
        QCOMPARE(hubs.pins().checks.value(rootId), Check::Valid);
        hubs.loadMorePins();
        QCOMPARE(sent.last().second.value("offset").toInt(), 2);   // offset + posts.size(), as the host counts
        hubs.onFrame(Magic::HubPinsResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray() } });
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "unpin" }, { "post", root } });
        QCOMPARE(sent.last().first, Magic::HubPins);

        // Review 1: a burst of events while a page is on its way asks once more, after it; the stale answer is not taken.
        const int pinAsks = countPins();
        for (int i = 0; i < 100; ++i)
            hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "remove" }, { "post", gone } });
        QCOMPARE(countPins(), pinAsks);
        hubs.loadMorePins();   // nothing while one is on its way
        QCOMPARE(countPins(), pinAsks);
        hubs.onFrame(Magic::HubPinsResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ pinned } } });
        QCOMPARE(countPins(), pinAsks + 1);   // the one more
        // Closed and opened again before the answer: only the newest answer counts.
        hubs.setPinsShown(false);
        hubs.setPinsShown(true);
        QCOMPARE(countPins(), pinAsks + 2);
        hubs.onFrame(Magic::HubPinsResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ pinned } } });
        QVERIFY(!hubs.pins().loaded);         // the older answer: ignored
        hubs.onFrame(Magic::HubPinsResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray() } });
        QVERIFY(hubs.pins().loaded && hubs.pins().posts.isEmpty());
        hubs.setPinsShown(false);

        // Threads: roots by newest reply.
        hubs.setThreadsShown(true);
        hubs.onFrame(Magic::HubThreadsResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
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
        hubs.onFrame(Magic::HubHistoryResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ edited } } });
        QCOMPARE(hubs.threadRootPost()->shownText(), QStringLiteral("edited root"));
        hubs.onFrame(Magic::HubHistoryResponse, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "thread", rootId },
                                                              { "error", "NOT_FOUND" } });
        QVERIFY(hubs.openThreadRoot().isEmpty());
        QVERIFY(hubs.openThread(rootId));
        const Act delAct{ own.pub, hub, kChannel, own.pub, QStringLiteral("8"), QStringLiteral("delete"), rootId, kTime + 80, QByteArray() };
        const QJsonObject deletedRoot{ { "seq", 9 }, { "postId", rootId }, { "author", root.value("author") },
            { "del", QJsonObject{ { "time", double(kTime + 80) }, { "sig", QString::fromLatin1(signAct(mod.priv, delAct).toBase64()) } } } };
        hubs.onFrame(Magic::HubHistoryResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ deletedRoot } } });
        QVERIFY(hubs.openThreadRoot().isEmpty());
        hubs.onFrame(Magic::HubHistoryResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ root } } });   // back for what follows
        QVERIFY(hubs.openThread(rootId));

        // Review 3: a members page for another offset (another asker's) is not taken.
        sent.clear();
        hubs.onConnected();   // asks members from offset 0 again
        QVERIFY(std::any_of(sent.begin(), sent.end(), [](const auto& x) { return x.first == Magic::HubMembers; }));
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ QJsonObject{
            { "hub", hub }, { "hostFp", "" }, { "name", "Here" }, { "joined", true }, { "channels", QJsonArray{ lobby, announce } } } } } });
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 200 },
            { "total", 2 }, { "roles", QJsonArray() }, { "members", QJsonArray{ cardJson(me), cardJson(modCard) } } });
        QCOMPARE(hubs.myRank(key), Rank::Admin);   // the stranger page (no roles) not taken
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 0 },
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
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "joined" }, { "card", cardJson(forgedCard) }, { "server", ownServer } });
        QCOMPARE(hubs.members(key).total, 2);
        QVERIFY(!hubs.members(key).order.contains(memberKey(QString(), "10")));
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "joined" }, { "card", cardJson(joinedCard) }, { "server", ownServer } });
        QCOMPARE(hubs.members(key).total, 3);
        QVERIFY(hubs.members(key).order.contains(memberKey(QString(), "9")));
        QVERIFY(hubs.card(key, QString(), QStringLiteral("9")));
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "joined" }, { "card", cardJson(joinedCard) }, { "server", ownServer } });
        QCOMPARE(hubs.members(key).total, 3);   // a repeated one counts once
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "left" }, { "reason", "left" },
                                                   { "target", QJsonObject{ { "fp", ownFp }, { "userId", "9" } } } });
        QCOMPARE(hubs.members(key).total, 2);
        QVERIFY(!hubs.members(key).order.contains(memberKey(QString(), "9")));
        const auto countMembers = [&] { return int(std::count_if(sent.begin(), sent.end(), [](const auto& x) { return x.first == Magic::HubMembers; })); };
        sent.clear();
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "members" } });
        QCOMPARE(countMembers(), 0);              // the members page is not shown: stale, asked when it shows
        QVERIFY(hubs.members(key).stale);
        hubs.setMembersShown(true);
        QCOMPARE(countMembers(), 1);
        for (int i = 0; i < 20; ++i) hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "members" } });
        QCOMPARE(countMembers(), 1);              // coalesced while one is on its way
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 0 },
            { "total", 2 }, { "roles", QJsonArray{ QJsonObject{ { "fp", ownFp }, { "userId", "42" }, { "role", "admin" } } } },
            { "members", QJsonArray{ cardJson(me), cardJson(modCard) } } });
        QCOMPARE(countMembers(), 2);              // once more after it
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 0 },
            { "total", 2 }, { "roles", QJsonArray{ QJsonObject{ { "fp", ownFp }, { "userId", "42" }, { "role", "admin" } } } },
            { "members", QJsonArray{ cardJson(me), cardJson(modCard) } } });
        QCOMPARE(countMembers(), 2);
        QVERIFY(!hubs.members(key).stale && hubs.members(key).complete);
        hubs.setMembersShown(false);

        // The root taken down: the thread closes.
        QJsonObject rootGone = root;
        rootGone["removed"] = QJsonObject{ { "time", double(kTime + 200) } };
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "remove" }, { "post", rootGone } });
        QVERIFY(hubs.openThreadRoot().isEmpty());
        QVERIFY(!hubs.findPost(rootId));

        // HUB_OUT: said once, the hub closes, the list is asked for; what waited for it shows Not sent or goes (review 5).
        QCOMPARE(hubs.post(QStringLiteral("waits")), synapsys::controller::HubController::ActError::None);
        QCOMPARE(hubs.kick(key, ownFp, QStringLiteral("8")), synapsys::controller::HubController::ActError::None);
        const QString kickOp = sent.last().second.value("opId").toString();
        QStringList out;
        connect(&hubs, &synapsys::controller::HubController::outOfHub, this, [&](const QString& name, const QString& reason) { out << name + QLatin1Char(':') + reason; });
        sent.clear();
        hubs.onFrame(Magic::HubOut, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "reason", "banned" } });
        QCOMPARE(out, QStringList{ QStringLiteral("Here:banned") });
        QVERIFY(!hubs.isOpen());
        QVERIFY(std::any_of(sent.begin(), sent.end(), [](const auto& x) { return x.first == Magic::HubList; }));
        QCOMPARE(hubs.waitingPosts(key, kChannel).size(), 1);
        QCOMPARE(hubs.waitingPosts(key, kChannel).first().state, WaitingOp::State::Refused);
        QCOMPARE(hubs.waitingPosts(key, kChannel).first().error, QStringLiteral("BANNED"));
        QVERIFY(!hubs.waitingOp(kickOp));
        // A late second one (the hub no longer joined): nothing said; nothing sent again after a reconnect.
        hubs.onFrame(Magic::HubOut, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "reason", "banned" } });
        QCOMPARE(out.size(), 1);
        sent.clear();
        hubs.onConnected();
        QVERIFY(std::none_of(sent.begin(), sent.end(), [](const auto& x) { return x.first == Magic::HubOp; }));
    }

    // 17h-fix: mentions in hub posts: typed names to tokens, tokens back to what the reader shows, nothing else touched.
    void mentions() {
        const QString fpA(64, QLatin1Char('a')), fpB(64, QLatin1Char('b'));
        const QString ch(32, QLatin1Char('c'));
        QCOMPARE(personToken(fpA, QStringLiteral("7")), QStringLiteral("<@hub:") + fpA + QStringLiteral("/7>"));
        QVERIFY(personToken(QStringLiteral("xyz"), QStringLiteral("7")).isEmpty());
        QVERIFY(personToken(fpA, QStringLiteral("07")).isEmpty());
        QVERIFY(channelToken(QStringLiteral("nope")).isEmpty());

        const QVector<QPair<QString, QString>> people{ { QStringLiteral("ada"), personToken(fpA, QStringLiteral("1")) },
                                                       { QStringLiteral("ada@basalt"), personToken(fpB, QStringLiteral("2")) } };
        const QVector<QPair<QString, QString>> channels{ { QStringLiteral("general"), channelToken(ch) } };
        const QString encoded = encodeMentions(QStringLiteral("hi @ada and @Ada@basalt in #general, not me@ada or @adam #generally"),
                                               people, channels);
        QCOMPARE(encoded, QStringLiteral("hi ") + people[0].second + QStringLiteral(" and ") + people[1].second + QStringLiteral(" in ")
                              + channels[0].second + QStringLiteral(", not me@ada or @adam #generally"));

        // Back: a person and a channel each as the reader's callbacks say; a broken token stays as it was.
        const QString shown = mapMentions(encoded + QStringLiteral(" <@hub:") + fpA + QStringLiteral("/0>"),
            [](const QString& fp, const QString& id) { return QStringLiteral("[") + fp.left(1) + id + QStringLiteral("]"); },
            [](const QString& id) { return QStringLiteral("{") + id.left(2) + QStringLiteral("}"); });
        QCOMPARE(shown, QStringLiteral("hi [a1] and [b2] in {cc}, not me@ada or @adam #generally <@hub:") + fpA + QStringLiteral("/0>"));
        QCOMPARE(mapMentions(QStringLiteral("plain <@12> words"), nullptr, nullptr), QStringLiteral("plain <@12> words"));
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

        // Nothing to keep: no file; but one that did not open last is kept until it opens again.
        QVERIFY(synapsys::controller::hub::HubStore::save(account, key, {}));
        QVERIFY(QFile::exists(synapsys::controller::hub::HubStore::pathFor(account)));
        QCOMPARE(synapsys::controller::hub::HubStore::load(account, key).waiting.size(), 2);
        QVERIFY(synapsys::controller::hub::HubStore::save(account, key, {}));
        QVERIFY(!QFile::exists(synapsys::controller::hub::HubStore::pathFor(account)));

        // The op's frame body.
        const QJsonObject body = opBody(op);
        QCOMPARE(body.value("text").toString(), op.text);
        QVERIFY(!body.contains("emoji"));
        QCOMPARE(QByteArray::fromBase64(body.value("sig").toString().toLatin1()), op.sig);
    }

    // --- 17g-6b, protocol 66: files and search (W/17G6B-VECTORS.md) ------------------------------------------------

    // The blob hashes, the parked ids, and the three signed acts with files, each checked byte for byte.
    void vectors66() {
        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const QString homeFp = fpOf(home.pub);
        QCOMPARE(homeFp, QStringLiteral("25843b3a196efcefbf5b1390d78db52babc290f100cb8455508ebcfb9923ba58"));
        QByteArray blob2(256, 0), blob4(1000, 0x5a);
        for (int i = 0; i < 256; ++i) blob2[i] = char(i);
        const QString h1 = blobHash("first encrypted blob"), h2 = blobHash(blob2), h3 = blobHash("third encrypted blob"), h4 = blobHash(blob4);
        QCOMPARE(h1, QStringLiteral("852b51a0e6b7b525fc248e23124a1d6ec12098f027f3360599558f7a08a5a5bf"));
        QCOMPARE(h2, QStringLiteral("39a7eb9fedc19aabc83425c6755dd90e6f9d0c804964a1f4aaeea3b9fb599835"));
        QCOMPARE(h3, QStringLiteral("6a34e37be592333ad6bb137348e62acf70d5092c7eb19ac9312774d030f34476"));
        QCOMPARE(h4, QStringLiteral("b885d71b9fca7b7a20fea0e0f18855c1a296776268c827411ac61d1db6145c52"));

        // The id the host keeps a file under: the upload's own on a hub hosted here, else the parked one.
        const QString a1 = QStringLiteral("a1a2a3a4a5a6a7a8a9aaabacadaeafb0"), a2 = QStringLiteral("b1b2b3b4b5b6b7b8b9babbbcbdbebfc0");
        const QString a3 = QStringLiteral("c1c2c3c4c5c6c7c8c9cacbcccdcecfd0"), a4 = QStringLiteral("d1d2d3d4d5d6d7d8d9dadbdcdddedfe0");
        QCOMPARE(hostFileId(QString(), homeFp, a1), a1);
        QCOMPARE(hostFileId(fpOf(host.pub), homeFp, QStringLiteral("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff")), QStringLiteral("27011ccea8b19e9863a3de13abfada0f"));
        const QString p3 = hostFileId(fpOf(host.pub), homeFp, a3), p4 = hostFileId(fpOf(host.pub), homeFp, a4);
        QCOMPARE(p3, QStringLiteral("e23f1559bba60ec1ab59b2ee018df398"));
        QCOMPARE(p4, QStringLiteral("6c8491a779ae24ec1dbd2b6ea0d903b2"));
        QCOMPARE(synapsys::network::peer::parkedFileId(QStringLiteral("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"),
                                                       QStringLiteral("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff")),
                 QStringLiteral("fcf4e679abb16afc03d0ac570f003cf8"));
        QVERIFY(hostFileId(QString(), homeFp, QStringLiteral("nothex")).isEmpty());

        // Post with two files (hosted here).
        WaitingOp post;
        post.hostFp = QString();
        post.hub = kHub;
        post.channel = kChannel;
        post.op = QStringLiteral("post");
        post.postId = kPostId;
        post.opId = kPostId;
        post.timeMs = kTime;
        post.text = QStringLiteral("two files ü");
        post.files = { { a1, h1, 0 }, { a2, h2, 0 } };
        QCOMPARE(payloadFor(post).toHex(), QByteArray("74776f2066696c657320c3bc0061316132613361346135613661376138613961616162616361646165616662303a383532623531613065366237623532356663323438653233313234613164366563313230393866303237663333363035393935353866376130386135613562660a62316232623362346235623662376238623962616262626362646265626663303a333961376562396665646331396161626338333432356336373535646439306536663964306338303439363461316634616165656133623966623539393833350a"));
        QCOMPARE(payloadHash(payloadFor(post)).toHex(), QByteArray("e737fe6651fe653e98a5834fc8a8db54835159f6cc9a3712d0ed31989aa01fc4"));
        const Act postAct{ host.pub, kHub, kChannel, home.pub, QStringLiteral("42"), QStringLiteral("post"), kPostId, kTime, payloadFor(post) };
        QCOMPARE(actMessage(postAct).toHex(), QByteArray("53796e61705359532f706c657875732f6875622f706f73742f76310000002003a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b80000002030303131323233333434353536363737383839396161626263636464656566660000002030313233343536373839616263646566303132333435363738396162636465660000002029acbae141bccaf0b22e1a94d34d0bc7361e526d0bfe12c89794bc9322966dd700000002343200000004706f73740000002066656463626139383736353433323130666564636261393837363534333231300000000d3137363732323536303130303000000020e737fe6651fe653e98a5834fc8a8db54835159f6cc9a3712d0ed31989aa01fc4"));
        const QByteArray postSig = signAct(author.priv, postAct);
        QCOMPARE(postSig.toHex(), QByteArray("61f8483a566b65e4daa5291b6ca9392ece49904a58507d0dfc2e03fec0be7c443e4b548c5b9ea7001b1a41ead03e99b3f74cb3ff7a0b053e8f461d4b688c6006"));
        // On the wire: files as [{id, hash}].
        const QJsonArray wire = opBody(post).value("files").toArray();
        QCOMPARE(wire.size(), 2);
        QCOMPARE(wire[0].toObject().value("id").toString(), a1);
        QCOMPARE(wire[1].toObject().value("hash").toString(), h2);

        // Reply with two parked files (hosted elsewhere).
        WaitingOp reply = post;
        reply.op = QStringLiteral("reply");
        reply.postId = QStringLiteral("aabbccddeeff00112233445566778899");
        reply.thread = kPostId;
        reply.text = QStringLiteral("a reply with files");
        reply.files = { { p3, h3, 0 }, { p4, h4, 0 } };
        QCOMPARE(payloadHash(payloadFor(reply)).toHex(), QByteArray("5a5f74781b95a77152de8653db8a782c59c9eca2582e58a4b9af99486e73da04"));
        const Act replyAct{ host.pub, kHub, kChannel, home.pub, QStringLiteral("42"), QStringLiteral("reply"), reply.postId, kTime, payloadFor(reply) };
        const QByteArray replySig = signAct(author.priv, replyAct);
        QCOMPARE(replySig.toHex(), QByteArray("82461d9df15504dd316ae652cf3f8096876e726b03c45ebae66d699968909f4f5a3d37861269eb3d75161cff41315fb3f9377b41b0f19326fb7de77758b8430b"));

        // Edit dropping a1, and one dropping everything (no files section at all).
        WaitingOp edit = post;
        edit.op = QStringLiteral("edit");
        edit.timeMs = kTime + 1000;
        edit.text = QStringLiteral("two files, one left");
        edit.files = { { a2, h2, 0 } };
        QCOMPARE(payloadHash(payloadFor(edit)).toHex(), QByteArray("f38d89bdb4ad7d4bf86911c9199647ef653770e43529c6b72ef2a0b14cb9f529"));
        const Act editAct{ host.pub, kHub, kChannel, home.pub, QStringLiteral("42"), QStringLiteral("edit"), kPostId, kTime + 1000, payloadFor(edit) };
        const QByteArray editSig = signAct(author.priv, editAct);
        QCOMPARE(editSig.toHex(), QByteArray("dc6ff326502d5bd2cb0223bf8bfa99f64b7d06482494eeb7994eb6df0c4dfc5623992954f0cb8681a324f4ade593b37e8036aabdf67756450d77c06aefc21d0a"));
        WaitingOp bare = edit;
        bare.timeMs = kTime + 2000;
        bare.text = QStringLiteral("no files left");
        bare.files.clear();
        QCOMPARE(payloadFor(bare).toHex(), QByteArray("6e6f2066696c6573206c656674"));
        const Act bareAct{ host.pub, kHub, kChannel, home.pub, QStringLiteral("42"), QStringLiteral("edit"), kPostId, kTime + 2000, payloadFor(bare) };
        QCOMPARE(signAct(author.priv, bareAct).toHex(), QByteArray("a14bb39d8b7a21559c621b861ae2231b020dbeac9744a5b42e0824ade1d31abe59a70844a62a34d3bab707af045e190944f65ffdb33f42e4eacdad201b939903"));

        // The post as the host sends it after the edit: files as posted, edit.files as kept; both verify, a1 is not shown.
        const Card card = vectorCard(home, host, author, homeFp);
        auto files = [](const QVector<FileRef>& list) {
            QJsonArray out;
            for (const FileRef& f : list) out.append(QJsonObject{ { "id", f.id }, { "hash", f.hash }, { "size", 100 } });
            return out;
        };
        QJsonObject obj{ { "seq", 1 }, { "postId", kPostId }, { "author", QJsonObject{ { "fp", homeFp }, { "userId", "42" } } },
                         { "time", double(kTime) }, { "stored", double(kTime) }, { "text", post.text },
                         { "sig", QString::fromLatin1(postSig.toBase64()) }, { "files", files(post.files) },
                         { "edit", QJsonObject{ { "time", double(kTime + 1000) }, { "text", edit.text }, { "sig", QString::fromLatin1(editSig.toBase64()) },
                                                { "files", files(edit.files) } } } };
        auto p = parsePost(obj);
        QVERIFY(p);
        QCOMPARE(p->files.size(), 2);
        QCOMPARE(p->shownFiles().size(), 1);
        QCOMPARE(p->shownFiles().first().id, a2);
        QCOMPARE(p->shownFiles().first().size, qint64(100));
        const ServerKey key{ home.pub, KeySource::Own };
        Verdict v = verifyPost(*p, host.pub, kHub, kChannel, { card }, key);
        QCOMPARE(v.check, Check::Valid);
        QVERIFY(v.editValid);

        // The failing cases: files dropped from the post, swapped, a hash swapped, raw ids for parked ones, the edit over both.
        Post dropped = *p;
        dropped.files.clear();
        QCOMPARE(verifyPost(dropped, host.pub, kHub, kChannel, { card }, key).check, Check::BadSignature);
        Post swapped = *p;
        std::swap(swapped.files[0], swapped.files[1]);
        QCOMPARE(verifyPost(swapped, host.pub, kHub, kChannel, { card }, key).check, Check::BadSignature);
        Post rehashed = *p;
        rehashed.files[0].hash = h3;
        QCOMPARE(verifyPost(rehashed, host.pub, kHub, kChannel, { card }, key).check, Check::BadSignature);
        WaitingOp raw = reply;
        raw.files = { { a3, h3, 0 }, { a4, h4, 0 } };
        QVERIFY(!verifyAct(author.pub, Act{ host.pub, kHub, kChannel, home.pub, QStringLiteral("42"), QStringLiteral("reply"), reply.postId, kTime,
                                             payloadFor(raw) }, replySig));
        Post editOverBoth = *p;
        editOverBoth.editFiles = p->files;
        Verdict both = verifyPost(editOverBoth, host.pub, kHub, kChannel, { card }, key);
        QCOMPARE(both.check, Check::Valid);
        QVERIFY(!both.editValid);
        // A forged edit is not applied: the post's own words and files stay (finding 10).
        const auto merged = merge(std::nullopt, editOverBoth, both);
        QVERIFY(merged);
        QVERIFY(!merged->first.edited);
        QCOMPARE(merged->first.shownFiles().size(), 2);

        // An edit that dropped every file (edit.files absent): nothing shown, the edit verifies over its text alone.
        QJsonObject none = obj;
        none["edit"] = QJsonObject{ { "time", double(kTime + 2000) }, { "text", bare.text },
                                    { "sig", QString::fromLatin1(signAct(author.priv, bareAct).toBase64()) } };
        p = parsePost(none);
        QVERIFY(p);
        QVERIFY(p->shownFiles().isEmpty());
        QVERIFY(verifyPost(*p, host.pub, kHub, kChannel, { card }, key).editValid);
    }

    // What a post's files are read as: bounded, well formed, an edit's only the post's; the view's ids.
    void parsing66() {
        const QString id1 = QStringLiteral("a1a2a3a4a5a6a7a8a9aaabacadaeafb0"), hash = QString(64, QLatin1Char('a'));
        QVERIFY(parseFiles(QJsonValue())->isEmpty());
        QVERIFY(!parseFiles(QJsonValue(QStringLiteral("x"))));
        QVERIFY(!parseFiles(QJsonArray{ QJsonObject{ { "id", id1 }, { "hash", hash.toUpper() } } }));
        QVERIFY(!parseFiles(QJsonArray{ QJsonObject{ { "id", id1 }, { "hash", hash } }, QJsonObject{ { "id", id1 }, { "hash", hash } } }));
        QJsonArray eleven;
        for (int i = 0; i < 11; ++i) eleven.append(QJsonObject{ { "id", QStringLiteral("%1").arg(i, 32, 16, QLatin1Char('0')) }, { "hash", hash } });
        QVERIFY(!parseFiles(eleven));
        eleven.removeLast();
        QCOMPARE(parseFiles(eleven)->size(), 10);

        // A post whose files do not read is not read; an edit naming a file the post lacks is not either.
        QJsonObject obj{ { "seq", 1 }, { "postId", kPostId }, { "author", QJsonObject{ { "fp", "" }, { "userId", "42" } } },
                         { "time", double(kTime) }, { "text", "x" }, { "sig", QString::fromLatin1(QByteArray(64, 1).toBase64()) },
                         { "files", QJsonArray{ QJsonObject{ { "id", id1 }, { "hash", hash } } } } };
        QVERIFY(parsePost(obj));
        QJsonObject badFiles = obj;
        badFiles["files"] = QJsonArray{ QJsonObject{ { "id", "zz" }, { "hash", hash } } };
        QVERIFY(!parsePost(badFiles));
        QJsonObject added = obj;
        added["edit"] = QJsonObject{ { "time", double(kTime + 1) }, { "text", "y" }, { "sig", QString::fromLatin1(QByteArray(64, 2).toBase64()) },
                                     { "files", QJsonArray{ QJsonObject{ { "id", QString(32, QLatin1Char('b')) }, { "hash", hash } } } } };
        QVERIFY(!parsePost(added));
        // Deleted and removed posts carry no files.
        QJsonObject removed = obj;
        removed["removed"] = QJsonObject{ { "time", double(kTime) } };
        QVERIFY(parsePost(removed)->files.isEmpty());

        // The view: a listed file by a local id bound to its hub and hash, anything else zeros.
        const QString key = hubKey(QString(), kHub);
        const QString local = localFileId(key, id1, hash);
        QVERIFY(synapsys::model::ids::isHexId(local));
        QVERIFY(local != localFileId(hubKey(QString(64, QLatin1Char('1')), kHub), id1, hash));
        QVERIFY(local != localFileId(key, id1, QString(64, QLatin1Char('b'))));
        const QString key32(32, QLatin1Char('k'));
        namespace markup = synapsys::utils::MessageMarkup;
        markup::Attachment a;
        a.id = id1;
        a.key = QByteArray(32, 7);
        a.type = QStringLiteral("png");
        a.width = a.height = 10;
        a.bytes = 100;
        a.name = QStringLiteral("x.png");
        markup::Attachment stranger = a;
        stranger.id = QString(32, QLatin1Char('c'));
        const QString text = markup::withAttachments({ a, stranger }, QStringLiteral("words"));
        const QVector<markup::Attachment> shown = markup::attachments(viewText(key, text, { { id1, hash, 0 } }));
        QCOMPARE(shown.size(), 2);
        QCOMPARE(shown[0].id, local);
        QCOMPARE(shown[1].id, QString(32, QLatin1Char('0')));
        QCOMPARE(markup::body(viewText(key, text, {})), QStringLiteral("words"));
    }

    // Search: the request's body, the answer read (channel per post, deleted ones out), bounds.
    void search66() {
        SearchRequest r;
        QVERIFY(searchBody(QString(), kHub, r, 0).isEmpty());   // asks for nothing
        r.channel = kChannel;
        QVERIFY(searchBody(QString(), kHub, r, 0).isEmpty());   // a channel alone is not a search
        r.text = QStringLiteral("  hello  ");
        r.has = QStringLiteral("image");
        r.authorFp = QString(64, QLatin1Char('a'));
        r.authorId = QStringLiteral("42");
        r.before = 5000;
        const QJsonObject body = searchBody(QString(), kHub, r, 25);
        QCOMPARE(body.value("text").toString(), QStringLiteral("hello"));
        QCOMPARE(body.value("channel").toString(), kChannel);
        QCOMPARE(body.value("has").toString(), QStringLiteral("image"));
        QCOMPARE(body.value("author").toObject().value("userId").toString(), QStringLiteral("42"));
        QCOMPARE(body.value("offset").toInt(), 25);
        QCOMPARE(body.value("limit").toInt(), kSearchPage);
        QVERIFY(!body.contains("after"));
        SearchRequest odd;
        odd.has = QStringLiteral("video");
        QVERIFY(searchBody(QString(), kHub, odd, 0).isEmpty());

        auto post = [](int seq, const QString& channel, bool reply) {
            QJsonObject o{ { "seq", seq }, { "postId", QStringLiteral("%1").arg(seq, 32, 16, QLatin1Char('0')) },
                           { "author", QJsonObject{ { "fp", "" }, { "userId", "42" } } }, { "time", double(kTime) }, { "text", "hello" },
                           { "sig", QString::fromLatin1(QByteArray(64, 1).toBase64()) } };
            if (!channel.isEmpty()) o["channel"] = channel;
            if (reply) o["thread"] = kPostId;
            return o;
        };
        QJsonObject deleted{ { "seq", 9 }, { "postId", QString(32, QLatin1Char('9')) }, { "author", QJsonObject{ { "fp", "" }, { "userId", "42" } } },
                             { "del", QJsonObject{ { "time", 1 }, { "sig", QString::fromLatin1(QByteArray(64, 3).toBase64()) } } }, { "channel", kChannel } };
        const QJsonObject answer{ { "status", "success" }, { "offset", 0 }, { "total", 7 }, { "more", true },
                                  { "posts", QJsonArray{ post(1, kChannel, false), post(2, QString(), true), deleted, post(3, "nope", false) } } };
        SearchPage page = parseSearch(answer, QString());
        QCOMPARE(page.found.size(), 1);   // no channel and a bad one are left out, as is the deleted one
        QCOMPARE(page.found[0].channel, kChannel);
        QCOMPARE(page.total, 7);
        QVERIFY(page.more);
        page = parseSearch(answer, kChannel);   // a search of one channel places the post without one
        QCOMPARE(page.found.size(), 2);
        QVERIFY(page.found[1].post.isReply());
    }

    // The controller: posts with files on the wire, edits that keep or drop only, Retry asks for an upload, search pages.
    void controller66() {
        const Keys own = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const QString ownFp = fpOf(own.pub);
        synapsys::controller::HubController hubs;
        QVector<QPair<Magic, QJsonObject>> sent;
        hubs.setSender([&](Magic magic, const QJsonObject& body) { sent.append({ magic, body }); return true; });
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
        const QString other = QStringLiteral("22222222222222222222222222222222");
        const QJsonObject lobby{ { "id", kChannel }, { "name", "lobby" }, { "type", "text" }, { "position", 0 }, { "last", 1 } };
        const QJsonObject second{ { "id", other }, { "name", "media" }, { "type", "text" }, { "position", 1 }, { "last", 0 } };
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ QJsonObject{
            { "hub", hub }, { "hostFp", "" }, { "name", "Here" }, { "joined", true }, { "maxFileMb", 25 },
            { "channels", QJsonArray{ lobby, second } } } } } });
        QCOMPARE(hubs.hub(key)->maxFileMb, 25);
        QVERIFY(hubs.open(key, kChannel));
        const Card me = makeCard(own, own.pub, hub, author.pub, ownFp, QStringLiteral("42"), QStringLiteral("kestrel"), QString(), QString());
        const QJsonObject meJson{ { "fp", me.fp }, { "userId", me.userId }, { "username", me.username }, { "displayName", "" }, { "avatarHash", "" },
                                  { "signPub", QString::fromLatin1(me.signPub.toBase64()) }, { "issuedAt", double(me.issuedAt) },
                                  { "cardSig", QString::fromLatin1(me.cardSig.toBase64()) } };
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "total", 1 },
                                                             { "members", QJsonArray{ meJson } } });

        // A post with two files: signed with them, both on the wire; eleven are refused before anything goes.
        const QString hash = blobHash("blob"), id1 = QString(32, QLatin1Char('1')), id2 = QString(32, QLatin1Char('2'));
        sent.clear();
        using AE = synapsys::controller::HubController::ActError;
        QCOMPARE(hubs.post(QStringLiteral("with files"), { { id1, hash, 0 }, { id2, hash, 0 } }), AE::None);
        const QJsonObject body = sent.last().second;
        QCOMPARE(body.value("files").toArray().size(), 2);
        const WaitingOp* w = hubs.waitingOp(body.value("opId").toString());
        QVERIFY(w);
        const Act signedPost{ own.pub, hub, kChannel, own.pub, QStringLiteral("42"), QStringLiteral("post"), w->postId, w->timeMs, payloadFor(*w) };
        QVERIFY(verifyAct(author.pub, signedPost, w->sig));
        QVERIFY(payloadFor(*w).contains('\0'));
        QVector<FileRef> many;
        for (int i = 0; i < 11; ++i) many.append({ QStringLiteral("%1").arg(i, 32, 16, QLatin1Char('0')), hash, 0 });
        QCOMPARE(hubs.post(QStringLiteral("x"), many), AE::Full);

        // The post comes back: an edit keeps a file or drops it, never adds one.
        QJsonObject stored{ { "seq", 1 }, { "postId", w->postId }, { "author", QJsonObject{ { "fp", ownFp }, { "userId", "42" } } },
                            { "time", double(w->timeMs) }, { "stored", double(w->timeMs) }, { "text", w->text },
                            { "sig", QString::fromLatin1(w->sig.toBase64()) },
                            { "files", QJsonArray{ QJsonObject{ { "id", id1 }, { "hash", hash }, { "size", 4 } },
                                                   QJsonObject{ { "id", id2 }, { "hash", hash }, { "size", 4 } } } } };
        const QString postId = w->postId;
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "channel", kChannel }, { "kind", "post" }, { "post", stored } });
        QCOMPARE(hubs.checkOf(1), Check::Valid);
        QCOMPARE(hubs.posts().first().shownFiles().size(), 2);
        QCOMPARE(hubs.edit(postId, QStringLiteral("added"), { { QString(32, QLatin1Char('3')), hash, 0 } }), AE::NotAllowed);
        sent.clear();
        QCOMPARE(hubs.edit(postId, QStringLiteral("one left"), { { id2, hash, 0 } }), AE::None);
        QCOMPARE(sent.last().second.value("files").toArray().size(), 1);

        // A failed post with files: Retry asks for its files again, then goes with the new ids, signed again.
        QCOMPARE(hubs.post(QStringLiteral("again"), { { id1, hash, 0 } }), AE::None);
        const QString opId = sent.last().second.value("opId").toString();
        hubs.onFrame(Magic::HubOpState, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "opId", opId }, { "state", "expired" } });
        QSignalSpy wanted(&hubs, &synapsys::controller::HubController::reuploadWanted);
        sent.clear();
        hubs.retry(opId);
        QCOMPARE(wanted.size(), 1);
        QVERIFY(sent.isEmpty());   // nothing goes before the files are up again
        const QString fresh = QString(32, QLatin1Char('4'));
        hubs.retryWith(opId, QStringLiteral("again"), { { fresh, hash, 0 } });
        QCOMPARE(sent.size(), 1);
        const QJsonObject again = sent.last().second;
        QVERIFY(again.value("opId").toString() != opId);
        QCOMPARE(again.value("files").toArray().first().toObject().value("id").toString(), fresh);
        const WaitingOp* retried = hubs.waitingOp(again.value("opId").toString());
        QVERIFY(retried && retried->retried);
        QVERIFY(verifyAct(author.pub, Act{ own.pub, hub, kChannel, own.pub, QStringLiteral("42"), QStringLiteral("post"), retried->postId,
                                            retried->timeMs, payloadFor(*retried) }, retried->sig));

        // Search (review 4): one on the wire; one typed over meanwhile waits and goes when the first is answered (that
        // answer dropped); results checked in their own channel; one in a channel not of this hub left out.
        QSignalSpy changed(&hubs, &synapsys::controller::HubController::searchChanged);
        SearchRequest r;
        r.text = QStringLiteral("with");
        sent.clear();
        hubs.search(r);
        r.text = QStringLiteral("files");
        hubs.search(r);
        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent.last().first, Magic::HubSearch);
        QCOMPARE(sent.last().second.value("text").toString(), QStringLiteral("with"));
        QJsonObject inOther = stored;
        inOther["channel"] = other;   // signed for lobby: fails in media
        QJsonObject inLobby = stored;
        inLobby["channel"] = kChannel;
        QJsonObject stranger = stored;
        stranger["channel"] = QString(32, QLatin1Char('f'));
        const QJsonObject page{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 0 }, { "total", 3 }, { "more", true },
                                { "posts", QJsonArray{ inLobby, stranger } } };
        hubs.onFrame(Magic::HubSearchResponse, page);   // the first one's answer: stale, the newest goes now
        QVERIFY(!hubs.searchState().loaded);
        QCOMPARE(sent.size(), 2);
        QCOMPARE(sent.last().second.value("text").toString(), QStringLiteral("files"));
        QCOMPARE(sent.last().second.value("limit").toInt(), kSearchPage);
        QJsonObject otherHub = page;
        otherHub["hub"] = QString(32, QLatin1Char('9'));
        hubs.onFrame(Magic::HubSearchResponse, otherHub);   // not the one on the wire
        QVERIFY(!hubs.searchState().loaded);
        hubs.onFrame(Magic::HubSearchResponse, page);
        QVERIFY(hubs.searchState().loaded);
        QCOMPARE(hubs.searchState().found.size(), 1);
        QCOMPARE(hubs.searchCheckOf(postId), Check::Valid);
        QCOMPARE(hubs.searchState().next, 2);
        sent.clear();
        hubs.loadMoreSearch();
        QCOMPARE(sent.last().second.value("offset").toInt(), 2);
        QJsonObject later = inOther;
        later["postId"] = QString(32, QLatin1Char('e'));
        later["seq"] = 5;
        hubs.onFrame(Magic::HubSearchResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 2 },
                                                            { "total", 9 }, { "more", true }, { "posts", QJsonArray{ later } } });
        QCOMPARE(hubs.searchState().found.size(), 2);
        QCOMPARE(hubs.searchCheckOf(QString(32, QLatin1Char('e'))), Check::BadSignature);

        // Review 7: a later page's failure keeps what was found (moreError), nothing more is asked.
        hubs.loadMoreSearch();
        hubs.onFrame(Magic::HubSearchResponse, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "offset", 3 }, { "error", "HOST_OFFLINE" } });
        QCOMPARE(hubs.searchState().found.size(), 2);
        QVERIFY(hubs.searchState().error.isEmpty());
        QCOMPARE(hubs.searchState().moreError, QStringLiteral("HOST_OFFLINE"));
        QVERIFY(!hubs.searchState().more);
        QVERIFY(!hubs.searchState().pending);

        // An answer for another page than asked is a failure, said (never a spinner left waiting).
        hubs.search(r);
        const int before = int(changed.size());
        hubs.onFrame(Magic::HubSearchResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 7 },
                                                            { "posts", QJsonArray{} } });
        QVERIFY(changed.size() > before);
        QCOMPARE(hubs.searchState().error, QStringLiteral("SERVER_ERROR"));
        QVERIFY(!hubs.searchState().pending);

        // Paging stops at the host's reach: offset + limit never past 500; the next page starts where the posts read ended.
        hubs.search(r);
        QJsonArray junk;
        for (int i = 0; i < kSearchPage; ++i) junk.append(QJsonObject{ { "seq", "x" } });   // read as posts, none valid
        int asked = 0;
        for (int round = 0; round < 30 && hubs.searchState().pending; ++round) {
            const QJsonObject q = sent.last().second;
            QVERIFY(q.value("offset").toInt() + q.value("limit").toInt() <= kSearchReach);
            asked = q.value("offset").toInt();
            hubs.onFrame(Magic::HubSearchResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub },
                                                                { "offset", asked }, { "total", 1000 }, { "more", true }, { "posts", junk } });
            hubs.loadMoreSearch();
        }
        QCOMPARE(asked, kSearchReach - kSearchPage);
        QCOMPARE(hubs.searchState().next, kSearchReach);
        QVERIFY(!hubs.searchState().more);

        // The host's index building: RATE_LIMITED with retryAfterSeconds is waited out, the page still searching, asked again.
        hubs.search(r);
        sent.clear();
        hubs.onFrame(Magic::HubSearchResponse, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "offset", 0 }, { "error", "RATE_LIMITED" },
                                                            { "retryAfterSeconds", 1 } });
        QVERIFY(hubs.searchState().pending);
        QVERIFY(hubs.searchState().error.isEmpty());
        QVERIFY(sent.isEmpty());
        QVERIFY(QTest::qWaitFor([&] { return !sent.isEmpty(); }, 2500));
        QCOMPARE(sent.last().first, Magic::HubSearch);
        QCOMPARE(sent.last().second.value("text").toString(), r.text);
        // A newer search meanwhile cancels a waiting retry.
        hubs.onFrame(Magic::HubSearchResponse, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "offset", 0 }, { "error", "RATE_LIMITED" },
                                                            { "retryAfterSeconds", 1 } });
        hubs.clearSearch();
        sent.clear();
        QTest::qWait(1300);
        QVERIFY(sent.isEmpty());

        // A search on its way when the connection goes is said lost.
        hubs.search(r);
        QVERIFY(hubs.searchState().pending);
        hubs.onDisconnected();
        QVERIFY(!hubs.searchState().pending);
        QCOMPARE(hubs.searchState().error, QStringLiteral("DISCONNECTED"));
        hubs.onConnected();

        // Errors: the host away is said, the search kept for its return; another hub's answer is not this one's.
        hubs.search(r);
        hubs.onFrame(Magic::HubSearchResponse, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "error", "HOST_OFFLINE" } });
        QCOMPARE(hubs.searchState().error, QStringLiteral("HOST_OFFLINE"));
        QVERIFY(hubs.searchState().found.isEmpty());
        hubs.close();
        QVERIFY(!hubs.searchState().loaded);
        QVERIFY(changed.size() >= 4);
    }

    // Review 2: a forged edit held while its author's card was missing is taken off once the post checks Valid — in the
    // pins (and every other list), not only in the channel's.
    void forgedEditStrippedOnRecheck66() {
        const Keys own = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const QString ownFp = fpOf(own.pub);
        synapsys::controller::HubController hubs;
        QVector<QPair<Magic, QJsonObject>> sent;
        hubs.setSender([&](Magic magic, const QJsonObject& body) { sent.append({ magic, body }); return true; });
        synapsys::controller::HubController::Identity id;
        id.serverKey = [&] { return own.pub; };
        id.userId = [] { return QStringLiteral("42"); };
        id.signPrivateKey = [&] { return author.priv; };
        id.homeName = [] { return QStringLiteral("Syntagma"); };
        hubs.setIdentity(id);
        hubs.onConnected();
        const QString hub = kHub, key = hubKey(QString(), hub);
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ QJsonObject{
            { "hub", hub }, { "hostFp", "" }, { "name", "Here" }, { "joined", true },
            { "channels", QJsonArray{ QJsonObject{ { "id", kChannel }, { "name", "lobby" }, { "type", "text" }, { "last", 1 } } } } } } } });
        QVERIFY(hubs.open(key, kChannel));
        hubs.setPinsShown(true);
        const Act a{ own.pub, hub, kChannel, own.pub, QStringLiteral("42"), QStringLiteral("post"), kPostId, kTime, QByteArray("real words") };
        const QJsonObject pinned{ { "seq", 1 }, { "postId", kPostId }, { "author", QJsonObject{ { "fp", ownFp }, { "userId", "42" } } },
                                  { "time", double(kTime) }, { "text", "real words" }, { "pinned", true },
                                  { "sig", QString::fromLatin1(signAct(author.priv, a).toBase64()) },
                                  { "edit", QJsonObject{ { "time", double(kTime + 5) }, { "text", "forged words" },
                                                         { "sig", QString::fromLatin1(QByteArray(64, 7).toBase64()) } } } };
        hubs.onFrame(Magic::HubPinsResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
                                                          { "posts", QJsonArray{ pinned } } });
        QCOMPARE(hubs.pins().posts.size(), 1);
        QCOMPARE(hubs.pins().checks.value(kPostId), Check::NoCard);   // no card yet: not shown, kept as it came
        const Card me = makeCard(own, own.pub, hub, author.pub, ownFp, QStringLiteral("42"), QStringLiteral("kestrel"), QString(), QString());
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "total", 1 },
            { "members", QJsonArray{ QJsonObject{ { "fp", me.fp }, { "userId", me.userId }, { "username", me.username }, { "displayName", "" },
                                                  { "avatarHash", "" }, { "signPub", QString::fromLatin1(me.signPub.toBase64()) },
                                                  { "issuedAt", double(me.issuedAt) }, { "cardSig", QString::fromLatin1(me.cardSig.toBase64()) } } } } });
        QCOMPARE(hubs.pins().checks.value(kPostId), Check::Valid);
        QVERIFY(!hubs.pins().posts.first().edited);
        QCOMPARE(hubs.pins().posts.first().shownText(), QStringLiteral("real words"));
    }

    // --- Calls (protocol 67, 17g-6c) ---------------------------------------------------------------------------

    // The call key the host seals to a participant's card key opens with the account's identity key and no other.
    void callKeySealedToTheCardKey67() {
        const Keys me = fromSeed(kAuthorSeed), other = fromSeed(kHomeSeed);
        QByteArray key(32, Qt::Uninitialized);
        randombytes_buf(key.data(), 32);
        auto sealTo = [&](const QByteArray& signPub) {
            unsigned char curve[crypto_box_PUBLICKEYBYTES];
            if (crypto_sign_ed25519_pk_to_curve25519(curve, reinterpret_cast<const unsigned char*>(signPub.constData())) != 0) return QByteArray();
            QByteArray sealed(32 + crypto_box_SEALBYTES, 0);
            crypto_box_seal(reinterpret_cast<unsigned char*>(sealed.data()), reinterpret_cast<const unsigned char*>(key.constData()), 32, curve);
            return sealed;
        };
        const QByteArray sealed = sealTo(me.pub);
        QCOMPARE(sealed.size(), kSealedCallKeyBytes);
        const auto opened = openCallKey(sealed, me.pub, me.priv);
        QVERIFY(opened.has_value());
        QCOMPARE(*opened, key);

        // Sealed to another card: nothing; with another's keys: nothing; one bit off: nothing; a wrong size: nothing.
        QVERIFY(!openCallKey(sealTo(other.pub), me.pub, me.priv));
        QVERIFY(!openCallKey(sealed, other.pub, other.priv));
        QByteArray flipped = sealed;
        flipped[40] = char(flipped[40] ^ 1);
        QVERIFY(!openCallKey(flipped, me.pub, me.priv));
        QVERIFY(!openCallKey(sealed.left(79), me.pub, me.priv));
        QVERIFY(!openCallKey(sealed + QByteArray(1, 0), me.pub, me.priv));
        QVERIFY(!openCallKey(sealed, me.pub, me.priv.left(32)));
        QVERIFY(!openCallKey(QByteArray(80, 0), me.pub, me.priv));
    }

    // Rotation: key indexes move round a ring of 16, one step per new key; only a newer one replaces the one held.
    void callKeyRotation67() {
        QVERIFY(takeCallKey(-1, 0));
        QVERIFY(takeCallKey(-1, 15));
        QVERIFY(takeCallKey(0, 1));
        QVERIFY(takeCallKey(3, 9));
        QVERIFY(takeCallKey(15, 0));     // round the ring
        QVERIFY(takeCallKey(14, 1));
        QVERIFY(!takeCallKey(1, 1));     // the same key again changes nothing
        QVERIFY(!takeCallKey(5, 4));     // an older one, late
        QVERIFY(!takeCallKey(0, 15));    // the one before, late
        QVERIFY(!takeCallKey(-1, -1));
        QVERIFY(!takeCallKey(0, 16));
        QVERIFY(!takeCallKey(2, 11));    // more than half the ring ahead reads as behind
    }

    // Who is who: a participant's number from (fp, userId) is the number the engine reads their LiveKit identity as,
    // hosted here or elsewhere, for this server's own people, the host's and a third server's.
    void callIdentityMapping67() {
        namespace peer = synapsys::network::peer;
        namespace callpeers = synapsys::voice::callpeers;
        const Keys own = fromSeed(kHomeSeed), host = fromSeed(kHostSeed), third = fromSeed(kAuthorSeed);
        const QString ownFp = fpOf(own.pub), hostFp = fpOf(host.pub), thirdFp = fpOf(third.pub);
        QCOMPARE(peer::fingerprintOf(own.pub), ownFp);
        const QString ownTag = peer::tagOfServerKey(own.pub), hostTag = peer::tagOfServerKey(host.pub), thirdTag = peer::tagOfServerKey(third.pub);
        const QString slot = QStringLiteral("0123456789abcdef0123456789abcdef");

        // Hosted here: this server's people are u<id>.<device>, the others r<tag>-<id>.<slot>.
        QCOMPARE(callpeers::numberOfIdentity(QStringLiteral("u42.") + slot), callNumber(ownFp, QStringLiteral("42"), ownFp, own.pub));
        QCOMPARE(callNumber(ownFp, QStringLiteral("42"), ownFp, QByteArray()), quint64(42));
        QCOMPARE(callpeers::numberOfIdentity(QStringLiteral("r") + thirdTag + QStringLiteral("-7.") + slot),
                 callNumber(thirdFp, QStringLiteral("7"), ownFp, third.pub));

        // Hosted elsewhere: the host's people are u<id> under its tag; this server's own come back under its tag and are
        // this server's ids again; a third server's keep theirs.
        QCOMPARE(callpeers::numberOfIdentity(QStringLiteral("u5.") + slot, hostTag, ownTag), callNumber(hostFp, QStringLiteral("5"), ownFp, host.pub));
        QVERIFY(peer::isRemoteNumber(callNumber(hostFp, QStringLiteral("5"), ownFp, host.pub)));
        QCOMPARE(callpeers::numberOfIdentity(QStringLiteral("r") + ownTag + QStringLiteral("-42.") + slot, hostTag, ownTag), quint64(42));
        QCOMPARE(callpeers::numberOfIdentity(QStringLiteral("r") + thirdTag + QStringLiteral("-7.") + slot, hostTag, ownTag),
                 callNumber(thirdFp, QStringLiteral("7"), ownFp, third.pub));
        QCOMPARE(callpeers::keyOfIdentity(QStringLiteral("r") + ownTag + QStringLiteral("-42.") + slot, hostTag, ownTag), QStringLiteral("42"));

        // Without the own tag (a DM call), the own server's form stays a remote key; strictness is unchanged.
        QCOMPARE(callpeers::keyOfIdentity(QStringLiteral("r") + ownTag + QStringLiteral("-42.") + slot, hostTag), QStringLiteral("r") + ownTag + QStringLiteral("-42"));
        QCOMPARE(callpeers::numberOfIdentity(QStringLiteral("r") + ownTag + QStringLiteral("-42"), hostTag, ownTag), quint64(0));
        QCOMPARE(callpeers::numberOfIdentity(QStringLiteral("r") + ownTag + QStringLiteral("-042.") + slot, hostTag, ownTag), quint64(0));
        QCOMPARE(callpeers::numberOfIdentity(QStringLiteral("r") + ownTag.toUpper() + QStringLiteral("-42.") + slot, hostTag, ownTag), quint64(0));

        // A server whose key is not known has no number; nor has a malformed id.
        QCOMPARE(callNumber(thirdFp, QStringLiteral("7"), ownFp, QByteArray()), quint64(0));
        QCOMPARE(callNumber(thirdFp, QStringLiteral("07"), ownFp, third.pub), quint64(0));
    }

    // The frames as read: channel kinds, participants, the list, a ticket's way in.
    void callParsing67() {
        const QString fp = QString(64, QLatin1Char('a')), fp2 = QString(64, QLatin1Char('b'));
        const auto voice = parseChannel(QJsonObject{ { "id", kChannel }, { "name", "Workbench" }, { "type", "voice" }, { "position", 1 } });
        QVERIFY(voice && voice->kind == synapsys::model::ChannelType::Voice && voice->isCall() && !voice->announcement && voice->maxStreams == 0);
        const auto streaming = parseChannel(QJsonObject{ { "id", kChannel }, { "name", "Stage" }, { "type", "streaming" } });
        QVERIFY(streaming && streaming->kind == synapsys::model::ChannelType::Streaming && streaming->maxStreams == kStreamsDefault);
        QCOMPARE(parseChannel(QJsonObject{ { "id", kChannel }, { "name", "S" }, { "type", "streaming" }, { "maxStreams", 9 } })->maxStreams, 9);
        QCOMPARE(parseChannel(QJsonObject{ { "id", kChannel }, { "name", "S" }, { "type", "streaming" }, { "maxStreams", 99 } })->maxStreams, kStreamsDefault);
        QVERIFY(!parseChannel(QJsonObject{ { "id", kChannel }, { "name", "S" }, { "type", "video" } }));
        QCOMPARE(kindWord(synapsys::model::ChannelType::Streaming), QStringLiteral("streaming"));
        QCOMPARE(kindOf(QStringLiteral("voice")), std::optional<synapsys::model::ChannelType>(synapsys::model::ChannelType::Voice));

        const QJsonArray members{
            QJsonObject{ { "fp", fp }, { "userId", "5" }, { "muted", true }, { "screen", true }, { "title", "Bench\ncam" }, { "liveSince", 1767225600000.0 } },
            QJsonObject{ { "fp", fp }, { "userId", "5" } },                                  // the same member again
            QJsonObject{ { "fp", "" }, { "userId", "6" } },                                   // no fp: never this server's short form
            QJsonObject{ { "fp", fp2 }, { "userId", "07" } },                                 // a malformed id
            QJsonObject{ { "fp", fp2 }, { "userId", 9 }, { "voice", false }, { "serverMuted", true }, { "watching", true } },
            QJsonObject{ { "fp", fp2 }, { "userId", "10" }, { "screen", true }, { "watching", true } } };
        const QVector<CallMember> read = parseCallMembers(members);
        QCOMPARE(read.size(), 3);
        QVERIFY(read[0].muted && read[0].screen && read[0].live() && read[0].liveSince > 0);
        QCOMPARE(read[0].title, QStringLiteral("Bench cam"));
        QVERIFY(!read[1].voice && read[1].serverMuted);
        QVERIFY(read[1].watching);
        QVERIFY(!read[2].watching);                   // never watching one's own screen

        const auto list = parseCallList(QJsonArray{ QJsonObject{ { "channel", kChannel }, { "members", members } },
                                                    QJsonObject{ { "channel", kChannel }, { "members", QJsonArray{} } },
                                                    QJsonObject{ { "channel", "nope" }, { "members", members } },
                                                    QJsonObject{ { "channel", kPostId }, { "members", QJsonArray{} } } });
        QCOMPARE(list.size(), 1);
        QCOMPARE(list.value(kChannel).size(), 3);

        // A ticket: the host's member's direct one, or the tunnel's with the relay; never both, never neither.
        QCOMPARE(callWayOf(QJsonObject{ { "url", "wss://lk" }, { "token", "t" } }), CallWay::Direct);
        QCOMPARE(callWayOf(QJsonObject{ { "tunnel", true }, { "relay", QJsonObject{} } }), CallWay::Tunnel);
        QCOMPARE(callWayOf(QJsonObject{ { "tunnel", true }, { "relay", QJsonObject{} }, { "token", "t" } }), CallWay::None);
        QCOMPARE(callWayOf(QJsonObject{ { "tunnel", true } }), CallWay::None);
        QCOMPARE(callWayOf(QJsonObject{}), CallWay::None);
        QCOMPARE(callIdOf(QJsonObject{ { "callId", kPostId } }), kPostId);
        QVERIFY(callIdOf(QJsonObject{ { "callId", kPostId.toUpper() } }).isEmpty());
    }

    // A call channel keeps posts under its call, as a local one keeps its chat: history asked, posts allowed.
    void callChannelsInTheController67() {
        const Keys own = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        synapsys::controller::HubController hubs;
        QVector<QPair<Magic, QJsonObject>> sent;
        hubs.setSender([&](Magic magic, const QJsonObject& body) { sent.append({ magic, body }); return true; });
        synapsys::controller::HubController::Identity id;
        id.serverKey = [&] { return own.pub; };
        id.userId = [] { return QStringLiteral("42"); };
        id.signPrivateKey = [&] { return author.priv; };
        id.signPublicKey = [&] { return author.pub; };
        id.homeName = [] { return QStringLiteral("Syntagma"); };
        hubs.setIdentity(id);
        hubs.onConnected();
        const QString key = hubKey(QString(), kHub);
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ QJsonObject{
            { "hub", kHub }, { "hostFp", "" }, { "name", "Here" }, { "joined", true },
            { "channels", QJsonArray{ QJsonObject{ { "id", kChannel }, { "name", "Workbench" }, { "type", "voice" } },
                                      QJsonObject{ { "id", kPostId }, { "name", "lobby" }, { "type", "text" }, { "position", 1 } } } } } } } });
        QCOMPARE(hubs.hub(key)->channels.size(), 2);
        sent.clear();
        QVERIFY(hubs.open(key, kChannel));
        QVERIFY(std::any_of(sent.begin(), sent.end(), [](const auto& x) { return x.first == Magic::HubHistory; }));
        QVERIFY(hubs.mayPost(key, kChannel));
        QVERIFY(hubs.channel(key, kChannel)->isCall());
        QVERIFY(!hubs.channel(key, kPostId)->isCall());
    }

    // Review 2: a sealed key counts only with the host's signature over it, for this session, index and hub channel.
    void callKeySigned67() {
        const Keys host = fromSeed(kHostSeed), other = fromSeed(kHomeSeed);
        const QString callId = QStringLiteral("abcdefabcdefabcdefabcdefabcdef01");
        const QByteArray sealed(80, 7);
        const QByteArray message = synapsys::network::hubCallKeyMessage(host.pub, kHub.toLatin1(), kChannel.toLatin1(), callId.toLatin1(), 5,
                                                                        payloadHash(sealed));
        QVERIFY(message.startsWith("SynapSYS/plexus/hub/callkey/v1"));
        auto sign = [&](const Keys& k) {
            QByteArray sig(64, 0);
            crypto_sign_detached(reinterpret_cast<unsigned char*>(sig.data()), nullptr, reinterpret_cast<const unsigned char*>(message.constData()),
                                 message.size(), reinterpret_cast<const unsigned char*>(k.priv.constData()));
            return sig;
        };
        const QByteArray sig = sign(host);
        QVERIFY(verifyCallKey(host.pub, kHub, kChannel, callId, 5, sealed, sig));
        QVERIFY(!verifyCallKey(host.pub, kHub, kChannel, QStringLiteral("abcdefabcdefabcdefabcdefabcdef02"), 5, sealed, sig));  // another session
        QVERIFY(!verifyCallKey(other.pub, kHub, kChannel, callId, 5, sealed, sig));                                          // not the host
        QVERIFY(!verifyCallKey(host.pub, kHub, kChannel, callId, 5, sealed, sign(other)));                                   // signed by another
        QVERIFY(!verifyCallKey(host.pub, kHub, kChannel, callId, 6, sealed, sig));                                           // another index
        QVERIFY(!verifyCallKey(host.pub, kHub, kPostId, callId, 5, sealed, sig));                                            // another channel
        QByteArray swapped = sealed;
        swapped[3] = 8;
        QVERIFY(!verifyCallKey(host.pub, kHub, kChannel, callId, 5, swapped, sig));                                          // another box
        QVERIFY(!verifyCallKey(host.pub, kHub, kChannel, callId, 5, sealed, sig.left(63)));
        QVERIFY(!verifyCallKey(QByteArray(), kHub, kChannel, callId, 5, sealed, sig));
        QVERIFY(!verifyCallKey(host.pub, kHub, kChannel, callId, 16, sealed, sig));
    }

    // Review 2: the server's call key vector (W/17G6C-SPEC.md "Call key vector"), reproduced and checked.
    void callKeyVector67() {
        const Keys host = fromSeed(kAuthorSeed);   // bytes 0x40..0x5f
        QCOMPARE(host.pub.toHex(), QByteArray("2543b92ff1095511476adc8369db6ddc933665a11978dda1404ee1066ca9559d"));
        const QString hub = QStringLiteral("0123456789abcdef0123456789abcdef"), channel = QStringLiteral("fedcba9876543210fedcba9876543210");
        const QString callId = QStringLiteral("00112233445566778899aabbccddeeff");
        QByteArray sealed(80, 0);
        for (int i = 0; i < 80; ++i) sealed[i] = char(i);
        QCOMPARE(payloadHash(sealed).toHex(), QByteArray("066de1009daca2b8390a9dc734bce547ac4e3cc4531645bb8b9cbc0070941d88"));
        const QByteArray message = synapsys::network::hubCallKeyMessage(host.pub, hub.toLatin1(), channel.toLatin1(), callId.toLatin1(), 3,
                                                                        payloadHash(sealed));
        QCOMPARE(message.toHex(), QByteArray("53796e61705359532f706c657875732f6875622f63616c6c6b65792f7631000000202543b92ff1095511476adc8369db6ddc933665a11978dda1404ee1066ca9559d000000203031323334353637383961626364656630313233343536373839616263646566000000206665646362613938373635343332313066656463626139383736353433323130000000203030313132323333343435353636373738383939616162626363646465656666000000013300000020066de1009daca2b8390a9dc734bce547ac4e3cc4531645bb8b9cbc0070941d88"));
        const QByteArray sig = hex("4a4235adacad2de925ec2734f2b4150979d396e4aa5a093d0cb0869207cdd87c4c72983cf06dc9ce90ed882d13a2274a9cee2067855f1c5cb16329373b22af08");
        QByteArray mine(64, 0);
        crypto_sign_detached(reinterpret_cast<unsigned char*>(mine.data()), nullptr, reinterpret_cast<const unsigned char*>(message.constData()),
                             message.size(), reinterpret_cast<const unsigned char*>(host.priv.constData()));
        QCOMPARE(mine.toHex(), sig.toHex());
        QVERIFY(verifyCallKey(host.pub, hub, channel, callId, 3, sealed, sig));
        QVERIFY(!verifyCallKey(host.pub, hub, channel, QStringLiteral("00112233445566778899aabbccddeef0"), 3, sealed, sig));  // wrong callId
        QVERIFY(!verifyCallKey(fromSeed(kHostSeed).pub, hub, channel, callId, 3, sealed, sig));                              // wrong key
        QVERIFY(!verifyCallKey(host.pub, hub, channel, callId, 4, sealed, sig));
    }

    // --- 17g-6d ------------------------------------------------------------------------------------------------

    // M8: the former hosts' chain: each fp the fingerprint of its key, each sig its key's over hubMovedMessage(key, hub,
    // next key, time), each next the following key, the last the current host's.
    void hostChain68() {
        const Keys a = fromSeed(kHostSeed), b = fromSeed(kHomeSeed), c = fromSeed(kThirdSeed);
        QVERIFY(synapsys::network::hubMovedMessage(a.pub, kHub.toLatin1(), b.pub, kTime).startsWith("SynapSYS/plexus/hub/moved/v1"));

        // None: nothing to vouch for, and valid. One move A -> B, B the host.
        QVERIFY(verifyHostChain(kHub, {}, b.pub) && verifyHostChain(kHub, {}, b.pub)->isEmpty());
        const FormerHost ab = moveLink(a, b.pub, kHub, kTime);
        auto keys = verifyHostChain(kHub, { ab }, b.pub);
        QVERIFY(keys && keys->size() == 1 && keys->value(fpOf(a.pub)) == a.pub);

        // A second move appends: A -> B -> C, C the host.
        const FormerHost bc = moveLink(b, c.pub, kHub, kTime + 1000);
        keys = verifyHostChain(kHub, { ab, bc }, c.pub);
        QVERIFY(keys && keys->size() == 2 && keys->value(fpOf(b.pub)) == b.pub);

        // Not ending at the host: A -> B while C hosts; A -> B -> C while B hosts; the order turned round.
        QVERIFY(!verifyHostChain(kHub, { ab }, c.pub));
        QVERIFY(!verifyHostChain(kHub, { ab, bc }, b.pub));
        QVERIFY(!verifyHostChain(kHub, { bc, ab }, c.pub));
        QVERIFY(!verifyHostChain(kHub, { ab }, QByteArray()));

        // A broken link: a signature changed, the middle one left out, another time than signed, another hub.
        FormerHost bad = bc;
        bad.sig[3] = char(bad.sig[3] ^ 1);
        QVERIFY(!verifyHostChain(kHub, { ab, bad }, c.pub));
        QVERIFY(!verifyHostChain(kHub, { moveLink(a, b.pub, kHub, kTime), moveLink(c, b.pub, kHub, kTime) }, b.pub));
        FormerHost late = ab;
        late.time += 1;
        QVERIFY(!verifyHostChain(kHub, { late }, b.pub));
        QVERIFY(!verifyHostChain(QStringLiteral("11111111111111111111111111111111"), { ab }, b.pub));

        // A wrong fingerprint for the key, a next naming another server, a host signed by another's key, one handing to itself.
        FormerHost wrongFp = ab;
        wrongFp.fp = fpOf(c.pub);
        QVERIFY(!verifyHostChain(kHub, { wrongFp }, b.pub));
        FormerHost wrongNext = ab;
        wrongNext.next = fpOf(c.pub);
        QVERIFY(!verifyHostChain(kHub, { wrongNext }, b.pub));
        FormerHost forged = moveLink(c, b.pub, kHub, kTime);
        forged.fp = fpOf(a.pub);
        forged.key = a.pub;
        QVERIFY(!verifyHostChain(kHub, { forged }, b.pub));
        QVERIFY(!verifyHostChain(kHub, { moveLink(b, b.pub, kHub, kTime) }, b.pub));

        // As read: absent is none; anything malformed, or more than 16, is not believed at all.
        const auto parsed = parseHosts(QJsonArray{ hostJson(ab), hostJson(bc) });
        QVERIFY(parsed && parsed->size() == 2 && parsed->at(1).next == fpOf(c.pub) && parsed->at(0).sig == ab.sig);
        QVERIFY(verifyHostChain(kHub, *parsed, c.pub));
        QVERIFY(parseHosts(QJsonValue()) && parseHosts(QJsonValue())->isEmpty());
        QVERIFY(!parseHosts(QJsonValue(QStringLiteral("x"))));
        QJsonObject shortKey = hostJson(ab);
        shortKey["key"] = QStringLiteral("AAAA");
        QVERIFY(!parseHosts(QJsonArray{ hostJson(bc), shortKey }));
        QJsonObject noTime = hostJson(ab);
        noTime.remove(QStringLiteral("time"));
        QVERIFY(!parseHosts(QJsonArray{ noTime }));
        QJsonArray many;
        for (int i = 0; i <= kFormerHostsMax; ++i) many.append(hostJson(ab));
        QVERIFY(!parseHosts(many));
    }

    // M8: a post and a card signed for a former host verify under its key once a chain vouches for it; an edit or a
    // delete after the move binds the new host.
    void movedPostVerifies68() {
        const Keys a = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed), b = fromSeed(kThirdSeed);
        const QString homeFp = fpOf(home.pub), aFp = fpOf(a.pub);
        Card card = makeCard(home, a.pub, kHub, author.pub, homeFp);
        card.host = aFp;
        const ServerKey key{ home.pub, KeySource::Linked };

        Post p;
        p.seq = 1;
        p.postId = kPostId;
        p.authorFp = homeFp;
        p.authorId = QStringLiteral("42");
        p.time = kTime;
        p.text = QStringLiteral("moved with the hub");
        p.sig = signAct(author.priv, act(a, home, QStringLiteral("post"), p.text.toUtf8()));
        p.host = aFp;

        const HostKeys after{ b.pub, fpOf(b.pub), { { aFp, a.pub } } };
        QCOMPARE(verifyPost(p, after, kHub, kChannel, { card }, key).check, Check::Valid);

        // No chain for A: the card cannot be checked; a card of the new host does, but the post names A.
        const HostKeys unvouched{ b.pub, fpOf(b.pub), {} };
        QCOMPARE(verifyPost(p, unvouched, kHub, kChannel, { card }, key).check, Check::BadCard);
        const Card fresh = makeCard(home, b.pub, kHub, author.pub, homeFp);
        QCOMPARE(verifyPost(p, unvouched, kHub, kChannel, { fresh }, key).check, Check::BadSignature);

        // The same post claiming the current host: it binds A, so it fails.
        Post claimed = p;
        claimed.host.clear();
        QCOMPARE(verifyPost(claimed, after, kHub, kChannel, { card }, key).check, Check::BadSignature);

        // An edit made after the move (bound to B) verifies; one bound to a server no chain names does not.
        Post edited = p;
        edited.edited = true;
        edited.editTime = kTime + 5;
        edited.editText = QStringLiteral("edited on the new host");
        edited.editSig = signAct(author.priv, act(b, home, QStringLiteral("edit"), edited.editText.toUtf8(), kTime + 5));
        Verdict v = verifyPost(edited, after, kHub, kChannel, { card }, key);
        QVERIFY(v.check == Check::Valid && v.editValid);
        edited.editSig = signAct(author.priv, act(fromSeed("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f"), home,
                                                  QStringLiteral("edit"), edited.editText.toUtf8(), kTime + 5));
        v = verifyPost(edited, after, kHub, kChannel, { card }, key);
        QVERIFY(v.check == Check::Valid && !v.editValid);

        // A delete after the move, bound to B.
        Post gone = p;
        gone.deleted = true;
        gone.delTime = kTime + 9;
        gone.delSig = signAct(author.priv, act(b, home, QStringLiteral("delete"), QByteArray(), kTime + 9));
        QVERIFY(verifyPost(gone, after, kHub, kChannel, { card }, key).deleteValid);

        // A second move (A -> B -> C): an edit made on B names B (edit.host); one naming no host must bind C or A.
        const Keys c = fromSeed("a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbcbdbebf");
        const HostKeys later{ c.pub, fpOf(c.pub), { { aFp, a.pub }, { fpOf(b.pub), b.pub } } };
        Post onB = p;
        onB.edited = true;
        onB.editTime = kTime + 5;
        onB.editText = QStringLiteral("edited on the second host");
        onB.editSig = signAct(author.priv, act(b, home, QStringLiteral("edit"), onB.editText.toUtf8(), kTime + 5));
        QVERIFY(!verifyPost(onB, later, kHub, kChannel, { card }, key).editValid);
        onB.editHost = fpOf(b.pub);
        v = verifyPost(onB, later, kHub, kChannel, { card }, key);
        QVERIFY(v.check == Check::Valid && v.editValid);
        onB.editHost = aFp;
        QVERIFY(!verifyPost(onB, later, kHub, kChannel, { card }, key).editValid);
        Post goneOnB = gone;
        goneOnB.delHost = fpOf(b.pub);
        QVERIFY(verifyPost(goneOnB, later, kHub, kChannel, { card }, key).deleteValid);
        goneOnB.delHost.clear();
        QVERIFY(!verifyPost(goneOnB, later, kHub, kChannel, { card }, key).deleteValid);

        // As read: host? is a fingerprint or the object is not one.
        QJsonObject wire{ { "seq", 1 }, { "postId", kPostId }, { "author", QJsonObject{ { "fp", homeFp }, { "userId", "42" } } },
                          { "time", double(kTime) }, { "text", p.text }, { "sig", QString::fromLatin1(p.sig.toBase64()) }, { "host", aFp } };
        QCOMPARE(parsePost(wire)->host, aFp);
        wire["host"] = QStringLiteral("nope");
        QVERIFY(!parsePost(wire));
        QJsonObject cardWire = cardToJson(card);
        QCOMPARE(parseCard(cardWire)->host, aFp);
        cardWire["host"] = 5;
        QVERIFY(!parseCard(cardWire));
    }

    // A server that left the hub (17g-6d): its members' cards carry its key, taken only when the fingerprint names it; a
    // member of a server with no link to the new host is told it leaves.
    void leftServerKey68() {
        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed), other = fromSeed(kThirdSeed);
        const QString homeFp = fpOf(home.pub);
        QVERIFY(keyMatches(home.pub, homeFp));
        QVERIFY(!keyMatches(other.pub, homeFp));
        QVERIFY(!keyMatches(home.pub.left(31), homeFp));

        const Card card = makeCard(home, host.pub, kHub, author.pub, homeFp);
        QJsonObject wire = cardToJson(card);
        QVERIFY(parseCard(wire) && parseCard(wire)->serverKey.isEmpty());
        wire["serverKey"] = QString::fromLatin1(home.pub.toBase64());
        QCOMPARE(parseCard(wire)->serverKey, home.pub);
        wire["serverKey"] = QString::fromLatin1(home.pub.left(16).toBase64());
        QVERIFY(!parseCard(wire));

        // Only a key whose hash is the fingerprint verifies the card; another server's is no key at all.
        QVERIFY(cardVerifies(ServerKey{ home.pub, KeySource::ViaHost }, host.pub, kHub, card));
        QVERIFY(!cardVerifies(ServerKey{ other.pub, KeySource::ViaHost }, host.pub, kHub, card));

        const QString to = QString(64, QLatin1Char('b'));
        const QJsonObject moving{ { "to", to }, { "state", "copying" }, { "leaving", true } };
        auto hub = parseHub(QJsonObject{ { "hub", kHub }, { "hostFp", fpOf(host.pub) }, { "name", "There" }, { "moving", moving } });
        QVERIFY(hub && hub->moving && hub->moving->leaving);
        hub = parseHub(QJsonObject{ { "hub", kHub }, { "hostFp", "" }, { "name", "Here" }, { "moving", moving } });
        QVERIFY(hub && hub->moving && !hub->moving->leaving);   // hosted here: this server never leaves
    }

    // The frames of a move as read: HUB_LIST moving, HUB_ADMIN_FETCH moves, MOVE_FAILED reasons, the move acts' frames.
    void parsing68() {
        const QString to = QString(64, QLatin1Char('b'));
        auto hub = parseHub(QJsonObject{ { "hub", kHub }, { "hostFp", "" }, { "name", "Here" }, { "joined", true },
                                         { "moving", QJsonObject{ { "to", to }, { "alias", "quarry" }, { "state", "copying" }, { "done", 12 }, { "total", 10 } } } });
        QVERIFY(hub && hub->moving && hub->moving->to == to && hub->moving->state == QLatin1String("copying"));
        QCOMPARE(hub->moving->done, qint64(10));   // never past the total
        hub = parseHub(QJsonObject{ { "hub", kHub }, { "hostFp", "" }, { "name", "Here" }, { "moving", QJsonObject{ { "to", to }, { "state", "done" } } } });
        QVERIFY(hub && !hub->moving);

        const Admin admin = parseAdmin(QJsonObject{
            { "hosted", QJsonArray{ QJsonObject{ { "hub", kHub }, { "name", "Here" }, { "posts", 1200 }, { "bytes", 5000000 } } } },
            { "moves", QJsonObject{
                { "outgoing", QJsonArray{ QJsonObject{ { "hub", kHub }, { "name", "Here" }, { "to", to }, { "alias", "quarry" }, { "state", "asked" },
                                                       { "by", "owner" }, { "unlinked", QJsonArray{ QString(64, QLatin1Char('c')), "x" } } },
                                          QJsonObject{ { "hub", "bad" }, { "name", "Bad" }, { "to", to }, { "state", "asked" } } } },
                { "incoming", QJsonArray{ QJsonObject{ { "hostFp", to }, { "hostAlias", "quarry" }, { "hub", kChannel }, { "name", "There" },
                                                       { "members", 40 }, { "posts", 900 }, { "bytes", 1024 }, { "servers", 3 }, { "state", "copying" },
                                                       { "done", 3 }, { "total", 9 } } } } } } });
        QCOMPARE(admin.hosted.size(), 1);
        QCOMPARE(admin.hosted[0].posts, qint64(1200));
        QCOMPARE(admin.outgoing.size(), 1);
        QCOMPARE(admin.outgoing[0].by, QStringLiteral("owner"));
        QCOMPARE(admin.outgoing[0].unlinked, QStringList{ QString(64, QLatin1Char('c')) });
        QCOMPARE(admin.incoming.size(), 1);
        QCOMPARE(admin.incoming[0].done, qint64(3));

        // Incoming unlinked (S: additive); a removed post's host kept, a malformed one dropped with the post still removed.
        const Admin withUnlinked = parseAdmin(QJsonObject{ { "moves", QJsonObject{ { "incoming", QJsonArray{ QJsonObject{
            { "hostFp", to }, { "hub", kChannel }, { "name", "There" }, { "state", "asked" }, { "unlinked", QJsonArray{ QString(64, QLatin1Char('d')) } } } } } } } });
        QCOMPARE(withUnlinked.incoming.value(0).unlinked, QStringList{ QString(64, QLatin1Char('d')) });
        QJsonObject removed{ { "seq", 3 }, { "postId", kPostId }, { "author", QJsonObject{ { "fp", to }, { "userId", "7" } } },
                             { "removed", QJsonObject{ { "time", double(kTime) }, { "host", to } } } };
        QVERIFY(parsePost(removed) && parsePost(removed)->removed && parsePost(removed)->removedHost == to);
        removed["removed"] = QJsonObject{ { "time", double(kTime) }, { "host", "x" } };
        QVERIFY(parsePost(removed) && parsePost(removed)->removed && parsePost(removed)->removedHost.isEmpty());

        QCOMPARE(moveErrorWord(QJsonObject{ { "error", "MOVE_FAILED" }, { "reason", "stalled" } }), QStringLiteral("MOVE_FAILED_STALLED"));
        QCOMPARE(moveErrorWord(QJsonObject{ { "error", "MOVE_FAILED" }, { "reason", "other" } }), QStringLiteral("MOVE_FAILED"));
        QCOMPARE(moveErrorWord(QJsonObject{ { "error", "MOVING" } }), QStringLiteral("MOVING"));

        // The owner's acts: hub acts, "move:<fp>" and "movecancel"; the waiting store keeps the target.
        QVERIFY(isOp(QStringLiteral("move")) && isHubAct(QStringLiteral("move")) && isHubAct(QStringLiteral("movecancel")));
        WaitingOp w;
        w.hostFp = QString();
        w.hub = kHub;
        w.channel = kHub;
        w.opId = kPostId;
        w.postId = kPostId;
        w.op = QStringLiteral("move");
        w.targetFp = to;
        w.timeMs = kTime;
        w.sig = QByteArray(64, 's');
        QCOMPARE(payloadFor(w), (QStringLiteral("move:") + to).toUtf8());
        QCOMPARE(opBody(w).value("target").toString(), to);
        const auto back = waitingFromJson(waitingToJson({ w }));
        QVERIFY(back.size() == 1 && back[0].targetFp == to && back[0].targetChannel.isEmpty());
        w.op = QStringLiteral("movecancel");
        QCOMPARE(payloadFor(w), QByteArray("movecancel"));
        QVERIFY(!opBody(w).contains("target"));
    }

    // C1: a hub moves (HUB_MOVED, a MOVED answer, the list naming it elsewhere): everything held follows, old posts verify
    // through the chain, a refused act is signed again for the new host on Retry; the owner's move acts; read-only while moving.
    void controllerMove68() {
        using HC = synapsys::controller::HubController;
        const Keys home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const Keys basalt = fromSeed(kHostSeed), quarry = fromSeed(kThirdSeed);
        const QString homeFp = fpOf(home.pub), basaltFp = fpOf(basalt.pub), quarryFp = fpOf(quarry.pub);
        auto& peers = synapsys::network::PlexusPeersStore::instance();
        peers.open(QString(32, QLatin1Char('M')), QByteArray(32, 'm'));
        const auto peer = [](const QString& alias, const Keys& k) {
            return QJsonObject{ { "alias", alias }, { "fingerprint", fpOf(k.pub) }, { "serverKey", QString::fromLatin1(k.pub.toBase64()) },
                                { "up", true }, { "dm", true }, { "logForked", false }, { "maxFileMb", 0 }, { "name", alias } };
        };
        peers.applyPeers(synapsys::network::PlexusPeersStore::parsePeers(QJsonArray{ peer("basalt", basalt), peer("quarry", quarry) }));

        HC hubs;
        QVector<QPair<Magic, QJsonObject>> sent;
        hubs.setSender([&](Magic magic, const QJsonObject& body) { sent.append({ magic, body }); return true; });
        HC::Identity id;
        id.serverKey = [&] { return home.pub; };
        id.userId = [] { return QStringLiteral("42"); };
        id.username = [] { return QStringLiteral("kestrel"); };
        id.signPrivateKey = [&] { return author.priv; };
        id.signPublicKey = [&] { return author.pub; };
        id.homeName = [] { return QStringLiteral("Syntagma"); };
        hubs.setIdentity(id);
        hubs.onConnected();
        QSignalSpy moved(&hubs, &HC::hubMoved);

        const QString side = QStringLiteral("11111111111111111111111111111111");
        const auto channels = [&](int sideLast) {
            return QJsonArray{ QJsonObject{ { "id", kChannel }, { "name", "lobby" }, { "type", "text" }, { "position", 0 }, { "last", 0 } },
                               QJsonObject{ { "id", side }, { "name", "side" }, { "type", "text" }, { "position", 1 }, { "last", sideLast } } };
        };
        const auto listed = [&](const QString& hostFp, int sideLast, const QJsonObject& extra = {}) {
            QJsonObject h{ { "hub", kHub }, { "hostFp", hostFp }, { "name", "Workshop" }, { "joined", true }, { "up", true },
                           { "channels", channels(sideLast) } };
            for (auto it = extra.begin(); it != extra.end(); ++it) h.insert(it.key(), it.value());
            return QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ h } } };
        };

        // Hosted on basalt; side read up to 2 of 5 later; lobby open; a post waits in basalt's queue.
        hubs.onFrame(Magic::HubListResponse, listed(basaltFp, 2));
        hubs.onFrame(Magic::HubListResponse, listed(basaltFp, 5));
        const QString oldKey = hubKey(basaltFp, kHub), newKey = hubKey(quarryFp, kHub);
        QCOMPARE(hubs.unread(oldKey, side), 3);
        QVERIFY(hubs.open(oldKey, kChannel));
        QCOMPARE(hubs.post(QStringLiteral("before the move")), HC::ActError::None);
        const QString opId = sent.last().second.value("opId").toString();
        hubs.onFrame(Magic::HubOpResponse, QJsonObject{ { "status", "queued" }, { "hostFp", basaltFp }, { "hub", kHub }, { "opId", opId } });
        QCOMPARE(hubs.waitingOp(opId)->state, WaitingOp::State::Queued);

        // Its members as basalt hosts it: this account's card names no host (basalt is the current one).
        const Card before = makeCard(home, basalt.pub, kHub, author.pub, homeFp, QStringLiteral("42"), QStringLiteral("kestrel"), QString(), QString());
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", basaltFp }, { "hub", kHub }, { "offset", 0 },
            { "total", 1 }, { "members", QJsonArray{ cardToJson(before) } } });
        QVERIFY(hubs.card(oldKey, homeFp, QStringLiteral("42")));

        // HUB_MOVED: under quarry now, the open channel asked again there, the waiting post Not sent (MOVED).
        sent.clear();
        hubs.onFrame(Magic::HubMoved, QJsonObject{ { "oldHostFp", basaltFp }, { "hub", kHub }, { "newHostFp", quarryFp }, { "newHostAlias", "quarry" } });
        QCOMPARE(moved.size(), 1);
        QCOMPARE(moved[0][0].toString(), oldKey);
        QCOMPARE(moved[0][1].toString(), newKey);
        QVERIFY(!hubs.hub(oldKey) && hubs.hub(newKey));
        QCOMPARE(hubs.openHub(), newKey);
        QCOMPARE(hubs.unread(newKey, side), 3);
        QVERIFY(std::any_of(sent.begin(), sent.end(), [&](const auto& x) {
            return x.first == Magic::HubHistory && x.second.value("hostFp").toString() == quarryFp && x.second.value("hub").toString() == kHub;
        }));
        QVERIFY(std::any_of(sent.begin(), sent.end(), [](const auto& x) { return x.first == Magic::HubList; }));
        const WaitingOp* w = hubs.waitingOp(opId);
        QVERIFY(w && w->hostFp == quarryFp && w->state == WaitingOp::State::Refused && w->error == QLatin1String("MOVED"));
        QCOMPARE(hubs.waitingPosts(newKey, kChannel).size(), 1);
        // The card held was issued for basalt: until a chain vouches for basalt it does not verify under quarry.
        QVERIFY(!hubs.card(newKey, homeFp, QStringLiteral("42")));
        hubs.onFrame(Magic::HubListResponse, listed(quarryFp, 5));
        QCOMPARE(hubs.unread(newKey, side), 3);

        // Posts and cards signed for basalt: quiet with a broken chain, verified through a good one.
        Card card = makeCard(home, basalt.pub, kHub, author.pub, homeFp, QStringLiteral("42"), QStringLiteral("kestrel"), QString(), QString());
        card.host = basaltFp;
        const auto oldPost = [&](int seq, const QString& text) {
            const QString postId = QStringLiteral("%1").arg(seq, 32, 16, QLatin1Char('0'));
            const Act a{ basalt.pub, kHub, kChannel, home.pub, QStringLiteral("42"), QStringLiteral("post"), postId, kTime + seq, text.toUtf8() };
            return QJsonObject{ { "seq", seq }, { "postId", postId }, { "author", QJsonObject{ { "fp", homeFp }, { "userId", "42" } } },
                                { "time", double(kTime + seq) }, { "stored", double(kTime + seq) }, { "text", text }, { "host", basaltFp },
                                { "sig", QString::fromLatin1(signAct(author.priv, a).toBase64()) } };
        };
        FormerHost link = moveLink(basalt, quarry.pub, kHub, kTime + 100);
        FormerHost broken = link;
        broken.sig[0] = char(broken.sig[0] ^ 1);
        const auto page = [&](const FormerHost& chain) {
            return QJsonObject{ { "status", "success" }, { "hostFp", quarryFp }, { "hub", kHub }, { "channel", kChannel }, { "more", false },
                                { "hosts", QJsonArray{ hostJson(chain) } }, { "cards", QJsonArray{ cardToJson(card) } },
                                { "posts", QJsonArray{ oldPost(1, QStringLiteral("from basalt days")) } } };
        };
        hubs.onFrame(Magic::HubHistoryResponse, page(broken));
        QVERIFY(hubs.checkOf(1) != Check::Valid);
        QVERIFY(hubs.hostKeys(newKey).former.isEmpty());
        hubs.onFrame(Magic::HubHistoryResponse, page(link));
        QCOMPARE(hubs.checkOf(1), Check::Valid);
        QCOMPARE(hubs.hostKeys(newKey).former.value(basaltFp), basalt.pub);
        QVERIFY(hubs.card(newKey, homeFp, QStringLiteral("42")));

        // A chain not ending at quarry (basalt -> a third key) is not believed: what was held stays.
        const Keys stray = fromSeed("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
        QJsonObject strayPage = page(moveLink(basalt, stray.pub, kHub, kTime + 100));
        hubs.onFrame(Magic::HubHistoryResponse, strayPage);
        QCOMPARE(hubs.hostKeys(newKey).former.value(basaltFp), basalt.pub);

        // Retry: a new opId, signed for quarry.
        sent.clear();
        hubs.retry(opId);
        QVERIFY(!sent.isEmpty() && sent.last().first == Magic::HubOp);
        const QJsonObject again = sent.last().second;
        QCOMPARE(again.value("hostFp").toString(), quarryFp);
        const Act signedAgain{ quarry.pub, kHub, kChannel, home.pub, QStringLiteral("42"), QStringLiteral("post"), again.value("postId").toString(),
                               qint64(again.value("time").toDouble()), again.value("text").toString().toUtf8() };
        QVERIFY(verifyAct(author.pub, signedAgain, QByteArray::fromBase64(again.value("sig").toString().toLatin1())));

        // The owner's move: back to basalt (now a taking-part server), signed for quarry; not to quarry itself; members may not.
        QCOMPARE(hubs.move(newKey, basaltFp), HC::ActError::NotAllowed);   // no rank yet
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", quarryFp }, { "hub", kHub }, { "offset", 0 },
            { "total", 1 }, { "roles", QJsonArray{ QJsonObject{ { "fp", homeFp }, { "userId", "42" }, { "role", "owner" } } } },
            { "hosts", QJsonArray{ hostJson(link) } }, { "members", QJsonArray{ cardToJson(card) } } });
        QVERIFY(hubs.isOwner(newKey));
        QCOMPARE(hubs.move(newKey, quarryFp), HC::ActError::NotAllowed);
        QCOMPARE(hubs.cancelMove(newKey), HC::ActError::NotFound);
        sent.clear();
        QCOMPARE(hubs.move(newKey, basaltFp), HC::ActError::None);
        const QJsonObject moveOp = sent.last().second;
        QSignalSpy started(&hubs, &HC::moveStarted);
        hubs.onFrame(Magic::HubOpResponse, QJsonObject{ { "status", "queued" }, { "hostFp", quarryFp }, { "hub", kHub }, { "opId", moveOp.value("opId") } });
        QCOMPARE(started.size(), 0);
        hubs.onFrame(Magic::HubOpState, QJsonObject{ { "state", "stored" }, { "hostFp", quarryFp }, { "hub", kHub }, { "opId", moveOp.value("opId") },
                                                      { "unlinked", QJsonArray{ homeFp, "junk", homeFp } } });
        QCOMPARE(started.size(), 1);
        QCOMPARE(started[0][0].toString(), newKey);
        QCOMPARE(started[0][1].toString(), basaltFp);
        QCOMPARE(started[0][2].toStringList(), QStringList{ QString() });   // this server, once
        QVERIFY(!hubs.waitingOp(moveOp.value("opId").toString()));
        QCOMPARE(moveOp.value("op").toString(), QStringLiteral("move"));
        QCOMPARE(moveOp.value("target").toString(), basaltFp);
        QCOMPARE(moveOp.value("channel").toString(), kHub);
        QCOMPARE(moveOp.value("postId").toString(), moveOp.value("opId").toString());
        const Act moveAct{ quarry.pub, kHub, kHub, home.pub, QStringLiteral("42"), QStringLiteral("move"), moveOp.value("postId").toString(),
                           qint64(moveOp.value("time").toDouble()), (QStringLiteral("move:") + basaltFp).toUtf8() };
        QVERIFY(verifyAct(author.pub, moveAct, QByteArray::fromBase64(moveOp.value("sig").toString().toLatin1())));

        // While it moves: read-only here (nothing sent), only the owner's cancel goes.
        hubs.onFrame(Magic::HubListResponse, listed(quarryFp, 5, QJsonObject{ { "moving", QJsonObject{
            { "to", basaltFp }, { "alias", "basalt" }, { "state", "copying" }, { "done", 4 }, { "total", 9 } } } }));
        QVERIFY(hubs.hub(newKey)->moving);
        QCOMPARE(hubs.moveTargetName(*hubs.hub(newKey)), QStringLiteral("basalt"));
        QCOMPARE(hubs.post(QStringLiteral("while moving")), HC::ActError::Moving);
        QCOMPARE(hubs.move(newKey, basaltFp), HC::ActError::Moving);
        sent.clear();
        QCOMPARE(hubs.cancelMove(newKey), HC::ActError::None);
        QCOMPARE(sent.last().second.value("op").toString(), QStringLiteral("movecancel"));

        // A MOVED answer names the new host: held things follow there once this server's list says so, Retry signs for it.
        hubs.onFrame(Magic::HubListResponse, listed(quarryFp, 5));
        sent.clear();
        QCOMPARE(hubs.post(QStringLiteral("after the move")), HC::ActError::None);
        const QString lateOp = sent.last().second.value("opId").toString();
        // MOVED without newHostFp names nowhere: nothing follows.
        const QString lostOp = lateOp;
        hubs.onFrame(Magic::HubOpState, QJsonObject{ { "state", "refused" }, { "hostFp", quarryFp }, { "hub", kHub }, { "opId", lostOp }, { "error", "MOVED" } });
        QCOMPARE(moved.size(), 1);
        QCOMPARE(hubs.openHub(), newKey);
        hubs.retry(lostOp);
        const QString retriedOp = sent.last().second.value("opId").toString();
        sent.clear();
        hubs.onFrame(Magic::HubOpResponse, QJsonObject{ { "hostFp", quarryFp }, { "hub", kHub }, { "opId", retriedOp }, { "error", "MOVED" },
                                                         { "newHostFp", basaltFp } });
        // Review: the answer alone (the old host's word, unsigned) re-keys nothing; the list is asked for.
        QCOMPARE(moved.size(), 1);
        QCOMPARE(hubs.openHub(), newKey);
        QCOMPARE(hubs.waitingOp(retriedOp)->hostFp, quarryFp);
        QCOMPARE(hubs.waitingOp(retriedOp)->error, QStringLiteral("MOVED"));
        QVERIFY(std::any_of(sent.begin(), sent.end(), [](const auto& x) { return x.first == Magic::HubList; }));
        // This server's list naming it under basalt, with nothing before saying it moves there: not followed yet (17g-7,
        // review E-M2); basalt's members are asked for, and its chain naming quarry is the proof: followed then, and the
        // channel that was open opens again.
        sent.clear();
        hubs.onFrame(Magic::HubListResponse, listed(basaltFp, 5));
        QCOMPARE(moved.size(), 1);
        QVERIFY(!hubs.isOpen());
        QCOMPARE(hubs.waitingOp(retriedOp)->hostFp, quarryFp);
        QVERIFY(std::any_of(sent.begin(), sent.end(), [&](const auto& x) {
            return x.first == Magic::HubMembers && x.second.value("hostFp").toString() == basaltFp;
        }));
        // This account's card as basalt keeps it: issued while quarry hosted, so naming quarry.
        Card onBasalt = makeCard(home, quarry.pub, kHub, author.pub, homeFp, QStringLiteral("42"), QStringLiteral("kestrel"), QString(), QString());
        onBasalt.host = quarryFp;
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", basaltFp }, { "hub", kHub }, { "offset", 0 },
            { "total", 1 }, { "hosts", QJsonArray{ hostJson(moveLink(quarry, basalt.pub, kHub, kTime + 200)) } },
            { "members", QJsonArray{ cardToJson(onBasalt) } } });
        QCOMPARE(moved.size(), 2);
        QCOMPARE(hubs.openHub(), oldKey);
        QCOMPARE(hubs.openChannel(), kChannel);
        QCOMPARE(hubs.waitingOp(retriedOp)->hostFp, basaltFp);
        QCOMPARE(hubs.waitingOp(retriedOp)->error, QStringLiteral("MOVED"));

        // The list naming it under another host (moved while away): followed without HUB_MOVED once quarry's chain names
        // basalt; read positions kept meanwhile.
        hubs.onFrame(Magic::HubListResponse, listed(basaltFp, 5));
        QCOMPARE(hubs.unread(oldKey, side), 3);
        hubs.onFrame(Magic::HubListResponse, listed(quarryFp, 5));
        QCOMPARE(moved.size(), 2);
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", quarryFp }, { "hub", kHub }, { "offset", 0 },
            { "total", 1 }, { "hosts", QJsonArray{ hostJson(link) } }, { "members", QJsonArray{ cardToJson(card) } } });
        QCOMPARE(moved.size(), 3);
        QCOMPARE(moved[2][1].toString(), newKey);
        QCOMPARE(hubs.unread(newKey, side), 3);
        QCOMPARE(hubs.openHub(), newKey);
        QCOMPARE(hubs.waitingOp(retriedOp)->hostFp, quarryFp);

        // The list before saying the hub moves to basalt is proof enough: followed at once.
        hubs.onFrame(Magic::HubListResponse, listed(quarryFp, 5, QJsonObject{ { "moving", QJsonObject{
            { "to", basaltFp }, { "alias", "basalt" }, { "state", "switching" }, { "done", 9 }, { "total", 9 } } } }));
        hubs.onFrame(Magic::HubListResponse, listed(basaltFp, 5));
        QCOMPARE(moved.size(), 4);
        QCOMPARE(hubs.openHub(), oldKey);
        hubs.onFrame(Magic::HubMoved, QJsonObject{ { "oldHostFp", basaltFp }, { "hub", kHub }, { "newHostFp", quarryFp }, { "newHostAlias", "quarry" } });
        QCOMPARE(moved.size(), 5);
        QCOMPARE(hubs.openHub(), newKey);
        hubs.onFrame(Magic::HubListResponse, listed(quarryFp, 5));

        // A repeated HUB_MOVED for a pair not held: nothing re-keyed, the list asked for.
        sent.clear();
        hubs.onFrame(Magic::HubMoved, QJsonObject{ { "oldHostFp", basaltFp }, { "hub", kHub }, { "newHostFp", quarryFp } });
        QCOMPARE(moved.size(), 5);
        QVERIFY(std::any_of(sent.begin(), sent.end(), [](const auto& x) { return x.first == Magic::HubList; }));

        // Review: the same id joined under two other hosts at once, or listed under another host without being joined there
        // (another server's hub), inherits nothing held for quarry's.
        const QString strayFp = fpOf(fromSeed("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f").pub);
        QJsonObject twice = listed(basaltFp, 5);
        {
            QJsonArray list = twice.value("hubs").toArray();
            QJsonObject other = list[0].toObject();
            other["hostFp"] = strayFp;
            list.append(other);
            twice["hubs"] = list;
        }
        hubs.onFrame(Magic::HubListResponse, twice);
        QCOMPARE(moved.size(), 5);
        QCOMPARE(hubs.waitingOp(retriedOp)->hostFp, quarryFp);
        QJsonObject notJoined = listed(basaltFp, 5);
        {
            QJsonArray list = notJoined.value("hubs").toArray();
            QJsonObject other = list[0].toObject();
            other["joined"] = false;
            list[0] = other;
            notJoined["hubs"] = list;
        }
        hubs.onFrame(Magic::HubListResponse, notJoined);
        QCOMPARE(moved.size(), 5);
        QCOMPARE(hubs.waitingOp(retriedOp)->hostFp, quarryFp);
        peers.close();
    }

    // --- 17g-7 -------------------------------------------------------------------------------------------------

    // Review E-M1: a verdict from signing keys already checked is the full check's, and its cache key moves with
    // everything the verdict depends on. Review E-L2: text over kTextMax UTF-16 units is refused whole.
    void verdicts7() {
        const Keys host = fromSeed(kHostSeed), home = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed);
        const Keys former = fromSeed(kThirdSeed);
        const QString homeFp = fpOf(home.pub);
        const Card card = vectorCard(home, host, author, homeFp);
        const ServerKey key{ home.pub, KeySource::Linked };
        Post p;
        p.seq = 1;
        p.postId = kPostId;
        p.authorFp = homeFp;
        p.authorId = QStringLiteral("42");
        p.time = kTime;
        p.text = QStringLiteral("hello");
        p.sig = signAct(author.priv, act(host, home, QStringLiteral("post"), p.text.toUtf8()));
        const HostKeys hosts{ host.pub, fpOf(host.pub), {} };

        const Verdict full = verifyPost(p, hosts, kHub, kChannel, { card }, key);
        const Verdict quick = verifyPostKeys(p, hosts, kHub, kChannel, { author.pub }, key);
        QCOMPARE(full.check, Check::Valid);
        QCOMPARE(quick.check, Check::Valid);
        QCOMPARE(verifyPostKeys(p, hosts, kHub, kChannel, {}, key).check, Check::BadCard);
        QCOMPARE(verifyPostKeys(p, hosts, kHub, kChannel, { author.pub }, ServerKey{}).check, Check::NoKey);

        const QByteArray base = verdictKey(p, hosts, kHub, kChannel, { author.pub }, key);
        QCOMPARE(base.size(), 32);
        QCOMPARE(verdictKey(p, hosts, kHub, kChannel, { author.pub }, key), base);
        Post forged = p;
        forged.sig[0] = char(forged.sig[0] ^ 1);
        QVERIFY(verdictKey(forged, hosts, kHub, kChannel, { author.pub }, key) != base);
        QCOMPARE(verifyPostKeys(forged, hosts, kHub, kChannel, { author.pub }, key).check, Check::BadSignature);
        Post edited = p;
        edited.edited = true;
        edited.editText = QStringLiteral("hello again");
        QVERIFY(verdictKey(edited, hosts, kHub, kChannel, { author.pub }, key) != base);
        QVERIFY(verdictKey(p, hosts, kHub, QStringLiteral("11111111111111111111111111111111"), { author.pub }, key) != base);
        QVERIFY(verdictKey(p, hosts, kHub, kChannel, { author.pub, former.pub }, key) != base);
        QVERIFY(verdictKey(p, hosts, kHub, kChannel, { author.pub }, ServerKey{ former.pub, KeySource::Linked }) != base);
        QVERIFY(verdictKey(p, HostKeys{ former.pub, fpOf(host.pub), {} }, kHub, kChannel, { author.pub }, key) != base);

        // A post signed for a former host: its verdict's key holds that host's key, so a chain that no longer vouches for
        // it asks again (and fails) rather than finding the old verdict.
        Post moved = p;
        moved.host = fpOf(former.pub);
        moved.sig = signAct(author.priv, Act{ former.pub, kHub, kChannel, home.pub, QStringLiteral("42"), QStringLiteral("post"), kPostId, kTime,
                                              p.text.toUtf8() });
        HostKeys chained = hosts;
        chained.former.insert(fpOf(former.pub), former.pub);
        QCOMPARE(verifyPostKeys(moved, chained, kHub, kChannel, { author.pub }, key).check, Check::Valid);
        QVERIFY(verdictKey(moved, chained, kHub, kChannel, { author.pub }, key) != verdictKey(moved, hosts, kHub, kChannel, { author.pub }, key));
        QCOMPARE(verifyPostKeys(moved, hosts, kHub, kChannel, { author.pub }, key).check, Check::BadSignature);

        // E-L2: at most kTextMax UTF-16 units; one more, and the text is not taken at all (never cut).
        QJsonObject frame{ { "seq", 1 }, { "postId", kPostId }, { "author", QJsonObject{ { "fp", homeFp }, { "userId", "42" } } },
                           { "time", double(kTime) }, { "text", QString(kTextMax, QLatin1Char('a')) },
                           { "sig", QString::fromLatin1(QByteArray(64, 's').toBase64()) } };
        QVERIFY(parsePost(frame));
        QCOMPARE(parsePost(frame)->text.size(), kTextMax);
        frame["text"] = QString(kTextMax + 1, QLatin1Char('a'));
        QVERIFY(parsePost(frame)->text.isEmpty());
        // Counted in UTF-16 units, as the server counts: fewer code points than kTextMax, more units.
        frame["text"] = QString::fromUtf16(u"\U0001F600").repeated(kTextMax / 2 + 1);
        QVERIFY(parsePost(frame)->text.isEmpty());
    }

    // The client side of the review E fixes and protocol 69 in the controller: a repeated "joined" changes and draws
    // nothing (M1), a new member's card checks their posts only, "reload" drops what is held and asks again once for a
    // burst, a look-alike hub never inherits a hub that left the list (M2), Retry only into a channel of the hub, a move
    // target's alias as a host-vouched name (L4).
    void controller7() {
        using HC = synapsys::controller::HubController;
        const Keys own = fromSeed(kHomeSeed), author = fromSeed(kAuthorSeed), other = fromSeed(kThirdSeed);
        const Keys basalt = fromSeed(kHostSeed), quarry = fromSeed("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
        const QString ownFp = fpOf(own.pub), basaltFp = fpOf(basalt.pub), quarryFp = fpOf(quarry.pub);
        HC hubs;
        QVector<QPair<Magic, QJsonObject>> sent;
        hubs.setSender([&](Magic magic, const QJsonObject& body) { sent.append({ magic, body }); return true; });
        HC::Identity id;
        id.serverKey = [&] { return own.pub; };
        id.userId = [] { return QStringLiteral("42"); };
        id.username = [] { return QStringLiteral("kestrel"); };
        id.signPrivateKey = [&] { return author.priv; };
        id.signPublicKey = [&] { return author.pub; };
        id.homeName = [] { return QStringLiteral("Syntagma"); };
        hubs.setIdentity(id);
        hubs.onConnected();
        const QString hub = kHub, key = hubKey(QString(), hub);
        const QJsonObject lobby{ { "id", kChannel }, { "name", "lobby" }, { "type", "text" }, { "position", 0 }, { "last", 0 } };
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ QJsonObject{
            { "hub", hub }, { "hostFp", "" }, { "name", "Here" }, { "joined", true }, { "channels", QJsonArray{ lobby } } } } } });
        QVERIFY(hubs.open(key, kChannel));

        const auto postJson = [&](int seq, const Keys& signer, const QString& userId, const QString& text) {
            const QString postId = QStringLiteral("%1").arg(seq, 32, 16, QLatin1Char('0'));
            const Act a{ own.pub, hub, kChannel, own.pub, userId, QStringLiteral("post"), postId, kTime + seq, text.toUtf8() };
            return QJsonObject{ { "seq", seq }, { "postId", postId }, { "author", QJsonObject{ { "fp", ownFp }, { "userId", userId } } },
                                { "time", double(kTime + seq) }, { "stored", double(kTime + seq) }, { "text", text },
                                { "sig", QString::fromLatin1(signAct(signer.priv, a).toBase64()) } };
        };
        const Card mine = makeCard(own, own.pub, hub, author.pub, ownFp);
        const Card theirs = makeCard(own, own.pub, hub, other.pub, ownFp, QStringLiteral("43"), QStringLiteral("ari"), QString(), QString());
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 0 },
            { "total", 1 }, { "members", QJsonArray{ cardToJson(mine) } } });
        QJsonObject garbage = postJson(2, author, QStringLiteral("42"), QStringLiteral("forged"));
        garbage["sig"] = QString::fromLatin1(QByteArray(64, 'g').toBase64());
        const QString tooLong(kTextMax + 1, QLatin1Char('x'));
        hubs.onFrame(Magic::HubHistoryResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ postJson(1, author, QStringLiteral("42"), QStringLiteral("mine")), garbage,
                                                      postJson(3, other, QStringLiteral("43"), QStringLiteral("theirs")),
                                                      postJson(4, author, QStringLiteral("42"), tooLong) } } });
        QCOMPARE(hubs.checkOf(1), Check::Valid);
        QCOMPARE(hubs.checkOf(2), Check::BadSignature);
        QCOMPARE(hubs.checkOf(3), Check::NoCard);
        QCOMPARE(hubs.checkOf(4), Check::BadSignature);   // E-L2: refused whole, so its signature cannot hold

        // M1: the same "joined" again: nothing checked or drawn again, nothing said.
        QSignalSpy posts(&hubs, &HC::postsChanged), members(&hubs, &HC::membersChanged);
        const QJsonObject joinedMine{ { "hostFp", "" }, { "hub", hub }, { "kind", "joined" }, { "card", cardToJson(mine) } };
        for (int i = 0; i < 50; ++i) hubs.onFrame(Magic::HubEvent, joinedMine);
        QCOMPARE(posts.size(), 0);
        QCOMPARE(members.size(), 0);

        // A new member: their posts verify now, said once; the same event again says nothing.
        const QJsonObject joinedTheirs{ { "hostFp", "" }, { "hub", hub }, { "kind", "joined" }, { "card", cardToJson(theirs) } };
        hubs.onFrame(Magic::HubEvent, joinedTheirs);
        QCOMPARE(hubs.checkOf(3), Check::Valid);
        QCOMPARE(posts.size(), 1);
        QCOMPARE(members.size(), 1);
        hubs.onFrame(Magic::HubEvent, joinedTheirs);
        QCOMPARE(posts.size(), 1);
        QCOMPARE(members.size(), 1);
        QCOMPARE(hubs.checkOf(1), Check::Valid);
        QCOMPARE(hubs.checkOf(2), Check::BadSignature);

        // A members page that changes no check draws no rows (the members' own lines follow membersChanged).
        hubs.setMembersShown(true);
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "members" } });
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "offset", 0 },
            { "total", 2 }, { "members", QJsonArray{ cardToJson(mine), cardToJson(theirs) } } });
        QCOMPARE(posts.size(), 1);
        QCOMPARE(hubs.checkOf(3), Check::Valid);

        // Protocol 69 "reload": dropped and asked again, once for a burst; nothing for a hub not open.
        sent.clear();
        for (int i = 0; i < 5; ++i)
            hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "reload" } });
        QCOMPARE(hubs.posts().size(), 4);   // not yet: a burst is waited out
        QTRY_VERIFY_WITH_TIMEOUT(hubs.posts().isEmpty(), 2000);
        QTest::qWait(300);
        const auto histories = [&] {
            return int(std::count_if(sent.begin(), sent.end(), [](const auto& x) { return x.first == Magic::HubHistory; }));
        };
        QCOMPARE(histories(), 1);
        QCOMPARE(hubs.checkOf(1), Check::NoCard);
        // A reload while that page is on its way waits for it, then asks again.
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", "" }, { "hub", hub }, { "kind", "reload" } });
        QTest::qWait(400);
        QCOMPARE(histories(), 1);
        hubs.onFrame(Magic::HubHistoryResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ postJson(1, author, QStringLiteral("42"), QStringLiteral("mine")) } } });
        QCOMPARE(hubs.posts().size(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(histories(), 2, 2000);
        QVERIFY(hubs.posts().isEmpty());
        hubs.onFrame(Magic::HubHistoryResponse, QJsonObject{ { "status", "success" }, { "hostFp", "" }, { "hub", hub }, { "channel", kChannel },
            { "more", false }, { "posts", QJsonArray{ postJson(1, author, QStringLiteral("42"), QStringLiteral("mine")) } } });
        QCOMPARE(hubs.checkOf(1), Check::Valid);

        // M2: the same hub id joined on basalt and on quarry (a look-alike quarry set up). basalt's leaves the list:
        // nothing of it follows to quarry's, no move is said, a post waiting for basalt stays basalt's.
        auto& peers = synapsys::network::PlexusPeersStore::instance();
        peers.open(QString(32, QLatin1Char('L')), QByteArray(32, 'l'));
        const auto peer = [](const QString& alias, const Keys& k) {
            return QJsonObject{ { "alias", alias }, { "fingerprint", fpOf(k.pub) }, { "serverKey", QString::fromLatin1(k.pub.toBase64()) },
                                { "up", true }, { "dm", true }, { "logForked", false }, { "maxFileMb", 0 }, { "name", alias } };
        };
        peers.applyPeers(synapsys::network::PlexusPeersStore::parsePeers(QJsonArray{ peer("basalt", basalt), peer("quarry", quarry) }));
        const QString away = QStringLiteral("22222222222222222222222222222222");
        const auto entry = [&](const QString& hostFp, const QJsonObject& extra = {}) {
            QJsonObject h{ { "hub", away }, { "hostFp", hostFp }, { "name", "Workshop" }, { "joined", true }, { "up", true },
                           { "channels", QJsonArray{ lobby } } };
            for (auto it = extra.begin(); it != extra.end(); ++it) h.insert(it.key(), it.value());
            return h;
        };
        const QString basaltKey = hubKey(basaltFp, away), quarryKey = hubKey(quarryFp, away);
        QSignalSpy moved(&hubs, &HC::hubMoved);
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ entry(basaltFp), entry(quarryFp) } } });
        QVERIFY(hubs.open(basaltKey, kChannel));
        QCOMPARE(hubs.post(QStringLiteral("for basalt")), HC::ActError::None);
        const QString opId = sent.last().second.value("opId").toString();
        hubs.onFrame(Magic::HubOpResponse, QJsonObject{ { "status", "queued" }, { "hostFp", basaltFp }, { "hub", away }, { "opId", opId } });
        sent.clear();
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ entry(quarryFp) } } });
        QCOMPARE(moved.size(), 0);
        QVERIFY(!hubs.isOpen());
        QCOMPARE(hubs.waitingOp(opId)->hostFp, basaltFp);
        QCOMPARE(hubs.waitingOp(opId)->state, WaitingOp::State::Queued);
        QVERIFY(hubs.waitingPosts(quarryKey, kChannel).isEmpty());
        // quarry's members come, with no chain naming basalt: still nothing follows, and it is not asked again.
        QVERIFY(std::any_of(sent.begin(), sent.end(), [&](const auto& x) { return x.first == Magic::HubMembers && x.second.value("hostFp").toString() == quarryFp; }));
        const Card atQuarry = makeCard(own, quarry.pub, away, author.pub, ownFp);
        hubs.onFrame(Magic::HubMembersResponse, QJsonObject{ { "status", "success" }, { "hostFp", quarryFp }, { "hub", away }, { "offset", 0 },
            { "total", 1 }, { "members", QJsonArray{ cardToJson(atQuarry) } } });
        // A chain quarry made up naming basalt (signed by quarry, not basalt) is not believed either.
        FormerHost madeUp = moveLink(quarry, quarry.pub, away, kTime);
        madeUp.fp = basaltFp;
        madeUp.key = basalt.pub;
        hubs.onFrame(Magic::HubEvent, QJsonObject{ { "hostFp", quarryFp }, { "hub", away }, { "kind", "members" }, { "hosts", QJsonArray{ hostJson(madeUp) } } });
        sent.clear();
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ entry(quarryFp) } } });
        QCOMPARE(moved.size(), 0);
        QCOMPARE(hubs.waitingOp(opId)->hostFp, basaltFp);
        QVERIFY(std::none_of(sent.begin(), sent.end(), [](const auto& x) { return x.first == Magic::HubMembers; }));

        // Retry goes only into a channel of the hub (the waiting act named one the hub does not have).
        WaitingOp stray;
        stray.opId = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
        stray.hostFp = quarryFp;
        stray.hub = away;
        stray.channel = QStringLiteral("33333333333333333333333333333333");
        stray.op = QStringLiteral("post");
        stray.postId = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
        stray.text = QStringLiteral("elsewhere");
        stray.timeMs = kTime;
        stray.state = WaitingOp::State::Refused;
        stray.error = QStringLiteral("MOVED");
        hubs.setWaitingForTest({ stray });
        sent.clear();
        hubs.retry(stray.opId);
        QVERIFY(sent.isEmpty());
        QCOMPARE(hubs.waitingOp(stray.opId)->state, WaitingOp::State::Refused);
        hubs.retryWith(stray.opId, QStringLiteral("again"), {});
        QVERIFY(sent.isEmpty());

        // L4: a move to a server this one does not link with, under a name this client uses: shown with its fingerprint.
        const QString unlinkedFp = QString(64, QLatin1Char('d'));
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ entry(quarryFp, QJsonObject{ { "moving",
            QJsonObject{ { "to", unlinkedFp }, { "alias", "basalt" }, { "state", "copying" }, { "done", 1 }, { "total", 9 } } } }) } } });
        QCOMPARE(hubs.moveTargetName(*hubs.hub(quarryKey)), QStringLiteral("basalt (dddd…)"));
        hubs.onFrame(Magic::HubListResponse, QJsonObject{ { "status", "success" }, { "hubs", QJsonArray{ entry(quarryFp, QJsonObject{ { "moving",
            QJsonObject{ { "to", unlinkedFp }, { "alias", "Elsewhere" }, { "state", "copying" }, { "done", 1 }, { "total", 9 } } } }) } } });
        QCOMPARE(hubs.moveTargetName(*hubs.hub(quarryKey)), QStringLiteral("Elsewhere"));
        peers.close();
    }
};

QTEST_GUILESS_MAIN(TestHub)
#include "tst_hub.moc"
