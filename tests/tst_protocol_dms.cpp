/**
 * @file tst_protocol_dms.cpp
 * @brief DM keys, devices and linking, sessions and messages, blocking, the mailbox and its acknowledgements.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares.
 */

#include "support/ProtocolCase.h"
#include "src/crypto/KeyLog.h"

/**
 * @class TestProtocolDms
 * @brief DM keys, sessions and messages, blocking, the mailbox and its acknowledgements.
 */
class TestProtocolDms : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolDms() : ProtocolCase(Setup::Message) {}

private:
    /** @brief A refusal of @p magic: on its answer magic, or as Magic::Error when it has none. */
    static QString refusalOf(ProtocolClient& c, Magic answerMagic, int timeoutMs = 3000) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < timeoutMs) {
            for (const Frame& f : c.collect(150)) {
                if (f.magic == Magic::Error || (answerMagic != Magic::None && f.magic == answerMagic && f.status != 0))
                    return f.payload.value("error").toString();
            }
        }
        return {};
    }

    /** @brief A throwaway account with its test record, so its devices can be named. */
    bool throwawayDmAccount(const QString& prefix, QString* id, QString* name = nullptr, QString* pass = nullptr) {
        QString n, p;
        if (!registerThrowaway(prefix, &n, &p, id)) return false;
        rememberDmAccount(*id, n, p);
        if (name) *name = n;
        if (pass) *pass = p;
        return true;
    }

    /** @brief Logs @p c in as the account of @p userId and names its device @p k. */
    bool loginDevice(ProtocolClient& c, const QString& userId, int k, bool acks = true) {
        const DmAccount& a = dmAccount(userId);
        c.setMailboxAcks(acks);
        Frame f;
        if (!login(c, a.user, a.pass, &f)) return false;
        QString why;
        if (!bindDevice(c, userId, k, &why)) {
            qWarning() << "could not name the device:" << why;
            return false;
        }
        return true;
    }

    /** @brief The latest signed head, checked against the server's key; nothing when it did not come. */
    static std::optional<synapsys::network::keylog::SignedHead> keyLogHead(ProtocolClient& c) {
        c.send(Magic::KeylogHead, QJsonObject{});
        Frame f;
        if (!c.await(Magic::KeylogHeadResponse, &f) || f.status != 0) return std::nullopt;
        const auto head = synapsys::network::keylog::SignedHead::fromJson(f.payload.value("sth"));
        if (!head || !head->verify(c.serverIdentityKey())) return std::nullopt;
        return head;
    }

    /** @brief The device list of a frame (top level or its `list`), as the log frames it. */
    static synapsys::network::DeviceList listIn(const QJsonObject& o) {
        synapsys::network::DeviceList list;
        list.version = quint32(o.value("version").toInteger());
        for (const QJsonValue& d : o.value("devices").toArray()) list.ids << d.toString();
        list.signature = QByteArray::fromBase64(o.value("signature").toString().toLatin1());
        return list;
    }

private slots:
    // -----------------------------------------------------------------------
    // Devices (protocol 54): Magic::DeviceHello, Magic::DeviceListPublish / _FETCH
    // -----------------------------------------------------------------------

    void prekeyCountArrivesAfterAHello() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(500);
        QVERIFY2(!client.sawAny(Magic::PrekeyCount), "a prekey count came before the device was named");
        client.forget();

        QString why;
        QVERIFY2(bindDevice(client, idA_, 0, &why), qPrintable(why));
        Frame f;
        QVERIFY2(client.await(Magic::PrekeyCount, &f), "the server never reported the device's one-time prekey count");
        QVERIFY(f.payload.contains("count"));
    }

    void helloStatesGateWhatADeviceMayDo() {
        REQUIRE_SERVER();

        QString id, name, pass;
        QVERIFY(throwawayDmAccount(QStringLiteral("hello"), &id, &name, &pass));
        DmAccount& acct = dmAccount(id);

        ProtocolClient c1;
        Frame f;
        QVERIFY(login(c1, name, pass, &f));
        c1.collect(300); c1.forget();

        // Before a HELLO nothing DM goes, but the mailbox switch.
        c1.send(Magic::DmRequest, dmRequest(idA_, newTestDeviceId(), false));
        QCOMPARE(refusalOf(c1, Magic::None), QStringLiteral("DEVICE_REQUIRED"));
        c1.send(Magic::DmMailboxPrefUpdate, { {"enabled", true} });
        QVERIFY(refusalOf(c1, Magic::None, 600).isEmpty());

        // A malformed id names nothing, and the connection stays unnamed.
        QCOMPARE(hello(c1, QStringLiteral("ABC")), QStringLiteral("INVALID_FORMAT"));
        c1.send(Magic::PrekeyBundleRequest, { {"userId", idA_} });
        QCOMPARE(refusalOf(c1, Magic::PrekeyBundleResponse), QStringLiteral("DEVICE_REQUIRED"));

        // No list yet: the first device. Keys, prekeys and the first list only.
        const QString d1 = newTestDeviceId();
        QCOMPARE(hello(c1, d1, &f), QStringLiteral("first"));
        QVERIFY(f.payload.value("maxDevices").toInt() >= 1);
        c1.send(Magic::PrekeyBundleRequest, { {"userId", idA_} });
        QCOMPARE(refusalOf(c1, Magic::PrekeyBundleResponse), QStringLiteral("DEVICE_NOT_LINKED"));

        c1.send(Magic::DmKeyUpload, { {"publicKey", acct.dhHex}, {"signPublicKey", QString::fromLatin1(acct.signPub.toBase64())} });
        c1.send(Magic::PrekeyUpload, { {"spk", signedPrekeyFor(c1, acct, d1, 9)} });

        // A first list must be exactly this device at version 1.
        QVERIFY(!publishList(c1, signedDeviceList(c1, acct, 2, { d1 })).isEmpty());
        QVERIFY(!publishList(c1, signedDeviceList(c1, acct, 1, { newTestDeviceId() })).isEmpty());
        QCOMPARE(publishList(c1, signedDeviceList(c1, acct, 1, { d1 })), QString());
        acct.version = 1;
        acct.listed = { d1 };
        acct.withSpk.insert(d1);
        acct.devices = { d1 };

        // Published: linked at once; the count comes, and a second HELLO is refused.
        QVERIFY2(c1.await(Magic::PrekeyCount, &f), "no prekey count once the first list was taken");
        QCOMPARE(hello(c1, d1), QStringLiteral("INVALID_FORMAT"));

        // Another device, not on the list: unlinked. It may look at its own list, nothing more.
        ProtocolClient c2;
        QVERIFY(login(c2, name, pass, &f));
        c2.collect(300); c2.forget();
        const QString d2 = newTestDeviceId();
        QCOMPARE(hello(c2, d2, &f), QStringLiteral("unlinked"));
        QCOMPARE(f.payload.value("listVersion").toInteger(), 1);
        c2.send(Magic::DmRequest, dmRequest(idA_, newTestDeviceId(), false));
        QCOMPARE(refusalOf(c2, Magic::None), QStringLiteral("DEVICE_NOT_LINKED"));
        c2.send(Magic::DeviceListFetch, { {"userId", id} });
        QVERIFY(c2.await(Magic::DeviceListFetchResponse, &f));
        QCOMPARE(f.status, quint8(0));
        c2.send(Magic::DeviceListFetch, { {"userId", idA_} });
        QVERIFY(c2.await(Magic::DeviceListFetchResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DEVICE_NOT_LINKED"));

        // The same device named on a new connection ends the older one.
        ProtocolClient c3;
        QVERIFY(login(c3, name, pass, &f));
        QCOMPARE(hello(c3, d1), QStringLiteral("linked"));
        QVERIFY2(c1.await(Magic::Error, &f), "the older connection of the device was not ended");
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DEVICE_ELSEWHERE"));
    }

    void listPublishRulesHold() {
        REQUIRE_SERVER();

        QString id;
        QVERIFY(throwawayDmAccount(QStringLiteral("lists"), &id));
        ProtocolClient c;
        QVERIFY(loginDevice(c, id, 0));
        DmAccount& acct = dmAccount(id);
        const QString d0 = acct.devices.at(0);
        const quint32 v = acct.version;
        c.collect(300); c.forget();

        // Not one up from the stored version: stale, with the current one.
        QJsonObject skip = signedDeviceList(c, acct, v + 2, acct.listed);
        c.send(Magic::DeviceListPublish, skip);
        Frame f;
        QVERIFY(c.await(Magic::DeviceListPublishResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("STALE_VERSION"));
        QCOMPARE(f.payload.value("version").toInteger(), qint64(v));

        // Signed by another key, or for another version than it says.
        QJsonObject forged = signedDeviceList(c, acct, v + 1, acct.listed + QStringList{ newTestDeviceId() });
        forged["signature"] = randomB64Key(crypto_sign_BYTES);
        QCOMPARE(publishList(c, forged), QStringLiteral("BAD_SIGNATURE"));

        // Twice the same device, or too many.
        QJsonObject twice = signedDeviceList(c, acct, v + 1, acct.listed);
        QJsonArray ids = twice.value("devices").toArray();
        ids.append(ids.first());
        twice["devices"] = ids;
        QVERIFY(!publishList(c, twice).isEmpty());
        QStringList six = acct.listed;
        while (six.size() < 6) six << newTestDeviceId();
        QCOMPARE(publishList(c, signedDeviceList(c, acct, v + 1, six)), QStringLiteral("TOO_MANY_DEVICES"));

        // A device cannot take itself off, and what it says it removes must be what goes.
        const QString other = newTestDeviceId();
        QVERIFY(!publishList(c, signedDeviceList(c, acct, v + 1, { other })).isEmpty());
        QVERIFY(!publishList(c, signedDeviceList(c, acct, v + 1, acct.listed), { other }).isEmpty());

        // A good one goes, and the account's sessions hear of it.
        QStringList next = acct.listed;
        next << other;
        QCOMPARE(publishList(c, signedDeviceList(c, acct, v + 1, next)), QString());
        QVERIFY2(c.await(Magic::DeviceListChanged, &f), "the account was not told its list changed");
        QCOMPARE(f.payload.value("version").toInteger(), qint64(v + 1));
        next.sort();
        acct.version = v + 1;
        acct.listed = next;
        QVERIFY(acct.listed.contains(d0));
    }

    // -----------------------------------------------------------------------
    // Key log (protocol 58): `log` on keys and lists, Magic::KeylogHead / _CONSISTENCY
    // -----------------------------------------------------------------------

    void keyLogProvesEveryKeyAndList() {
        REQUIRE_SERVER();
        namespace kl = synapsys::network::keylog;

        QString id;
        QVERIFY(throwawayDmAccount(QStringLiteral("klog"), &id));
        ProtocolClient a, b;
        QVERIFY(loginDevice(a, id, 0));
        QVERIFY(loginDevice(b, idB_, 0));
        a.collect(300); a.forget();
        b.collect(300); b.forget();
        const DmAccount& acct = dmAccount(id);
        const QByteArray serverKey = b.serverIdentityKey();
        const QByteArray dh = QByteArray::fromHex(acct.dhHex.toLatin1());

        // The identity: proven under a head the server signed; a leaf logged now carries its day only.
        b.send(Magic::DmIdentityRequest, { {"userId", id} });
        Frame f;
        QVERIFY(b.await(Magic::DmIdentityResponse, &f));
        QCOMPARE(f.status, quint8(0));
        const QJsonValue identityLog = f.payload.value("log");
        QVERIFY2(kl::verifyIdentity(identityLog, id, dh, acct.signPub, serverKey).has_value(), "the identity has no valid proof");
        QCOMPARE(identityLog.toObject().value("leafTimestamp").toString().toLongLong() % 86400000LL, 0LL);

        // Not for other keys than the ones served.
        QByteArray otherDh = dh;
        otherDh[0] = char(otherDh[0] ^ 1);
        QVERIFY(!kl::verifyIdentity(identityLog, id, otherDh, acct.signPub, serverKey).has_value());

        // The list, fetched alone.
        b.send(Magic::DeviceListFetch, { {"userId", id} });
        QVERIFY(b.await(Magic::DeviceListFetchResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY2(kl::verifyDeviceList(f.payload.value("log"), id, listIn(f.payload), serverKey).has_value(),
                 "the device list has no valid proof");

        // The bundle: both proofs, under one head.
        b.send(Magic::PrekeyBundleRequest, { {"userId", id} });
        QVERIFY(b.await(Magic::PrekeyBundleResponse, &f));
        QCOMPARE(f.status, quint8(0));
        const QJsonObject list = f.payload.value("list").toObject();
        const auto identityHead = kl::verifyIdentity(f.payload.value("log"), id, dh, acct.signPub, serverKey);
        const auto listHead = kl::verifyDeviceList(list.value("log"), id, listIn(list), serverKey);
        QVERIFY2(identityHead && listHead, "the bundle's proofs do not verify");
        QVERIFY(*identityHead == *listHead);
    }

    void keyLogGrowsConsistently() {
        REQUIRE_SERVER();
        namespace kl = synapsys::network::keylog;

        ProtocolClient c;
        QVERIFY(loginDevice(c, idB_, 0));
        c.collect(300); c.forget();
        const auto before = keyLogHead(c);
        QVERIFY2(before.has_value(), "no signed head");

        // A new account's keys and first list are two leaves more.
        QString id;
        QVERIFY(throwawayDmAccount(QStringLiteral("kgrow"), &id));
        ProtocolClient fresh;
        QVERIFY(loginDevice(fresh, id, 0));
        std::optional<kl::SignedHead> after;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 6000) {
            after = keyLogHead(c);
            if (after && after->size >= before->size + 2) break;
            c.collect(250);
        }
        QVERIFY2(after && after->size >= before->size + 2, "the log did not grow by the new account's keys and list");

        // The old head is the start of the new one.
        c.send(Magic::KeylogConsistency, { {"from", qint64(before->size)}, {"to", qint64(after->size)} });
        Frame f;
        QVERIFY(c.await(Magic::KeylogConsistencyResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY2(kl::consistent(*before, *after, f.payload.value("proof")), "the consistency proof does not verify");

        // Out of shape, and past the latest head.
        c.send(Magic::KeylogConsistency, { {"from", 0}, {"to", qint64(after->size)} });
        QCOMPARE(refusalOf(c, Magic::KeylogConsistencyResponse), QStringLiteral("INVALID_FORMAT"));
        c.send(Magic::KeylogConsistency, { {"from", qint64(after->size)}, {"to", qint64(before->size)} });
        QCOMPARE(refusalOf(c, Magic::KeylogConsistencyResponse), QStringLiteral("INVALID_FORMAT"));
        c.send(Magic::KeylogConsistency, { {"from", 1}, {"to", qint64(after->size + 1000)} });
        QElapsedTimer wait;
        wait.start();
        bool outOfRange = false;
        while (!outOfRange && wait.elapsed() < 3000)
            for (const Frame& r : c.collect(150))
                if (r.magic == Magic::KeylogConsistencyResponse) {
                    QCOMPARE(r.payload.value("error").toString(), QStringLiteral("OUT_OF_RANGE"));
                    QVERIFY(r.payload.value("size").toInteger() >= qint64(after->size));
                    outOfRange = true;
                }
        QVERIFY2(outOfRange, "no OUT_OF_RANGE for a size past the log");
    }

    void keysUploadOnceAndComeBack() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        QVERIFY(loginDevice(a, idA_, 0));
        QVERIFY(loginDevice(b, idB_, 0));
        a.collect(400); a.forget();
        b.collect(400); b.forget();
        const DmAccount& acct = dmAccount(idA_);

        b.send(Magic::DmIdentityRequest, { {"userId", idA_} });
        Frame f;
        QVERIFY(b.await(Magic::DmIdentityResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("dhPublicKey").toString(), acct.dhHex);
        QCOMPARE(f.payload.value("signPublicKey").toString(), QString::fromLatin1(acct.signPub.toBase64()));

        // The account has devices: other keys are refused, the same ones changed nothing.
        a.send(Magic::DmKeyUpload, { {"publicKey", randomHexKey()}, {"signPublicKey", randomB64Key(crypto_sign_PUBLICKEYBYTES)} });
        QCOMPARE(refusalOf(a, Magic::None), QStringLiteral("KEYS_EXIST"));
        a.send(Magic::DmKeyUpload, { {"publicKey", acct.dhHex}, {"signPublicKey", QString::fromLatin1(acct.signPub.toBase64())} });
        QVERIFY(refusalOf(a, Magic::None, 600).isEmpty());

        b.send(Magic::DmIdentityRequest, { {"userId", idA_} });
        QVERIFY(b.await(Magic::DmIdentityResponse, &f));
        QCOMPARE(f.payload.value("dhPublicKey").toString(), acct.dhHex);
    }

    void dmIdentityRequestRejectsAJunkUserId() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QVERIFY(loginDevice(client, idB_, 0));
        client.collect(500); client.forget();

        client.send(Magic::DmIdentityRequest, { {"userId", QStringLiteral("not-a-number")} });

        Frame f;
        QVERIFY(client.await(Magic::DmIdentityResponse, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_USER_ID"));
    }

    void prekeyBundleIsSignedByTheServer() {
        REQUIRE_SERVER();

        ProtocolClient a0, a1, b;
        QVERIFY(loginDevice(a0, idA_, 0));
        QVERIFY(loginDevice(a1, idA_, 1));
        QVERIFY(loginDevice(b, idB_, 0));
        for (ProtocolClient* c : { &a0, &a1, &b }) { c->collect(300); c->forget(); }
        const DmAccount& acct = dmAccount(idA_);

        b.send(Magic::PrekeyBundleRequest, { {"userId", idA_} });
        Frame f;
        QVERIFY(b.await(Magic::PrekeyBundleResponse, &f));
        QCOMPARE(f.status, quint8(0));

        // The list, signed by A's identity key, and one part per device with a signed prekey, in order.
        const QJsonObject list = f.payload.value("list").toObject();
        QStringList listed;
        for (const QJsonValue& v : list.value("devices").toArray()) listed << v.toString();
        QList<QByteArray> raw;
        for (const QString& d : listed) raw << d.toLatin1();
        const QByteArray listSig = QByteArray::fromBase64(list.value("signature").toString().toLatin1());
        const QByteArray listMessage = synapsys::network::deviceListMessage(b.serverIdentityKey(), idA_.toUtf8(),
                                                                            quint32(list.value("version").toInteger()), raw);
        QVERIFY2(crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(listSig.constData()),
                                             reinterpret_cast<const unsigned char*>(listMessage.constData()), listMessage.size(),
                                             reinterpret_cast<const unsigned char*>(acct.signPub.constData())) == 0,
                 "the list in the bundle is not the one A signed");

        QList<synapsys::network::DmDeviceBundle> parts;
        QStringList partIds;
        for (const QJsonValue& v : f.payload.value("bundles").toArray()) {
            const QJsonObject p = v.toObject();
            synapsys::network::DmDeviceBundle d;
            d.deviceId = p.value("deviceId").toString().toLatin1();
            d.spkPublicKey = QByteArray::fromBase64(p.value("spk").toObject().value("publicKey").toString().toLatin1());
            d.spkSignature = QByteArray::fromBase64(p.value("spk").toObject().value("signature").toString().toLatin1());
            d.spkKeyId = p.value("spk").toObject().value("keyId").toString().toLongLong();
            if (p.contains("opk")) {
                d.opkPublicKey = QByteArray::fromBase64(p.value("opk").toObject().value("publicKey").toString().toLatin1());
                d.opkKeyId = p.value("opk").toObject().value("keyId").toString().toLongLong();
            }
            parts << d;
            partIds << QString::fromLatin1(d.deviceId);
        }
        QVERIFY(partIds.contains(a0.deviceId) && partIds.contains(a1.deviceId));
        QVERIFY2(!partIds.contains(acct.keeper), "a device with no signed prekey had a part");
        QStringList sortedIds = partIds;
        sortedIds.sort();
        QCOMPARE(partIds, sortedIds);

        const QByteArray transcript = synapsys::network::dmBundleTranscript(
            idA_.toUtf8(), QByteArray::fromHex(f.payload.value("dhPublicKey").toString().toLatin1()),
            QByteArray::fromBase64(f.payload.value("signPublicKey").toString().toLatin1()),
            quint32(list.value("version").toInteger()), listSig, parts, f.payload.value("timestamp").toString().toLongLong());
        const QByteArray serverSig = QByteArray::fromBase64(f.payload.value("serverSignature").toString().toLatin1());
        QVERIFY2(crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(serverSig.constData()),
                                             reinterpret_cast<const unsigned char*>(transcript.constData()), transcript.size(),
                                             reinterpret_cast<const unsigned char*>(b.serverIdentityKey().constData())) == 0,
                 "the server's signature does not cover the bundle (v2)");

        // One's own bundle: every device but the one asking.
        a0.send(Magic::PrekeyBundleRequest, { {"userId", idA_} });
        QVERIFY(a0.await(Magic::PrekeyBundleResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QStringList own;
        for (const QJsonValue& v : f.payload.value("bundles").toArray()) own << v.toObject().value("deviceId").toString();
        QVERIFY(own.contains(a1.deviceId));
        QVERIFY(!own.contains(a0.deviceId));
    }

    void replacedPrekeysLeaveNoneBehind() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        QVERIFY(loginDevice(a, idA_, 0));
        QVERIFY(loginDevice(b, idB_, 0));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        const QJsonObject spk = signedPrekeyFor(a, dmAccount(idA_), a.deviceId, 43);
        const auto upload = [&](int from, int count, bool replace) {
            QJsonArray opks;
            for (int i = 0; i < count; ++i)
                opks.append(QJsonObject{ {"keyId", QString::number(from + i)}, {"publicKey", randomB64Key(crypto_scalarmult_BYTES)} });
            QJsonObject body{ {"spk", spk}, {"opks", opks} };
            if (replace) body["replace"] = true;
            a.send(Magic::PrekeyUpload, body);
        };

        // A device's keys made anew: the ones on file before are dropped, never handed out.
        upload(3001, 3, false);
        upload(4001, 2, true);

        // A's frames are handled in order: once this is answered, both uploads are in.
        a.send(Magic::InvitePauseGet, {});
        Frame f;
        QVERIFY(a.await(Magic::InvitePauseGetResponse, &f));

        // Per device: only this device's part counts.
        QSet<QString> handedOut;
        for (int i = 0; i < 3; ++i) {
            b.send(Magic::PrekeyBundleRequest, { {"userId", idA_} });
            QVERIFY(b.await(Magic::PrekeyBundleResponse, &f));
            QCOMPARE(f.status, quint8(0));
            for (const QJsonValue& v : f.payload.value("bundles").toArray()) {
                const QJsonObject p = v.toObject();
                if (p.value("deviceId").toString() != a.deviceId) continue;
                const QString opk = p.value("opk").toObject().value("keyId").toString();
                if (!opk.isEmpty()) handedOut.insert(opk);
            }
        }
        QCOMPARE(handedOut, (QSet<QString>{ QStringLiteral("4001"), QStringLiteral("4002") }));
    }

    // A signed prekey whose signature does not bind A, this server and this device is not kept:
    // every client would refuse it, so it would only leave the device unreachable.
    void signedPrekeysNotBoundToTheDeviceAreNotKept() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        QVERIFY(loginDevice(a, idA_, 0));
        QVERIFY(loginDevice(b, idB_, 0));
        a.collect(400); a.forget();
        b.collect(400); b.forget();
        const DmAccount& acct = dmAccount(idA_);

        const auto signedAs = [&](qint64 keyId, const QByteArray& serverKey, const QString& userId, const QString& device) {
            const QByteArray pub = QByteArray::fromBase64(randomB64Key(crypto_scalarmult_BYTES).toLatin1());
            const QByteArray message = device.isNull() ? pub
                : synapsys::network::signedPrekeyMessage(serverKey, userId.toUtf8(), device.toLatin1(), keyId, pub);
            return QJsonObject{ {"keyId", QString::number(keyId)}, {"publicKey", QString::fromLatin1(pub.toBase64())},
                                {"signature", QString::fromLatin1(signWith(acct.signPriv, message).toBase64())},
                                {"createdAtMs", QString::number(QDateTime::currentMSecsSinceEpoch())} };
        };

        // The good one first; then each newer one bound to something else, or forged.
        QByteArray elsewhere(crypto_sign_PUBLICKEYBYTES, 0);
        randombytes_buf(elsewhere.data(), elsewhere.size());
        a.send(Magic::PrekeyUpload, { {"spk", signedAs(50, a.serverIdentityKey(), idA_, a.deviceId)} });
        a.send(Magic::PrekeyUpload, { {"spk", signedAs(51, a.serverIdentityKey(), idA_, QString())} });
        a.send(Magic::PrekeyUpload, { {"spk", signedAs(52, a.serverIdentityKey(), idB_, a.deviceId)} });
        a.send(Magic::PrekeyUpload, { {"spk", signedAs(53, elsewhere, idA_, a.deviceId)} });
        a.send(Magic::PrekeyUpload, { {"spk", signedAs(54, a.serverIdentityKey(), idA_, newTestDeviceId())} });
        QJsonObject forged = signedAs(55, a.serverIdentityKey(), idA_, a.deviceId);
        forged["signature"] = randomB64Key(crypto_sign_BYTES);
        a.send(Magic::PrekeyUpload, { {"spk", forged} });

        a.send(Magic::InvitePauseGet, {});
        Frame f;
        QVERIFY(a.await(Magic::InvitePauseGetResponse, &f));

        b.send(Magic::PrekeyBundleRequest, { {"userId", idA_} });
        QVERIFY(b.await(Magic::PrekeyBundleResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QString kept;
        for (const QJsonValue& v : f.payload.value("bundles").toArray())
            if (v.toObject().value("deviceId").toString() == a.deviceId)
                kept = v.toObject().value("spk").toObject().value("keyId").toString();
        QCOMPARE(kept, QStringLiteral("50"));
    }

    // -----------------------------------------------------------------------
    // DM sessions and messages per device: Magic::DmRequest, _ACCEPT, _REJECT,
    // _SESSION_END, Magic::DmMessageSend / _RECEIVE / _SENT_COPY / _EDIT
    // -----------------------------------------------------------------------

    void dmRequestAndAcceptAreRelayedBetweenDevices() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        QVERIFY(loginDevice(a, idA_, 0));
        QVERIFY(loginDevice(b, idB_, 0));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        a.send(Magic::DmRequest, dmRequest(idB_, b.deviceId, false));
        Frame req;
        QVERIFY2(b.await(Magic::DmRequest, &req), "the DM request never reached the device");
        QCOMPARE(req.payload.value("fromUserId").toString(), idA_);
        QCOMPARE(req.payload.value("fromDeviceId").toString(), a.deviceId);
        QCOMPARE(req.payload.value("toDeviceId").toString(), b.deviceId);
        QVERIFY(!req.payload.value("device").toBool(true));

        b.send(Magic::DmRequestAccept, { {"toUserId", idA_}, {"toDeviceId", a.deviceId} });
        Frame accept;
        QVERIFY2(a.await(Magic::DmRequestAccept, &accept), "the acceptance never came back");
        QCOMPARE(accept.payload.value("fromUserId").toString(), idB_);
        QCOMPARE(accept.payload.value("fromDeviceId").toString(), b.deviceId);

        // Accepted, a silent device session goes too; to a device not on the list, nothing does.
        a.send(Magic::DmRequest, dmRequest(idB_, b.deviceId, true));
        QVERIFY(b.await(Magic::DmRequest, &req));
        QVERIFY(req.payload.value("device").toBool());
        const QString nobody = newTestDeviceId();
        a.send(Magic::DmRequest, dmRequest(idB_, nobody, true));
        Frame refused;
        QVERIFY(a.await(Magic::Error, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("DEVICES_CHANGED"));
        QCOMPARE(refused.payload.value("toDeviceId").toString(), nobody);
    }

    // 17d-1 review round 2 (R1): a device request says whether it replaces a session, and that is relayed.
    void aDeviceRequestRelaysWhetherItReplacesASession() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        QVERIFY(loginDevice(a, idA_, 0));
        QVERIFY(loginDevice(b, idB_, 0));
        a.collect(400); a.forget();
        b.collect(400); b.forget();
        QVERIFY(establishDmSession(a, b, idA_, idB_));

        QJsonObject replacing = dmRequest(idB_, b.deviceId, true);
        replacing["replaces"] = true;
        a.send(Magic::DmRequest, replacing);
        Frame req;
        QVERIFY2(b.await(Magic::DmRequest, &req), "the replacing device request never reached the device");
        QVERIFY(req.payload.value("device").toBool());
        QVERIFY(req.payload.value("replaces").toBool());

        // A first setup says it replaces nothing.
        a.send(Magic::DmRequest, dmRequest(idB_, b.deviceId, true));
        QVERIFY(b.await(Magic::DmRequest, &req));
        QVERIFY(!req.payload.value("replaces").toBool(true));

        // A person's request replaces no device session, whatever it says.
        QJsonObject person = dmRequest(idB_, b.deviceId, false);
        person["replaces"] = true;
        a.send(Magic::DmRequest, person);
        QVERIFY(b.await(Magic::DmRequest, &req));
        QVERIFY(!req.payload.value("device").toBool(true));
        QVERIFY(!req.payload.value("replaces").toBool(true));
        b.send(Magic::DmRequestAccept, { {"toUserId", idA_}, {"toDeviceId", a.deviceId} });
        Frame accept;
        QVERIFY(a.await(Magic::DmRequestAccept, &accept));

        // Not a flag: nothing goes.
        b.forget();
        QJsonObject junk = dmRequest(idB_, b.deviceId, true);
        junk["replaces"] = QStringLiteral("yes");
        a.send(Magic::DmRequest, junk);
        b.collect(600);
        QVERIFY(!b.sawAny(Magic::DmRequest));
    }

    // 17d-1 review round 2 (R4): a send refused before the handler runs still names its conversation.
    void aSendRefusedBeforeAHelloNamesItsConversation() {
        REQUIRE_SERVER();

        ProtocolClient c;
        Frame f;
        QVERIFY(login(c, userA_, passA_, &f));
        c.collect(300); c.forget();

        c.send(Magic::DmMessageSend, { {"toUserId", idB_}, {"timestamp", QStringLiteral("1")} });
        QVERIFY2(c.await(Magic::DmMessageSendResponse, &f), "a send before the HELLO was not answered on its own magic");
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DEVICE_REQUIRED"));
        QCOMPARE(f.payload.value("toUserId").toString(), idB_);

        // An edit names its message too.
        c.send(Magic::DmMessageEdit, { {"toUserId", idB_}, {"messageId", QStringLiteral("m1")}, {"timestamp", QStringLiteral("1")} });
        QVERIFY(c.await(Magic::DmMessageSendResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DEVICE_REQUIRED"));
        QCOMPARE(f.payload.value("toUserId").toString(), idB_);
        QCOMPARE(f.payload.value("messageId").toString(), QStringLiteral("m1"));

        // A recipient that does not parse goes back empty: the sender takes its oldest send.
        c.send(Magic::DmMessageSend, { {"toUserId", QStringLiteral("not a number")} });
        QVERIFY(c.await(Magic::DmMessageSendResponse, &f));
        QVERIFY(f.payload.contains("toUserId"));
        QVERIFY(f.payload.value("toUserId").toString().isEmpty());
    }

    void aMessageReachesEveryDeviceAndCopiesTheSendersOthers() {
        REQUIRE_SERVER();

        ProtocolClient a0, a1, b0, b1;
        QVERIFY(loginDevice(a0, idA_, 0));
        QVERIFY(loginDevice(a1, idA_, 1));
        QVERIFY(loginDevice(b0, idB_, 0));
        QVERIFY(loginDevice(b1, idB_, 1));
        QVERIFY(establishDmSession(a0, b0, idA_, idB_));
        for (ProtocolClient* c : { &a0, &a1, &b0, &b1 }) { c->collect(300); c->forget(); }

        const QJsonObject msg = dmMessage(idA_, a0.deviceId, idB_);
        a0.send(Magic::DmMessageSend, msg);

        // Each of B's devices gets the body and its own key, the header as it was sent.
        for (ProtocolClient* b : { &b0, &b1 }) {
            Frame f;
            QVERIFY2(b->await(Magic::DmMessageReceive, &f), "a device of the recipient missed the message");
            QCOMPARE(f.payload.value("fromUserId").toString(), idA_);
            QCOMPARE(f.payload.value("fromDeviceId").toString(), a0.deviceId);
            QCOMPARE(f.payload.value("body").toObject(), msg.value("body").toObject());
            const QJsonObject key = f.payload.value("key").toObject();
            QCOMPARE(key.value("deviceId").toString(), b->deviceId);
            for (const QJsonValue& v : msg.value("keys").toArray())
                if (v.toObject().value("deviceId").toString() == b->deviceId && !v.toObject().value("own").toBool()) {
                    QCOMPARE(key.value("ratchetKey").toString(), v.toObject().value("ratchetKey").toString());
                    QCOMPARE(key.value("ciphertext").toString(), v.toObject().value("ciphertext").toString());
                }
        }

        // A's other device gets its copy; the sending device nothing.
        Frame copy;
        QVERIFY2(a1.await(Magic::DmMessageSentCopy, &copy), "the sender's other device got no copy");
        QCOMPARE(copy.payload.value("toUserId").toString(), idB_);
        QCOMPARE(copy.payload.value("fromDeviceId").toString(), a0.deviceId);
        QCOMPARE(copy.payload.value("key").toObject().value("deviceId").toString(), a1.deviceId);
        a0.collect(500);
        QVERIFY(!a0.sawAny(Magic::DmMessageSentCopy) && !a0.sawAny(Magic::DmMessageReceive));

        // Once each.
        int copies = 0;
        for (const Frame& fr : b1.collect(600)) copies += fr.magic == Magic::DmMessageReceive;
        QCOMPARE(copies, 0);
    }

    void aSendForOtherDevicesThanListedIsRefused() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        QVERIFY(loginDevice(a, idA_, 0));
        QVERIFY(loginDevice(b, idB_, 0));
        QVERIFY(establishDmSession(a, b, idA_, idB_));
        a.collect(300); a.forget();
        b.collect(300); b.forget();

        const auto refusedAs = [&](QJsonObject msg) {
            a.send(Magic::DmMessageSend, msg);
            Frame f;
            if (!a.await(Magic::DmMessageSendResponse, &f)) return QString();
            return f.payload.value("error").toString();
        };

        // An older list, one device short, one too many: nothing is delivered, and the lists are named.
        QJsonObject stale = dmMessage(idA_, a.deviceId, idB_);
        stale["listVersion"] = QString::number(dmAccount(idB_).version - 1);
        QCOMPARE(refusedAs(stale), QStringLiteral("DEVICES_CHANGED"));

        QJsonObject shortOne = dmMessage(idA_, a.deviceId, idB_);
        QJsonArray keys = shortOne.value("keys").toArray();
        for (int i = 0; i < keys.size(); ++i)
            if (!keys.at(i).toObject().value("own").toBool()) { keys.removeAt(i); break; }
        shortOne["keys"] = keys;
        QCOMPARE(refusedAs(shortOne), QStringLiteral("DEVICES_CHANGED"));

        QJsonObject extra = dmMessage(idA_, a.deviceId, idB_);
        keys = extra.value("keys").toArray();
        keys.append(testKeyEntry(newTestDeviceId(), false));
        extra["keys"] = keys;
        a.send(Magic::DmMessageSend, extra);
        Frame f;
        QVERIFY(a.await(Magic::DmMessageSendResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DEVICES_CHANGED"));
        QCOMPARE(f.payload.value("listVersion").toInteger(), qint64(dmAccount(idB_).version));
        QCOMPARE(f.payload.value("ownListVersion").toInteger(), qint64(dmAccount(idA_).version));

        // A key without its ratchet header is no message.
        QJsonObject headless = dmMessage(idA_, a.deviceId, idB_);
        keys = headless.value("keys").toArray();
        QJsonObject first = keys.at(0).toObject();
        first.remove("ratchetKey");
        keys[0] = first;
        headless["keys"] = keys;
        QCOMPARE(refusedAs(headless), QStringLiteral("INVALID_FORMAT"));

        b.collect(500);
        QVERIFY2(!b.sawAny(Magic::DmMessageReceive), "a refused message was delivered");
    }

    void controlsToOneselfReachOnlyOnesOwnDevices() {
        REQUIRE_SERVER();

        ProtocolClient a0, a1, b;
        QVERIFY(loginDevice(a0, idA_, 0));
        QVERIFY(loginDevice(a1, idA_, 1));
        QVERIFY(loginDevice(b, idB_, 0));
        for (ProtocolClient* c : { &a0, &a1, &b }) { c->collect(300); c->forget(); }

        a0.send(Magic::DmMessageSend, dmMessage(idA_, a0.deviceId, idA_));
        Frame f;
        QVERIFY2(a1.await(Magic::DmMessageSentCopy, &f), "the control never reached the account's other device");
        QCOMPARE(f.payload.value("toUserId").toString(), idA_);
        QCOMPARE(f.payload.value("key").toObject().value("deviceId").toString(), a1.deviceId);

        // Taken, and told so: every send is answered, in order.
        QVERIFY(a0.await(Magic::DmMessageSendResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QCOMPARE(f.payload.value("toUserId").toString(), idA_);

        b.collect(500);
        QVERIFY(!b.sawAny(Magic::DmMessageReceive) && !b.sawAny(Magic::DmMessageSentCopy));

        // Never an edit of one's own.
        QJsonObject edit = dmMessage(idA_, a0.deviceId, idA_);
        edit["messageId"] = QStringLiteral("m1");
        a0.send(Magic::DmMessageEdit, edit);
        QVERIFY(a0.await(Magic::DmMessageSendResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
    }

    void dmEditIsRelayedWithItsCopy() {
        REQUIRE_SERVER();

        ProtocolClient a0, a1, b;
        QVERIFY(loginDevice(a0, idA_, 0));
        QVERIFY(loginDevice(a1, idA_, 1));
        QVERIFY(loginDevice(b, idB_, 0));
        QVERIFY(establishDmSession(a0, b, idA_, idB_));
        for (ProtocolClient* c : { &a0, &a1, &b }) { c->collect(300); c->forget(); }

        QJsonObject edit = dmMessage(idA_, a0.deviceId, idB_);
        edit["messageId"] = QStringLiteral("12345");
        a0.send(Magic::DmMessageEdit, edit);

        Frame f;
        QVERIFY2(b.await(Magic::DmMessageEditReceive, &f), "the DM edit was never relayed");
        QCOMPARE(f.payload.value("messageId").toString(), QStringLiteral("12345"));
        QCOMPARE(f.payload.value("key").toObject().value("deviceId").toString(), b.deviceId);
        QVERIFY2(a1.await(Magic::DmMessageSentCopy, &f), "the edit's copy never reached the sender's other device");
        QCOMPARE(f.payload.value("edit").toString(), QStringLiteral("12345"));
    }

    void dmSessionEndAndRejectAreRelayed() {
        REQUIRE_SERVER();

        ProtocolClient a0, a1, b0, b1;
        QVERIFY(loginDevice(a0, idA_, 0));
        QVERIFY(loginDevice(a1, idA_, 1));
        QVERIFY(loginDevice(b0, idB_, 0));
        QVERIFY(loginDevice(b1, idB_, 1));
        for (ProtocolClient* c : { &a0, &a1, &b0, &b1 }) { c->collect(300); c->forget(); }

        a0.send(Magic::DmRequest, dmRequest(idB_, b0.deviceId, false));
        Frame req;
        QVERIFY(b0.await(Magic::DmRequest, &req));

        b0.send(Magic::DmRequestReject, { {"toUserId", idA_}, {"toDeviceId", a0.deviceId} });
        Frame reject;
        QVERIFY2(a0.await(Magic::DmRequestReject, &reject), "rejection was never relayed");
        QCOMPARE(reject.payload.value("fromUserId").toString(), idB_);
        QCOMPARE(reject.payload.value("fromDeviceId").toString(), b0.deviceId);

        QVERIFY(establishDmSession(a0, b0, idA_, idB_));
        for (ProtocolClient* c : { &a0, &a1, &b0, &b1 }) { c->collect(300); c->forget(); }

        // The end reaches every device of B, and A's other devices with whose conversation it was.
        a0.send(Magic::DmSessionEnd, { {"toUserId", idB_} });
        for (ProtocolClient* b : { &b0, &b1 }) {
            Frame end;
            QVERIFY2(b->await(Magic::DmSessionEnd, &end), "a device of B missed the end");
            QCOMPARE(end.payload.value("fromUserId").toString(), idA_);
        }
        Frame own;
        QVERIFY2(a1.await(Magic::DmSessionEnd, &own), "A's other device was not told");
        QCOMPARE(own.payload.value("toUserId").toString(), idB_);
    }

    // -----------------------------------------------------------------------
    // Blocking: Magic::BlockSet, Magic::BlocksChanged, the login's "blocks",
    // and the DM guard both ways
    // -----------------------------------------------------------------------

    void queuedEditsFromOneSenderStopAtTwoMegabytesAndOthersStillGetThrough() {
        REQUIRE_SERVER();

        QString senderId, otherId, recipientId;
        QVERIFY(throwawayDmAccount(QStringLiteral("editor"), &senderId));
        QVERIFY(throwawayDmAccount(QStringLiteral("editor2"), &otherId));
        QVERIFY(throwawayDmAccount(QStringLiteral("editee"), &recipientId));
        ProtocolClient s1, s2, r;
        QVERIFY(loginDevice(s1, senderId, 0));
        QVERIFY(loginDevice(s2, otherId, 0));
        QVERIFY(loginDevice(r, recipientId, 0));
        QVERIFY(establishDmSession(s1, r, senderId, recipientId));
        QVERIFY(establishDmSession(s2, r, otherId, recipientId));

        // The recipient holds controls in its mailbox and goes offline.
        r.send(Magic::DmMailboxPrefUpdate, { {"enabled", true} });
        r.collect(300);
        r.close();
        for (ProtocolClient* c : { &s1, &s2 }) { c->collect(300); c->forget(); }

        // An edit with the largest body there is: taken, whether held or not.
        const QString body = QString::fromLatin1(QByteArray(96 * 1024, 'e').toBase64());
        auto edit = [&](ProtocolClient& c, const QString& from, const QString& messageId) {
            for (int attempt = 0; attempt < 10; ++attempt) {
                QJsonObject e = dmMessage(from, c.deviceId, recipientId, body);
                e["messageId"] = messageId;
                c.forget();
                c.send(Magic::DmMessageEdit, e);
                Frame f;
                if (!c.await(Magic::DmMessageSendResponse, &f)) return QStringLiteral("NO_ANSWER");
                if (f.payload.value("error").toString() != QLatin1String("RATE_LIMITED")) return f.payload.value("error").toString(f.payload.value("status").toString());
                QTest::qWait(1000 * std::max(1, f.payload.value("retryAfterSeconds").toInt()));
            }
            return QStringLiteral("RATE_LIMITED");
        };
        for (int i = 1; i <= 20; ++i) QCOMPARE(edit(s1, senderId, QStringLiteral("e%1").arg(i)), QStringLiteral("success"));
        QCOMPARE(edit(s2, otherId, QStringLiteral("o1")), QStringLiteral("success"));

        // One sender's held edits stop short of 2 MiB; another sender's still fits.
        QString why;
        const auto held = [&](const QString& from) {
            return server_.query(QStringLiteral("SELECT COUNT(*), COALESCE(SUM(LENGTH(payload)), 0), COALESCE(MAX(LENGTH(payload)), 0) "
                                                "FROM dm_control_mailbox WHERE to_user_id = %1 AND from_user_id = %2 AND kind = 'EDIT'")
                                     .arg(recipientId, from), &why).value(0);
        };
        const QVariantList mine = held(senderId), theirs = held(otherId);
        QVERIFY2(mine.size() == 3, qPrintable(why));
        const qint64 cap = 2 * 1024 * 1024;
        QVERIFY2(mine.at(0).toInt() > 10 && mine.at(0).toInt() < 20, qPrintable(mine.at(0).toString()));
        QVERIFY(mine.at(1).toLongLong() <= cap);
        QVERIFY(mine.at(1).toLongLong() + mine.at(2).toLongLong() > cap);
        QCOMPARE(theirs.value(0).toInt(), 1);
        QVERIFY(server_.serverOutput().contains(QStringLiteral("Could not hold a DM \"EDIT\" for %1 from %2").arg(recipientId, senderId)));
    }

    void blockingGuardsDirectMessagesBothWays() {
        REQUIRE_SERVER();

        ProtocolClient a1, a2, b;
        Frame f;
        QVERIFY(loginDevice(a1, idA_, 0));
        QVERIFY(login(a2, userA_, passA_, &f));
        QVERIFY(loginDevice(b, idB_, 0));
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
                c.send(Magic::BlockSet, { {"userId", t.idB_}, {"blocked", false} });
                c.await(Magic::BlockSetResponse, &g);
            }
        } unblock{ *this };

        a1.send(Magic::BlockSet, { {"userId", idB_}, {"blocked", true} });
        QVERIFY(a1.await(Magic::BlockSetResponse, &f));
        QCOMPARE(f.status, 0);
        QCOMPARE(f.payload.value("userId").toString(), idB_);

        // Every session of the blocker hears of it; the blocked person does not.
        for (ProtocolClient* c : { &a1, &a2 }) {
            QVERIFY2(c->await(Magic::BlocksChanged, &f), "a session of the blocker was not told");
            QCOMPARE(f.payload.value("userId").toString(), idB_);
            QVERIFY(f.payload.value("blocked").toBool());
            QVERIFY(f.payload.value("at").toString().toLongLong() > 0);
        }
        b.collect(300);
        QVERIFY2(!b.sawAny(Magic::BlocksChanged), "the blocked person was told of the block");

        // The blocked person is told why; the blocker is reminded.
        b.send(Magic::DmMessageSend, dmMessage(idB_, b.deviceId, idA_));
        QVERIFY(b.await(Magic::DmMessageSendResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED"));
        a1.send(Magic::DmMessageSend, dmMessage(idA_, a1.deviceId, idB_));
        QVERIFY(a1.await(Magic::DmMessageSendResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED_BY_YOU"));

        // Nor can either start a conversation again, or spend the other's keys.
        b.send(Magic::DmRequest, dmRequest(idA_, a1.deviceId, false));
        QVERIFY(b.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED"));
        b.send(Magic::PrekeyBundleRequest, { {"userId", idA_} });
        QVERIFY(b.await(Magic::PrekeyBundleResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED"));

        a1.collect(400);
        QVERIFY2(!a1.sawAny(Magic::DmMessageReceive) && !a1.sawAny(Magic::DmRequest),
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
        a1.send(Magic::BlockSet, { {"userId", idB_}, {"blocked", false} });
        QVERIFY(a1.await(Magic::BlockSetResponse, &f));
        QCOMPARE(f.status, 0);
        QVERIFY(a2.await(Magic::BlocksChanged, &f));
        QVERIFY(!f.payload.value("blocked").toBool(true));

        b.send(Magic::DmMessageSend, dmMessage(idB_, b.deviceId, idA_));
        QVERIFY2(a1.await(Magic::DmMessageReceive, &f), "a message after the unblock was not relayed");
    }

    void blockingRefusesWhatItShould() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        a.collect(400); a.forget();

        const auto refusal = [&](const QJsonObject& body) {
            a.send(Magic::BlockSet, body);
            return a.await(Magic::BlockSetResponse, &f) && f.status != 0 ? f.payload.value("error").toString() : QString();
        };

        QCOMPARE(refusal({ {"userId", idA_}, {"blocked", true} }), QStringLiteral("CANNOT_BLOCK_SELF"));
        QCOMPARE(refusal({ {"userId", "0"}, {"blocked", true} }), QStringLiteral("INVALID_USER_ID"));
        QCOMPARE(refusal({ {"userId", "not a number"}, {"blocked", true} }), QStringLiteral("INVALID_USER_ID"));
        QCOMPARE(refusal({ {"userId", "18446744073709551615"}, {"blocked", true} }), QStringLiteral("INVALID_USER_ID"));
        QCOMPARE(refusal({ {"userId", idB_}, {"blocked", "yes"} }), QStringLiteral("INVALID_JSON"));
        QCOMPARE(refusal({ {"userId", idB_} }), QStringLiteral("INVALID_JSON"));

        // Unblocking someone never blocked is no error and tells no session anything.
        a.forget();
        a.send(Magic::BlockSet, { {"userId", "123456789"}, {"blocked", false} });
        QVERIFY(a.await(Magic::BlockSetResponse, &f));
        QCOMPARE(f.status, 0);
    }

    // --- The Phase 12 and 17d frames under hostile input ---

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
                                      "forward", "content", "messageId", "attachments", "query", "limit", "x",
                                      "deviceId", "version", "devices", "signature", "payload", "ack", "sid", "keys", "body" };
        constexpr int kKeys = int(sizeof(keys) / sizeof(keys[0]));

        // A device of its own, so the device frames are read as far as they go.
        ProtocolClient a;
        QVERIFY(loginDevice(a, idA_, 3));
        a.collect(400); a.forget();

        // Each new way in, over and over, with whatever: never more than an error back.
        for (const Magic magic : { Magic::BlockSet, Magic::Inbox, Magic::ChatSend,
                                     Magic::DeviceListFetch, Magic::DeviceListPublish,
                                     Magic::LinkMsg, Magic::LinkEnd, Magic::DmMessageSend }) {
            for (int round = 0; round < rounds; ++round) {
                QJsonObject body;
                for (int i = random.bounded(8); i > 0; --i) body[QLatin1String(keys[random.bounded(kKeys)])] = value(0);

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
        Frame f;
        QVERIFY(login(b, userB_, passB_, &f));
        b.collect(300); b.forget();
        b.send(Magic::BlockSet, { {"userId", "123456789"}, {"blocked", false} });
        QVERIFY(b.await(Magic::BlockSetResponse, &f));
        QCOMPARE(f.status, 0);
    }

    // --- Magic::DmMailboxPrefUpdate, and offline delivery through each device's mailbox ---

    void mailboxHoldsAMessageForAnOfflineDevice() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        QVERIFY(loginDevice(a, idA_, 0));
        QVERIFY(loginDevice(b, idB_, 0));
        QVERIFY(establishDmSession(a, b, idA_, idB_));
        a.collect(300); a.forget();

        b.send(Magic::DmMailboxPrefUpdate, { {"enabled", true} });
        b.collect(300);
        b.close();

        const QJsonObject msg = dmMessage(idA_, a.deviceId, idB_);
        a.send(Magic::DmMessageSend, msg);
        a.collect(400);

        // Nothing before the device is named; then the message, its key intact.
        ProtocolClient bAgain;
        Frame f;
        QVERIFY(login(bAgain, userB_, passB_, &f));
        bAgain.collect(500);
        QVERIFY2(!bAgain.sawAny(Magic::DmMessageReceive), "the mailbox drained before the device was named");
        bAgain.forget();
        QString why;
        QVERIFY2(bindDevice(bAgain, idB_, 0, &why), qPrintable(why));
        QVERIFY2(bAgain.await(Magic::DmMessageReceive, &f), "the mailboxed message was never delivered");
        QCOMPARE(f.payload.value("body").toObject(), msg.value("body").toObject());
        QCOMPARE(f.payload.value("key").toObject().value("deviceId").toString(), bAgain.deviceId);
    }

    /**
     * @brief Names device @p k of @p userId and acknowledges what its mailbox delivers, until it delivers nothing more.
     * @return false if the sign-in failed.
     */
    bool emptyMailboxOf(const QString& userId, int k) {
        ProtocolClient c;
        if (!loginDevice(c, userId, k, false)) return false;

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
            c.send(Magic::DmMailboxAck, ack);
        }
        return false;
    }

    /** @brief The frame of @p frames carrying the message whose body is @p tag, or an empty one. */
    static Frame carrying(const QVector<Frame>& frames, const QString& tag, Magic magic = Magic::DmMessageReceive) {
        for (const Frame& fr : frames)
            if (fr.magic == magic && fr.payload.value("body").toObject().value("ciphertext").toString() == tag) return fr;
        return Frame();
    }

    void eachDeviceDrainsItsOwnMailbox() {
        REQUIRE_SERVER();

        ProtocolClient a, b0, b1;
        QVERIFY(loginDevice(a, idA_, 0));
        QVERIFY(loginDevice(b0, idB_, 0));
        QVERIFY(loginDevice(b1, idB_, 1));
        QVERIFY(establishDmSession(a, b0, idA_, idB_));
        b0.send(Magic::DmMailboxPrefUpdate, { {"enabled", true} });
        b0.collect(300);
        b0.close();
        b1.close();
        QVERIFY(emptyMailboxOf(idB_, 0));
        QVERIFY(emptyMailboxOf(idB_, 1));
        a.collect(300); a.forget();

        const QString tag = QString::fromLatin1(randomBlob(24).toBase64());
        a.send(Magic::DmMessageSend, dmMessage(idA_, a.deviceId, idB_, tag));
        a.collect(400);

        // One device takes it and acknowledges it: its row goes, the other device's stays.
        ProtocolClient first;
        QVERIFY(loginDevice(first, idB_, 0));
        QVERIFY2(carrying(first.collect(700), tag).magic == Magic::DmMessageReceive, "device 0 did not get it");
        first.close();

        ProtocolClient firstAgain;
        QVERIFY(loginDevice(firstAgain, idB_, 0));
        QVERIFY2(carrying(firstAgain.collect(700), tag).magic == Magic::None, "an acknowledged row came back to the device");
        firstAgain.close();

        ProtocolClient second;
        QVERIFY(loginDevice(second, idB_, 1));
        const Frame other = carrying(second.collect(700), tag);
        QVERIFY2(other.magic == Magic::DmMessageReceive, "the other device's copy went with the first device's acknowledgement");
        QCOMPARE(other.payload.value("key").toObject().value("deviceId").toString(), second.deviceId);
    }

    void aMailboxRowOutlivesALoginThatDoesNotAcknowledgeIt() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame f;
        QVERIFY(loginDevice(a, idA_, 0));
        QVERIFY(loginDevice(b, idB_, 0));
        QVERIFY(establishDmSession(a, b, idA_, idB_));
        a.collect(300); a.forget();

        b.send(Magic::DmMailboxPrefUpdate, { {"enabled", true} });
        b.collect(300);
        b.close();
        QVERIFY(emptyMailboxOf(idB_, 0));

        const QString tag = QString::fromLatin1(randomBlob(24).toBase64());
        a.send(Magic::DmMessageSend, dmMessage(idA_, a.deviceId, idB_, tag));
        a.collect(400);

        // Somebody else's acknowledgement, of any id at all, deletes nothing of B's.
        a.send(Magic::DmMailboxAck, { {"messages", QStringLiteral("999999999999")}, {"controls", QStringLiteral("999999999999")} });
        a.collect(300);

        // A login that does not acknowledge: the message is delivered, and stays.
        ProtocolClient first;
        QVERIFY(loginDevice(first, idB_, 0, false));
        const Frame one = carrying(first.collect(700), tag);
        QVERIFY2(one.magic == Magic::DmMessageReceive, "the mailboxed message was not delivered");
        QCOMPARE(one.payload.value("mailbox").toString(), QStringLiteral("messages"));
        const QString rowId = one.payload.value("mailboxId").toString();
        QVERIFY(rowId.toULongLong() > 0);
        first.close();

        // The next login gets it again, the same row.
        ProtocolClient second;
        QVERIFY(loginDevice(second, idB_, 0, false));
        const Frame two = carrying(second.collect(700), tag);
        QVERIFY2(two.magic == Magic::DmMessageReceive, "an unacknowledged message was not delivered again");
        QCOMPARE(two.payload.value("mailboxId").toString(), rowId);

        // Acknowledgements that are not ids are dropped, and delete nothing.
        for (const QJsonValue& bad : { QJsonValue(5), QJsonValue(QStringLiteral("0")), QJsonValue(QStringLiteral("-1")),
                                       QJsonValue(QStringLiteral("12abc")), QJsonValue(QStringLiteral("")),
                                       QJsonValue(QStringLiteral("99999999999999999999999")), QJsonValue(true) })
            second.send(Magic::DmMailboxAck, { {"messages", bad} });
        second.send(Magic::DmMailboxAck, {});
        second.collect(400);
        second.close();

        ProtocolClient third;
        QVERIFY(loginDevice(third, idB_, 0, false));
        QVERIFY2(carrying(third.collect(700), tag).magic == Magic::DmMessageReceive, "a malformed acknowledgement deleted a row");

        // Acknowledged, it is gone for good.
        third.send(Magic::DmMailboxAck, { {"messages", rowId} });
        third.collect(400);
        third.close();

        ProtocolClient fourth;
        QVERIFY(loginDevice(fourth, idB_, 0));
        QVERIFY2(carrying(fourth.collect(700), tag).magic == Magic::None, "an acknowledged message was delivered again");
    }

    void theWholeMailboxIsDeliveredAndOnlyWhatIsAcknowledgedGoes() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame f;
        QVERIFY(loginDevice(a, idA_, 0));
        QVERIFY(loginDevice(b, idB_, 0));
        QVERIFY(establishDmSession(a, b, idA_, idB_));
        a.collect(300); a.forget();

        b.send(Magic::DmMailboxPrefUpdate, { {"enabled", true} });
        b.collect(300);
        b.close();
        QVERIFY(emptyMailboxOf(idB_, 0));

        // More than a page, and a control frame nobody will acknowledge: an end
        // of the session, sent last but delivered first, as controls always are.
        constexpr int kHeld = 70;
        for (int i = 0; i < kHeld; ++i) {
            a.send(Magic::DmMessageSend, dmMessage(idA_, a.deviceId, idB_));
            if (i % 10 == 9) a.collect(150);
        }
        a.send(Magic::DmSessionEnd, { {"toUserId", idB_} });

        // Answered only once every frame before it is handled: all of it is
        // held before the recipient signs in, none of it comes live as well.
        a.send(Magic::DeviceListFetch, { {"userId", idB_} });
        QVERIFY(a.await(Magic::DeviceListFetchResponse, &f));
        a.collect(300);

        const auto messageIds = [](const QVector<Frame>& frames) {
            QVector<quint64> ids;
            for (const Frame& fr : frames)
                if (fr.magic == Magic::DmMessageReceive) ids << fr.payload.value("mailboxId").toString().toULongLong();
            return ids;
        };

        // Not acknowledged: all of it, every page, and all of it again next time.
        ProtocolClient never;
        QVERIFY(loginDevice(never, idB_, 0, false));
        const QVector<quint64> all = messageIds(never.collect(2000));
        QCOMPARE(all.size(), kHeld);
        never.close();

        ProtocolClient again;
        QVERIFY(loginDevice(again, idB_, 0, false));
        QCOMPARE(messageIds(again.collect(2000)), all);

        // Part acknowledged: only the rest comes back.
        again.send(Magic::DmMailboxAck, { {"messages", QString::number(all.at(63))} });
        again.collect(300);
        again.close();

        ProtocolClient part;
        QVERIFY(loginDevice(part, idB_, 0, false));
        QCOMPARE(messageIds(part.collect(1500)), all.mid(64));
        part.send(Magic::DmMailboxAck, { {"messages", QString::number(all.constLast())} });
        part.collect(300);
        part.close();

        ProtocolClient last;
        QVERIFY(loginDevice(last, idB_, 0, false));
        QVERIFY(messageIds(last.collect(700)).isEmpty());
    }

    void anInvisibleRecipientWithoutAMailboxLooksOfflineToADmUpload() {
        REQUIRE_SERVER();

        QString id;
        QVERIFY(throwawayDmAccount(QStringLiteral("hidden"), &id));

        ProtocolClient a, c;
        Frame f;
        QVERIFY(loginDevice(a, idA_, 0));
        QVERIFY(loginDevice(c, id, 0));
        a.collect(500); a.forget();
        c.collect(500); c.forget();
        QVERIFY(establishDmSession(a, c, idA_, id));

        c.send(Magic::DmMailboxPrefUpdate, { {"enabled", false} });
        c.send(Magic::PresenceSet, { {"choice", "invisible"} });
        QVERIFY(c.await(Magic::PresenceChoice, &f));

        const auto beginUpload = [&] {
            a.send(Magic::AttachBegin, { {"ref", "dm"}, {"size", 10}, {"scope", "dm"}, {"toUserId", id} });
            Frame answer;
            return a.await(Magic::AttachBeginResponse, &answer) ? answer : Frame();
        };

        // Invisible, it is answered as for somebody who is not there.
        const Frame hidden = beginUpload();
        QVERIFY(hidden.magic == Magic::AttachBeginResponse);
        QCOMPARE(hidden.payload.value("error").toString(), QStringLiteral("RECIPIENT_OFFLINE_NO_MAILBOX"));

        // Shown again, the same upload is taken.
        c.send(Magic::PresenceSet, { {"choice", "online"} });
        QVERIFY(c.await(Magic::PresenceChoice, &f));
        const Frame shown = beginUpload();
        QVERIFY(shown.magic == Magic::AttachBeginResponse);
        QCOMPARE(shown.status, quint8(0));
        QVERIFY(!shown.payload.value("attachmentId").toString().isEmpty());
    }

    void aDmFileIsFetchedByEveryDeviceItWentTo() {
        REQUIRE_SERVER();

        ProtocolClient a0, b0;
        QVERIFY(loginDevice(a0, idA_, 0));
        QVERIFY(loginDevice(b0, idB_, 0));
        QVERIFY(establishDmSession(a0, b0, idA_, idB_));

        // Every device the file is for: each of B's that can be reached, and each other one of A's.
        std::vector<std::unique_ptr<ProtocolClient>> fetchers;
        const auto open = [&](const QString& userId, const QString& except) {
            const DmAccount& acct = dmAccount(userId);
            for (const QString& device : reachableDevices(userId, except)) {
                if (device == b0.deviceId) continue;
                auto c = std::make_unique<ProtocolClient>();
                if (!loginDevice(*c, userId, int(acct.devices.indexOf(device)))) return false;
                fetchers.push_back(std::move(c));
            }
            return true;
        };
        QVERIFY(open(idB_, QString()));
        QVERIFY(open(idA_, a0.deviceId));
        QVERIFY(fetchers.size() >= 1);
        for (auto& c : fetchers) { c->collect(200); c->forget(); }
        a0.collect(300); a0.forget();
        b0.collect(300); b0.forget();

        const QByteArray blob = randomBlob(3000);
        QString error;
        const QString file = uploadBlob(a0, blob, idB_, &error);
        QVERIFY2(!file.isEmpty(), qPrintable(error));

        // Each fetches it, and each release counts once: kept until the last of them has it.
        QCOMPARE(fetchBlob(b0, file, &error), blob);
        b0.send(Magic::AttachRelease, { {"attachmentId", file} });
        b0.collect(300);
        for (auto& c : fetchers) {
            QCOMPARE(fetchBlob(*c, file, &error), blob);
            c->send(Magic::AttachRelease, { {"attachmentId", file} });
            c->collect(300);
        }

        // The last of them released it: gone for everyone.
        QVERIFY(fetchBlob(*fetchers.back(), file, &error).isEmpty());
        QVERIFY(fetchBlob(b0, file, &error).isEmpty());
    }

    // -----------------------------------------------------------------------
    // Linking: Magic::LinkWait, _JOIN, _PAIRED, _MSG (flow control), _END
    // -----------------------------------------------------------------------

    void theLinkRelayPairsAndHoldsEightInFlight() {
        REQUIRE_SERVER();

        QString id, name, pass;
        QVERIFY(throwawayDmAccount(QStringLiteral("link"), &id, &name, &pass));
        ProtocolClient old;
        QVERIFY(loginDevice(old, id, 0));
        old.collect(300); old.forget();

        // The new device: signed in, not on the list; it waits with a sid and its platform.
        ProtocolClient fresh;
        Frame f;
        QVERIFY(login(fresh, name, pass, &f));
        const QString freshId = newTestDeviceId();
        QCOMPARE(hello(fresh, freshId), QStringLiteral("unlinked"));
        const QString sid = newTestDeviceId();
        fresh.send(Magic::LinkWait, { {"sid", sid}, {"platform", "linux"} });
        QVERIFY(fresh.await(Magic::LinkWaitResponse, &f));
        QCOMPARE(f.status, quint8(0));

        // A linked device cannot wait, an unlinked one cannot join.
        old.send(Magic::LinkWait, { {"sid", sid}, {"platform", "linux"} });
        QVERIFY(old.await(Magic::LinkWaitResponse, &f));
        QVERIFY(f.status != 0);
        fresh.send(Magic::LinkJoin, {});
        QCOMPARE(refusalOf(fresh, Magic::LinkJoinResponse), QStringLiteral("DEVICE_NOT_LINKED"));

        old.send(Magic::LinkJoin, {});
        QVERIFY(old.await(Magic::LinkJoinResponse, &f));
        QCOMPARE(f.status, quint8(0));
        Frame pairedNew, pairedOld;
        QVERIFY(fresh.await(Magic::LinkPaired, &pairedNew));
        QVERIFY(old.await(Magic::LinkPaired, &pairedOld));
        QCOMPARE(pairedNew.payload.value("role").toString(), QStringLiteral("new"));
        QCOMPARE(pairedOld.payload.value("role").toString(), QStringLiteral("old"));
        QCOMPARE(pairedOld.payload.value("sid").toString(), sid);
        QCOMPARE(pairedOld.payload.value("platform").toString(), QStringLiteral("linux"));
        QCOMPARE(pairedOld.payload.value("peerDeviceId").toString(), freshId);
        QCOMPARE(pairedNew.payload.value("peerDeviceId").toString(), old.deviceId);

        // Already paired: nothing more to join.
        old.send(Magic::LinkJoin, {});
        QVERIFY(old.await(Magic::LinkJoinResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NO_PENDING_LINK"));

        // Relayed verbatim, and an acknowledgement goes back to its sender.
        const QString payload = QString::fromLatin1(randomBlob(1000).toBase64());
        fresh.send(Magic::LinkMsg, { {"payload", payload} });
        QVERIFY(old.await(Magic::LinkMsg, &f));
        QCOMPARE(f.payload.value("payload").toString(), payload);
        old.send(Magic::LinkMsg, { {"ack", 1} });
        QVERIFY(fresh.await(Magic::LinkMsg, &f));
        QCOMPARE(f.payload.value("ack").toInt(), 1);

        // Eight unacknowledged are fine; a ninth ends the link for both.
        for (int i = 0; i < 8; ++i) fresh.send(Magic::LinkMsg, { {"payload", QString::fromLatin1(randomBlob(64).toBase64())} });
        old.collect(500);
        int relayed = 0;
        for (const Frame& fr : old.collect(300)) relayed += fr.magic == Magic::LinkMsg;
        fresh.send(Magic::LinkMsg, { {"payload", QString::fromLatin1(randomBlob(64).toBase64())} });
        QVERIFY(fresh.await(Magic::LinkEnd, &f));
        QCOMPARE(f.payload.value("reason").toString(), QStringLiteral("FLOW_CONTROL"));
        QVERIFY(old.await(Magic::LinkEnd, &f));
        QCOMPARE(f.payload.value("reason").toString(), QStringLiteral("FLOW_CONTROL"));
        Q_UNUSED(relayed)

        // A new wait, and its end from the new side, reach the old side's next join only as NO_PENDING_LINK.
        fresh.send(Magic::LinkWait, { {"sid", newTestDeviceId()}, {"platform", "other"} });
        QVERIFY(fresh.await(Magic::LinkWaitResponse, &f));
        fresh.send(Magic::LinkEnd, { {"reason", "CANCELLED"} });
        fresh.collect(300);
        old.send(Magic::LinkJoin, {});
        QVERIFY(old.await(Magic::LinkJoinResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NO_PENDING_LINK"));
    }

    void joiningIsLimitedToFiveAnHour() {
        REQUIRE_SERVER();

        QString id;
        QVERIFY(throwawayDmAccount(QStringLiteral("joins"), &id));
        ProtocolClient old;
        QVERIFY(loginDevice(old, id, 0));
        old.collect(300); old.forget();

        Frame f;
        for (int i = 0; i < 5; ++i) {
            old.send(Magic::LinkJoin, {});
            QVERIFY(old.await(Magic::LinkJoinResponse, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NO_PENDING_LINK"));
        }
        old.send(Magic::LinkJoin, {});
        QVERIFY(old.await(Magic::LinkJoinResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RATE_LIMITED"));
        QVERIFY(f.payload.value("retryAfterSeconds").toInt() > 0);
    }

    void aRemovedDeviceIsEndedAndCannotComeBack() {
        REQUIRE_SERVER();

        QString id, name, pass;
        QVERIFY(throwawayDmAccount(QStringLiteral("remove"), &id, &name, &pass));
        ProtocolClient c0, c1;
        QVERIFY(loginDevice(c0, id, 0));
        QVERIFY(loginDevice(c1, id, 1));
        c0.collect(300); c0.forget();
        c1.collect(300); c1.forget();
        DmAccount& acct = dmAccount(id);
        const QString gone = c1.deviceId;

        QStringList next = acct.listed;
        next.removeAll(gone);
        QCOMPARE(publishList(c0, signedDeviceList(c0, acct, acct.version + 1, next), { gone }), QString());
        acct.version += 1;
        acct.listed = next;
        acct.withSpk.remove(gone);

        Frame f;
        QVERIFY2(c1.await(Magic::Error, &f), "the removed device's connection was not ended");
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DEVICE_REMOVED"));

        // Handed the list that left it out, as the account signed it: it can tell it was removed.
        const QJsonObject handed = f.payload.value("list").toObject();
        QCOMPARE(handed.value("version").toInteger(), qint64(acct.version));
        QVERIFY(!handed.value("devices").toArray().contains(gone));
        QVERIFY(!handed.value("signature").toString().isEmpty());
        QVERIFY(c1.awaitDisconnect());
        QVERIFY(c0.await(Magic::DeviceListChanged, &f));

        // Signed in again with the password, it is not on the list.
        ProtocolClient back;
        QVERIFY(login(back, name, pass, &f));
        QCOMPARE(hello(back, gone), QStringLiteral("unlinked"));
    }

    // --- Devices prove their own key (protocol 55) ---------------------------------

    void aHelloWithAWrongSignatureIsRefused() {
        REQUIRE_SERVER();

        QString id, name, pass;
        QVERIFY(throwawayDmAccount(QStringLiteral("badsig"), &id, &name, &pass));
        ProtocolClient c;
        Frame f;
        QVERIFY(login(c, name, pass, &f));
        c.collect(300); c.forget();
        QCOMPARE(c.deviceNonce.size(), 32);

        // The right id and key, a signature by nobody.
        const QString d = newTestDeviceId();
        QJsonObject body = helloBody(c, id, d);
        body["signature"] = randomB64Key(crypto_sign_BYTES);
        c.send(Magic::DeviceHello, body);
        QVERIFY(c.await(Magic::DeviceHelloResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BAD_SIGNATURE"));

        // Signed by the device, but for another account.
        ProtocolClient c2;
        QVERIFY(login(c2, name, pass, &f));
        c2.collect(300); c2.forget();
        QCOMPARE(helloAs(c2, idA_, d), QStringLiteral("BAD_SIGNATURE"));

        // Neither connection is named.
        c.send(Magic::PrekeyBundleRequest, { {"userId", idA_} });
        QCOMPARE(refusalOf(c, Magic::PrekeyBundleResponse), QStringLiteral("DEVICE_REQUIRED"));
        c2.send(Magic::PrekeyBundleRequest, { {"userId", idA_} });
        QCOMPARE(refusalOf(c2, Magic::PrekeyBundleResponse), QStringLiteral("DEVICE_REQUIRED"));
    }

    void aDeviceNonceIsGoodForOneHelloOnItsOwnConnection() {
        REQUIRE_SERVER();

        QString id, name, pass;
        QVERIFY(throwawayDmAccount(QStringLiteral("nonce"), &id, &name, &pass));
        ProtocolClient c1;
        Frame f;
        QVERIFY(login(c1, name, pass, &f));
        c1.collect(300); c1.forget();
        const QByteArray first = c1.deviceNonce;
        QCOMPARE(first.size(), 32);

        // Spent by a HELLO that went through (first: no list yet, so it may ask again).
        const QString d = newTestDeviceId();
        QCOMPARE(hello(c1, d), QStringLiteral("first"));

        // Asked again with the same nonce: refused, whatever a fresh one the answer brought.
        c1.deviceNonce = first;
        c1.send(Magic::DeviceHello, helloBody(c1, id, d));
        QVERIFY(c1.await(Magic::DeviceHelloResponse, &f));
        QVERIFY(f.status != 0);
        const QString again = f.payload.value("error").toString();
        QVERIFY2(again == QLatin1String("BAD_SIGNATURE") || again == QLatin1String("INVALID_FORMAT"), qPrintable(again));

        // Another connection's nonce names nothing here.
        ProtocolClient c2;
        QVERIFY(login(c2, name, pass, &f));
        c2.collect(300); c2.forget();
        QVERIFY(c2.deviceNonce != first);
        c2.deviceNonce = first;
        const QString other = newTestDeviceId();
        c2.send(Magic::DeviceHello, helloBody(c2, id, other));
        QVERIFY(c2.await(Magic::DeviceHelloResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BAD_SIGNATURE"));
        c2.send(Magic::PrekeyBundleRequest, { {"userId", idA_} });
        QCOMPARE(refusalOf(c2, Magic::PrekeyBundleResponse), QStringLiteral("DEVICE_REQUIRED"));
    }

    // 17d-1 review round 2 (R6): past the budget nothing is spent, and the held nonce comes back.
    void aHelloRefusedByTheLimiterHandsBackTheHeldNonce() {
        REQUIRE_SERVER();

        QString id, name, pass;
        QVERIFY(throwawayDmAccount(QStringLiteral("hellolimit"), &id, &name, &pass));
        ProtocolClient c;
        Frame f;
        QVERIFY(login(c, name, pass, &f));
        c.collect(300); c.forget();

        // Each hello the limiter lets through spends the nonce held and hands out the next, refused or not.
        QByteArray held = c.deviceNonce;
        QCOMPARE(held.size(), 32);
        QByteArray handedBack;
        for (int i = 0; i < 1000 && handedBack.isEmpty(); ++i) {
            c.send(Magic::DeviceHello, { {"deviceId", QStringLiteral("junk")} });
            QVERIFY(c.await(Magic::DeviceHelloResponse, &f));
            QVERIFY(f.status != 0);
            const QByteArray nonce = QByteArray::fromBase64(f.payload.value("deviceNonce").toString().toLatin1());
            QCOMPARE(nonce.size(), 32);
            if (f.payload.value("error").toString() == QLatin1String("RATE_LIMITED")) handedBack = nonce;
            else held = nonce;
        }
        QVERIFY2(!handedBack.isEmpty(), "the limiter never refused a hello");
        QCOMPARE(handedBack, held);
        QVERIFY(f.payload.value("retryAfterSeconds").toInt() > 0);
    }

    void anIdThatIsNotTheHashOfTheKeyIsRefused() {
        REQUIRE_SERVER();

        QString id, name, pass;
        QVERIFY(throwawayDmAccount(QStringLiteral("idhash"), &id, &name, &pass));
        ProtocolClient c;
        Frame f;
        QVERIFY(login(c, name, pass, &f));
        c.collect(300); c.forget();

        // Signed well by one key, naming the id of another.
        const QString named = newTestDeviceId();
        const QString signer = newTestDeviceId();
        QJsonObject body = helloBody(c, id, named, deviceKeys_.value(signer));
        QCOMPARE(body.value("deviceId").toString(), named);
        c.send(Magic::DeviceHello, body);
        QVERIFY(c.await(Magic::DeviceHelloResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // No key at all.
        ProtocolClient c2;
        QVERIFY(login(c2, name, pass, &f));
        c2.collect(300); c2.forget();
        c2.send(Magic::DeviceHello, { {"deviceId", newTestDeviceId()} });
        QVERIFY(c2.await(Magic::DeviceHelloResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
    }

    void aRemovedDeviceCannotNameItselfAsASibling() {
        REQUIRE_SERVER();

        QString id, name, pass;
        QVERIFY(throwawayDmAccount(QStringLiteral("sibling"), &id, &name, &pass));
        ProtocolClient c0, c1;
        QVERIFY(loginDevice(c0, id, 0));
        QVERIFY(loginDevice(c1, id, 1));
        c0.collect(300); c0.forget();
        c1.collect(300); c1.forget();
        DmAccount& acct = dmAccount(id);
        const QString kept = c0.deviceId;
        const QString gone = c1.deviceId;

        QStringList next = acct.listed;
        next.removeAll(gone);
        QCOMPARE(publishList(c0, signedDeviceList(c0, acct, acct.version + 1, next), { gone }), QString());
        acct.version += 1;
        acct.listed = next;
        acct.withSpk.remove(gone);
        QVERIFY(c1.awaitDisconnect());
        c0.collect(500); c0.forget();

        // The removed device knows the password, the identity key and its sibling's id, not its key.
        ProtocolClient back;
        Frame f;
        QVERIFY(login(back, name, pass, &f));
        back.collect(300); back.forget();
        back.send(Magic::DeviceHello, helloBody(back, id, kept, deviceKeys_.value(gone)));
        QVERIFY(back.await(Magic::DeviceHelloResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // Nor with the sibling's public key and its own signature.
        ProtocolClient back2;
        QVERIFY(login(back2, name, pass, &f));
        back2.collect(300); back2.forget();
        QJsonObject posing = helloBody(back2, id, gone);
        posing["deviceId"] = kept;
        posing["devicePub"] = QString::fromLatin1(devicePubOf(deviceKeys_.value(kept)).toBase64());
        back2.send(Magic::DeviceHello, posing);
        QVERIFY(back2.await(Magic::DeviceHelloResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BAD_SIGNATURE"));

        // The sibling keeps its connection, and the unnamed one cannot put itself back.
        for (const Frame& fr : c0.collect(800))
            QVERIFY2(fr.magic != Magic::Error, qPrintable(fr.payload.value("error").toString()));
        back.send(Magic::DeviceListPublish, signedDeviceList(back, acct, acct.version + 1, acct.listed + QStringList{ gone }));
        QVERIFY(back.await(Magic::DeviceListPublishResponse, &f));
        QVERIFY(f.status != 0);
    }

    void aLinkedCallerOffTheStoredListCannotPublish() {
        REQUIRE_SERVER();

        QString id;
        QVERIFY(throwawayDmAccount(QStringLiteral("offlist"), &id));
        ProtocolClient c0, c1;
        QVERIFY(loginDevice(c0, id, 0));
        QVERIFY(loginDevice(c1, id, 1));
        c0.collect(300); c0.forget();
        c1.collect(300); c1.forget();
        DmAccount& acct = dmAccount(id);
        const QString gone = c1.deviceId;
        const quint32 v = acct.version;

        // Removed by its sibling, and at once publishing the list after that with itself back on.
        QStringList without = acct.listed;
        without.removeAll(gone);
        c0.send(Magic::DeviceListPublish, [&] {
            QJsonObject body = signedDeviceList(c0, acct, v + 1, without);
            body["removed"] = QJsonArray{ gone };
            return body;
        }());
        c1.send(Magic::DeviceListPublish, signedDeviceList(c1, acct, v + 2, acct.listed));

        Frame f;
        QVERIFY(c0.await(Magic::DeviceListPublishResponse, &f));
        QCOMPARE(f.status, quint8(0));
        acct.version = v + 1;
        acct.listed = without;
        acct.withSpk.remove(gone);

        // Refused, or never answered before its connection ended: never taken.
        if (c1.await(Magic::DeviceListPublishResponse, &f, 3000)) QVERIFY(f.status != 0);
        c0.send(Magic::DeviceListFetch, { {"userId", id} });
        QVERIFY(c0.await(Magic::DeviceListFetchResponse, &f));
        QCOMPARE(f.payload.value("version").toInteger(), qint64(v + 1));
        QVERIFY(!f.payload.value("devices").toArray().contains(gone));
    }

    void aWaitWhileALinkIsPairedIsBusy() {
        REQUIRE_SERVER();

        QString id, name, pass;
        QVERIFY(throwawayDmAccount(QStringLiteral("busy"), &id, &name, &pass));
        ProtocolClient old;
        QVERIFY(loginDevice(old, id, 0));
        old.collect(300); old.forget();

        ProtocolClient fresh;
        Frame f;
        QVERIFY(login(fresh, name, pass, &f));
        QCOMPARE(hello(fresh, newTestDeviceId()), QStringLiteral("unlinked"));
        fresh.send(Magic::LinkWait, { {"sid", newTestDeviceId()}, {"platform", "linux"} });
        QVERIFY(fresh.await(Magic::LinkWaitResponse, &f));
        QCOMPARE(f.status, quint8(0));
        old.send(Magic::LinkJoin, {});
        QVERIFY(old.await(Magic::LinkPaired, &f));
        QVERIFY(fresh.await(Magic::LinkPaired, &f));

        // A third device asking to wait does not take the link being transferred.
        ProtocolClient third;
        QVERIFY(login(third, name, pass, &f));
        QCOMPARE(hello(third, newTestDeviceId()), QStringLiteral("unlinked"));
        third.send(Magic::LinkWait, { {"sid", newTestDeviceId()}, {"platform", "other"} });
        QVERIFY(third.await(Magic::LinkWaitResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("LINK_BUSY"));
        QVERIFY(!fresh.sawAny(Magic::LinkEnd));

        // The paired two still talk.
        const QString payload = QString::fromLatin1(randomBlob(200).toBase64());
        fresh.send(Magic::LinkMsg, { {"payload", payload} });
        QVERIFY(old.await(Magic::LinkMsg, &f));
        QCOMPARE(f.payload.value("payload").toString(), payload);
        fresh.send(Magic::LinkEnd, { {"reason", "CANCELLED"} });
    }

    void keysWithoutResetOnAnAccountThatHasKeysAreRefused() {
        REQUIRE_SERVER();

        QString id, name, pass;
        QVERIFY(throwawayDmAccount(QStringLiteral("keys"), &id, &name, &pass));
        DmAccount& acct = dmAccount(id);

        // The first device uploads its keys and has not published a list yet.
        ProtocolClient c1;
        Frame f;
        QVERIFY(login(c1, name, pass, &f));
        c1.collect(300); c1.forget();
        const QString d1 = newTestDeviceId();
        QCOMPARE(hello(c1, d1), QStringLiteral("first"));
        c1.send(Magic::DmKeyUpload, { {"publicKey", acct.dhHex}, {"signPublicKey", QString::fromLatin1(acct.signPub.toBase64())} });
        QVERIFY(refusalOf(c1, Magic::None, 800).isEmpty());

        // Another device, also first (still no list), with keys of its own and no reset.
        ProtocolClient c2;
        QVERIFY(login(c2, name, pass, &f));
        c2.collect(300); c2.forget();
        QCOMPARE(hello(c2, newTestDeviceId()), QStringLiteral("first"));
        QByteArray pub(crypto_sign_PUBLICKEYBYTES, 0), priv(crypto_sign_SECRETKEYBYTES, 0);
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(priv.data()));
        c2.send(Magic::DmKeyUpload, { {"publicKey", randomHexKey()}, {"signPublicKey", QString::fromLatin1(pub.toBase64())} });
        QCOMPARE(refusalOf(c2, Magic::None), QStringLiteral("KEYS_EXIST"));

        // The first keys still stand: a list they sign is taken.
        QCOMPARE(publishList(c1, signedDeviceList(c1, acct, 1, { d1 })), QString());
        acct.version = 1;
        acct.listed = { d1 };
        acct.devices = { d1 };
        acct.withSpk.clear();
    }

    void startingOverLeavesTheCallerTheOnlyDevice() {
        REQUIRE_SERVER();

        QString id, name, pass;
        QVERIFY(throwawayDmAccount(QStringLiteral("over"), &id, &name, &pass));
        ProtocolClient c0;
        QVERIFY(loginDevice(c0, id, 0));
        c0.collect(300); c0.forget();

        // A device not on the list starts over, with new keys.
        ProtocolClient fresh;
        Frame f;
        QVERIFY(login(fresh, name, pass, &f));
        const QString freshId = newTestDeviceId();
        QCOMPARE(hello(fresh, freshId), QStringLiteral("unlinked"));

        DmAccount& acct = dmAccount(id);
        QByteArray pub(crypto_sign_PUBLICKEYBYTES, 0), priv(crypto_sign_SECRETKEYBYTES, 0);
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(priv.data()));

        // Without reset, other keys are refused.
        fresh.send(Magic::DmKeyUpload, { {"publicKey", randomHexKey()}, {"signPublicKey", QString::fromLatin1(pub.toBase64())} });
        QCOMPARE(refusalOf(fresh, Magic::None), QStringLiteral("KEYS_EXIST"));

        const QString dh = randomHexKey();
        fresh.send(Magic::DmKeyUpload, { {"publicKey", dh}, {"signPublicKey", QString::fromLatin1(pub.toBase64())}, {"reset", true} });
        QVERIFY(fresh.await(Magic::DeviceHelloResponse, &f));
        QCOMPARE(f.payload.value("state").toString(), QStringLiteral("first"));

        // Every other connection of the account ends.
        QVERIFY2(c0.await(Magic::Error, &f), "the old device's connection was not ended");
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DEVICE_REMOVED"));

        // The new keys are the account's now, and the caller publishes the first list.
        acct.signPub = pub;
        acct.signPriv = priv;
        acct.dhHex = dh;
        acct.devices = { freshId };
        acct.withSpk.clear();
        QCOMPARE(publishList(fresh, signedDeviceList(fresh, acct, 1, { freshId })), QString());
        acct.version = 1;
        acct.listed = { freshId };

        ProtocolClient other;
        QVERIFY(login(other, name, pass, &f));
        QCOMPARE(hello(other, acct.keeper), QStringLiteral("unlinked"));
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
            c.send(Magic::ChatSend, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString()))}, {"channelId", room} });
            Frame sent;
            return c.await(Magic::ChatMessage, &sent);
        };

        // Forty in a row, well past the thirty a minute that pause a reflex: one member's own excess is dropped,
        // a few answered, and nothing is paused.
        for (int i = 0; i < 40; ++i) QVERIFY(say(a, QStringLiteral("pingpong %1").arg(i)));

        int answered = 0;
        for (const Frame& fr : owner.collect(4000)) {
            if (fr.magic != Magic::ChatMessage) continue;
            const QJsonObject msg = fr.payload.value("message").toObject();
            if (msg.value("channelId").toString() == room && msg.contains("reflex")) ++answered;
        }
        QVERIFY2(answered > 0, "the reflex never answered the flooder");
        QVERIFY2(answered < 30, qPrintable(QStringLiteral("a member got %1 answers in a minute").arg(answered)));
        owner.forget();

        const QJsonObject listed = reflexIn(reflexAsk(owner, Magic::ReflexList, Magic::ReflexListResponse, {}).value("reflexes").toArray(), id);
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
        const QJsonObject saved = reflexAsk(owner, Magic::ReflexSave, Magic::ReflexSaveResponse,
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
        owner.send(Magic::Login, { {"username", QStringLiteral("admin")}, {"password", credential} });
        Frame login;
        QVERIFY(owner.await(Magic::LoginResponse, &login));
        QCOMPARE(login.status, quint8(0));
        const QString ownerId = login.payload.value("user").toObject().value("userId").toVariant().toString();
        const QString chosen = sha256Hex("reflex-owner");
        owner.send(Magic::Update, { {"current", credential}, {"new", chosen} });
        Frame f;
        QVERIFY(owner.await(Magic::UpdateResponse, &f));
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
        QVERIFY(!reflexAsk(owner, Magic::ReflexEnable, Magic::ReflexEnableResponse, { {"id", later}, {"enabled", true} }).contains("error"));

        // Someone with the database and no key: the switched-off one switched on, the other one handed to
        // another account.
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "d.reflexes.updateOne({_id: NumberLong('%1')}, {$set: {enabled: true}});"
            "d.reflexes.updateOne({_id: NumberLong('%2')}, {$set: {saver: NumberLong('1')}}); print('ok')").arg(off, on)),
            QStringLiteral("ok"));

        QVERIFY2(fx.restart(&why), qPrintable(why));
        ProtocolClient again;
        QVERIFY2(again.open(fx.port(), &why), qPrintable(why));
        again.send(Magic::Login, { {"username", QStringLiteral("admin")}, {"password", chosen} });
        QVERIFY(again.await(Magic::LoginResponse, &f));
        QCOMPARE(f.status, quint8(0));
        again.collect(400); again.forget();

        const QJsonArray listed = reflexAsk(again, Magic::ReflexList, Magic::ReflexListResponse, {}).value("reflexes").toArray();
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
        m.send(Magic::ThreadCreate, { {"channelId", room}, {"name", "side talk"} });
        Frame made;
        QVERIFY(m.await(Magic::ThreadCreateResponse, &made));
        const QString thread = made.payload.value("thread").toObject().value("id").toString();
        QVERIFY2(!thread.isEmpty(), qPrintable(made.payload.value("error").toString()));
        m.collect(300); m.forget();

        m.send(Magic::ChatSend, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(
                                       QStringLiteral("<@1> <@2> <@3> <@%1> look").arg(mId).toStdString()))},
                                  {"channelId", thread} });
        Frame sent;
        QVERIFY(m.await(Magic::ChatMessage, &sent));
        const QString pinged = sent.payload.value("message").toObject().value("id").toString();
        QVERIFY(!pinged.isEmpty());
        Frame gone1;
        QVERIFY2(m.await(Magic::MsgDeleteBroadcast, &gone1), "four mentions in a thread stayed");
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
            m.send(Magic::ChatSend, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString()))}, {"channelId", room} });
            Frame sent;
            return m.await(Magic::ChatMessage, &sent) ? sent.payload.value("message").toObject().value("id").toString() : QString();
        };

        const QString pinged = say(QStringLiteral("<@1> <@2> <@3> <@%1> look").arg(mId));
        QVERIFY(!pinged.isEmpty());
        Frame gone1;
        QVERIFY2(m.await(Magic::MsgDeleteBroadcast, &gone1), "four mentions stayed");
        QCOMPARE(gone1.payload.value("messageId").toString(), pinged);

        owner.forget();
        QVERIFY(!say(QStringLiteral("one")).isEmpty());
        QVERIFY(!say(QStringLiteral("two")).isEmpty());
        m.send(Magic::ChatSend, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt("three"))}, {"channelId", room} });
        int deleted = 0;
        bool slowed = false;
        QString told;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 6000 && (told.isEmpty() || !slowed || deleted < 3)) {
            for (const Frame& fr : owner.collect(200)) {
                deleted += fr.magic == Magic::MsgDeleteBroadcast ? 1 : 0;
                if (fr.magic == Magic::ChannelStructure) slowed |= channelIn(fr, room).value("slowSeconds").toInt() == 5;
                const QJsonObject msg = fr.payload.value("message").toObject();
                if (fr.magic == Magic::ChatMessage && msg.contains("reflex"))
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
            owner.send(Magic::ChatSend, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(words))}, {"channelId", room} });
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
                if (fr.magic == Magic::ChannelStructure) locked |= channelIn(fr, room).contains("lock");
                const QJsonObject msg = fr.payload.value("message").toObject();
                if (fr.magic == Magic::ChatMessage && msg.contains("reflex") && msg.value("channelId").toString() == room) {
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
        reflexAsk(owner, Magic::ReflexButton, Magic::ReflexButtonResponse, { {"messageId", postId}, {"button", 0} }, &status);
        QCOMPARE(status, quint8(0));
        bool unlocked = false;
        clock.restart();
        while (clock.elapsed() < 5000 && !unlocked)
            for (const Frame& fr : owner.collect(200))
                if (fr.magic == Magic::ChannelStructure && !channelIn(fr, room).isEmpty()) unlocked = !channelIn(fr, room).contains("lock");
        QVERIFY(unlocked);

        // A new account's link.
        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("linker"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();
        m.send(Magic::ChatSend, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt("see https://example.org/free"))}, {"channelId", room} });
        Frame answer;
        QVERIFY2(m.await(Magic::ReflexEphemeral, &answer), "a new account's link went unanswered");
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
                if (fr.magic == Magic::ChatMessage && msg.value("kind").toString() == QLatin1String("poll")) {
                    const QJsonObject words = QJsonDocument::fromJson(QByteArray::fromStdString(
                        NCCrypt(key).msgDecrypt(msg.value("content").toString().toStdString()))).object();
                    poll = words.value("question").toString() == QLatin1String("Coming to Movie night?") && msg.contains("reflex");
                }
                if (fr.magic == Magic::ChatMessage && msg.value("channelId").toString() == room && msg.contains("reflex")
                    && msg.value("kind").toString().isEmpty())
                    countdown = QString::fromStdString(NCCrypt(key).msgDecrypt(msg.value("content").toString().toStdString()));
                if (fr.magic == Magic::ThreadUpdate && fr.payload.value("op").toString() == QLatin1String("created")) thread = true;
                if (fr.magic == Magic::EventUpdate && fr.payload.value("change").toString() == QLatin1String("event")) event = true;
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
            owner.send(Magic::EventCreate, QJsonObject{ {"channelId", calendar}, {"title", "sealed-title"}, {"content", "sealed-words"},
                                                        {"start", start}, {"end", start + 3600 * 1000}, {"allDay", false},
                                                        {"repeat", repeat}, {"zone", "Europe/Berlin"}, {"colour", 1} });
            QVERIFY(owner.await(Magic::EventCreateResponse, &f));
            QCOMPARE(f.status, quint8(0));
            eventIds << f.payload.value("eventId").toString();
        }
        owner.collect(300); owner.forget();

        // Listed: both, nothing else, no more to come.
        quint8 status = 1;
        QJsonObject answer = reflexAsk(owner, Magic::ReflexEvents, Magic::ReflexEventsResponse, { {"channelId", calendar} }, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(answer.value("events").toArray().size(), 2);
        QVERIFY(!answer.value("more").toBool());
        QVERIFY(!answer.value("events").toArray().at(0).toObject().contains("spec"));

        // By id: the one asked after, and the ones that are not here as missing.
        answer = reflexAsk(owner, Magic::ReflexEvents, Magic::ReflexEventsResponse,
                           { {"channelId", calendar}, {"ids", QJsonArray{ eventIds.at(1), "4242424242" }} }, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(answer.value("events").toArray().size(), 1);
        QCOMPARE(answer.value("events").toArray().at(0).toObject().value("id").toString(), eventIds.at(1));
        QCOMPARE(answer.value("missing").toArray().size(), 1);

        // Refused: a channel that is no calendar, ids that are not ids, too many of them.
        answer = reflexAsk(owner, Magic::ReflexEvents, Magic::ReflexEventsResponse, { {"channelId", room} }, &status);
        QCOMPARE(status, quint8(1));
        QCOMPARE(answer.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        answer = reflexAsk(owner, Magic::ReflexEvents, Magic::ReflexEventsResponse,
                           { {"channelId", calendar}, {"ids", QJsonArray{ "abc" }} }, &status);
        QCOMPARE(answer.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QJsonArray many;
        for (int i = 1; i <= 26; ++i) many.append(QString::number(i));
        answer = reflexAsk(owner, Magic::ReflexEvents, Magic::ReflexEventsResponse, { {"channelId", calendar}, {"ids", many} }, &status);
        QCOMPARE(answer.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        answer = reflexAsk(owner, Magic::ReflexEvents, Magic::ReflexEventsResponse, { {"channelId", calendar}, {"ids", "7"} }, &status);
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
        answer = reflexAsk(owner, Magic::ReflexGet, Magic::ReflexGetResponse, { {"id", saved.value("id").toString()} });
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
        answer = reflexAsk(plain, Magic::ReflexEvents, Magic::ReflexEventsResponse, { {"channelId", calendar} }, &status);
        QCOMPARE(status, quint8(1));
        QCOMPARE(answer.value("error").toString(), QStringLiteral("FORBIDDEN"));
    }

    // Protocol 62 (17g-3b): a request canceled by its sender is gone; an accept that finds it gone is told NO_REQUEST, and
    // a second device of the same person accepting a pair accepted already still hears nothing. Last of the cases: its
    // devices are known by then, so its logins spend nothing of the address's password-check budget later cases need.
    void anAcceptAfterACancelIsToldNoRequest() {
        REQUIRE_SERVER();

        ProtocolClient a, b, b1;
        QVERIFY(loginDevice(a, idA_, 0));
        QVERIFY(loginDevice(b, idB_, 0));
        QVERIFY(loginDevice(b1, idB_, 1));
        a.send(Magic::DmSessionEnd, { {"toUserId", idB_} });   // whatever an earlier case left between them
        a.collect(400); a.forget();
        b.collect(400); b.forget();
        b1.collect(400); b1.forget();

        // Asked, then canceled: the person's devices hear the END; the accept that follows is told NO_REQUEST.
        a.send(Magic::DmRequest, dmRequest(idB_, b.deviceId, false));
        QVERIFY(b.await(Magic::DmRequest, nullptr));
        a.send(Magic::DmSessionEnd, { {"toUserId", idB_} });
        Frame end;
        QVERIFY2(b.await(Magic::DmSessionEnd, &end), "the cancel never reached the person asked");
        QCOMPARE(end.payload.value("fromUserId").toString(), idA_);
        b.send(Magic::DmRequestAccept, { {"toUserId", idA_}, {"toDeviceId", a.deviceId} });
        Frame refused;
        QVERIFY2(b.await(Magic::Error, &refused), "an accept with no request left was not answered");
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("NO_REQUEST"));
        QCOMPARE(refused.payload.value("toUserId").toString(), idA_);
        a.collect(500);
        QVERIFY(!a.sawAny(Magic::DmRequestAccept));

        // Asked again and accepted on one device: the other device's accept for the same pair gets no answer.
        a.forget();
        b.forget();
        b1.forget();
        a.send(Magic::DmRequest, dmRequest(idB_, b.deviceId, false));
        QVERIFY(b.await(Magic::DmRequest, nullptr));
        b.send(Magic::DmRequestAccept, { {"toUserId", idA_}, {"toDeviceId", a.deviceId} });
        QVERIFY(a.await(Magic::DmRequestAccept, nullptr));
        b1.forget();
        b1.send(Magic::DmRequestAccept, { {"toUserId", idA_}, {"toDeviceId", a.deviceId} });
        b1.collect(900);
        QVERIFY2(!b1.sawAny(Magic::Error), "a second accept of an accepted pair was answered");
        a.send(Magic::DmSessionEnd, { {"toUserId", idB_} });
        a.collect(300);
    }

};

QTEST_MAIN(TestProtocolDms)
#include "tst_protocol_dms.moc"
