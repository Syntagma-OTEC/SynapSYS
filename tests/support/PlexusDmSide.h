/**
 * @file PlexusDmSide.h
 * @brief Direct-message helpers bound to one server of several (cross-server DMs, 17g-2a).
 *
 * ProtocolCase's DM helpers work against the part's own server. A case with
 * people on two linked servers needs the same per server: accounts registered
 * on an owner's invite, their identity and device keys, devices bound and
 * listed with a signed prekey, and messages keyed to exactly the devices that
 * read them. DmSide is that, for one server's port; the remote forms of the
 * frames (toServer / server) are built on top of it.
 */

#pragma once

#include "support/ProtocolClient.h"

#include "src/shared/SecureProtocol.h"
#include "src/shared/LoginCredential.h"

#include <sodium.h>

#include <QCryptographicHash>
#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QStringList>
#include <QTest>

#include <functional>

namespace synapsys::test {

    /**
     * @class DmSide
     * @brief One server's accounts and devices, as the tests hold them.
     */
    class DmSide {
    public:
        using Frame = ProtocolClient::Frame;

        /** @brief What a test holds of one account: its identity, its devices, its list as last seen. */
        struct Account {
            QString userId, user, pass;
            QByteArray signPub, signPriv;
            QString dhHex;
            QString keeper;           ///< A listed device no test connection names: it publishes the changes.
            QStringList devices;      ///< The device ids handed out to the tests, by number.
            QStringList listed;       ///< The list on the server, as last seen.
            quint32 version = 0;
            QSet<QString> withSpk;    ///< The devices that uploaded a signed prekey.
        };

        /**
         * @param port The server's port.
         * @param ownerLogin Opens a connection and logs the server's owner in on it.
         */
        DmSide(quint16 port, std::function<bool(ProtocolClient&)> ownerLogin) : port_(port), ownerLogin_(std::move(ownerLogin)) {}

        quint16 port() const { return port_; }

        static QString randomB64(int bytes) {
            QByteArray k(bytes, 0);
            randombytes_buf(k.data(), static_cast<size_t>(k.size()));
            return QString::fromLatin1(k.toBase64());
        }

        static QString randomHex(int bytes) {
            QByteArray k(bytes, 0);
            randombytes_buf(k.data(), static_cast<size_t>(k.size()));
            return QString::fromLatin1(k.toHex());
        }

        /** @brief Registers a fresh account on an invite from the owner; its keys made, nothing on the server yet. */
        bool registerAccount(const QString& prefix, Account* out) {
            ProtocolClient owner;
            if (!ownerLogin_(owner)) return false;
            owner.collect(300);
            owner.forget();
            owner.send(MAGIC_INVITE_CREATE, { {"hours", 1} });
            Frame f;
            if (!owner.await(MAGIC_INVITE_CREATE_RESPONSE, &f) || f.status != 0) return false;
            const QString invite = f.payload.value("code").toString();

            static int counter = 0;
            out->user = QStringLiteral("%1%2x%3").arg(prefix).arg(QDateTime::currentMSecsSinceEpoch() % 100000000).arg(++counter);
            out->pass = QString::fromLatin1(QCryptographicHash::hash((out->user + QStringLiteral(" password")).toUtf8(),
                                                                     QCryptographicHash::Sha256).toHex());

            QJsonArray verifiers;
            for (int i = 0; i < 8; ++i) verifiers.append(randomHex(32));

            ProtocolClient c;
            QString error;
            if (!c.open(port_, &error)) return false;
            c.send(MAGIC_REGISTER, { {"username", out->user}, {"password", out->pass}, {"inviteCode", invite},
                                     {"salt", synapsys::auth::newLoginSalt()}, {"verifiers", verifiers} });
            if (!c.await(MAGIC_REGISTER_RESPONSE, &f) || f.status != 0) return false;
            out->userId = f.payload.value("user").toObject().value("userId").toString();

            out->signPub.resize(crypto_sign_PUBLICKEYBYTES);
            out->signPriv.resize(crypto_sign_SECRETKEYBYTES);
            crypto_sign_keypair(reinterpret_cast<unsigned char*>(out->signPub.data()), reinterpret_cast<unsigned char*>(out->signPriv.data()));
            out->dhHex = randomHex(crypto_scalarmult_BYTES);
            out->keeper = newDevice();
            return !out->userId.isEmpty();
        }

        /** @brief Opens @p c and logs @p a in; @p out gets the answer. */
        bool login(ProtocolClient& c, const Account& a, Frame* out = nullptr) {
            QString error;
            if (!c.open(port_, &error)) return false;
            c.send(MAGIC_LOGIN, { {"username", a.user}, {"password", a.pass} });
            Frame f;
            if (!c.await(MAGIC_LOGIN_RESPONSE, &f)) return false;
            if (out) *out = f;
            return f.status == 0;
        }

        /** @brief A fresh device: a key pair of its own, and the id it names. */
        QString newDevice() {
            QByteArray pub(crypto_sign_PUBLICKEYBYTES, 0), secret(crypto_sign_SECRETKEYBYTES, 0);
            crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(secret.data()));
            const QString id = deviceIdOf(pub);
            deviceKeys_.insert(id, secret);
            return id;
        }

        /** @brief Names device number @p k of @p a on @p c (logged in as @p a), listed and with a signed prekey and one-time prekeys. */
        bool bindDevice(ProtocolClient& c, Account& a, int k, QString* why = nullptr) {
            while (a.devices.size() <= k) a.devices << newDevice();
            const QString id = a.devices.at(k);

            if (!a.listed.contains(id) && !ensureListed(a, id, why)) return false;
            Frame f;
            QString state = hello(c, a, id, &f);
            if (state != QLatin1String("linked")) {
                if (why) *why = QStringLiteral("hello: ") + state;
                return false;
            }
            noteList(a, f.payload);
            c.deviceId = id;

            if (!a.withSpk.contains(id)) {
                QJsonArray opks;
                for (int i = 0; i < 5; ++i)
                    opks.append(QJsonObject{ {"keyId", QString::number(100 + i)}, {"publicKey", randomB64(crypto_scalarmult_BYTES)} });
                c.send(MAGIC_PREKEY_UPLOAD, { {"spk", signedPrekey(c, a, id, 7000)}, {"opks", opks}, {"replace", true} });
                c.send(MAGIC_DEVICE_LIST_FETCH, { {"userId", a.userId} });
                if (!c.await(MAGIC_DEVICE_LIST_FETCH_RESPONSE, &f)) {
                    if (why) *why = QStringLiteral("no list after the prekeys");
                    return false;
                }
                a.withSpk.insert(id);
            }
            return true;
        }

        /**
         * @brief After @p c started @p a over with new identity keys (DM_KEY_UPLOAD reset, @p a holding the new ones), its device is
         *        the first and only one: publishes the list of that one device, so it is linked again. @return The error, empty when done.
         */
        QString relistAfterReset(ProtocolClient& c, Account& a) {
            const QString error = publish(c, signedList(c, a, 1, { c.deviceId }));
            if (!error.isEmpty()) return error;
            a.version = 1;
            a.listed = { c.deviceId };
            a.keeper = c.deviceId;
            return QString();
        }

        /** @brief Logs @p a in on @p c and binds device @p k. */
        bool connect(ProtocolClient& c, Account& a, int k, QString* why = nullptr) {
            if (!login(c, a)) {
                if (why) *why = QStringLiteral("login");
                return false;
            }
            return bindDevice(c, a, k, why);
        }

        /** @brief The devices a message must carry a key for: listed, with a signed prekey; but @p except. */
        static QStringList reachable(const Account& a, const QString& except = {}) {
            QStringList out;
            for (const QString& id : a.listed)
                if (a.withSpk.contains(id) && id != except) out << id;
            out.sort();
            return out;
        }

        static QJsonObject keyEntry(const QString& deviceId, bool own) {
            return { {"deviceId", deviceId}, {"own", own}, {"ratchetKey", randomB64(crypto_scalarmult_BYTES)},
                     {"prevChain", QStringLiteral("0")}, {"msgNum", QStringLiteral("1")}, {"nonce", randomB64(24)},
                     {"ciphertext", randomB64(48)} };
        }

        /**
         * @brief A send to @p to on another server, keyed to their reachable devices and the sender's other ones.
         * @param server The other server, 64 hex digits.
         * @param bodyTag The body's ciphertext (base64), so a case can tell its message apart.
         * @param sendId Set to the send's id, base64.
         */
        static QJsonObject remoteMessage(const Account& from, const QString& fromDevice, const QString& server, const Account& to,
                                         const QString& bodyTag, QString* sendId = nullptr) {
            QJsonArray keys;
            for (const QString& d : reachable(to)) keys.append(keyEntry(d, false));
            for (const QString& d : reachable(from, fromDevice)) keys.append(keyEntry(d, true));
            const QString id = randomB64(16);
            if (sendId) *sendId = id;
            return { {"toServer", server}, {"toUserId", to.userId}, {"sendId", id},
                     {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
                     {"body", QJsonObject{ {"ciphertext", bodyTag}, {"nonce", randomB64(24)} }}, {"keys", keys},
                     {"listVersion", QString::number(to.version)}, {"ownListVersion", QString::number(from.version)} };
        }

        /** @brief A request to one device of @p to on another server; with the first message when @p first is given. */
        static QJsonObject remoteRequest(const QString& server, const QString& toUserId, const QString& toDeviceId, bool device,
                                         const QJsonObject& first = {}) {
            QJsonObject r{ {"toServer", server}, {"toUserId", toUserId}, {"toDeviceId", toDeviceId}, {"device", device},
                           {"ephemeralPublicKey", randomB64(crypto_scalarmult_BYTES)}, {"spkKeyId", QStringLiteral("7000")},
                           {"ephemeral", false} };
            if (!first.isEmpty()) r.insert("first", first);
            return r;
        }

        /** @brief The first message of a request, as remoteMessage() keys it: {sendId, timestamp, body, keys, listVersion, ownListVersion}. */
        static QJsonObject firstMessage(const Account& from, const QString& fromDevice, const Account& to, const QString& bodyTag,
                                        QString* sendId) {
            QJsonObject m = remoteMessage(from, fromDevice, QString(), to, bodyTag, sendId);
            m.remove("toServer");
            m.remove("toUserId");
            return m;
        }

        /** @brief Publishes a list with one more device of @p a, so its list version moves on. */
        bool addDevice(Account& a, QString* added = nullptr) {
            const QString id = newDevice();
            if (added) *added = id;
            return ensureListed(a, id);
        }

    private:
        static QString deviceIdOf(const QByteArray& devicePub) {
            const QByteArray input = QByteArrayLiteral("SynapSYS/dm/device-id/v1") + devicePub;
            QByteArray out(16, 0);
            crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), static_cast<size_t>(out.size()),
                               reinterpret_cast<const unsigned char*>(input.constData()), static_cast<unsigned long long>(input.size()),
                               nullptr, 0);
            return QString::fromLatin1(out.toHex());
        }

        static QByteArray devicePubOf(const QByteArray& secret) {
            QByteArray pub(crypto_sign_PUBLICKEYBYTES, 0);
            crypto_sign_ed25519_sk_to_pk(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<const unsigned char*>(secret.constData()));
            return pub;
        }

        static QByteArray signWith(const QByteArray& priv, const QByteArray& message) {
            QByteArray sig(crypto_sign_BYTES, 0);
            crypto_sign_detached(reinterpret_cast<unsigned char*>(sig.data()), nullptr,
                                 reinterpret_cast<const unsigned char*>(message.constData()), message.size(),
                                 reinterpret_cast<const unsigned char*>(priv.constData()));
            return sig;
        }

        QJsonObject signedList(const ProtocolClient& on, const Account& a, quint32 version, QStringList ids) const {
            ids.sort();
            QList<QByteArray> raw;
            for (const QString& id : ids) raw << id.toLatin1();
            const QByteArray sig = signWith(a.signPriv, network::deviceListMessage(on.serverIdentityKey(), a.userId.toUtf8(), version, raw));
            return { {"version", static_cast<qint64>(version)}, {"devices", QJsonArray::fromStringList(ids)},
                     {"signature", QString::fromLatin1(sig.toBase64())} };
        }

        QJsonObject signedPrekey(const ProtocolClient& on, const Account& a, const QString& deviceId, qint64 keyId) const {
            const QByteArray pub = QByteArray::fromBase64(randomB64(crypto_scalarmult_BYTES).toLatin1());
            const QByteArray sig = signWith(a.signPriv, network::signedPrekeyMessage(on.serverIdentityKey(), a.userId.toUtf8(),
                                                                                    deviceId.toLatin1(), keyId, pub));
            return { {"keyId", QString::number(keyId)}, {"publicKey", QString::fromLatin1(pub.toBase64())},
                     {"signature", QString::fromLatin1(sig.toBase64())}, {"createdAtMs", QString::number(QDateTime::currentMSecsSinceEpoch())} };
        }

        static void noteList(Account& a, const QJsonObject& payload) {
            if (!payload.contains("listVersion")) return;
            a.version = static_cast<quint32>(payload.value("listVersion").toInteger());
            a.listed.clear();
            for (const QJsonValue& v : payload.value("devices").toArray()) a.listed << v.toString();
        }

        QString hello(ProtocolClient& c, const Account& a, const QString& deviceId, Frame* out) {
            const QByteArray secret = deviceKeys_.value(deviceId);
            const QByteArray sig = signWith(secret, network::deviceHelloMessage(c.serverIdentityKey(), a.userId.toLatin1(),
                                                                                deviceId.toLatin1(), c.deviceNonce));
            c.send(MAGIC_DEVICE_HELLO, { {"deviceId", deviceId}, {"devicePub", QString::fromLatin1(devicePubOf(secret).toBase64())},
                                         {"signature", QString::fromLatin1(sig.toBase64())} });
            c.deviceNonce.clear();
            Frame f;
            if (!c.await(MAGIC_DEVICE_HELLO_RESPONSE, &f)) return {};
            if (out) *out = f;
            return f.status == 0 ? f.payload.value("state").toString() : f.payload.value("error").toString();
        }

        QString publish(ProtocolClient& c, const QJsonObject& list) {
            for (int attempt = 0; attempt < 20; ++attempt) {
                c.send(MAGIC_DEVICE_LIST_PUBLISH, list);
                Frame f;
                if (!c.await(MAGIC_DEVICE_LIST_PUBLISH_RESPONSE, &f)) return QStringLiteral("NO_ANSWER");
                if (f.status == 0) return {};
                const QString error = f.payload.value("error").toString();
                if (error != QLatin1String("RATE_LIMITED")) return error;
                QTest::qWait(600);
            }
            return QStringLiteral("RATE_LIMITED");
        }

        bool ensureListed(Account& a, const QString& deviceId, QString* why = nullptr) {
            const auto failed = [&](const QString& reason) {
                if (why) *why = reason;
                return false;
            };

            ProtocolClient h;
            Frame f;
            if (!login(h, a)) return failed(QStringLiteral("keeper login"));
            h.setMailboxAcks(false);

            const QString state = hello(h, a, a.keeper, &f);
            if (state == QLatin1String("first")) {
                h.send(MAGIC_DM_KEY_UPLOAD, { {"publicKey", a.dhHex}, {"signPublicKey", QString::fromLatin1(a.signPub.toBase64())} });
                const QString error = publish(h, signedList(h, a, 1, { a.keeper }));
                if (!error.isEmpty()) return failed(QStringLiteral("first list: ") + error);
                a.version = 1;
                a.listed = { a.keeper };
            } else if (state == QLatin1String("linked")) {
                noteList(a, f.payload);
            } else {
                return failed(QStringLiteral("keeper hello: ") + state);
            }

            if (!a.listed.contains(deviceId)) {
                QStringList next = a.listed;
                next << deviceId;
                const QString error = publish(h, signedList(h, a, a.version + 1, next));
                if (!error.isEmpty()) return failed(QStringLiteral("list +1: ") + error);
                a.version += 1;
                next.sort();
                a.listed = next;
            }
            h.close();
            return true;
        }

        quint16 port_;
        std::function<bool(ProtocolClient&)> ownerLogin_;
        QHash<QString, QByteArray> deviceKeys_;
    };

}
