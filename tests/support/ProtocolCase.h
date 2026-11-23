/**
 * @file ProtocolCase.h
 * @brief What every tst_protocol_* part shares: the server, the two accounts, the helpers.
 *
 * Each part is its own executable with its own server and databases, so ctest
 * runs them side by side. A part starts from a fresh server and, before its
 * first case, makes what its cases take for granted: the two accounts, the
 * owner's password, the first channel, the first message. It makes them with
 * the cases that test them, so each is exactly what the accounts part checks.
 *
 * Within a part, cases run in declaration order and share that server.
 * Everything skips rather than fails when there is no server binary or no
 * database it may create. See ServerFixture.
 */

#pragma once

#include <QRandomGenerator>
#include <climits>
#include <QtTest>
#include "src/model/Docs.h"
#include "src/model/Events.h"
#include "src/model/Forward.h"
#include "src/model/Lists.h"
#include "src/model/Media.h"
#include "src/model/Scheduling.h"
#include "src/model/Template.h"
#include "src/content/TemplateImport.h"
#include <functional>
#include <QBuffer>
#include <QRegularExpression>

#include <limits>

#include "src/crypto/FileCrypto.h"
#include "src/shared/NCCrypt.h"
#include "src/model/Thread.h"
#include "src/model/Card.h"
#include "src/model/SearchText.h"
#include "src/model/Expressions.h"
#include "support/ProtocolClient.h"
#include "support/ServerFixture.h"
#include "support/FakeKlipy.h"
#include "support/FakeLiveKit.h"

#include "src/shared/SecureProtocol.h"
#include "src/model/Role.h"
#include "src/model/User.h"
#include "src/crypto/DmRatchet.h"

#include <sodium.h>

#include <QCryptographicHash>

#include "src/shared/LoginCredential.h"

using synapsys::test::ProtocolClient;
using synapsys::test::ServerFixture;
using synapsys::test::FakeKlipy;
using synapsys::test::FakeLiveKit;
using Frame = ProtocolClient::Frame;

namespace {
    inline QString sha256Hex(const QString& text) {
        return QString::fromLatin1(
            QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex());
    }

    /** @brief 64 random hex characters: all a credential or a verifier is to the server. */
    inline QString randomHex64() {
        QByteArray k(32, 0);
        randombytes_buf(k.data(), k.size());
        return QString::fromLatin1(k.toHex());
    }

    /**
     * @brief The verifiers of a set of backup codes, as a client sends them.
     *
     * The server keeps a hash of each and never derives one, so random ones
     * do: what is tested is what it does with them.
     */
    inline QJsonArray verifierSet(QStringList* out = nullptr) {
        QJsonArray set;
        for (int i = 0; i < synapsys::auth::kBackupCodeCount; ++i) {
            const QString v = randomHex64();
            set.append(v);
            if (out) *out << v;
        }
        return set;
    }

    /**
     * @brief A registration as a client sends it: with the login salt it
     *        chose and the verifiers of the backup codes it made.
     */
    inline QJsonObject registration(const QString& name, const QString& credential, const QString& invite,
                             QStringList* verifiers = nullptr, QString* salt = nullptr) {
        const QString loginSalt = synapsys::auth::newLoginSalt();
        if (salt) *salt = loginSalt;
        return QJsonObject{
            {"username", name}, {"password", credential}, {"inviteCode", invite},
            {"salt", loginSalt}, {"verifiers", verifierSet(verifiers)},
        };
    }

    /** @brief A hex X25519 public key, for the DM key upload cases. */
    inline QString randomHexKey() {
        QByteArray k(crypto_scalarmult_BYTES, 0);
        randombytes_buf(k.data(), k.size());
        return QString::fromLatin1(k.toHex());
    }

    inline QString randomB64Key(int bytes) {
        QByteArray k(bytes, 0);
        randombytes_buf(k.data(), k.size());
        return QString::fromLatin1(k.toBase64());
    }
}

/**
 * @class ProtocolCase
 * @brief The fixture and helpers of the protocol parts, and the setup they share.
 */
class ProtocolCase : public QObject {
    Q_OBJECT

public:
    /** @brief What a part makes before its first case: each step needs the ones before it. */
    enum class Setup {
        None,       ///< Nothing: the part tests the steps themselves.
        Accounts,   ///< The two accounts.
        Owner,      ///< And the owner's password.
        Channel,    ///< And the first channel.
        Message,    ///< And the first message in it.
    };

    explicit ProtocolCase(Setup setup) : setup_(setup) {}

protected:
    Setup setup_;

    /** @brief Settings of this part's server on top of the shared ones, set in a part's constructor. */
    QHash<QString, QString> envOverrides_;

    FakeKlipy klipy_;       ///< Before the server, which is pointed at it.
    FakeLiveKit liveKit_;   ///< Likewise.
    ServerFixture server_;
    bool usable_ = false;
    QString skipReason_;

    // Two accounts, shared by every case that needs a peer.
    QString userA_, passA_, accountA_, idA_;
    QString userB_, passB_, accountB_, idB_;

    QString channelId_;     ///< A channel created by the channel case.
    QString messageId_;     ///< A message sent by the chat case.

    QString ownerPass_;     ///< The owner's password once the bootstrap case chose one.
    QString saltA_;         ///< The login salt the first account registered with.
    QStringList verifiersA_; ///< The verifiers of the first account's backup codes.
    QString ownerId_;       ///< The owner's user id, from its first login.

    /**
     * @brief Skips or fails the current case when there is no usable server.
     *
     * A macro rather than a function on purpose: QSKIP returns from whatever
     * function it is written in, so inside a helper it would skip the helper
     * and let the case run on against a server that is not there.
     */
#define REQUIRE_SERVER()                                                            \
    do {                                                                            \
        if (!usable_) QSKIP(qPrintable(skipReason_));                               \
        if (!server_.serverStillRunning())                                          \
            QFAIL(qPrintable(QStringLiteral("server died:\n%1").arg(server_.serverOutput()))); \
    } while (false)

    /** @brief Opens a connection and logs in as one of the two accounts. */
    bool login(ProtocolClient& client, const QString& user, const QString& pass, Frame* out) {
        QString error;
        if (!client.open(server_.port(), &error)) {
            qWarning() << "handshake failed:" << error;
            return false;
        }

        client.send(MAGIC_LOGIN, { {"username", user}, {"password", pass} });
        Frame answer;
        const bool answered = client.await(MAGIC_LOGIN_RESPONSE, &answer);

        // Logins crowded (a part that turns proof of work on): the salt, which
        // asks for one, and the same login again with it, as a client does.
        if (answered && answer.payload.value("error").toString() == QLatin1String("POW_REQUIRED")) {
            client.send(MAGIC_LOGIN_SALT, { {"username", user} });
            Frame salt;
            if (!client.await(MAGIC_LOGIN_SALT_RESPONSE, &salt)) return false;
            const QJsonObject pow = salt.payload.value("pow").toObject();
            const QByteArray nonce = synapsys::auth::solvePow(
                QByteArray::fromBase64(pow.value("challenge").toString().toLatin1()), pow.value("bits").toInt());
            client.send(MAGIC_LOGIN, { {"username", user}, {"password", pass}, {"pow", QString::fromLatin1(nonce.toBase64())} });
            if (!client.await(MAGIC_LOGIN_RESPONSE, &answer)) return false;
        }
        if (out) *out = answer;
        return answered;
    }

    /**
     * @brief Asks for the salt a login by @p name is derived with.
     * @param client An open connection.
     * @return The salt, or an empty string if there was no answer.
     */
    static QString loginSaltOf(ProtocolClient& client, const QString& name) {
        client.send(MAGIC_LOGIN_SALT, { {"username", name} });
        Frame f;
        if (!client.await(MAGIC_LOGIN_SALT_RESPONSE, &f) || f.status != 0) return {};
        return f.payload.value("salt").toString();
    }

    /** @brief Logs in as the bootstrapped owner, once the bootstrap case chose its password. */
    bool loginOwner(ProtocolClient& client, Frame* out) {
        if (ownerPass_.isEmpty()) return false;
        return login(client, QStringLiteral("admin"), ownerPass_, out);
    }

    /** @brief The id of a role by name, from a login response or a role list. */
    static QString roleIdNamed(const QJsonObject& payload, const QString& name) {
        for (const QJsonValue& v : payload.value("roles").toArray())
            if (v.toObject().value("name").toString() == name) return v.toObject().value("id").toString();
        return QString();
    }

    /**
     * @brief Gives or takes a role as the owner, over the protocol.
     *
     * The server keeps roles in memory, so the only way to grant one the
     * server will honour is the way a client does it.
     */
    bool changeRole(const QString& userId, const QString& roleName, bool add, QString* why = nullptr) {
        ProtocolClient owner;
        Frame login;
        if (!loginOwner(owner, &login) || login.status != 0) {
            if (why) *why = QStringLiteral("owner login failed");
            return false;
        }

        const QString roleId = roleIdNamed(login.payload, roleName);
        if (roleId.isEmpty()) {
            if (why) *why = QStringLiteral("no role named ") + roleName;
            return false;
        }

        owner.collect(300); owner.forget();
        owner.send(MAGIC_USER_MGMT_ACTION, { {"action", add ? QStringLiteral("add_role") : QStringLiteral("remove_role")},
                                              {"userId", userId}, {"roleId", roleId} });

        Frame f;
        if (!owner.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f)) {
            if (why) *why = QStringLiteral("no answer");
            return false;
        }
        if (f.status != 0) {
            if (why) *why = f.payload.value("error").toString();
            return false;
        }

        return true;
    }

    // --- Linked devices (protocol 54) -------------------------------------------------

    /** @brief What these tests hold of an account's DM identity and devices. */
    struct DmAccount {
        QString userId, user, pass;
        QByteArray signPub, signPriv;  ///< The identity's Ed25519 pair, as a client keeps it.
        QString dhHex;                 ///< The identity's X25519 public key, hex.
        QString keeper;                ///< A listed device no test connection names: it publishes the changes.
        QStringList devices;           ///< The device ids handed out to the tests, by number.
        QStringList listed;            ///< The list on the server, as last seen.
        quint32 version = 0;           ///< Its version.
        QSet<QString> withSpk;         ///< The devices that uploaded a signed prekey.
    };

    /** @brief Every account a case named a device of, by user id. */
    QHash<QString, DmAccount> dmAccounts_;

    /** @brief The secret key of every device id handed out, as each device keeps its own (protocol 55). */
    QHash<QString, QByteArray> deviceKeys_;

    /** @brief The id a device key names: BLAKE2b-128 over "SynapSYS/dm/device-id/v1" and the key, hex. */
    static QString deviceIdOf(const QByteArray& devicePub) {
        const QByteArray input = QByteArrayLiteral("SynapSYS/dm/device-id/v1") + devicePub;
        QByteArray out(16, 0);
        crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), static_cast<size_t>(out.size()),
                           reinterpret_cast<const unsigned char*>(input.constData()),
                           static_cast<unsigned long long>(input.size()), nullptr, 0);
        return QString::fromLatin1(out.toHex());
    }

    /** @brief The public half of a device's secret key. */
    static QByteArray devicePubOf(const QByteArray& deviceSecret) {
        QByteArray pub(crypto_sign_PUBLICKEYBYTES, 0);
        crypto_sign_ed25519_sk_to_pk(reinterpret_cast<unsigned char*>(pub.data()),
                                     reinterpret_cast<const unsigned char*>(deviceSecret.constData()));
        return pub;
    }

    /** @brief A fresh device: a key pair of its own, and the id it names (32 lower-case hex digits). */
    QString newTestDeviceId() {
        QByteArray pub(crypto_sign_PUBLICKEYBYTES, 0), secret(crypto_sign_SECRETKEYBYTES, 0);
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(secret.data()));
        const QString id = deviceIdOf(pub);
        deviceKeys_.insert(id, secret);
        return id;
    }

    /**
     * @brief A DEVICE_HELLO body for @p deviceId, signed as the app signs it.
     * @param c The connection: its server key and its current nonce.
     * @param userId The account, decimal.
     * @param deviceId The device; its own key signs, unless @p signer is given.
     * @param signer Another secret key to sign with (a device posing as another), or empty.
     */
    QJsonObject helloBody(const ProtocolClient& c, const QString& userId, const QString& deviceId,
                          const QByteArray& signer = {}) const {
        const QByteArray secret = signer.isEmpty() ? deviceKeys_.value(deviceId) : signer;
        if (secret.size() != crypto_sign_SECRETKEYBYTES) return { {"deviceId", deviceId} };

        const QByteArray sig = signWith(secret, synapsys::network::deviceHelloMessage(
            c.serverIdentityKey(), userId.toLatin1(), deviceId.toLatin1(), c.deviceNonce));
        return { {"deviceId", deviceId}, {"devicePub", QString::fromLatin1(devicePubOf(secret).toBase64())},
                 {"signature", QString::fromLatin1(sig.toBase64())} };
    }

    /** @brief Makes the test's account record known, for an account the fixture does not name (a throwaway). */
    void rememberDmAccount(const QString& userId, const QString& user, const QString& pass) {
        DmAccount& a = dmAccounts_[userId];
        a.userId = userId;
        a.user = user;
        a.pass = pass;
    }

    /** @brief The account's record, with an identity and a keeper made the first time. */
    DmAccount& dmAccount(const QString& userId) {
        DmAccount& a = dmAccounts_[userId];
        a.userId = userId;
        if (a.user.isEmpty() && userId == idA_) { a.user = userA_; a.pass = passA_; }
        if (a.user.isEmpty() && userId == idB_) { a.user = userB_; a.pass = passB_; }
        if (a.signPriv.isEmpty()) {
            a.signPub.resize(crypto_sign_PUBLICKEYBYTES);
            a.signPriv.resize(crypto_sign_SECRETKEYBYTES);
            crypto_sign_keypair(reinterpret_cast<unsigned char*>(a.signPub.data()),
                                reinterpret_cast<unsigned char*>(a.signPriv.data()));
            a.dhHex = randomHexKey();
            a.keeper = newTestDeviceId();
        }
        return a;
    }

    /** @brief An Ed25519 signature by @p priv over @p message. */
    static QByteArray signWith(const QByteArray& priv, const QByteArray& message) {
        QByteArray sig(crypto_sign_BYTES, 0);
        crypto_sign_detached(reinterpret_cast<unsigned char*>(sig.data()), nullptr,
                             reinterpret_cast<const unsigned char*>(message.constData()), message.size(),
                             reinterpret_cast<const unsigned char*>(priv.constData()));
        return sig;
    }

    /** @brief A device list as a client publishes it, signed by the account's identity key. */
    QJsonObject signedDeviceList(const ProtocolClient& on, const DmAccount& a, quint32 version, QStringList ids) {
        ids.sort();
        QList<QByteArray> raw;
        for (const QString& id : ids) raw << id.toLatin1();
        const QByteArray sig = signWith(a.signPriv, synapsys::network::deviceListMessage(on.serverIdentityKey(), a.userId.toUtf8(),
                                                                                         version, raw));
        return { {"version", static_cast<qint64>(version)}, {"devices", QJsonArray::fromStringList(ids)},
                 {"signature", QString::fromLatin1(sig.toBase64())} };
    }

    /** @brief A signed prekey for @p deviceId, signed as a client signs it (v2: server, account, device). */
    QJsonObject signedPrekeyFor(const ProtocolClient& on, const DmAccount& a, const QString& deviceId, qint64 keyId) {
        const QByteArray pub = QByteArray::fromBase64(randomB64Key(crypto_scalarmult_BYTES).toLatin1());
        const QByteArray sig = signWith(a.signPriv, synapsys::network::signedPrekeyMessage(
            on.serverIdentityKey(), a.userId.toUtf8(), deviceId.toLatin1(), keyId, pub));
        return { {"keyId", QString::number(keyId)}, {"publicKey", QString::fromLatin1(pub.toBase64())},
                 {"signature", QString::fromLatin1(sig.toBase64())},
                 {"createdAtMs", QString::number(QDateTime::currentMSecsSinceEpoch())} };
    }

    /** @brief Notes what a HELLO answer or a list fetch says of the account's list. */
    static void noteList(DmAccount& a, const QJsonObject& payload, const char* versionKey) {
        if (!payload.contains(versionKey)) return;
        a.version = static_cast<quint32>(payload.value(versionKey).toInteger());
        a.listed.clear();
        for (const QJsonValue& v : payload.value("devices").toArray()) a.listed << v.toString();
    }

    /**
     * @brief Sends DEVICE_HELLO and waits for the answer.
     * @return The state ("linked", "first", "unlinked"), or the error, or empty without an answer.
     */
    QString hello(ProtocolClient& c, const QString& deviceId, Frame* out = nullptr) {
        // Signed for the account the connection logged in to, as the app signs it.
        return helloAs(c, c.loggedInUserId, deviceId, out);
    }

    /** @brief hello() signed for an account named outright (a test signing for the wrong one). */
    QString helloAs(ProtocolClient& c, const QString& userId, const QString& deviceId, Frame* out = nullptr) {
        c.send(MAGIC_DEVICE_HELLO, helloBody(c, userId, deviceId));
        c.deviceNonce.clear();
        Frame f;
        if (!c.await(MAGIC_DEVICE_HELLO_RESPONSE, &f)) return {};
        if (out) *out = f;
        return f.status == 0 ? f.payload.value("state").toString() : f.payload.value("error").toString();
    }

    /** @brief Publishes a list from @p c and waits; empty on success, the error otherwise. */
    QString publishList(ProtocolClient& c, const QJsonObject& list, const QStringList& removed = {}) {
        QJsonObject body = list;
        if (!removed.isEmpty()) body["removed"] = QJsonArray::fromStringList(removed);
        for (int attempt = 0; attempt < 20; ++attempt) {
            c.send(MAGIC_DEVICE_LIST_PUBLISH, body);
            Frame f;
            if (!c.await(MAGIC_DEVICE_LIST_PUBLISH_RESPONSE, &f)) return QStringLiteral("NO_ANSWER");
            if (f.status == 0) return {};
            const QString error = f.payload.value("error").toString();
            if (error != QLatin1String("RATE_LIMITED")) return error;
            QTest::qWait(600);
        }
        return QStringLiteral("RATE_LIMITED");
    }

    /**
     * @brief Makes sure @p deviceId is on the account's list, publishing from its keeper device.
     *
     * The keeper is made the account's first device when it has no list,
     * and starts over (new list, the account's own keys) when the server no
     * longer lists it: whatever a case did before, the next one finds the
     * account usable.
     */
    bool ensureListed(DmAccount& a, const QString& deviceId, QString* why = nullptr) {
        const auto failed = [&](const QString& reason) {
            if (why) *why = reason;
            return false;
        };

        ProtocolClient h;
        Frame f;
        if (!login(h, a.user, a.pass, &f)) return failed(QStringLiteral("keeper login"));
        h.setMailboxAcks(false);

        QString state = hello(h, a.keeper, &f);
        if (state == QLatin1String("unlinked")) {
            h.send(MAGIC_DM_KEY_UPLOAD, { {"publicKey", a.dhHex}, {"signPublicKey", QString::fromLatin1(a.signPub.toBase64())},
                                          {"reset", true} });
            if (!h.await(MAGIC_DEVICE_HELLO_RESPONSE, &f)) return failed(QStringLiteral("start over unanswered"));
            state = f.payload.value("state").toString();
            a.withSpk.clear();
        }
        if (state == QLatin1String("first")) {
            h.send(MAGIC_DM_KEY_UPLOAD, { {"publicKey", a.dhHex}, {"signPublicKey", QString::fromLatin1(a.signPub.toBase64())} });
            const QString error = publishList(h, signedDeviceList(h, a, 1, { a.keeper }));
            if (!error.isEmpty()) return failed(QStringLiteral("first list: ") + error);
            a.version = 1;
            a.listed = { a.keeper };
            a.withSpk.clear();
        } else if (state == QLatin1String("linked")) {
            noteList(a, f.payload, "listVersion");
        } else {
            return failed(QStringLiteral("keeper hello: ") + state);
        }

        if (!a.listed.contains(deviceId)) {
            QStringList next = a.listed;
            next << deviceId;
            const QString error = publishList(h, signedDeviceList(h, a, a.version + 1, next));
            if (!error.isEmpty()) return failed(QStringLiteral("list +1: ") + error);
            a.version += 1;
            next.sort();
            a.listed = next;
        }
        h.close();
        return true;
    }

    /**
     * @brief Names device number @p k of the account on @p c, listed and with a signed prekey on file.
     *
     * Two connections of one account at once need two numbers: the server
     * keeps one connection per device.
     */
    bool bindDevice(ProtocolClient& c, const QString& userId, int k, QString* why = nullptr) {
        DmAccount& a = dmAccount(userId);
        while (a.devices.size() <= k) a.devices << newTestDeviceId();
        const QString id = a.devices.at(k);

        if (!a.listed.contains(id) && !ensureListed(a, id, why)) return false;
        Frame f;
        QString state = hello(c, id, &f);
        if (state == QLatin1String("unlinked")) {
            if (!ensureListed(a, id, why)) return false;
            state = hello(c, id, &f);
        }
        if (state != QLatin1String("linked")) {
            if (why) *why = QStringLiteral("hello: ") + state;
            return false;
        }
        noteList(a, f.payload, "listVersion");
        c.deviceId = id;

        // A signed prekey (and a few one-time ones), so the device can be reached; in once the fetch is answered.
        if (!a.withSpk.contains(id)) {
            QJsonArray opks;
            for (int i = 0; i < 5; ++i)
                opks.append(QJsonObject{ {"keyId", QString::number(100 + i)}, {"publicKey", randomB64Key(crypto_scalarmult_BYTES)} });
            c.send(MAGIC_PREKEY_UPLOAD, { {"spk", signedPrekeyFor(c, a, id, 7000)}, {"opks", opks}, {"replace", true} });
            c.send(MAGIC_DEVICE_LIST_FETCH, { {"userId", userId} });
            if (!c.await(MAGIC_DEVICE_LIST_FETCH_RESPONSE, &f)) {
                if (why) *why = QStringLiteral("no list after the prekeys");
                return false;
            }
            a.withSpk.insert(id);
        }
        return true;
    }

    /** @brief The devices of an account a message must carry a key for: listed, with a signed prekey. */
    QStringList reachableDevices(const QString& userId, const QString& except = {}) {
        const DmAccount& a = dmAccount(userId);
        QStringList out;
        for (const QString& id : a.listed)
            if (a.withSpk.contains(id) && id != except) out << id;
        out.sort();
        return out;
    }

    /** @brief One device's key entry, random bytes of the right sizes (the server never opens them). */
    static QJsonObject testKeyEntry(const QString& deviceId, bool own, quint32 msgNum = 1) {
        return { {"deviceId", deviceId}, {"own", own}, {"ratchetKey", randomB64Key(crypto_scalarmult_BYTES)},
                 {"prevChain", QStringLiteral("0")}, {"msgNum", QString::number(msgNum)},
                 {"nonce", randomB64Key(24)}, {"ciphertext", randomB64Key(48)} };
    }

    /**
     * @brief A v54 message from @p from's device @p fromDevice to @p to, keyed to every device that must have it.
     * @param bodyTag The body's ciphertext, base64, so a case can tell its message apart; random when empty.
     */
    QJsonObject dmMessage(const QString& from, const QString& fromDevice, const QString& to, const QString& bodyTag = {}) {
        QJsonArray keys;
        const bool self = from == to;
        if (!self)
            for (const QString& d : reachableDevices(to)) keys.append(testKeyEntry(d, false));
        for (const QString& d : reachableDevices(from, fromDevice)) keys.append(testKeyEntry(d, true));
        return { {"toUserId", to}, {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
                 {"body", QJsonObject{ {"ciphertext", bodyTag.isEmpty() ? randomB64Key(40) : bodyTag}, {"nonce", randomB64Key(24)} }},
                 {"keys", keys},
                 {"listVersion", QString::number(dmAccount(self ? from : to).version)},
                 {"ownListVersion", QString::number(dmAccount(from).version)} };
    }

    /** @brief A DM request from a bound device to one device of another account (or one's own). */
    static QJsonObject dmRequest(const QString& toUserId, const QString& toDeviceId, bool device) {
        return { {"toUserId", toUserId}, {"toDeviceId", toDeviceId}, {"device", device},
                 {"ephemeralPublicKey", randomB64Key(crypto_scalarmult_BYTES)}, {"spkKeyId", QStringLiteral("7000")},
                 {"ephemeral", false} };
    }

    /**
     * @brief Runs a request from @p a to @p b and b's acceptance, so the pair
     * has an accepted session on the server. Either connection not bound to
     * a device yet is bound to its account's device 0.
     */
    bool establishDmSession(ProtocolClient& a, ProtocolClient& b, const QString& idOfA, const QString& idOfB) {
        QString why;
        if (a.deviceId.isEmpty() && !bindDevice(a, idOfA, 0, &why)) {
            qWarning() << "establishDmSession: could not bind A:" << why;
            return false;
        }
        if (b.deviceId.isEmpty() && !bindDevice(b, idOfB, 0, &why)) {
            qWarning() << "establishDmSession: could not bind B:" << why;
            return false;
        }

        a.send(MAGIC_DM_REQUEST, dmRequest(idOfB, b.deviceId, false));
        Frame req;
        if (!b.await(MAGIC_DM_REQUEST, &req)) return false;

        b.send(MAGIC_DM_REQUEST_ACCEPT, { {"toUserId", idOfA}, {"toDeviceId", a.deviceId} });
        Frame accept;
        return a.await(MAGIC_DM_REQUEST_ACCEPT, &accept);
    }

    /**
     * @brief Uploads a blob in chunks, the way the client does.
     * @return Its attachment id, or empty with @p error set.
     */
    QString uploadBlob(ProtocolClient& c, const QByteArray& blob, const QString& toUserId, QString* error) {
        QJsonObject begin{ {"ref", QStringLiteral("r1")}, {"size", blob.size()},
                           {"scope", toUserId.isEmpty() ? QStringLiteral("channel") : QStringLiteral("dm")} };
        if (!toUserId.isEmpty()) begin["toUserId"] = toUserId;
        c.send(MAGIC_ATTACH_BEGIN, begin);
        Frame f;
        if (!c.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f)) {
            *error = QStringLiteral("no answer to begin");
            return {};
        }
        if (f.status != 0) {
            *error = f.payload.value("error").toString();
            return {};
        }

        const QString id = f.payload.value("attachmentId").toString();
        const int chunk = f.payload.value("chunkSize").toInt();
        const int count = f.payload.value("chunkCount").toInt();

        for (int i = 0; i < count; ++i) {
            c.send(MAGIC_ATTACH_CHUNK, { {"attachmentId", id}, {"index", i},
                                          {"data", QString::fromLatin1(blob.mid(qsizetype(i) * chunk, chunk).toBase64())} });

            if (!c.await(MAGIC_ATTACH_CHUNK_RESPONSE, &f)) {
                *error = QStringLiteral("no answer to a chunk");
                return {};
            }
            if (f.status != 0) {
                *error = f.payload.value("error").toString();
                return {};
            }
            if ((i == count - 1) != f.payload.value("stored").toBool()) {
                *error = QStringLiteral("stored at the wrong chunk");
                return {};
            }
        }

        return id;
    }

    /**
     * @brief Fetches a whole blob.
     * @return Its bytes, or empty with @p error set.
     */
    QByteArray fetchBlob(ProtocolClient& c, const QString& id, QString* error) {
        QByteArray out;
        int count = 1;

        for (int i = 0; i < count; ++i) {
            c.send(MAGIC_ATTACH_FETCH, { {"attachmentId", id}, {"index", i} });
            Frame f;
            if (!c.await(MAGIC_ATTACH_FETCH_RESPONSE, &f)) {
                *error = QStringLiteral("no answer to a fetch");
                return {};
            }
            if (f.status != 0) {
                *error = f.payload.value("error").toString();
                return {};
            }

            count = f.payload.value("chunkCount").toInt();
            out += QByteArray::fromBase64(f.payload.value("data").toString().toLatin1());
        }

        return out;
    }

    /** @brief Sends one channel batch and waits for its answer. */
    static bool channelBatch(ProtocolClient& c, const QJsonArray& ops, Frame* answer) {
        c.send(MAGIC_CHANNEL_UPDATE, { {"ops", ops} });
        return c.await(MAGIC_CHANNEL_RESPONSE, answer);
    }

    /** @brief The categories of a tree, in order, each with its channels in order. */
    static QStringList treeLayout(const Frame& tree) {
        QStringList out;
        for (const QJsonValue& cat : tree.payload.value("channels").toArray()) {
            QStringList names;
            for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                names << ch.toObject().value("name").toString();
            out << cat.toObject().value("name").toString() + ":" + names.join(',');
        }
        return out;
    }

    /** @brief Only the entries of a layout whose category is named one of @p names, in order. */
    static QStringList only(const QStringList& layout, const QStringList& names) {
        QStringList out;
        for (const QString& entry : layout)
            if (names.contains(entry.section(':', 0, 0))) out << entry;
        return out;
    }

    /** @brief One layout entry: a category and its channels, in order. */
    static QJsonObject laid(const QString& category, const QStringList& channels) {
        return QJsonObject{ {"category", category}, {"channels", QJsonArray::fromStringList(channels)} };
    }

    /** @brief A small plan: two roles, a category only they see, and a forum, an announcements and a text channel in it. */
    static QJsonObject smallPlan(const QString& prefix) {
        using namespace synapsys::model;
        namespace tmpl = synapsys::model::tmpl;

        tmpl::Plan plan;
        plan.name = QStringLiteral("Club");
        plan.roles = {
            { "r0", prefix + " Member", 0x58ff, false, false, SendMessages },
            { "r1", prefix + " Mod", 0xce1414, true, true, KickMembers | ManageMessages | ManageAnnouncements },
        };
        plan.categories = { { "k2", prefix + " Club",
                              { { tmpl::everyoneRef(), 0, ViewChannel }, { "r0", ViewChannel, 0 }, { "r1", ViewChannel, 0 } } } };
        plan.channels = {
            // A set of its own: the category's, with the moderators managing the forum's posts.
            { "c3", "k2", "help", ChannelType::Forum,
              { { tmpl::everyoneRef(), 0, ViewChannel }, { "r0", ViewChannel, 0 }, { "r1", ViewChannel | ManageForumPosts, 0 } }, false },
            { "c4", "k2", "news", ChannelType::Announcements, {} },
            { "c5", "k2", "talk", ChannelType::Text, {} },
        };
        return plan.toJson();
    }

    static bool importPlan(ProtocolClient& c, const QJsonObject& plan, Frame* answer) {
        c.send(MAGIC_TEMPLATE_IMPORT, plan);
        return c.await(MAGIC_TEMPLATE_IMPORT_RESPONSE, answer);
    }

    /** @brief The plan with one role's name changed. */
    static QJsonObject renamedRole(QJsonObject plan, int index, const QString& name) {
        QJsonArray roles = plan["roles"].toArray();
        QJsonObject role = roles[index].toObject();
        role["name"] = name;
        roles[index] = role;
        plan["roles"] = roles;
        return plan;
    }

    /** @brief A category of a channel tree by id, or an empty object. */
    static QJsonObject categoryIn(const QJsonArray& tree, const QString& id) {
        for (const QJsonValue& v : tree)
            if (v.toObject().value("id").toString() == id) return v.toObject();
        return {};
    }

    /** @brief Asks for a page of the audit log and waits for it. */
    static bool auditPage(ProtocolClient& c, const QJsonObject& query, Frame* answer) {
        c.send(MAGIC_AUDIT_LOG_REQUEST, query);
        return c.await(MAGIC_AUDIT_LOG_RESPONSE, answer);
    }

    /** @brief The entries of an audit log page whose target has this id. */
    static QList<QJsonObject> aboutTarget(const Frame& page, const QString& id) {
        QList<QJsonObject> out;
        for (const QJsonValue& v : page.payload.value("entries").toArray())
            if (v.toObject().value("target").toObject().value("id").toString() == id) out << v.toObject();
        return out;
    }

    /** @brief Creates a role as the owner and returns its id, or empty. */
    QString makeRole(ProtocolClient& owner, const QString& name, quint64 permissions) {
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", name},
                                        {"permissions", QString::number(permissions)} });
        Frame made;
        if (!owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &made) || made.status != 0) return {};
        owner.collect(300); owner.forget();
        return made.payload.value("roleId").toString();
    }

    /** @brief Gives @everyone these on top of what it starts with. @return Whether the server took it. */
    bool everyoneAlso(ProtocolClient& owner, quint64 extra) {
        using namespace synapsys::model;
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("update")}, {"roleId", QString::number(kEveryoneRoleId)},
                                        {"permissions", QString::number(kEveryoneDefault | extra)} });
        Frame f;
        const bool ok = owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f) && f.status == 0;
        owner.collect(300); owner.forget();
        return ok;
    }

    /** @brief @everyone as it starts again, when a case that gave it more is over, however it ends. */
    struct EveryoneBack {
        ProtocolCase& test;
        ProtocolClient& owner;
        ~EveryoneBack() { test.everyoneAlso(owner, 0); }
    };

    /** @brief Deletes roles as the owner. */
    void dropRoles(ProtocolClient& owner, const QStringList& ids) {
        for (const QString& id : ids) {
            owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("delete")}, {"roleId", id} });
            Frame f;
            owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f);
        }

        owner.collect(300); owner.forget();
    }

    /** @brief A channel's key from a tree, as the client reads it. */
    static uint32_t keyIn(const Frame& tree, const QString& channelId) {
        for (const QJsonValue& cat : tree.payload.value("channels").toArray())
            for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                if (ch.toObject().value("id").toString() == channelId)
                    return static_cast<uint32_t>(ch.toObject().value("key").toString().toULongLong());
        return 0;
    }

    /** @brief What a tree says its reader may do in a channel. */
    static quint64 permsIn(const Frame& tree, const QString& channelId) {
        for (const QJsonValue& cat : tree.payload.value("channels").toArray())
            for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                if (ch.toObject().value("id").toString() == channelId)
                    return ch.toObject().value("permissions").toString().toULongLong();
        return 0;
    }

    /** @brief Logs a throwaway account in, or fails the case. */
    bool loginAs(ProtocolClient& c, const QString& name, const QString& pass) {
        Frame f;
        if (!login(c, name, pass, &f) || f.status != 0) return false;
        c.collect(300); c.forget();
        return true;
    }

    static QByteArray randomBlob(int size) {
        QByteArray b(size, Qt::Uninitialized);
        randombytes_buf(b.data(), b.size());
        return b;
    }

    /**
     * @brief Waits for a roster that says what @p shows wants.
     *
     * Rosters are folded on an interval, so the one that answers a login may
     * still be on its way when a change is made; the first roster to arrive is
     * not necessarily the one that carries the change.
     */
    static bool awaitRosterWhere(ProtocolClient& watcher, const std::function<bool(const QJsonObject&)>& shows,
                                 Frame* out, int timeoutMs = 8000) {
        QElapsedTimer clock;
        clock.start();
        for (;;) {
            // The roster as the client holds it: the full one, with every change since.
            const QJsonObject roster = watcher.roster();
            if (!roster.isEmpty() && shows(roster)) {
                if (out) { out->magic = MAGIC_USER_LIST_UPDATE; out->payload = roster; }
                return true;
            }
            const int left = int(timeoutMs - clock.elapsed());
            if (left <= 0 || !watcher.awaitRosterChange(left)) return false;
        }
    }

    /** @return The roster entry of the connected account @p userId, empty if it is not listed online. */
    static QJsonObject activeEntry(const QJsonObject& roster, const QString& userId) {
        for (const QJsonValue& v : roster.value("activeUsers").toArray())
            if (v.toObject().value("userId").toString() == userId) return v.toObject();
        return {};
    }

    /**
     * @brief Waits for a roster in which @p name is listed the way @p wanted says.
     * @param wanted "online", "idle" or "dnd" for listed as connected with that presence; "offline" for listed as not.
     */
    static bool awaitRosterShowing(ProtocolClient& watcher, const QString& name, const QString& wanted,
                                   Frame* last = nullptr, int timeoutMs = 6000) {
        return awaitRosterWhere(watcher, [&](const QJsonObject& roster) {
            QString shown;
            for (const QJsonValue& v : roster.value("activeUsers").toArray())
                if (v.toObject().value("username").toString() == name) shown = v.toObject().value("presence").toString();
            for (const QJsonValue& v : roster.value("inactiveUsers").toArray())
                if (v.toObject().value("username").toString() == name) shown = QStringLiteral("offline");
            return shown == wanted;
        }, last, timeoutMs);
    }

    /** @return Whether any roster change among @p frames names @p name. */
    static bool changeNames(const QVector<Frame>& frames, const QString& name) {
        for (const Frame& fr : frames) {
            if (fr.magic != MAGIC_USER_LIST_DELTA) continue;
            for (const QJsonValue& v : fr.payload.value("changed").toArray())
                if (v.toObject().value("username").toString().startsWith(name)) return true;
        }
        return false;
    }

    // --- Calls ---

    /** @brief A voice channel, a streaming channel and a text channel in a category of their own, deleted at the end. */
    struct CallPlace {
        ProtocolClient& owner;
        QString category, voice, streaming, text;
        ~CallPlace() {
            owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
            Frame done;
            owner.await(MAGIC_CHANNEL_RESPONSE, &done);
            owner.collect(500);
        }
    };

    std::unique_ptr<CallPlace> makeCallPlace(ProtocolClient& owner, const QString& tag) {
        Frame f;
        const bool made = channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Calls " + tag}, {"client_id", "temp-cc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "talk"}, {"client_id", "temp-cv"}, {"category_id", "temp-cc"},
                         {"channel_type", "voice"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "shows"}, {"client_id", "temp-cs"}, {"category_id", "temp-cc"},
                         {"channel_type", "streaming"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "words"}, {"client_id", "temp-ct"}, {"category_id", "temp-cc"} } }, &f);
        if (!made || !f.payload.value("success").toBool()) return nullptr;

        const QJsonObject ids = f.payload.value("mappings").toObject();
        // Made in place: a temporary's destructor would delete the category at once.
        std::unique_ptr<CallPlace> place(new CallPlace{ owner, ids.value("temp-cc").toString(), ids.value("temp-cv").toString(),
                                                        ids.value("temp-cs").toString(), ids.value("temp-ct").toString() });
        owner.collect(400); owner.forget();
        return place;
    }

    /** @brief Asks for a ticket. @return The answer's payload; "error" set on a refusal. */
    static QJsonObject callTicket(ProtocolClient& c, const QString& channel) {
        c.send(MAGIC_CALL_TICKET, { {"channelId", channel} });
        Frame f;
        if (!c.await(MAGIC_CALL_TICKET_RESPONSE, &f)) return { {"error", "no answer"} };
        return f.payload;
    }

    /** @brief Says it joined. @return The answer's payload. */
    static QJsonObject callJoined(ProtocolClient& c, const QString& channel, const QJsonObject& extra = {}) {
        QJsonObject body = extra;
        body["channelId"] = channel;
        c.send(MAGIC_CALL_JOINED, body);
        Frame f;
        if (!c.await(MAGIC_CALL_JOINED_RESPONSE, &f)) return { {"error", "no answer"} };
        return f.payload;
    }

    /** @brief Ticket, in at LiveKit, joined. @return The join's payload. */
    QJsonObject joinCall(ProtocolClient& c, const QString& channel, const QString& userId) {
        const QJsonObject ticket = callTicket(c, channel);
        if (ticket.contains("error")) return ticket;
        liveKit_.admit("c" + channel, "u" + userId);
        return callJoined(c, channel);
    }

    /** @brief Sends a call request and waits for its answer. @return Its payload; "error" set on a refusal. */
    static QJsonObject callAsk(ProtocolClient& c, quint32 magic, quint32 answer, const QJsonObject& body) {
        c.send(magic, body);
        Frame f;
        if (!c.await(answer, &f)) return { {"error", "no answer"} };
        return f.payload;
    }

    /** @return The last route @p c was sent by now, after waiting a moment for more; empty when none came. */
    static QJsonObject lastRoute(ProtocolClient& c) {
        QJsonObject route;
        for (const Frame& f : c.collect(600))
            if (f.magic == MAGIC_CALL_ROUTE) route = f.payload;
        return route;
    }

    static QStringList idsIn(const QJsonObject& route, const char* list) {
        QStringList out;
        for (const QJsonValue& v : route.value(QLatin1String(list)).toArray()) out << v.toString();
        out.sort();
        return out;
    }

    /** @return The room @p userId is in, as @p members lists it. */
    static QString roomOf(const QJsonArray& members, const QString& userId) {
        for (const QJsonValue& m : members)
            // No room said is the lobby, as the client reads it (protocol 47 leaves defaults out).
            if (m.toObject().value("id").toString() == userId) return m.toObject().value("room").toString(QStringLiteral("0"));
        return {};
    }

    static QStringList memberIds(const QJsonArray& members) {
        QStringList out;
        for (const QJsonValue& m : members) out << m.toObject().value("id").toString();
        return out;
    }

    /** @brief Waits for what LiveKit is asked about someone. */
    bool awaitLiveKitCall(const QString& method, const QString& identity, int timeoutMs = 6000) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < timeoutMs) {
            if (!liveKit_.callsOf(method, identity).isEmpty()) return true;
            QTest::qWait(50);
        }
        return false;
    }

    /**
     * @brief Registers an account nobody else uses, on an invite from the owner.
     * @return false if any step failed.
     */
    bool registerThrowaway(const QString& prefix, QString* name, QString* pass, QString* id,
                           QStringList* verifiers = nullptr, QString* salt = nullptr, QString* accountId = nullptr) {
        ProtocolClient owner;
        Frame f;
        if (!loginOwner(owner, &f) || f.status != 0) return false;

        owner.collect(300); owner.forget();
        owner.send(MAGIC_INVITE_CREATE, { {"hours", 1} });
        if (!owner.await(MAGIC_INVITE_CREATE_RESPONSE, &f) || f.status != 0) return false;
        const QString invite = f.payload.value("code").toString();

        *name = QStringLiteral("%1%2").arg(prefix).arg(QDateTime::currentMSecsSinceEpoch());
        *pass = sha256Hex(*name + QStringLiteral(" password"));

        ProtocolClient c;
        QString error;
        if (!c.open(server_.port(), &error)) return false;
        c.send(MAGIC_REGISTER, registration(*name, *pass, invite, verifiers, salt));
        if (!c.await(MAGIC_REGISTER_RESPONSE, &f) || f.status != 0) return false;

        *id = f.payload.value("user").toObject().value("userId").toString();
        if (accountId) *accountId = f.payload.value("accountId").toString();
        return !id->isEmpty();
    }

    /** @brief The channel's newest messages, as the server hands them out. */
    QJsonArray historyOf(ProtocolClient& c, const QString& channelId) {
        c.forget();
        c.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId}, {"limit", 100} });
        Frame f;
        return c.await(MAGIC_CHANNEL_HISTORY, &f) ? f.payload.value("messages").toArray() : QJsonArray();
    }

    static QJsonObject messageById(const QJsonArray& messages, const QString& id) {
        for (const QJsonValue& v : messages)
            if (v.toObject().value("id").toString() == id) return v.toObject();
        return {};
    }

    /** @brief Sends one channel message and returns its id, as the other client heard it. */
    QString sendAndHear(ProtocolClient& from, ProtocolClient& to, const QString& text) {
        to.forget();
        from.send(MAGIC_CHAT_SEND, { {"content", text}, {"channelId", channelId_} });
        Frame relayed;
        if (!to.await(MAGIC_CHAT_MESSAGE, &relayed)) return {};
        return relayed.payload.value("message").toObject().value("id").toString();
    }


    /** @brief A 1x1 PNG, as base64: the smallest picture a reflex may have. */
    static QString tinyPng() {
        return QStringLiteral("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==");
    }

    /** @brief One reflex request and its answer's payload; @p status set to the answer's status. */
    static QJsonObject reflexAsk(ProtocolClient& c, quint32 magic, quint32 answer, const QJsonObject& body, quint8* status = nullptr) {
        c.forget();
        c.send(magic, body);
        Frame f;
        if (!c.await(answer, &f)) return QJsonObject{ {"error", "NO_ANSWER"} };
        if (status) *status = f.status;
        return f.payload;
    }

    /** @brief Saves a reflex; @return the answer: {status, id} or {error, where, ...}. */
    static QJsonObject saveReflex(ProtocolClient& c, const QJsonObject& definition, bool enabled = true,
                                  const QString& id = QString(), const QJsonValue& picture = QJsonValue::Undefined) {
        QJsonObject body{ {"definition", definition}, {"enabled", enabled} };
        if (!id.isEmpty()) body["id"] = id;
        if (!picture.isUndefined()) body["picture"] = picture;
        return reflexAsk(c, MAGIC_REFLEX_SAVE, MAGIC_REFLEX_SAVE_RESPONSE, body);
    }

    /** @brief A reflex that posts in @p channel when a member joins, and gives @p role when one is named. */
    static QJsonObject greeting(const QString& persona, const QString& channel, const QString& text, const QString& role = QString()) {
        QJsonArray steps{ QJsonObject{ {"kind", "post"}, {"channel", channel}, {"text", text}, {"pings", "member"} } };
        if (!role.isEmpty()) steps.append(QJsonObject{ {"kind", "give_role"}, {"role", role}, {"seconds", 0} });
        return QJsonObject{ {"name", persona + QStringLiteral(" message")}, {"persona", persona},
                            {"trigger", QJsonObject{ {"kind", "member_join"} }}, {"steps", steps} };
    }

    /** @brief One summary from a list, by id. */
    static QJsonObject reflexIn(const QJsonArray& summaries, const QString& id) {
        for (const QJsonValue& v : summaries)
            if (v.toObject().value("id").toString() == id) return v.toObject();
        return {};
    }

    /** @brief The first post a reflex makes in @p channel within @p ms, or an empty object. */
    static QJsonObject reflexPostIn(ProtocolClient& c, const QString& channel, int ms) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms) {
            for (const Frame& fr : c.collect(200)) {
                if (fr.magic != MAGIC_CHAT_MESSAGE) continue;
                const QJsonObject msg = fr.payload.value("message").toObject();
                if (msg.value("channelId").toString() == channel && msg.contains("reflex")) return msg;
            }
        }
        return {};
    }

    /** @brief Deletes every reflex there is, as the owner: later cases register members and must set nothing off. */
    void dropReflexes(ProtocolClient& owner) {
        const QJsonObject list = reflexAsk(owner, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {});
        for (const QJsonValue& v : list.value("reflexes").toArray())
            reflexAsk(owner, MAGIC_REFLEX_DELETE, MAGIC_REFLEX_DELETE_RESPONSE, { {"id", v.toObject().value("id").toString()} });
        reflexAsk(owner, MAGIC_REFLEX_PAUSE_ALL, MAGIC_REFLEX_PAUSE_ALL_RESPONSE, { {"paused", false} });
        owner.collect(300); owner.forget();
    }

    struct ReflexesGone {
        ProtocolCase& test;
        ProtocolClient& owner;
        ~ReflexesGone() { test.dropReflexes(owner); }
    };

    /** @brief Makes a category with one text channel and waits for its key. @return The channel's id. */
    QString makeKeyedRoom(ProtocolClient& owner, const QString& name, QString* category, uint32_t* key) {
        Frame f;
        if (!channelBatch(owner, {
                QJsonObject{ {"type", "create_category"}, {"name", name + QStringLiteral(" cat")}, {"client_id", "temp-kc"} },
                QJsonObject{ {"type", "create_channel"}, {"name", name}, {"client_id", "temp-k1"}, {"category_id", "temp-kc"} } }, &f)
            || !f.payload.value("success").toBool())
            return {};
        *category = f.payload.value("mappings").toObject().value("temp-kc").toString();
        const QString room = f.payload.value("mappings").toObject().value("temp-k1").toString();
        Frame tree;
        if (!owner.await(MAGIC_CHANNEL_STRUCTURE, &tree)) return {};
        *key = keyIn(tree, room);
        owner.collect(300); owner.forget();
        return room;
    }


    /** @brief Uses a command; @return the answer, {status, name} or {error, option, retryAfter}. */
    static QJsonObject useCommand(ProtocolClient& c, const QString& channel, const QString& name, const QJsonObject& options,
                                  quint8* status = nullptr) {
        return reflexAsk(c, MAGIC_REFLEX_COMMAND, MAGIC_REFLEX_COMMAND_RESPONSE,
                         { {"channelId", channel}, {"name", name}, {"options", options} }, status);
    }

    /** @brief The commands @p c may use in a channel. */
    static QJsonArray commandsIn(ProtocolClient& c, const QString& channel) {
        return reflexAsk(c, MAGIC_REFLEX_COMMANDS, MAGIC_REFLEX_COMMANDS_RESPONSE, { {"channelId", channel} }).value("commands").toArray();
    }

    /** @brief Gives or takes a role by id, as the owner. */
    static bool setRole(ProtocolClient& owner, const QString& userId, const QString& roleId, bool add) {
        owner.forget();
        owner.send(MAGIC_USER_MGMT_ACTION, { {"action", add ? QStringLiteral("add_role") : QStringLiteral("remove_role")},
                                              {"userId", userId}, {"roleId", roleId} });
        Frame f;
        const bool ok = owner.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f) && f.status == 0;
        owner.collect(300); owner.forget();
        return ok;
    }


    /** @brief Makes a saved value as the owner; @return its id, or empty. */
    static QString makeValue(ProtocolClient& owner, const QJsonObject& value, QJsonObject* refused = nullptr) {
        const QJsonObject a = reflexAsk(owner, MAGIC_REFLEX_VALUE_SAVE, MAGIC_REFLEX_VALUE_SAVE_RESPONSE, value);
        if (refused) *refused = a;
        return a.value("id").toString();
    }

    /** @brief Deletes every saved value, when a case is over, however it ends. */
    struct ValuesGone {
        ProtocolClient& owner;
        ~ValuesGone() {
            const QJsonObject list = reflexAsk(owner, MAGIC_REFLEX_VALUES, MAGIC_REFLEX_VALUES_RESPONSE, {});
            for (const QJsonValue& v : list.value("values").toArray())
                reflexAsk(owner, MAGIC_REFLEX_VALUE_DELETE, MAGIC_REFLEX_VALUE_DELETE_RESPONSE, { {"id", v.toObject().value("id").toString()} });
        }
    };

    /** @brief The words of the first post a reflex makes in a channel within @p ms, opened; empty for none. */
    static QString reflexWordsIn(ProtocolClient& c, const QString& channel, uint32_t key, int ms) {
        const QJsonObject post = reflexPostIn(c, channel, ms);
        if (post.isEmpty()) return {};
        return QString::fromStdString(NCCrypt(key).msgDecrypt(post.value("content").toString().toStdString()));
    }

    /** @brief A channel of a tree by id, or an empty object. */
    static QJsonObject channelIn(const Frame& tree, const QString& id) {
        for (const QJsonValue& cat : tree.payload.value("channels").toArray())
            for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                if (ch.toObject().value("id").toString() == id) return ch.toObject();
        return {};
    }

    /** @brief Whether an account, logged in afresh, is sent a channel in its tree. */
    bool seesInTree(const QString& name, const QString& pass, const QString& channel) {
        ProtocolClient c;
        Frame answer;
        if (!this->login(c, name, pass, &answer)) return false;
        return !channelIn(answer, channel).isEmpty();
    }

    /** @brief Makes a category with one text channel as the owner. @return The channel's id; @p category its category's. */
    QString makeRoom(ProtocolClient& owner, const QString& name, QString* category) {
        Frame f;
        if (!channelBatch(owner, {
                QJsonObject{ {"type", "create_category"}, {"name", name + QStringLiteral(" cat")}, {"client_id", "temp-rc"} },
                QJsonObject{ {"type", "create_channel"}, {"name", name}, {"client_id", "temp-r1"}, {"category_id", "temp-rc"} } }, &f)
            || !f.payload.value("success").toBool())
            return {};
        owner.collect(400); owner.forget();
        *category = f.payload.value("mappings").toObject().value("temp-rc").toString();
        return f.payload.value("mappings").toObject().value("temp-r1").toString();
    }

    /** @brief A roster entry by id, as the client holds the roster. */
    static QJsonObject rosterEntryOf(const ProtocolClient& c, const QString& id) {
        for (const char* list : { "activeUsers", "inactiveUsers" })
            for (const QJsonValue& v : c.roster().value(list).toArray())
                if (v.toObject().value("userId").toVariant().toString() == id) return v.toObject();
        return {};
    }

    /** @brief Waits until the roster @p c holds says what @p holds wants. */
    static bool rosterUntil(ProtocolClient& c, const std::function<bool()>& holds, int timeoutMs = 5000) {
        QElapsedTimer clock;
        clock.start();
        while (!holds()) {
            if (clock.elapsed() > timeoutMs) return false;
            c.awaitRosterChange(500);
        }
        return true;
    }

    /** @brief Makes what setup_ asks for, with the cases that test it; stops at the first that fails. */
    void prepare() {
        using Step = void (ProtocolCase::*)();
        const std::pair<Setup, Step> steps[] = {
            { Setup::Accounts, &ProtocolCase::registerCreatesAnAccount },
            { Setup::Accounts, &ProtocolCase::registerCreatesTheSecondAccount },
            { Setup::Owner, &ProtocolCase::theBootstrappedOwnerMustSetAPasswordFirst },
            { Setup::Channel, &ProtocolCase::channelBatchCreatesACategoryAndChannel },
            { Setup::Channel, &ProtocolCase::backToAMember },
            { Setup::Message, &ProtocolCase::chatMessageReachesTheOtherClient },
        };
        for (const auto& [needed, step] : steps) {
            if (setup_ < needed) return;
            (this->*step)();
            if (QTest::currentTestFailed()) return;
        }
    }

    /** @brief The first account a member again, as the case after the channel case leaves it. */
    void backToAMember() {
        QString why;
        QVERIFY2(changeRole(idA_, QStringLiteral("Administrator"), false, &why), qPrintable(why));
    }

    // --- The setup steps, which are also cases of the parts that test them ---

    void registerCreatesAnAccount() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        QJsonObject request = registration(userA_, passA_, server_.inviteCode(0), &verifiersA_, &saltA_);
        request["recoveryKey"] = QString::fromLatin1(QByteArray(32, '\x07').toHex());
        client.send(MAGIC_REGISTER, request);

        Frame f;
        QVERIFY(client.await(MAGIC_REGISTER_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        accountA_ = f.payload.value("accountId").toString();
        QVERIFY(!accountA_.isEmpty());

        const QJsonObject user = f.payload.value("user").toObject();
        QCOMPARE(user.value("username").toString(), userA_);
        idA_ = user.value("userId").toString();
        QVERIFY(idA_.toULongLong() != 0);

        // The codes were made by the client, and the server never knew them.
        QVERIFY2(!f.payload.contains("backupCodes"), "the server answered with backup codes it should never have had");

        // The record must name the avatar, not carry it - that is the whole
        // point of the roster change.
        QVERIFY(user.contains("avatarHash"));
    }

    void registerCreatesTheSecondAccount() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        QJsonObject request = registration(userB_, passB_, server_.inviteCode(2));
        request["recoveryKey"] = QString::fromLatin1(QByteArray(32, '\x09').toHex());
        client.send(MAGIC_REGISTER, request);

        Frame f;
        QVERIFY(client.await(MAGIC_REGISTER_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        accountB_ = f.payload.value("accountId").toString();
        idB_      = f.payload.value("user").toObject().value("userId").toString();
        QVERIFY(!accountB_.isEmpty());
        QVERIFY(idB_.toULongLong() != 0);
    }

    void theBootstrappedOwnerMustSetAPasswordFirst() {
        REQUIRE_SERVER();

        // The server created the owner on its first run. Without a terminal
        // it writes the one-time password to a file only its user can read,
        // and only says where: never to its output, which a service manager
        // or a container would keep.
        static const QRegularExpression pattern(QStringLiteral("one-time password: ([A-Z2-7-]+)"));
        QVERIFY2(!pattern.match(server_.serverOutput()).hasMatch(), "the owner's one-time password reached the server output");

        const QRegularExpressionMatch m = pattern.match(server_.awaitOperatorSecrets(pattern));
        QVERIFY2(m.hasMatch(), "no owner one-time password in console-secrets.txt");

        const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup
                                          | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
        QVERIFY2(!(server_.operatorSecretsPermissions() & others), "console-secrets.txt is readable by others");
        const QString oneTime = m.captured(1);

        // What the owner logs in with is the credential of LoginCredential.h,
        // bound to this server's key, not the SHA-256 of the password, which
        // any server it was ever sent to could have used elsewhere.
        ProtocolClient owner;
        QString error;
        QVERIFY2(owner.open(server_.port(), &error), qPrintable(error));
        const QString salt = loginSaltOf(owner, QStringLiteral("admin"));
        QVERIFY2(synapsys::auth::isLoginSalt(salt), "no login salt for the owner");
        const QString credential = synapsys::auth::loginCredential(oneTime, salt, owner.serverIdentityKey());

        {
            ProtocolClient old;
            Frame refused;
            QVERIFY(this->login(old, QStringLiteral("admin"), sha256Hex(oneTime), &refused));
            QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
        }

        owner.send(MAGIC_LOGIN, { {"username", QStringLiteral("admin")}, {"password", credential} });
        Frame login;
        QVERIFY(owner.await(MAGIC_LOGIN_RESPONSE, &login));
        QCOMPARE(login.status, quint8(0));

        // Told back, for the password checks a session makes later.
        QCOMPARE(login.payload.value("loginSalt").toString(), salt);
        QVERIFY2(login.payload.value("user").toObject().value("mustChangePassword").toBool(),
                 "the owner was not told to change its password");
        QCOMPARE(login.payload.value("user").toObject().value("role").toString(), QStringLiteral("Owner"));

        // The owner role is held, and it is everything.
        const QJsonArray held = login.payload.value("user").toObject().value("roles").toArray();
        QVERIFY(held.contains(QJsonValue(QString::number(synapsys::model::kOwnerRoleId))));
        QCOMPARE(login.payload.value("permissions").toString(), QString::number(synapsys::model::kAllPermissions));
        QCOMPARE(roleIdNamed(login.payload, QStringLiteral("Owner")), QString::number(synapsys::model::kOwnerRoleId));
        ownerId_ = login.payload.value("user").toObject().value("userId").toString();
        QVERIFY(!ownerId_.isEmpty());
        owner.collect(400); owner.forget();

        // Nothing else works yet.
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("hello there")}, {"channelId", QStringLiteral("1")} });
        Frame refused;
        QVERIFY2(owner.await(MAGIC_ERROR, &refused), "the owner was allowed to chat before setting a password");
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("PASSWORD_CHANGE_REQUIRED"));

        // Choosing a password clears the requirement.
        owner.send(MAGIC_UPDATE, { {"current", credential}, {"new", sha256Hex("owner-chose-this")} });
        Frame updated;
        QVERIFY(owner.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));
        QVERIFY(!updated.payload.value("user").toObject().value("mustChangePassword").toBool());
        ownerPass_ = sha256Hex("owner-chose-this");
        owner.collect(300); owner.forget();

        owner.send(MAGIC_TYPING_START, { {"channelId", QStringLiteral("1")} });
        for (const Frame& f : owner.collect(500))
            QVERIFY2(!(f.magic == MAGIC_ERROR && f.payload.value("error").toString() == QLatin1String("PASSWORD_CHANGE_REQUIRED")),
                     "still gated after the password was set");
    }

    void channelBatchCreatesACategoryAndChannel() {
        REQUIRE_SERVER();

        // Alice becomes an administrator the way a client would make her one.
        QString why;
        QVERIFY2(changeRole(idA_, QStringLiteral("Administrator"), true, &why), qPrintable(why));

        // Someone who only completed the handshake, and a member who logged in.
        ProtocolClient stranger;
        QString error;
        QVERIFY2(stranger.open(server_.port(), &error), qPrintable(error));

        ProtocolClient client, member;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        QVERIFY(login(member, userB_, passB_, &ignored));
        client.collect(400); client.forget();
        member.collect(400); member.forget();
        stranger.collect(200); stranger.forget();

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Test Category"}, {"client_id", "temp-cat-1"} });
        ops.append(QJsonObject{ {"type", "create_channel"},  {"name", "test-channel"},
                                {"client_id", "temp-ch-1"},  {"category_id", "temp-cat-1"} });

        client.send(MAGIC_CHANNEL_UPDATE, { {"ops", ops} });

        Frame f;
        QVERIFY(client.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(),
                 qPrintable(f.payload.value("error").toString()));

        // The response maps the client's temporary ids onto real ones, which is
        // how the tree stops being provisional.
        const QJsonObject mappings = f.payload.value("mappings").toObject();
        if (mappings.contains("temp-ch-1")) channelId_ = mappings.value("temp-ch-1").toString();
        QVERIFY2(!channelId_.isEmpty(), "no real id came back for the created channel");

        // Every logged-in client, the creator included, gets the new tree with
        // the channel's key, so nothing is ever encrypted without it.
        auto keyIn = [this](const Frame& tree) {
            for (const QJsonValue& cat : tree.payload.value("channels").toArray())
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("id").toString() == channelId_)
                        return ch.toObject().value("key").toString();
            return QString();
        };

        Frame creatorTree, memberTree;
        QVERIFY2(client.await(MAGIC_CHANNEL_STRUCTURE, &creatorTree), "the creator never got the new tree");
        QVERIFY2(member.await(MAGIC_CHANNEL_STRUCTURE, &memberTree), "a member never got the new tree");
        QVERIFY2(!keyIn(creatorTree).isEmpty(), "the new channel came without its key");
        QCOMPARE(keyIn(memberTree), keyIn(creatorTree));

        for (const Frame& f : stranger.collect(1000))
            QVERIFY2(f.magic != MAGIC_CHANNEL_STRUCTURE, "channel keys went to a connection that never logged in");
    }

    void chatMessageReachesTheOtherClient() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("hello from the test")},
                                  {"channelId", channelId_} });

        Frame relayed;
        QVERIFY2(b.await(MAGIC_CHAT_MESSAGE, &relayed), "the message never reached the other client");

        const QJsonObject msg = relayed.payload.value("message").toObject();
        QCOMPARE(msg.value("channelId").toString(), channelId_);
        messageId_ = msg.value("id").toString();

        // An instant, not a wall-clock time: UTC, marked as such, and now.
        const QString stamp = msg.value("timestamp").toString();
        QVERIFY2(stamp.endsWith(QLatin1Char('Z')), qPrintable(QStringLiteral("no zone on the timestamp: ") + stamp));
        const QDateTime sent = QDateTime::fromString(stamp, Qt::ISODateWithMs);
        QVERIFY(sent.isValid());
        QVERIFY2(qAbs(sent.secsTo(QDateTime::currentDateTimeUtc())) < 120, qPrintable(stamp));
        QVERIFY(!messageId_.isEmpty());
    }

protected slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);

        QHash<QString, QString> env{
            {"KLIPY_API_KEY", QLatin1String(FakeKlipy::kKey)}, {"KLIPY_API_BASE", klipy_.base()},
            {"LIVEKIT_URL", liveKit_.url()}, {"LIVEKIT_API_KEY", QLatin1String(FakeLiveKit::kKey)},
            {"LIVEKIT_API_SECRET", QLatin1String(FakeLiveKit::kSecret)},
            // The budgets the connection cases exercise, short enough to wait
            // out. The chat limit is high because several cases send bursts.
            {"CHAT_RATE_LIMIT", "200"},
            {"SEND_STALL_SECS", "3"},
            {"SOCKET_SEND_BUFFER_KB", "64"},
            {"PRELOGIN_TIMEOUT_SECS", "4"},
            {"HANDSHAKE_TIMEOUT_SECS", "2"},
            {"MAX_CONNECTIONS_PER_ADDRESS", "40"},
            // The cases log the same accounts in many times in a row, and a
            // closed connection takes a moment to be gone; the cap has a case of its own.
            {"MAX_SESSIONS_PER_ACCOUNT", "12"},
            // Every recovery case spends some of the address's budget.
            {"RECOVERY_RATE_LIMIT", "100"},
            // Password changes and checks are budgeted per account, six in ten minutes.
            {"PASSWORD_OP_RATE_LIMIT", "100000"},
            // Every case connects from the loopback, so the per-address
            // pre-login cap has to leave room for the crowd cases, which
            // handshake two dozen clients before logging any of them in.
            {"MAX_PRELOGIN_PER_ADDRESS", "30"},
            // Every case connects from the loopback, many times a second at times.
            {"ACCEPT_RATE_LIMIT", "100000"},
            {"LOGIN_RATE_LIMIT", "100000"},
            // The profile case saves more than ten times; its own budget is not what it checks.
            {"SERVER_PROFILE_RATE_LIMIT", "1000"},
        };
        for (auto it = envOverrides_.constBegin(); it != envOverrides_.constEnd(); ++it) env.insert(it.key(), it.value());
        server_.setExtraEnv(env);

        usable_ = server_.start(&skipReason_);
        if (!usable_) {
            // A server that ran and never answered is broken: that fails, where a missing one skips.
            if (server_.launched()) QFAIL(qPrintable(skipReason_));
            qInfo().noquote() << "protocol test skipped:" << skipReason_;
            return;
        }

        const qint64 stamp = QDateTime::currentMSecsSinceEpoch();
        userA_ = QStringLiteral("alice%1").arg(stamp);
        userB_ = QStringLiteral("bob%1").arg(stamp);
        passA_ = sha256Hex(QStringLiteral("correct horse battery staple"));
        passB_ = sha256Hex(QStringLiteral("hunter2 but longer"));

        prepare();
    }

    void cleanupTestCase() { server_.stop(); }
};
