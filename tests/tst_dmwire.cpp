#include <QtTest>

#include <sodium.h>

#include "src/controllers/dm/DmWire.h"

namespace dmwire = synapsys::controller::dmwire;
using synapsys::crypto::DmMessageCrypto;
using synapsys::crypto::DmRatchet;
using synapsys::network::DeviceList;

namespace {
    /** @brief A linked server's tag and fingerprint, as a store key and a frame name it (17g-2a). */
    QString tag() { return QString(32, QLatin1Char('a')); }
    QString fp() { return QString(64, QLatin1Char('b')); }
}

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
    // --- Linked servers (17g-2a) ----------------------------------------------------------------

    void aLocalFrameKeepsItsShape() {
        // Addressed to someone here: exactly the pre-60 frame, no server field.
        QJsonObject local;
        QVERIFY(dmwire::address(local, QStringLiteral("5"), fp(), "toUserId", "toServer"));
        QCOMPARE(local, (QJsonObject{ {"toUserId", "5"} }));

        // An envelope without a send id has none.
        const QJsonObject env = dmwire::envelope(QStringLiteral("5"), 1, { random(40), random(24) }, QJsonArray(), 1, 1);
        QVERIFY(!env.contains("sendId"));
        QVERIFY(!env.contains("toServer"));
    }

    void aRemoteFrameNamesItsServer() {
        const QString key = QStringLiteral("r") + tag() + QStringLiteral("-17");

        QJsonObject send;
        QVERIFY(dmwire::address(send, key, fp().toUpper(), "toUserId", "toServer"));
        QCOMPARE(send, (QJsonObject{ {"toUserId", "17"}, {"toServer", fp()} }));

        QJsonObject fetch;
        QVERIFY(dmwire::address(fetch, key, fp(), "userId", "server"));
        QCOMPARE(fetch, (QJsonObject{ {"userId", "17"}, {"server", fp()} }));

        // Remote without a known server, or a key that is no key: nothing may go.
        QJsonObject none;
        QVERIFY(!dmwire::address(none, key, QString(), "toUserId", "toServer"));
        QVERIFY(!dmwire::address(none, QStringLiteral("r1-5"), fp(), "toUserId", "toServer"));

        // A remote send carries its send id.
        const QString sendId = dmwire::newSendId();
        QVERIFY(dmwire::isSendId(sendId));
        QVERIFY(dmwire::newSendId() != sendId);
        QVERIFY(!dmwire::isSendId(QStringLiteral("abc")));
        const QJsonObject env = dmwire::envelope(key, 1, { random(40), random(24) }, QJsonArray(), 1, 1, QString(), sendId);
        QCOMPARE(env["sendId"].toString(), sendId);
        QVERIFY(!env.contains("files"));

        // Its files (17g-3): only with a send id, at most ten, left out when there are none.
        QStringList files;
        for (int i = 0; i < 12; ++i) files << QString(32, QLatin1Char("0123456789ab"[i]));
        const QJsonObject withFiles = dmwire::envelope(key, 1, { random(40), random(24) }, QJsonArray(), 1, 1, QString(), sendId, files);
        QCOMPARE(withFiles["files"].toArray().size(), 10);
        QCOMPARE(withFiles["files"].toArray().first().toString(), files.first());
        QVERIFY(!dmwire::envelope(QStringLiteral("5"), 1, { random(40), random(24) }, QJsonArray(), 1, 1, QString(), QString(), files)
                     .contains("files"));
        QVERIFY(!dmwire::envelope(key, 1, { random(40), random(24) }, QJsonArray(), 1, 1, QString(), sendId, QStringList())
                     .contains("files"));
    }

    void incomingRemoteIdsBecomeStoreKeys() {
        // A frame from a linked server: every id it names becomes a store key under that server's tag.
        QJsonObject in = frame(dev('a'));
        in["fromServer"] = fp();
        const dmwire::ServerMark mark = dmwire::serverMarkOf(in);
        QVERIFY(mark.remote && !mark.bad);
        QCOMPARE(mark.fingerprint, fp());
        QCOMPARE(mark.userField, QStringLiteral("fromUserId"));
        QVERIFY(dmwire::normalize(in, tag(), mark.userField));
        QCOMPARE(in["fromUserId"].toString(), QStringLiteral("r") + tag() + QStringLiteral("-9"));
        const auto parsed = dmwire::parseIncoming(in, MAGIC_DM_MESSAGE_RECEIVE);
        QVERIFY(parsed);
        QCOMPARE(parsed->fromUserId, QStringLiteral("r") + tag() + QStringLiteral("-9"));

        // A remote id in a frame that names no server is never read: it would pass for a linked server's person.
        QJsonObject forged = frame(dev('a'));
        forged["fromUserId"] = QStringLiteral("r") + tag() + QStringLiteral("-9");
        QVERIFY(!dmwire::serverMarkOf(forged).remote);
        QVERIFY(!dmwire::normalize(forged, QString()));

        // Nor one already in the remote form inside a remote frame.
        QJsonObject twice = forged;
        twice["fromServer"] = fp();
        QVERIFY(!dmwire::normalize(twice, tag(), QStringLiteral("fromUserId")));

        // Only the id the server field qualifies: an END copy to one's own devices names oneself as fromUserId.
        QJsonObject endCopy{ {"toServer", fp()}, {"toUserId", "17"}, {"fromUserId", "3"}, {"fromDeviceId", dev('a')} };
        const dmwire::ServerMark endMark = dmwire::serverMarkOf(endCopy);
        QCOMPARE(endMark.userField, QStringLiteral("toUserId"));
        QVERIFY(dmwire::normalize(endCopy, tag(), endMark.userField));
        QCOMPARE(endCopy["toUserId"].toString(), QStringLiteral("r") + tag() + QStringLiteral("-17"));
        QCOMPARE(endCopy["fromUserId"].toString(), QStringLiteral("3"));
        QJsonObject fetched{ {"server", fp()}, {"userId", "17"} };
        QVERIFY(dmwire::normalize(fetched, tag(), dmwire::serverMarkOf(fetched).userField));
        QCOMPARE(fetched["userId"].toString(), QStringLiteral("r") + tag() + QStringLiteral("-17"));

        // Two server fields, or one that is not a fingerprint: bad.
        QJsonObject two = frame(dev('a'));
        two["fromServer"] = fp();
        two["server"] = fp();
        QVERIFY(dmwire::serverMarkOf(two).bad);
        QJsonObject odd = frame(dev('a'));
        odd["fromServer"] = QStringLiteral("kestrel");
        QVERIFY(dmwire::serverMarkOf(odd).bad);

        // A local frame is untouched; "0" names nobody and passes.
        QJsonObject local = frame(dev('a'));
        local["toUserId"] = QStringLiteral("0");
        QVERIFY(dmwire::normalize(local, QString()));
        QCOMPARE(local["fromUserId"].toString(), QStringLiteral("9"));
    }

    void aRemoteRequestCarriesTheFirstMessage() {
        DmRatchet::Header header;
        header.ratchetPublicKey = random(32);
        DmMessageCrypto::Encrypted body{ random(64), random(24) };
        const QString sendId = dmwire::newSendId();
        const QJsonObject first = dmwire::firstMessage(sendId, 1700000000123, body,
            QJsonArray{ dmwire::keyEntry(dev('c'), false, header, { random(48), random(24) }),
                        dmwire::keyEntry(dev('d'), false, header, { random(48), random(24) }),
                        dmwire::keyEntry(dev('f'), true, header, { random(48), random(24) }) }, 4, 6);
        QCOMPARE(first["sendId"].toString(), sendId);
        QCOMPARE(first["keys"].toArray().size(), 3);
        QCOMPARE(first["listVersion"].toString(), QStringLiteral("4"));
        QCOMPARE(first["ownListVersion"].toString(), QStringLiteral("6"));
        QVERIFY(!first.contains("toUserId"));

        // As the recipient's server hands it on: this device's key only, as `key`.
        QJsonObject delivered{ {"sendId", sendId}, {"timestamp", first["timestamp"]}, {"body", first["body"]},
                               {"key", first["keys"].toArray().at(0)} };
        QJsonObject obj{ {"fromUserId", "9"}, {"fromServer", fp()}, {"fromDeviceId", dev('b')}, {"toDeviceId", dev('c')},
                         {"ephemeralPublicKey", QString::fromLatin1(random(32).toBase64())}, {"spkKeyId", "3"}, {"first", delivered} };
        QVERIFY(dmwire::normalize(obj, tag(), QStringLiteral("fromUserId")));
        const auto request = dmwire::parseRequest(obj);
        QVERIFY(request);
        QVERIFY(!request->first.isEmpty());

        // This device's key entry, read as a received message from the requester.
        const auto in = dmwire::firstOf(*request);
        QVERIFY(in);
        QCOMPARE(in->fromUserId, request->fromUserId);
        QCOMPARE(in->fromDeviceId, dev('b'));
        QCOMPARE(in->timestampMs, qint64(1700000000123));
        QCOMPARE(in->body.ciphertext, body.ciphertext);

        // Kept with only this device's key, and read back from what is kept.
        const QJsonObject kept = dmwire::keptFirst(*request);
        QVERIFY(kept.contains("key") && !kept.contains("keys"));
        QCOMPARE(kept["sendId"].toString(), sendId);
        dmwire::Request again = *request;
        again.first = kept;
        QCOMPARE(dmwire::firstOf(again)->body.ciphertext, body.ciphertext);

        // The whole send (a `keys` array) is searched for this device; another device has nothing to open.
        dmwire::Request whole = *request;
        whole.first = first;
        QVERIFY(dmwire::firstOf(whole));
        whole.toDeviceId = dev('e');
        QVERIFY(!dmwire::firstOf(whole));
        QJsonObject local = obj;
        local["fromUserId"] = QStringLiteral("9");
        local.remove("fromServer");

        // Someone here with a friend request (17h): carried and read the same way; a device session never carries one.
        const auto here = dmwire::parseRequest(local);
        QVERIFY(here && !here->first.isEmpty());
        QVERIFY(dmwire::firstOf(*here));
        local["device"] = true;
        QVERIFY(dmwire::parseRequest(local)->first.isEmpty());
    }

    void lookupAnswersAndStatuses() {
        // Not found, by its word or by its error; never a bundle.
        QCOMPARE(dmwire::parseLookup(QJsonObject{ {"server", fp()}, {"name", "juno"}, {"status", "notFound"} }).status,
                 dmwire::Lookup::Status::NotFound);
        QCOMPARE(dmwire::parseLookup(QJsonObject{ {"server", fp()}, {"name", "juno"}, {"error", "NOT_FOUND"} }).status,
                 dmwire::Lookup::Status::NotFound);
        QCOMPARE(dmwire::parseLookup(QJsonObject{ {"name", "sky"}, {"status", "notLinked"} }).status, dmwire::Lookup::Status::NotLinked);
        QCOMPARE(dmwire::parseLookup(QJsonObject{ {"status", "error"}, {"error", "PEER_LOG_FORKED"} }).status,
                 dmwire::Lookup::Status::LogForked);
        QCOMPARE(dmwire::parseLookup(QJsonObject{ {"status", "rateLimited"} }).status, dmwire::Lookup::Status::RateLimited);

        // Found without keys that parse: nothing.
        const dmwire::Lookup broken = dmwire::parseLookup(QJsonObject{ {"server", fp()}, {"status", "found"}, {"userId", "5"} });
        QCOMPARE(broken.status, dmwire::Lookup::Status::Other);
        QVERIFY(!broken.bundle);

        // A status: a remote peer, a send id, a known state; refusals keep a clean error word.
        const QString key = QStringLiteral("r") + tag() + QStringLiteral("-17");
        const QString sendId = dmwire::newSendId();
        auto status = dmwire::parseStatus(QJsonObject{ {"toUserId", key}, {"sendId", sendId}, {"state", "refused"}, {"error", "NO_DM_SESSION"} });
        QVERIFY(status);
        QCOMPARE(status->state, dmwire::SendState::Refused);
        QCOMPARE(status->error, QStringLiteral("NO_DM_SESSION"));
        status = dmwire::parseStatus(QJsonObject{ {"toUserId", key}, {"sendId", sendId}, {"state", "delivered"}, {"error", "<b>x</b>"} });
        QVERIFY(status && status->error.isEmpty());
        QVERIFY(!dmwire::parseStatus(QJsonObject{ {"toUserId", "17"}, {"sendId", sendId}, {"state", "delivered"} }));
        QVERIFY(!dmwire::parseStatus(QJsonObject{ {"toUserId", key}, {"sendId", "x"}, {"state", "delivered"} }));
        QVERIFY(!dmwire::parseStatus(QJsonObject{ {"toUserId", key}, {"sendId", sendId}, {"state", "queued"} }));
    }

    void aHeldPreviewHidesLinksAndPictures() {
        const QString body = QStringLiteral("<reply:abc:1:x><img:b1:k:image/png:4:4:10:a.png>Hi <@42>, see https://example.org\n"
                                            "<file:f1:k:10:plan.pdf> \u202Eok");
        const QString shown = dmwire::previewText(body, QStringLiteral("[picture]"), QStringLiteral("[file]"), 2000);
        QVERIFY(shown.contains(QStringLiteral("[picture]")));
        QVERIFY(shown.contains(QStringLiteral("[file]")));
        QVERIFY(shown.contains(QStringLiteral("https://example.org")));   // as text: the row never makes it a link
        QVERIFY(shown.contains(QStringLiteral("Hi @, see")));
        QVERIFY(!shown.contains(QLatin1Char('<')) && !shown.contains(QLatin1Char('\n')));
        QVERIFY(!shown.contains(QChar(0x202E)));
        QCOMPARE(dmwire::previewText(QString(50, QLatin1Char('x')), QString(), QString(), 10).size(), 10);
    }

    void sendStatesOnlyGoForward() {
        using S = dmwire::SendState;
        dmwire::SendStates states;
        const QString a = dmwire::newSendId(), b = dmwire::newSendId(), c = dmwire::newSendId();
        states.sent(a, QStringLiteral("p"), QStringLiteral("m1"));
        QCOMPARE(states.stateOf(a), S::None);

        QVERIFY(states.apply(a, S::Queued));
        QVERIFY(!states.apply(a, S::Queued));
        QVERIFY(states.apply(a, S::Expired));

        // Expired, then delivered after all (a lost acknowledgement): taken; nothing after delivered.
        QVERIFY(states.apply(a, S::Delivered));
        QVERIFY(!states.apply(a, S::Expired));
        QVERIFY(!states.apply(a, S::Refused));
        QCOMPARE(states.stateOfMessage(QStringLiteral("p"), QStringLiteral("m1")), S::Delivered);

        // Refused is final, with its error.
        states.sent(b, QStringLiteral("p"), QStringLiteral("m2"));
        QVERIFY(states.apply(b, S::Queued));
        QVERIFY(states.apply(b, S::Refused, QStringLiteral("BLOCKED")));
        QVERIFY(!states.apply(b, S::Delivered));
        QCOMPARE(states.entry(b)->error, QStringLiteral("BLOCKED"));

        // A status for a send not known (sent before a restart) is still kept.
        QVERIFY(states.apply(c, S::Delivered, QString(), QStringLiteral("p")));
        QCOMPARE(states.stateOf(c), S::Delivered);
        QVERIFY(!states.apply(QStringLiteral("x"), S::Delivered));

        // The table of steps.
        QVERIFY(dmwire::SendStates::allowed(S::None, S::Queued));
        QVERIFY(dmwire::SendStates::allowed(S::Queued, S::Delivered));
        QVERIFY(!dmwire::SendStates::allowed(S::Expired, S::Queued));
        QVERIFY(!dmwire::SendStates::allowed(S::Delivered, S::Queued));

        // A refusal that named no send (a request's, taken for its first message) gives way to a delivery.
        const QString d = dmwire::newSendId();
        states.sent(d, QStringLiteral("p"), QStringLiteral("m4"));
        QVERIFY(states.apply(d, S::Queued));
        QVERIFY(states.apply(d, S::Refused, QStringLiteral("NOT_FOUND"), QString(), false));
        QVERIFY(states.apply(d, S::Delivered));
        QVERIFY(!states.apply(d, S::Refused, QStringLiteral("NOT_FOUND"), QString(), false));

        // Bounded.
        for (int i = 0; i < dmwire::SendStates::kMax + 10; ++i) states.sent(dmwire::newSendId(), QStringLiteral("p"), QString());
        QCOMPARE(states.size(), dmwire::SendStates::kMax);
    }
};

QTEST_APPLESS_MAIN(TestDmWire)
#include "tst_dmwire.moc"
