/**
 * @file tst_contactlink.cpp
 * @brief Contact links, fingerprints, safety words and the request gate (Phase 17b-1).
 *
 * The link is parsed strictly: anything a link this client writes reads back
 * as itself, and nothing else reads as a link. The words are the safety
 * number's, the same for both people in a conversation and stable across
 * runs (a vector pins them).
 */

#include <future>

#include <QtTest>
#include <sodium.h>

#include "src/crypto/ContactLink.h"
#include "src/store/dm/DmPeerIdentityStore.h"
#include "src/shared/IdentityFingerprint.h"
#include "src/crypto/Bip39.h"
#include "src/platform/LinkArguments.h"
#include "src/platform/SingleInstance.h"

using synapsys::crypto::DmAddress;
using synapsys::network::ContactLink;
using synapsys::network::DmPeerIdentityStore;
namespace contact = synapsys::network::contact;

namespace {
    QByteArray bytes(char c, int n = 32) { return QByteArray(n, c); }

    const QString kIk = QStringLiteral("a3f95c21e8d07b4419ce0f6ad53288b1");
    const QString kSrv = QStringLiteral("19ce0f6ad53288b1a3f95c21e8d07b44");

    QString link(const QString& authority, const QString& name = QStringLiteral("robin"),
                 const QString& ik = kIk, const QString& srv = kSrv) {
        return QStringLiteral("synapsys://%1/u/%2#%3.%4").arg(authority, name, ik, srv);
    }

    /** @return A link by server key (17g-3b): synapsys://dm/<name>@<label>#<ik>.<srv>. */
    QString serverLink(const QString& name = QStringLiteral("robin"), const QString& label = QStringLiteral("kestrel"),
                       const QString& ik = kIk, const QString& srv = kSrv) {
        return QStringLiteral("synapsys://dm/%1@%2#%3.%4").arg(name, label, ik, srv);
    }

    /** @return 64 hex digits of BLAKE2b-256 of @p key, as PEERS names a server. */
    QString fingerprintOf(const QByteArray& key) {
        unsigned char hash[32];
        crypto_generichash(hash, sizeof(hash), reinterpret_cast<const unsigned char*>(key.constData()),
                           static_cast<unsigned long long>(key.size()), nullptr, 0);
        return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(hash), 32).toHex());
    }
}

class TestContactLink : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);

        // A data folder of the test's own: the channel's name is made from it, never the app's.
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_contactlink"));
    }

    // --- Fingerprints ---

    void identityFingerprintIsSixteenLabelledBytes() {
        const QByteArray fp = contact::identityFingerprint(bytes('d'), bytes('s'));
        QCOMPARE(fp.size(), 16);
        QCOMPARE(contact::identityFingerprint(bytes('d'), bytes('s')), fp);

        // BLAKE2b-128 over the label, a NUL, then both keys in that order.
        QByteArray in("SynapSYS/contact/ik/v1");
        in.append('\0');
        in.append(bytes('d') + bytes('s'));
        QByteArray want(16, '\0');
        crypto_generichash(reinterpret_cast<unsigned char*>(want.data()), 16,
                           reinterpret_cast<const unsigned char*>(in.constData()), static_cast<unsigned long long>(in.size()), nullptr, 0);
        QCOMPARE(fp, want);

        // Either key, or their order, changes it; nothing comes from nothing.
        QVERIFY(contact::identityFingerprint(bytes('s'), bytes('d')) != fp);
        QVERIFY(contact::identityFingerprint(bytes('e'), bytes('s')) != fp);
        QVERIFY(contact::identityFingerprint(bytes('d'), bytes('t')) != fp);
        QVERIFY(contact::identityFingerprint(QByteArray(), bytes('s')).isEmpty());
        QCOMPARE(contact::groups(QByteArray::fromHex(kIk.toLatin1())), QStringLiteral("a3f9-5c21-e8d0-7b44-19ce-0f6a-d532-88b1"));
    }

    void serverFingerprintIsWhatTheTrustPromptShows() {
        const QByteArray key = bytes('K');
        const QByteArray fp = contact::serverFingerprint(key);
        QCOMPARE(fp.size(), 16);

        // The first eight groups of the server fingerprint a trust prompt reads out.
        const QString shown = synapsys::network::identityFingerprint(key);
        QCOMPARE(QString::fromLatin1(fp.toHex()), shown.left(39).remove(QLatin1Char(':')));
    }

    // --- The link ---

    void goodLinksReadBackAsThemselves() {
        for (const QString& text : { link(QStringLiteral("syntagma.site")), link(QStringLiteral("chat.syntagma.site:1644")),
                                     link(QStringLiteral("10.0.0.7:7000")), link(QStringLiteral("[::1]")),
                                     link(QStringLiteral("[2001:db8::5]:1644")), link(QStringLiteral("syntagma.site"), QStringLiteral("jules.b-2")) }) {
            const std::optional<ContactLink> parsed = ContactLink::parse(text);
            QVERIFY2(parsed, qPrintable(text));
            QCOMPARE(parsed->text(), text);
            QCOMPARE(parsed->identityFp.size(), 16);
            QCOMPARE(parsed->serverFp.size(), 16);
        }

        const std::optional<ContactLink> one = ContactLink::parse(QStringLiteral("  ") + link(QStringLiteral("chat.syntagma.site:1644")) + QStringLiteral("\n"));
        QVERIFY(one);
        QCOMPARE(one->host, QStringLiteral("chat.syntagma.site"));
        QCOMPARE(one->port, quint16(1644));
        QCOMPARE(one->username, QStringLiteral("robin"));
        QCOMPARE(QString::fromLatin1(one->identityFp.toHex()), kIk);
        QCOMPARE(QString::fromLatin1(one->serverFp.toHex()), kSrv);

        // The scheme in any case, as some systems hand it over.
        QVERIFY(ContactLink::parse(QStringLiteral("SYNAPSYS://syntagma.site/u/robin#%1.%2").arg(kIk, kSrv)));
    }

    void badLinksAreNotLinks_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("empty") << QString();
        QTest::newRow("other scheme") << QStringLiteral("https://syntagma.site/u/robin#%1.%2").arg(kIk, kSrv);
        QTest::newRow("no path") << QStringLiteral("synapsys://syntagma.site#%1.%2").arg(kIk, kSrv);
        QTest::newRow("other path") << QStringLiteral("synapsys://syntagma.site/user/robin#%1.%2").arg(kIk, kSrv);
        QTest::newRow("no fragment") << QStringLiteral("synapsys://syntagma.site/u/robin");
        QTest::newRow("one fp") << QStringLiteral("synapsys://syntagma.site/u/robin#%1").arg(kIk);
        QTest::newRow("upper hex") << link(QStringLiteral("syntagma.site"), QStringLiteral("robin"), kIk.toUpper());
        QTest::newRow("short fp") << link(QStringLiteral("syntagma.site"), QStringLiteral("robin"), kIk.left(30));
        QTest::newRow("long fp") << link(QStringLiteral("syntagma.site"), QStringLiteral("robin"), kIk + QStringLiteral("00"));
        QTest::newRow("dashed fp") << link(QStringLiteral("syntagma.site"), QStringLiteral("robin"), QStringLiteral("a3f9-5c21-e8d0-7b44"));
        QTest::newRow("query") << link(QStringLiteral("syntagma.site"), QStringLiteral("robin?x=1"));
        QTest::newRow("two hashes") << link(QStringLiteral("syntagma.site")) + QStringLiteral("#x");
        QTest::newRow("trailing") << link(QStringLiteral("syntagma.site")) + QStringLiteral(".00");
        QTest::newRow("bad name") << link(QStringLiteral("syntagma.site"), QStringLiteral("-robin"));
        QTest::newRow("short name") << link(QStringLiteral("syntagma.site"), QStringLiteral("ro"));
        QTest::newRow("long name") << link(QStringLiteral("syntagma.site"), QString(33, QLatin1Char('r')));
        QTest::newRow("name like an id") << link(QStringLiteral("syntagma.site"), QString(32, QLatin1Char('a')));
        QTest::newRow("upper host") << link(QStringLiteral("Syntagma.Site"));
        QTest::newRow("bad port") << link(QStringLiteral("syntagma.site:0"));
        QTest::newRow("huge port") << link(QStringLiteral("syntagma.site:70000"));
        QTest::newRow("bare v6") << link(QStringLiteral("::1"));
        QTest::newRow("user info") << link(QStringLiteral("me@syntagma.site"));
        QTest::newRow("no host") << link(QString());
        QTest::newRow("controls") << link(QStringLiteral("syntagma.site"), QStringLiteral("rob") + QChar(0x202E) + QStringLiteral("in"));
        QTest::newRow("too long") << link(QStringLiteral("syntagma.site")) + QString(400, QLatin1Char(' ')) + QStringLiteral("x");
    }

    void badLinksAreNotLinks() {
        QFETCH(QString, text);
        QVERIFY2(!ContactLink::parse(text), qPrintable(text));
    }

    // --- Links by server key (17g-3b) ---

    void serverFormLinksReadBackAsThemselves() {
        for (const QString& text : { serverLink(), serverLink(QStringLiteral("jules.b-2"), QStringLiteral("a")),
                                     serverLink(QStringLiteral("robin"), QStringLiteral("syntagma-chat-2")),
                                     serverLink(QStringLiteral("robin"), QString(32, QLatin1Char('k'))) }) {
            const std::optional<ContactLink> parsed = ContactLink::parse(text);
            QVERIFY2(parsed, qPrintable(text));
            QCOMPARE(parsed->form, ContactLink::Form::Server);
            QCOMPARE(parsed->text(), text);
            QVERIFY(parsed->host.isEmpty());
            QCOMPARE(parsed->port, quint16(0));
        }
        const std::optional<ContactLink> one = ContactLink::parse(QStringLiteral(" SynapSYS://dm/robin@kestrel#%1.%2\n").arg(kIk, kSrv));
        QVERIFY(one);
        QCOMPARE(one->username, QStringLiteral("robin"));
        QCOMPARE(one->label, QStringLiteral("kestrel"));
        QCOMPARE(one->authority(), QStringLiteral("kestrel"));
        QCOMPARE(QString::fromLatin1(one->identityFp.toHex()), kIk);
        QCOMPARE(QString::fromLatin1(one->serverFp.toHex()), kSrv);

        // Both forms forever: a 17b link stays a 17b link, even to a host called "dm".
        const std::optional<ContactLink> old = ContactLink::parse(link(QStringLiteral("dm")));
        QVERIFY(old);
        QCOMPARE(old->form, ContactLink::Form::Address);
        QCOMPARE(old->host, QStringLiteral("dm"));
        QCOMPARE(old->text(), link(QStringLiteral("dm")));
    }

    void badServerFormLinks_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("no label") << QStringLiteral("synapsys://dm/robin#%1.%2").arg(kIk, kSrv);
        QTest::newRow("empty label") << serverLink(QStringLiteral("robin"), QString());
        QTest::newRow("empty name") << serverLink(QString());
        QTest::newRow("two ats") << serverLink(QStringLiteral("robin"), QStringLiteral("kes@trel"));
        QTest::newRow("upper label") << serverLink(QStringLiteral("robin"), QStringLiteral("Kestrel"));
        QTest::newRow("label digit first") << serverLink(QStringLiteral("robin"), QStringLiteral("2kestrel"));
        QTest::newRow("label dot") << serverLink(QStringLiteral("robin"), QStringLiteral("kestrel.site"));
        QTest::newRow("label too long") << serverLink(QStringLiteral("robin"), QString(33, QLatin1Char('k')));
        QTest::newRow("label bidi") << serverLink(QStringLiteral("robin"), QStringLiteral("kes") + QChar(0x202E) + QStringLiteral("trel"));
        QTest::newRow("bad name") << serverLink(QStringLiteral("-robin"));
        QTest::newRow("name like an id") << serverLink(QString(32, QLatin1Char('b')));
        QTest::newRow("query") << serverLink(QStringLiteral("robin"), QStringLiteral("kestrel?x=1"));
        QTest::newRow("path") << QStringLiteral("synapsys://dm/x/robin@kestrel#%1.%2").arg(kIk, kSrv);
        QTest::newRow("two hashes") << serverLink() + QStringLiteral("#x");
        QTest::newRow("trailing") << serverLink() + QStringLiteral(".00");
        QTest::newRow("one fp") << QStringLiteral("synapsys://dm/robin@kestrel#%1").arg(kIk);
        QTest::newRow("upper hex") << serverLink(QStringLiteral("robin"), QStringLiteral("kestrel"), kIk.toUpper());
        QTest::newRow("short server fp") << serverLink(QStringLiteral("robin"), QStringLiteral("kestrel"), kIk, kSrv.left(31));
        QTest::newRow("upper dm") << QStringLiteral("synapsys://DM/robin@kestrel#%1.%2").arg(kIk, kSrv);
        QTest::newRow("too long") << serverLink() + QString(400, QLatin1Char(' ')) + QStringLiteral("x");
        QTest::newRow("no fragment") << QStringLiteral("synapsys://dm/robin@kestrel");
    }

    void badServerFormLinks() {
        QFETCH(QString, text);
        QVERIFY2(!ContactLink::parse(text), qPrintable(text));
    }

    void labelsFollowTheAliasRules() {
        QCOMPARE(contact::labelFor(QStringLiteral("Syntagma")), QStringLiteral("syntagma"));
        QCOMPARE(contact::labelFor(QStringLiteral("My  Chat! Server")), QStringLiteral("my-chat-server"));
        QCOMPARE(contact::labelFor(QStringLiteral("  --2nd place--  ")), QStringLiteral("nd-place"));
        QCOMPARE(contact::labelFor(QStringLiteral("Café")), QStringLiteral("caf"));
        QCOMPARE(contact::labelFor(QStringLiteral("日本")), QStringLiteral("server"));
        QCOMPARE(contact::labelFor(QString()), QStringLiteral("server"));
        QCOMPARE(contact::labelFor(QStringLiteral("x").repeated(80)).size(), 32);
        QCOMPARE(contact::labelFor(QStringLiteral("a").repeated(31) + QStringLiteral(" b")), QStringLiteral("a").repeated(31));

        // What the client writes, it reads back.
        ContactLink l;
        l.form = ContactLink::Form::Server;
        l.username = QStringLiteral("robin");
        l.label = contact::labelFor(QStringLiteral("Night Owls (EU)"));
        l.identityFp = bytes('i', 16);
        l.serverFp = bytes('s', 16);
        const std::optional<ContactLink> back = ContactLink::parse(l.text());
        QVERIFY(back);
        QCOMPARE(back->label, QStringLiteral("night-owls-eu"));
    }

    void serverResolution() {
        using contact::LinkRoute;
        const QByteArray home = bytes('H'), kestrel = bytes('K'), basalt = bytes('B'), forked = bytes('F'), quiet = bytes('Q');
        const QList<contact::KnownServer> servers{
            { fingerprintOf(kestrel), QString(32, QLatin1Char('a')), QStringLiteral("kestrel"), true, true, false },
            { fingerprintOf(basalt), QString(32, QLatin1Char('b')), QStringLiteral("basalt"), true, true, false },
            { fingerprintOf(forked), QString(32, QLatin1Char('c')), QStringLiteral("fern"), true, true, true },
            { fingerprintOf(quiet), QString(32, QLatin1Char('d')), QStringLiteral("quarry"), true, false, false },
        };
        auto routeOf = [&](const QByteArray& key, const QString& label) {
            ContactLink l = *ContactLink::parse(serverLink(QStringLiteral("robin"), label));
            l.serverFp = contact::serverFingerprint(key);
            return contact::resolveServer(l, home, servers);
        };

        // Home: the pinned key's first half, whatever the label.
        QCOMPARE(routeOf(home, QStringLiteral("kestrel")).route, LinkRoute::Home);

        // A linked server, under its alias here: the label is only a hint.
        const auto k = routeOf(kestrel, QStringLiteral("anything"));
        QCOMPARE(k.route, LinkRoute::Linked);
        QCOMPARE(k.alias, QStringLiteral("kestrel"));
        QCOMPARE(k.tag, QString(32, QLatin1Char('a')));
        QCOMPARE(routeOf(basalt, QStringLiteral("kestrel")).alias, QStringLiteral("basalt"));

        // A forked log, no DMs, unknown, no home key: not linked.
        QCOMPARE(routeOf(forked, QStringLiteral("fern")).route, LinkRoute::NotLinked);
        QCOMPARE(routeOf(quiet, QStringLiteral("quarry")).route, LinkRoute::NotLinked);
        QCOMPARE(routeOf(bytes('Z'), QStringLiteral("zed")).route, LinkRoute::NotLinked);
        ContactLink l = *ContactLink::parse(serverLink());
        l.serverFp = contact::serverFingerprint(home);
        QCOMPARE(contact::resolveServer(l, QByteArray(), {}).route, LinkRoute::NotLinked);

        // A server no longer linked does not count.
        QList<contact::KnownServer> unlinked = servers;
        unlinked[0].linked = false;
        ContactLink kl = *ContactLink::parse(serverLink());
        kl.serverFp = contact::serverFingerprint(kestrel);
        QCOMPARE(contact::resolveServer(kl, home, unlinked).route, LinkRoute::NotLinked);

        // The server part against a fingerprint in any form PEERS writes it.
        QVERIFY(contact::serverPartIs(contact::serverFingerprint(kestrel), fingerprintOf(kestrel).toUpper()));
        QVERIFY(!contact::serverPartIs(contact::serverFingerprint(kestrel), fingerprintOf(basalt)));
        QVERIFY(!contact::serverPartIs(QByteArray(15, 'x'), fingerprintOf(kestrel)));
        QVERIFY(!contact::serverPartIs(contact::serverFingerprint(kestrel), QStringLiteral("abc")));
    }

    void remoteLinkOutcomes() {
        using contact::RemoteLinkOutcome;
        const QByteArray ik = contact::identityFingerprint(bytes('d'), bytes('s'));
        QCOMPARE(contact::remoteLinkOutcome(true, true, ik, bytes('d'), bytes('s')), RemoteLinkOutcome::Match);
        // Their server hands other keys: the red pop-up, nothing pinned.
        QCOMPARE(contact::remoteLinkOutcome(true, true, ik, bytes('d'), bytes('t')), RemoteLinkOutcome::KeyMismatch);
        QCOMPARE(contact::remoteLinkOutcome(true, true, ik, bytes('e'), bytes('s')), RemoteLinkOutcome::KeyMismatch);
        // Keys that do not verify under the linked server's key never match, whatever they are.
        QCOMPARE(contact::remoteLinkOutcome(true, false, ik, bytes('d'), bytes('s')), RemoteLinkOutcome::Failed);
        QCOMPARE(contact::remoteLinkOutcome(false, true, ik, bytes('d'), bytes('s')), RemoteLinkOutcome::NoKeys);
        QCOMPARE(contact::remoteLinkOutcome(true, true, QByteArray(), bytes('d'), bytes('s')), RemoteLinkOutcome::KeyMismatch);
    }

    void theLinksServerIsKeptWithTheVerification() {
        const QString account = QStringLiteral("B1B2C3D4E5F60718293A4B5C6D7E8F91");
        const QString peer = QStringLiteral("r") + QString(32, QLatin1Char('a')) + QStringLiteral("-4021");
        const QByteArray master = bytes('m');
        const QString fp = QString::fromLatin1(contact::serverFingerprint(bytes('K')).toHex());
        DmPeerIdentityStore::pin(account, peer, master, bytes('d'), bytes('s'));

        // Not kept while not verified, nor anything that is not 32 lower hex.
        DmPeerIdentityStore::setLinkServer(account, peer, master, fp);
        QVERIFY(DmPeerIdentityStore::load(account, peer, master).linkServerFp.isEmpty());
        DmPeerIdentityStore::setVerified(account, peer, master, true, QStringLiteral("link"));
        DmPeerIdentityStore::setLinkServer(account, peer, master, fp.toUpper());
        DmPeerIdentityStore::setLinkServer(account, peer, master, fp.left(30));
        QVERIFY(DmPeerIdentityStore::load(account, peer, master).linkServerFp.isEmpty());
        DmPeerIdentityStore::setLinkServer(account, peer, master, fp);
        QCOMPARE(DmPeerIdentityStore::load(account, peer, master).linkServerFp, fp);

        // Gone with the verification, and with a new key.
        DmPeerIdentityStore::setVerified(account, peer, master, false);
        QVERIFY(DmPeerIdentityStore::load(account, peer, master).linkServerFp.isEmpty());
        DmPeerIdentityStore::setVerified(account, peer, master, true, QStringLiteral("link"));
        DmPeerIdentityStore::setLinkServer(account, peer, master, fp);
        DmPeerIdentityStore::pin(account, peer, master, bytes('e'), bytes('s'));
        QVERIFY(DmPeerIdentityStore::load(account, peer, master).linkServerFp.isEmpty());
    }

    // --- Safety words ---

    void safetyWordsAreTheSameOnBothSides() {
        const QByteArray server = bytes('S');
        const DmAddress a{ server, QStringLiteral("101") };
        const DmAddress b{ server, QStringLiteral("202") };
        const QString fromA = DmPeerIdentityStore::safetyNumber(a, bytes('1'), bytes('2'), b, bytes('3'), bytes('4'));
        const QString fromB = DmPeerIdentityStore::safetyNumber(b, bytes('3'), bytes('4'), a, bytes('1'), bytes('2'));
        QCOMPARE(fromA, fromB);

        const QStringList words = contact::safetyWords(fromA);
        QCOMPARE(words.size(), 8);
        QCOMPARE(contact::safetyWords(fromB), words);
        for (const QString& w : words) QVERIFY2(synapsys::crypto::bip39Index(w) >= 0, qPrintable(w));

        // Another key, another person: other words.
        QVERIFY(contact::safetyWords(DmPeerIdentityStore::safetyNumber(a, bytes('1'), bytes('2'), b, bytes('3'), bytes('5'))) != words);
    }

    void safetyWordsAreDeterministic() {
        // The number's 32 bytes, as identityFingerprint() writes them, and the words they give: pinned, so
        // every version of every client reads the same words for the same number.
        QStringList groups;
        for (int i = 0; i < 16; ++i) groups << QStringLiteral("%1%2").arg(i * 2, 2, 16, QLatin1Char('0')).arg(i * 2 + 1, 2, 16, QLatin1Char('0'));
        const QString number = groups.join(QLatin1Char(':'));
        QCOMPARE(contact::safetyNumberBytes(number), QByteArray::fromHex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"));

        // Eleven bits a word from the first 88 bits of BLAKE2b-128(label, NUL, the 32 bytes).
        QByteArray in("SynapSYS/safety-words/v1");
        in.append('\0');
        in.append(contact::safetyNumberBytes(number));
        unsigned char h[16];
        crypto_generichash(h, sizeof(h), reinterpret_cast<const unsigned char*>(in.constData()), static_cast<unsigned long long>(in.size()), nullptr, 0);
        QStringList want;
        for (int w = 0; w < 8; ++w) {
            int index = 0;
            for (int b = w * 11; b < w * 11 + 11; ++b) index = (index << 1) | ((h[b / 8] >> (7 - b % 8)) & 1);
            want << synapsys::crypto::bip39Word(index);
        }
        QCOMPARE(contact::safetyWords(number), want);
        QCOMPARE(contact::safetyWords(number), contact::safetyWords(number));

        // Not a number: no words.
        QVERIFY(contact::safetyWords(QStringLiteral("a1b2:c3d4")).isEmpty());
        QVERIFY(contact::safetyWords(number.toUpper()).isEmpty());
        QVERIFY(contact::safetyWords(QString()).isEmpty());
    }

    // --- Decisions ---

    void serverCheck() {
        const QByteArray key = bytes('K');
        ContactLink l = *ContactLink::parse(link(QStringLiteral("chat.syntagma.site")));
        l.serverFp = contact::serverFingerprint(key);
        QCOMPARE(contact::checkServer(l, QStringLiteral("chat.syntagma.site"), 0, key), contact::ServerCheck::Same);
        QCOMPARE(contact::checkServer(l, QStringLiteral("CHAT.syntagma.site"), 1644, key), contact::ServerCheck::Same);
        QCOMPARE(contact::checkServer(l, QStringLiteral("other.site"), 0, key), contact::ServerCheck::OtherServer);
        QCOMPARE(contact::checkServer(l, QStringLiteral("chat.syntagma.site"), 0, bytes('L')), contact::ServerCheck::WrongKey);
        QCOMPARE(contact::checkServer(l, QStringLiteral("chat.syntagma.site"), 0, QByteArray()), contact::ServerCheck::WrongKey);
        l.port = 7000;
        QCOMPARE(contact::checkServer(l, QStringLiteral("chat.syntagma.site"), 1644, key), contact::ServerCheck::OtherServer);
    }

    void identityMatch() {
        ContactLink l = *ContactLink::parse(link(QStringLiteral("syntagma.site")));
        l.identityFp = contact::identityFingerprint(bytes('d'), bytes('s'));
        QVERIFY(contact::identityMatches(l.identityFp, bytes('d'), bytes('s')));
        QVERIFY(!contact::identityMatches(l.identityFp, bytes('d'), bytes('t')));
        QVERIFY(!contact::identityMatches(l.identityFp, QByteArray(), QByteArray()));
    }

    void verifiedOnlyGate() {
        using contact::RequestGate;
        QCOMPARE(contact::gateRequest(false, false), RequestGate::Ask);
        QCOMPARE(contact::gateRequest(false, true), RequestGate::Ask);
        QCOMPARE(contact::gateRequest(true, false), RequestGate::Hold);
        QCOMPARE(contact::gateRequest(true, true), RequestGate::Ask);
    }

    void linkNeverReplacesAPinnedKey() {
        using contact::LinkPin;
        QCOMPARE(contact::linkPin(false, false, false), LinkPin::Pin);
        QCOMPARE(contact::linkPin(true, true, false), LinkPin::MarkVerified);
        QCOMPARE(contact::linkPin(true, true, true), LinkPin::AlreadyVerified);
        QCOMPARE(contact::linkPin(true, false, false), LinkPin::SavedKeyDiffers);
        QCOMPARE(contact::linkPin(true, false, true), LinkPin::SavedKeyDiffers);
    }

    void aLinkStartKeepsOnlyTheLink() {
        using synapsys::utils::linkOnlyArguments;
        QVERIFY(synapsys::utils::isLinkArgument("synapsys://a.site/u/x#1.2"));
        QVERIFY(synapsys::utils::isLinkArgument("SynapSYS:anything"));
        QVERIFY(!synapsys::utils::isLinkArgument("synapsys"));
        QVERIFY(!synapsys::utils::isLinkArgument("-platform"));
        QVERIFY(!synapsys::utils::isLinkArgument(nullptr));

        // A link among Qt options: the program and the link, nothing else, argv still ends in null.
        char program[] = "synapsys";
        char opt[] = "-platformpluginpath";
        char path[] = "/tmp/evil";
        char link[] = "SYNAPSYS://chat.example.org/u/robin#00.11";
        char style[] = "-style";
        char* argv[] = { program, opt, path, link, style, nullptr };
        QCOMPARE(linkOnlyArguments(5, argv), 2);
        QCOMPARE(QByteArray(argv[0]), QByteArray("synapsys"));
        QCOMPARE(QByteArray(argv[1]), QByteArray(link));
        QVERIFY(argv[2] == nullptr);

        // No link: left as it is.
        char* plain[] = { program, opt, path, nullptr };
        QCOMPARE(linkOnlyArguments(3, plain), 3);
        QCOMPARE(QByteArray(plain[1]), QByteArray(opt));
        char* alone[] = { program, nullptr };
        QCOMPARE(linkOnlyArguments(1, alone), 1);
    }

    void theSingleInstanceChannelIsPrivate() {
        using synapsys::utils::SingleInstance;
        const QString name = SingleInstance::serverName();
#if defined(Q_OS_UNIX)
        // In the user's runtime folder, never the shared temp folder; short enough for sockaddr_un.
        const QString runtime = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation));
        QVERIFY(!name.isEmpty());
        QVERIFY(name.startsWith(runtime + QLatin1Char('/')));
        QVERIFY(name.toUtf8().size() <= 100);
        QCOMPARE(name, SingleInstance::serverName());
#endif

        // A link handed over reaches the running end, and only links do.
        SingleInstance running;
        QVERIFY(running.listen());
        QStringList got;
        connect(&running, &SingleInstance::linkReceived, this, [&got](const QString& l) { got << l; });
        // Handed over from another thread, as from another process: a named pipe's writer waits for its reader.
        auto handed = std::async(std::launch::async, [] {
            return SingleInstance::handOver({ QStringLiteral("-style"), QStringLiteral("synapsys://chat.example.org/u/robin#0.1") });
        });
        QVERIFY(QTest::qWaitFor([&] { return !got.isEmpty(); }, 3000));
        QVERIFY(handed.get());
        QCOMPARE(got, QStringList{ QStringLiteral("synapsys://chat.example.org/u/robin#0.1") });
    }
};

QTEST_GUILESS_MAIN(TestContactLink)
#include "tst_contactlink.moc"
