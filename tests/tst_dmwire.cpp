#include <QtTest>

#include <sodium.h>

#include "src/controllers/dm/DmWire.h"

namespace dmwire = synapsys::controller::dmwire;
using synapsys::crypto::DmMessageCrypto;
using synapsys::crypto::DmRatchet;
using synapsys::network::DeviceList;

/**
 * @brief The protocol-54 DM frames as the client reads and writes them.
 *
 * Shapes only: every field a frame brings is checked here before any of it
 * reaches the crypto, and what the client builds is what the server parses.
 */
class TestDmWire : public QObject {
    Q_OBJECT

    static QString dev(char c) { return QString(32, QLatin1Char(c)); }

    static QByteArray random(int n) {
        QByteArray out(n, 0);
        randombytes_buf(out.data(), static_cast<size_t>(n));
        return out;
    }

    /** @brief A key entry and body as a sender would build them, sizes right. */
    static QJsonObject frame(const QString& toDevice) {
        DmRatchet::Header header;
        header.ratchetPublicKey = random(32);
        header.previousChainLength = 3;
        header.messageNumber = 7;
        DmMessageCrypto::Encrypted key{ random(48), random(24) };
        DmMessageCrypto::Encrypted body{ random(64), random(24) };
        const QJsonObject env = dmwire::envelope(QStringLiteral("5"), 1700000000000, body,
                                                 QJsonArray{ dmwire::keyEntry(toDevice, false, header, key) }, 2, 3);
        return QJsonObject{ {"fromUserId", "9"}, {"fromDeviceId", dev('b')}, {"timestamp", env["timestamp"]},
                            {"body", env["body"]}, {"key", env["keys"].toArray().first()} };
    }

private slots:
    void initTestCase() { QVERIFY(sodium_init() >= 0); }

    void anEnvelopeCarriesWhatTheServerParses() {
        DmRatchet::Header header;
        header.ratchetPublicKey = random(32);
        header.previousChainLength = 1;
        header.messageNumber = 2;
        const QJsonObject env = dmwire::envelope(QStringLiteral("5"), 123, { random(40), random(24) },
                                                 QJsonArray{ dmwire::keyEntry(dev('c'), true, header, { random(48), random(24) }) },
                                                 4, 6, QStringLiteral("msgid"));
        QCOMPARE(env["toUserId"].toString(), QStringLiteral("5"));
        QCOMPARE(env["listVersion"].toString(), QStringLiteral("4"));
        QCOMPARE(env["ownListVersion"].toString(), QStringLiteral("6"));
        QCOMPARE(env["messageId"].toString(), QStringLiteral("msgid"));
        const QJsonObject key = env["keys"].toArray().first().toObject();
        QCOMPARE(key["deviceId"].toString(), dev('c'));
        QVERIFY(key["own"].toBool());
        QCOMPARE(key["prevChain"].toString(), QStringLiteral("1"));
        QCOMPARE(key["msgNum"].toString(), QStringLiteral("2"));

        // A send has no messageId.
        QVERIFY(!dmwire::envelope(QStringLiteral("5"), 1, {}, {}, 1, 1).contains("messageId"));
    }

    void aReceivedMessageReadsBack() {
        const auto in = dmwire::parseIncoming(frame(dev('a')), MAGIC_DM_MESSAGE_RECEIVE);
        QVERIFY(in);
        QVERIFY(!in->sentCopy);
        QCOMPARE(in->fromUserId, QStringLiteral("9"));
        QCOMPARE(in->fromDeviceId, dev('b'));
        QCOMPARE(in->timestampMs, qint64(1700000000000));
        QCOMPARE(in->header.previousChainLength, 3u);
        QCOMPARE(in->header.messageNumber, 7u);
        QVERIFY(in->editOf.isEmpty());
    }

    void aSentCopyNamesWhomItWentTo() {
        QJsonObject f = frame(dev('a'));
        f.remove("fromUserId");
        QVERIFY(!dmwire::parseIncoming(f, MAGIC_DM_MESSAGE_SENT_COPY));
        f["toUserId"] = QStringLiteral("5");
        auto in = dmwire::parseIncoming(f, MAGIC_DM_MESSAGE_SENT_COPY);
        QVERIFY(in);
        QVERIFY(in->sentCopy);
        QCOMPARE(in->toUserId, QStringLiteral("5"));

        f["edit"] = QStringLiteral("m1");
        in = dmwire::parseIncoming(f, MAGIC_DM_MESSAGE_SENT_COPY);
        QVERIFY(in);
        QCOMPARE(in->editOf, QStringLiteral("m1"));
    }

    void anEditNeedsItsMessage() {
        QJsonObject f = frame(dev('a'));
        QVERIFY(!dmwire::parseIncoming(f, MAGIC_DM_MESSAGE_EDIT_RECEIVE));
        f["messageId"] = QStringLiteral("m9");
        const auto in = dmwire::parseIncoming(f, MAGIC_DM_MESSAGE_EDIT_RECEIVE);
        QVERIFY(in);
        QCOMPARE(in->editOf, QStringLiteral("m9"));
    }

    void aMalformedMessageIsRefused() {
        const QJsonObject good = frame(dev('a'));
        const auto broken = [&](auto change) {
            QJsonObject f = good;
            change(f);
            return !dmwire::parseIncoming(f, MAGIC_DM_MESSAGE_RECEIVE).has_value();
        };
        QVERIFY(broken([](QJsonObject& f) { f["fromDeviceId"] = QStringLiteral("ABC"); }));
        QVERIFY(broken([](QJsonObject& f) { f["fromUserId"] = QStringLiteral("0"); }));
        QVERIFY(broken([](QJsonObject& f) { f["fromUserId"] = QStringLiteral("12a"); }));
        QVERIFY(broken([](QJsonObject& f) { f["timestamp"] = QStringLiteral("-1"); }));
        QVERIFY(broken([](QJsonObject& f) {
            QJsonObject k = f["key"].toObject();
            k["ratchetKey"] = QString::fromLatin1(QByteArray(31, 'x').toBase64());
            f["key"] = k;
        }));
        QVERIFY(broken([](QJsonObject& f) {
            QJsonObject k = f["key"].toObject();
            k["ciphertext"] = QString::fromLatin1(QByteArray(300, 'x').toBase64());
            f["key"] = k;
        }));
        QVERIFY(broken([](QJsonObject& f) {
            QJsonObject b = f["body"].toObject();
            b["nonce"] = QStringLiteral("not base64!");
            f["body"] = b;
        }));
        QVERIFY(broken([](QJsonObject& f) {
            QJsonObject b = f["body"].toObject();
            b["ciphertext"] = QString::fromLatin1(QByteArray(DmMessageCrypto::kMaxBodyBytes + 1, 'x').toBase64());
            f["body"] = b;
        }));
    }

    void aRequestReadsBackAndRefusesJunk() {
        QJsonObject r{ {"fromUserId", "9"}, {"fromDeviceId", dev('b')}, {"toDeviceId", dev('c')}, {"device", true},
                       {"ephemeralPublicKey", QString::fromLatin1(random(32).toBase64())}, {"spkKeyId", "17"} };
        auto parsed = dmwire::parseRequest(r);
        QVERIFY(parsed);
        QVERIFY(parsed->device);
        QVERIFY(!parsed->hasOpk);
        QCOMPARE(parsed->spkKeyId, qint64(17));

        r["opkKeyId"] = QStringLiteral("5");
        parsed = dmwire::parseRequest(r);
        QVERIFY(parsed && parsed->hasOpk && parsed->opkKeyId == 5);

        QJsonObject bad = r;
        bad["toDeviceId"] = QStringLiteral("x");
        QVERIFY(!dmwire::parseRequest(bad));
        bad = r;
        bad["spkKeyId"] = QStringLiteral("0");
        QVERIFY(!dmwire::parseRequest(bad));
        bad = r;
        bad["ephemeralPublicKey"] = QString::fromLatin1(random(16).toBase64());
        QVERIFY(!dmwire::parseRequest(bad));
    }

    void aBundleReadsItsListAndParts() {
        const QJsonObject list{ {"version", 3}, {"devices", QJsonArray{ dev('a'), dev('b') }},
                                {"signature", QString::fromLatin1(random(64).toBase64())} };
        QJsonObject part{ {"deviceId", dev('a')},
                          {"spk", QJsonObject{ {"keyId", "4"}, {"publicKey", QString::fromLatin1(random(32).toBase64())},
                                               {"signature", QString::fromLatin1(random(64).toBase64())} }},
                          {"opk", QJsonObject{ {"keyId", "8"}, {"publicKey", QString::fromLatin1(random(32).toBase64())} }} };
        QJsonObject b{ {"userId", "9"}, {"dhPublicKey", QString::fromLatin1(random(32).toHex())},
                       {"signPublicKey", QString::fromLatin1(random(32).toBase64())}, {"list", list},
                       {"bundles", QJsonArray{ part }}, {"timestamp", "1000"},
                       {"serverSignature", QString::fromLatin1(random(64).toBase64())} };
        const auto parsed = dmwire::parseBundle(b);
        QVERIFY(parsed);
        QCOMPARE(parsed->list.version, 3u);
        QCOMPARE(parsed->devices.size(), 1);
        QCOMPARE(parsed->devices.first().spkKeyId, qint64(4));
        QCOMPARE(parsed->devices.first().opkKeyId, qint64(8));

        // A part without its signed prekey, or a list out of order, is no bundle.
        part.remove("spk");
        b["bundles"] = QJsonArray{ part };
        QVERIFY(!dmwire::parseBundle(b));
        QJsonObject unsorted = list;
        unsorted["devices"] = QJsonArray{ dev('b'), dev('a') };
        b["list"] = unsorted;
        b["bundles"] = QJsonArray{};
        QVERIFY(!dmwire::parseBundle(b));
    }

    void aListAnswerIsCheckedAgainstTheServersKey() {
        QByteArray pk(crypto_sign_PUBLICKEYBYTES, 0), sk(crypto_sign_SECRETKEYBYTES, 0);
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(pk.data()), reinterpret_cast<unsigned char*>(sk.data()));

        const QByteArray listSig = random(64);
        const QByteArray transcript = synapsys::network::deviceListTranscript(
            QByteArray("9"), 2, { dev('a').toLatin1(), dev('b').toLatin1() }, listSig, 5000);
        QByteArray sig(crypto_sign_BYTES, 0);
        crypto_sign_detached(reinterpret_cast<unsigned char*>(sig.data()), nullptr,
                             reinterpret_cast<const unsigned char*>(transcript.constData()), transcript.size(),
                             reinterpret_cast<const unsigned char*>(sk.constData()));

        QJsonObject obj{ {"status", "success"}, {"userId", "9"}, {"version", 2}, {"devices", QJsonArray{ dev('a'), dev('b') }},
                         {"signature", QString::fromLatin1(listSig.toBase64())}, {"timestamp", "5000"},
                         {"serverSignature", QString::fromLatin1(sig.toBase64())},
                         {"lastActive", QJsonObject{ {dev('a'), "1234"}, {"junk", "1"} }} };

        // Signed, but not proven in the key log (17b-2): refused like a bad signature.
        auto answer = dmwire::parseListAnswer(obj);
        QVERIFY(answer);
        QVERIFY(!dmwire::listAnswerSigned(*answer, pk));

        // In a log of one leaf, under a head the server signed: the server's word.
        namespace keylog = synapsys::network::keylog;
        const QByteArray leaf = keylog::leafHash(keylog::deviceListLeaf(9, 2, { dev('a'), dev('b') }, listSig, 4000));
        keylog::SignedHead head;
        head.size = 1;
        head.root = leaf;
        head.timestampMs = 6000;
        const QByteArray message = synapsys::network::keyLogHeadMessage(pk, 1, leaf, 6000);
        head.signature = QByteArray(crypto_sign_BYTES, 0);
        crypto_sign_detached(reinterpret_cast<unsigned char*>(head.signature.data()), nullptr,
                             reinterpret_cast<const unsigned char*>(message.constData()), message.size(),
                             reinterpret_cast<const unsigned char*>(sk.constData()));
        obj["log"] = QJsonObject{ {"index", 0}, {"leafTimestamp", "4000"}, {"sth", head.toJson()}, {"proof", QJsonArray()} };
        answer = dmwire::parseListAnswer(obj);
        QVERIFY(answer);
        QVERIFY(dmwire::listAnswerSigned(*answer, pk));
        QCOMPARE(answer->lastActive.size(), 1);
        QCOMPARE(answer->lastActive.value(dev('a')), qint64(1234));

        // The leaf at another time is another leaf.
        QJsonObject otherLeaf = obj;
        otherLeaf["log"] = QJsonObject{ {"index", 0}, {"leafTimestamp", "4001"}, {"sth", head.toJson()}, {"proof", QJsonArray()} };
        answer = dmwire::parseListAnswer(otherLeaf);
        QVERIFY(answer && !dmwire::listAnswerSigned(*answer, pk));

        // Another time, another key: not the server's word.
        obj["timestamp"] = QStringLiteral("5001");
        answer = dmwire::parseListAnswer(obj);
        QVERIFY(answer && !dmwire::listAnswerSigned(*answer, pk));
        QVERIFY(!dmwire::listAnswerSigned(*answer, random(31)));
    }

    void targetsAreTheListedDevicesWithASession() {
        QCOMPARE(dmwire::targets({ dev('c'), dev('a'), dev('x') }, { dev('a'), dev('c') }),
                 QStringList({ dev('a'), dev('c') }));
        QCOMPARE(dmwire::targets({ dev('a'), dev('b') }, { dev('a'), dev('b') }, dev('a')), QStringList({ dev('b') }));
        QVERIFY(dmwire::targets({}, { dev('a') }).isEmpty());
        QVERIFY(dmwire::targets({ dev('a') }, {}).isEmpty());
    }

    // C7: the server's answers to sends, matched first in, first out.
    void answersMatchFirstInFirstOut() {
        dmwire::AnswerQueue q;

        // Until a success has been seen, nothing can be told: a refusal names no send.
        q.sent(1, QStringLiteral("7"));
        q.sent(2, QStringLiteral("7"));
        QCOMPARE(q.answered(QStringLiteral("7"), false), quint64(0));
        QVERIFY(!q.exact());

        // A server that answers successes: from then on each answer is its send.
        QCOMPARE(q.answered(QStringLiteral("7"), true), quint64(2));
        QVERIFY(q.exact());
        q.sent(3, QStringLiteral("7"));
        q.sent(4, QStringLiteral("9"));
        q.sent(5, QStringLiteral("7"));
        QCOMPARE(q.answered(QStringLiteral("7"), true), quint64(3));
        QCOMPARE(q.answered(QStringLiteral("9"), false), quint64(4));   // only this one refused
        QCOMPARE(q.answered(QStringLiteral("7"), true), quint64(5));
        QCOMPARE(q.pending(), qsizetype(0));

        // An answer with nothing waiting is nobody's.
        QCOMPARE(q.answered(QStringLiteral("7"), false), quint64(0));

        // Out of step (another person than the oldest send): matching stops for the connection.
        q.sent(6, QStringLiteral("7"));
        QCOMPARE(q.answered(QStringLiteral("9"), false), quint64(0));
        QVERIFY(!q.exact());
        q.sent(7, QStringLiteral("7"));
        QCOMPARE(q.answered(QStringLiteral("7"), true), quint64(0));

        // A new connection starts over.
        q.clear();
        q.sent(8, QStringLiteral("7"));
        QCOMPARE(q.answered(QStringLiteral("7"), true), quint64(8));
        QVERIFY(q.exact());
    }

    // R4: an answer that names nobody (a recipient that did not parse, a refusal before the
    // handler ran) is the oldest send's, and matching goes on.
    void anAnswerNamingNobodyIsTheOldestSends() {
        dmwire::AnswerQueue q;
        q.sent(1, QStringLiteral("7"));
        QCOMPARE(q.answered(QStringLiteral("7"), true), quint64(1));

        q.sent(2, QStringLiteral("7"));
        q.sent(3, QStringLiteral("9"));
        q.sent(4, QStringLiteral("9"));
        QCOMPARE(q.answered(QString(), false), quint64(2));
        QCOMPARE(q.answered(QStringLiteral("0"), false), quint64(3));
        QVERIFY(q.exact());
        QCOMPARE(q.answered(QStringLiteral("9"), true), quint64(4));
        QCOMPARE(q.pending(), qsizetype(0));

        // Nothing waiting: nobody's.
        QCOMPARE(q.answered(QString(), false), quint64(0));
        QVERIFY(q.exact());
    }
};

QTEST_APPLESS_MAIN(TestDmWire)
#include "tst_dmwire.moc"
