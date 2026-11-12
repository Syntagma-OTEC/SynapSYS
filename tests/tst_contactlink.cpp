/**
 * @file tst_contactlink.cpp
 * @brief Contact links, fingerprints, safety words and the request gate (Phase 17b-1).
 *
 * The link is parsed strictly: anything a link this client writes reads back
 * as itself, and nothing else reads as a link. The words are the safety
 * number's, the same for both people in a conversation and stable across
 * runs (a vector pins them).
 */

#include <QtTest>
#include <sodium.h>

#include "src/network/ContactLink.h"
#include "src/network/DmPeerIdentityStore.h"
#include "src/network/IdentityFingerprint.h"
#include "src/utils/Bip39.h"
#include "src/utils/LinkArguments.h"
#include "src/utils/SingleInstance.h"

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
        QString number;
        for (int i = 0; i < 16; ++i) number += (i ? QStringLiteral(":") : QString()) + QStringLiteral("%1%2").arg(i * 2, 2, 16, QLatin1Char('0')).arg(i * 2 + 1, 2, 16, QLatin1Char('0'));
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
        QVERIFY(contact::identityMatches(l, bytes('d'), bytes('s')));
        QVERIFY(!contact::identityMatches(l, bytes('d'), bytes('t')));
        QVERIFY(!contact::identityMatches(l, QByteArray(), QByteArray()));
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
        QVERIFY(SingleInstance::handOver({ QStringLiteral("-style"), QStringLiteral("synapsys://chat.example.org/u/robin#0.1") }));
        QVERIFY(QTest::qWaitFor([&] { return !got.isEmpty(); }, 3000));
        QCOMPARE(got, QStringList{ QStringLiteral("synapsys://chat.example.org/u/robin#0.1") });
    }
};

QTEST_GUILESS_MAIN(TestContactLink)
#include "tst_contactlink.moc"
