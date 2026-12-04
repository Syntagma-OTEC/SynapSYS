/**
 * @file PlexusFixture.h
 * @brief More servers beside a part's own, and a link peer played by the test itself (Plexus links, 17g-1).
 *
 * ExtraServer is one more real server on databases of its own, with its owner
 * past the one-time password, for cases that link servers with each other.
 *
 * FakeLinkPeer plays another server on a link from the dialing end: its own
 * Ed25519 identity, the SecureLayer handshake, the server info, then
 * LINK_HELLO and LINK_CONFIRM, and from there any frame a test wants to send,
 * well formed or not. That is what lets a case look at the answering server's
 * side of the link exactly: what it takes, what it acknowledges, what it
 * refuses and when it cuts the connection. Live frames (17g-4, PLEXUS_LINK_LIVE)
 * are kept apart from the rest, and it can answer PINGs by itself, as a
 * server with a call live on the link must within seconds.
 */

#pragma once

#include "support/ProtocolClient.h"
#include "support/ServerFixture.h"

#include "src/shared/IdentityFingerprint.h"
#include "src/shared/SecureLayer.h"
#include "src/shared/SecureProtocol.h"
#include "src/shared/LoginCredential.h"

#include <sodium.h>

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QThread>

#include <functional>
#include <memory>

namespace synapsys::test {

    /**
     * @class ExtraServer
     * @brief One more server, its owner's password chosen.
     */
    class ExtraServer {
    public:
        /**
         * @brief Starts it with @p env over its .env and gets its owner past the one-time password.
         * @param why Set to the reason when it fails or the server is missing.
         * @return false when the server could not start or its owner not be bootstrapped.
         */
        bool start(const QHash<QString, QString>& env, QString* why) {
            // A name of its own: two linked servers that read alike lose their names for each other (17g-7).
            static int started = 0;
            QHash<QString, QString> named = env;
            if (!named.contains(QStringLiteral("SERVER_NAME"))) named.insert(QStringLiteral("SERVER_NAME"), QStringLiteral("Extra Server %1").arg(++started));
            fixture_.setExtraEnv(named);
            if (!fixture_.start(why)) return false;
            return bootstrapOwner(why);
        }

        /** @brief Opens @p c and logs the owner in. */
        bool loginOwner(ProtocolClient& c, QString* why) {
            QString error;
            if (!c.open(fixture_.port(), &error)) {
                if (why) *why = error;
                return false;
            }

            c.send(MAGIC_LOGIN, { {"username", QStringLiteral("admin")}, {"password", ownerPass_} });
            ProtocolClient::Frame answer;
            if (!c.await(MAGIC_LOGIN_RESPONSE, &answer)) {
                if (why) *why = QStringLiteral("no login answer");
                return false;
            }

            // Logins crowded: the salt, which asks for a proof of work, and the login again with it.
            if (answer.payload.value("error").toString() == QLatin1String("POW_REQUIRED")) {
                c.send(MAGIC_LOGIN_SALT, { {"username", QStringLiteral("admin")} });
                ProtocolClient::Frame salt;
                if (!c.await(MAGIC_LOGIN_SALT_RESPONSE, &salt)) return false;
                const QJsonObject pow = salt.payload.value("pow").toObject();
                const QByteArray nonce = synapsys::auth::solvePow(QByteArray::fromBase64(pow.value("challenge").toString().toLatin1()),
                                                                  pow.value("bits").toInt());
                c.send(MAGIC_LOGIN, { {"username", QStringLiteral("admin")}, {"password", ownerPass_},
                                      {"pow", QString::fromLatin1(nonce.toBase64())} });
                if (!c.await(MAGIC_LOGIN_RESPONSE, &answer)) return false;
            }

            if (answer.status != 0 && why) *why = answer.payload.value("error").toString();
            return answer.status == 0;
        }

        ServerFixture& fixture() { return fixture_; }
        quint16 port() const { return fixture_.port(); }

    private:
        bool bootstrapOwner(QString* why) {
            static const QRegularExpression pattern(QStringLiteral("one-time password: ([A-Z2-7-]+)"));
            const QRegularExpressionMatch m = pattern.match(fixture_.awaitOperatorSecrets(pattern));
            if (!m.hasMatch()) {
                *why = QStringLiteral("no owner one-time password in console-secrets.txt");
                return false;
            }

            ProtocolClient owner;
            QString error;
            if (!owner.open(fixture_.port(), &error)) {
                *why = error;
                return false;
            }

            owner.send(MAGIC_LOGIN_SALT, { {"username", QStringLiteral("admin")} });
            ProtocolClient::Frame f;
            if (!owner.await(MAGIC_LOGIN_SALT_RESPONSE, &f) || f.status != 0) {
                *why = QStringLiteral("no login salt for the owner");
                return false;
            }
            const QString credential = synapsys::auth::loginCredential(m.captured(1), f.payload.value("salt").toString(),
                                                                       owner.serverIdentityKey());

            owner.send(MAGIC_LOGIN, { {"username", QStringLiteral("admin")}, {"password", credential} });
            if (!owner.await(MAGIC_LOGIN_RESPONSE, &f) || f.status != 0) {
                *why = QStringLiteral("the owner's one-time login failed");
                return false;
            }

            const QString chosen = QString::fromLatin1(QCryptographicHash::hash("owner-chose-this", QCryptographicHash::Sha256).toHex());
            owner.send(MAGIC_UPDATE, { {"current", credential}, {"new", chosen} });
            if (!owner.await(MAGIC_UPDATE_RESPONSE, &f) || f.status != 0) {
                *why = QStringLiteral("the owner could not choose a password");
                return false;
            }

            ownerPass_ = chosen;
            return true;
        }

        ServerFixture fixture_;
        QString ownerPass_;
    };

    /**
     * @class FakeLinkPeer
     * @brief Another server on a link, as the test plays it: it dials.
     */
    class FakeLinkPeer {
    public:
        FakeLinkPeer() {
            publicKey_.resize(crypto_sign_PUBLICKEYBYTES);
            secretKey_.resize(crypto_sign_SECRETKEYBYTES);
            crypto_sign_keypair(reinterpret_cast<unsigned char*>(publicKey_.data()), reinterpret_cast<unsigned char*>(secretKey_.data()));
            epoch_ = random(16);
        }

        ~FakeLinkPeer() { close(); }

        QByteArray publicKey() const { return publicKey_; }
        QString fingerprint() const { return network::identityFingerprint(publicKey_); }

        /** @brief The epoch its hellos carry: a new one plays a peer that removed and added the link again. */
        void setEpoch(const QByteArray& epoch) { epoch_ = epoch; }

        /** @brief The features its hellos announce (17g-2: "dm/v1" beside "link/v1"); link/v1 alone by default. */
        void setFeatures(const QStringList& features) { features_ = features; }

        /** @brief An Ed25519 signature by this peer's own identity key, as its server would sign a head. */
        QByteArray signAsServer(const QByteArray& message) const { return sign(message); }

        /** @brief One item this peer received, read from its LINK_FRAME. */
        struct ReceivedItem {
            quint64 seq = 0;
            QString kind;
            QByteArray body;
        };

        /** @brief The items that arrive within @p quietMs, oldest first; acknowledged up to the last unless told not to. */
        QVector<ReceivedItem> takeItems(int quietMs, bool acknowledge = true) {
            QVector<ReceivedItem> out;
            for (const ProtocolClient::Frame& f : collect(quietMs)) {
                if (f.magic != MAGIC_PLEXUS_LINK_FRAME) continue;
                out.append(ReceivedItem{ static_cast<quint64>(f.payload.value("seq").toDouble()), f.payload.value("kind").toString(),
                                         QByteArray::fromBase64(f.payload.value("body").toString().toLatin1()) });
            }
            if (acknowledge && !out.isEmpty()) send(MAGIC_PLEXUS_LINK_ACK, { {"upTo", static_cast<double>(out.last().seq)} });
            return out;
        }

        /** @brief Waits up to @p timeoutMs for an item of @p kind, acknowledging what comes; the others are kept in @p others. */
        bool awaitItem(const QString& kind, ReceivedItem* out, int timeoutMs = 10000, QVector<ReceivedItem>* others = nullptr,
                       bool acknowledge = true) {
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < timeoutMs) {
                for (const ReceivedItem& item : takeItems(300, acknowledge)) {
                    if (item.kind == kind && out->kind.isEmpty()) *out = item;
                    else if (others) others->append(item);
                }
                if (!out->kind.isEmpty()) return true;
                if (!connected()) return false;
            }
            return false;
        }

        /** @brief Answers every PING as it arrives, while anything reads the connection (17g-4: a live call's link is cut after 15 silent seconds). */
        void setAutoPong(bool on) { autoPong_ = on; }

        /** @brief Reads the connection for @p ms, keeping what arrives; PINGs are answered with auto-pong on. */
        void service(int ms) {
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < ms && connected()) pump(50);
        }

        /** @brief Sends one live frame. */
        void sendLive(const QJsonObject& frame) { send(MAGIC_PLEXUS_LINK_LIVE, frame); }

        /** @brief Waits up to @p timeoutMs for a live frame @p wanted takes; the others stay. */
        bool awaitLive(const std::function<bool(const QJsonObject&)>& wanted, QJsonObject* out, int timeoutMs = 10000) {
            QElapsedTimer clock;
            clock.start();
            for (;;) {
                for (int i = 0; i < live_.size(); ++i) {
                    if (!wanted(live_[i])) continue;
                    if (out) *out = live_[i];
                    live_.removeAt(i);
                    return true;
                }
                if (clock.elapsed() >= timeoutMs) return false;
                if (!pump(100) && !connected()) return false;
            }
        }

        /** @brief Every live frame that arrives within @p quietMs, and those before. */
        QVector<QJsonObject> takeLive(int quietMs) {
            service(quietMs);
            QVector<QJsonObject> all = live_;
            live_.clear();
            return all;
        }

        /** @brief What its hellos say it takes in (limits), which the server paces its items to. */
        void setLimits(int itemsPerSecond, int mbPerMinute) {
            itemsPerSecond_ = itemsPerSecond;
            mbPerMinute_ = mbPerMinute;
        }

        /** @brief Connects, handshakes and asks who the server is. @return false with @p why on failure. */
        bool open(quint16 port, QString* why) {
            close();
            layer_ = std::make_unique<network::SecureLayer>(network::SecureLayer::Role::Client);
            rx_.clear();
            received_.clear();
            live_.clear();

            socket_.connectToHost(QHostAddress::LocalHost, port);
            if (!socket_.waitForConnected(5000)) {
                *why = QStringLiteral("connect failed: %1").arg(socket_.errorString());
                return false;
            }

            const QByteArray nonce = random(32);
            const QJsonObject handshake{ {"type", "HANDSHAKE"}, {"pubkey", QString::fromLatin1(layer_->getPublicKey().toBase64())},
                                         {"nonce", QString::fromLatin1(nonce.toBase64())} };
            socket_.write(QJsonDocument(handshake).toJson(QJsonDocument::Compact));

            QByteArray plain;
            QElapsedTimer clock;
            clock.start();
            QJsonObject ack;
            while (clock.elapsed() < 8000 && ack.isEmpty()) {
                socket_.waitForReadyRead(200);
                plain.append(socket_.readAll());
                const QJsonDocument doc = QJsonDocument::fromJson(plain);
                if (doc.isObject()) ack = doc.object();
            }
            if (ack.value("type").toString() != QLatin1String("HANDSHAKE_OK")) {
                *why = QStringLiteral("no HANDSHAKE_OK");
                return false;
            }
            layer_->deriveSessionKey(QByteArray::fromBase64(ack.value("pubkey").toString().toLatin1()));

            send(MAGIC_SERVER_INFO_REQUEST, {});
            ProtocolClient::Frame info;
            if (!await(MAGIC_SERVER_INFO, &info)) {
                *why = QStringLiteral("no server info");
                return false;
            }
            serverKey_ = QByteArray::fromBase64(info.payload.value("identityKey").toString().toLatin1());
            return serverKey_.size() == crypto_sign_PUBLICKEYBYTES;
        }

        /** @brief How the hello is signed: as a dialer must, not at all, or with bytes that are no signature. */
        enum class HelloSignature { Valid, Missing, Garbage };

        /**
         * @brief The hello as a dialer sends it, claiming @p claimedKey (its own unless given).
         *
         * Signed with this peer's own secret key, which is a valid signature
         * only for its own key: claiming another server's key, it cannot sign
         * for that one.
         */
        QJsonObject helloBody(const QByteArray& claimedKey = QByteArray(), HelloSignature how = HelloSignature::Valid) {
            helloNonce_ = random(32);
            const QByteArray claimed = claimedKey.isEmpty() ? publicKey_ : claimedKey;
            QJsonObject hello{
                {"serverKey", QString::fromLatin1(claimed.toBase64())},
                {"nonce", QString::fromLatin1(helloNonce_.toBase64())},
                {"linkVersions", QJsonArray{ 1, 1 }},
                {"features", QJsonArray::fromStringList(features_)},
                {"maxAttachmentMb", 25},
                {"epoch", QString::fromLatin1(epoch_.toBase64())},
                {"limits", QJsonObject{ {"itemsPerSecond", itemsPerSecond_}, {"mbPerMinute", mbPerMinute_} }},
            };

            if (how == HelloSignature::Valid)
                hello.insert("signature", QString::fromLatin1(
                    sign(network::plexusLinkMessage(claimed, serverKey_, helloNonce_, layer_->sessionBinding())).toBase64()));
            else if (how == HelloSignature::Garbage)
                hello.insert("signature", QString::fromLatin1(random(64).toBase64()));
            return hello;
        }

        /**
         * @brief Sends the hello, checks the answer's signature and confirms: the link is up on the other end after this.
         * @return false with @p why when the hello was not answered or its answer does not verify.
         */
        bool hello(QString* why) {
            send(MAGIC_PLEXUS_LINK_HELLO, helloBody());
            ProtocolClient::Frame answer;
            if (!await(MAGIC_PLEXUS_LINK_HELLO_RESPONSE, &answer)) {
                *why = connected() ? QStringLiteral("no hello answer") : QStringLiteral("closed on the hello");
                return false;
            }

            const QByteArray theirKey = QByteArray::fromBase64(answer.payload.value("serverKey").toString().toLatin1());
            const QByteArray theirNonce = QByteArray::fromBase64(answer.payload.value("nonce").toString().toLatin1());
            const QByteArray signature = QByteArray::fromBase64(answer.payload.value("signature").toString().toLatin1());
            const QByteArray binding = layer_->sessionBinding();
            if (theirKey != serverKey_
                || !verify(theirKey, signature, network::plexusLinkMessage(theirKey, publicKey_, helloNonce_, binding))) {
                *why = QStringLiteral("the hello answer does not verify");
                return false;
            }
            peerEpoch_ = QByteArray::fromBase64(answer.payload.value("epoch").toString().toLatin1());

            send(MAGIC_PLEXUS_LINK_CONFIRM,
                 { {"signature", QString::fromLatin1(sign(network::plexusLinkMessage(publicKey_, theirKey, theirNonce, binding)).toBase64())} });
            return true;
        }

        /** @brief One queued item, as a sender puts it on the wire. */
        void sendItem(quint64 seq, const QString& kind, const QByteArray& body, bool jump = false) {
            QJsonObject frame{ {"seq", static_cast<double>(seq)}, {"kind", kind}, {"body", QString::fromLatin1(body.toBase64())} };
            if (jump) frame.insert("jump", true);
            send(MAGIC_PLEXUS_LINK_FRAME, frame);
        }

        void send(quint32 magic, const QJsonObject& payload) {
            socket_.write(layer_->sealFrame(magic, 0, QJsonDocument(payload).toJson(QJsonDocument::Compact)));
            socket_.flush();
        }

        bool await(quint32 magic, ProtocolClient::Frame* out, int timeoutMs = 8000) {
            QElapsedTimer clock;
            clock.start();
            for (;;) {
                for (int i = 0; i < received_.size(); ++i) {
                    if (received_[i].magic == magic) {
                        if (out) *out = received_[i];
                        received_.removeAt(i);
                        return true;
                    }
                }
                if (clock.elapsed() >= timeoutMs) return false;
                if (!pump(100) && !connected()) return false;
            }
        }

        /** @brief Everything that arrives in the next @p quietMs. */
        QVector<ProtocolClient::Frame> collect(int quietMs) {
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < quietMs) pump(50);
            QVector<ProtocolClient::Frame> all = received_;
            received_.clear();
            return all;
        }

        bool awaitDisconnect(int timeoutMs = 8000) {
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < timeoutMs) {
                if (!connected()) return true;
                pump(100);
            }
            return !connected();
        }

        bool connected() const { return socket_.state() == QAbstractSocket::ConnectedState; }

        void close() {
            if (socket_.state() != QAbstractSocket::UnconnectedState) {
                socket_.abort();
            }
        }

        QByteArray serverKey() const { return serverKey_; }
        QByteArray peerEpoch() const { return peerEpoch_; }

    private:
        static QByteArray random(int n) {
            QByteArray out(n, '\0');
            randombytes_buf(out.data(), static_cast<size_t>(n));
            return out;
        }

        QByteArray sign(const QByteArray& message) const {
            QByteArray sig(crypto_sign_BYTES, '\0');
            crypto_sign_detached(reinterpret_cast<unsigned char*>(sig.data()), nullptr,
                                 reinterpret_cast<const unsigned char*>(message.constData()), message.size(),
                                 reinterpret_cast<const unsigned char*>(secretKey_.constData()));
            return sig;
        }

        static bool verify(const QByteArray& key, const QByteArray& sig, const QByteArray& message) {
            return key.size() == crypto_sign_PUBLICKEYBYTES && sig.size() == crypto_sign_BYTES
                && crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(sig.constData()),
                                               reinterpret_cast<const unsigned char*>(message.constData()), message.size(),
                                               reinterpret_cast<const unsigned char*>(key.constData())) == 0;
        }

        bool pump(int waitMs) {
            if (socket_.bytesAvailable() == 0) socket_.waitForReadyRead(waitMs);
            const QByteArray more = socket_.readAll();
            if (more.isEmpty()) return false;
            rx_.append(more);

            int offset = 0, consumed = 0;
            SecureRequest req;
            while (SecureRequest::deserializeAt(rx_, offset, req, consumed)) {
                offset += consumed;
                QByteArray plain;
                try {
                    plain = layer_->openFrame(req);
                } catch (const std::exception&) {
                    socket_.abort();
                    return false;
                }
                const QJsonObject payload = QJsonDocument::fromJson(plain).object();
                if (req.header.magic == MAGIC_PLEXUS_LINK_LIVE) {
                    live_.append(payload);
                    continue;
                }
                if (req.header.magic == MAGIC_PLEXUS_LINK_PING && autoPong_) {
                    send(MAGIC_PLEXUS_LINK_PONG, { {"nonce", payload.value("nonce")} });
                    continue;
                }
                received_.append(ProtocolClient::Frame{ req.header.magic, req.header.status, payload });
            }
            rx_.remove(0, offset);
            return true;
        }

        QByteArray publicKey_;
        QByteArray secretKey_;
        QByteArray epoch_;
        QStringList features_{ QStringLiteral("link/v1") };
        int itemsPerSecond_ = 50;
        int mbPerMinute_ = 64;
        QByteArray helloNonce_;
        QByteArray serverKey_;
        QByteArray peerEpoch_;
        std::unique_ptr<network::SecureLayer> layer_;
        QTcpSocket socket_;
        QByteArray rx_;
        QVector<ProtocolClient::Frame> received_;
        QVector<QJsonObject> live_;
        bool autoPong_ = false;
    };


    /** @brief A random server identity seed, base64, as SERVER_IDENTITY_SEED_B64 takes it. */
    inline QString freshSeed() {
        if (sodium_init() < 0) return QString();
        QByteArray seed(32, '\0');
        randombytes_buf(seed.data(), seed.size());
        return QString::fromLatin1(seed.toBase64());
    }

    /** @brief A server's fingerprint: the hex of its identity key's 32-byte hash. */
    inline QString fpOf(const QByteArray& key) {
        QByteArray out(32, '\0');
        crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), 32, reinterpret_cast<const unsigned char*>(key.constData()),
                           static_cast<unsigned long long>(key.size()), nullptr, 0);
        return QString::fromLatin1(out.toHex());
    }

    /** @brief Sends one request and waits for its answer; status 255 when none came or the connection is gone. */
    inline ProtocolClient::Frame ask(ProtocolClient& c, quint32 magic, quint32 answer, const QJsonObject& body, int timeoutMs = 15000) {
        ProtocolClient::Frame f;
        f.status = 255;
        if (!c.connected()) return f;
        c.send(magic, body);
        if (!c.await(answer, &f, timeoutMs)) f.status = 255;
        return f;
    }

    /** @brief Polls @p done every 250 ms until it holds or the time is up. */
    inline bool waitUntil(const std::function<bool()>& done, int timeoutMs = 20000) {
        QElapsedTimer clock;
        clock.start();
        do {
            if (done()) return true;
            QThread::msleep(250);
        } while (clock.elapsed() < timeoutMs);
        return false;
    }

    /** @brief The hub list's entry for @p hub, or empty. */
    inline QJsonObject listed(ProtocolClient& c, const QString& hub) {
        for (const QJsonValue& v : ask(c, MAGIC_HUB_LIST, MAGIC_HUB_LIST_RESPONSE, {}).payload.value("hubs").toArray())
            if (v.toObject().value("hub").toString() == hub) return v.toObject();
        return {};
    }

    /** @brief A server's own fingerprint from its Plexus page, asked until it comes: one just started, under load, can be slow. */
    inline QString ownFingerprint(ProtocolClient& c, int timeoutMs = 60000) {
        QElapsedTimer clock;
        clock.start();
        do {
            c.forget();
            c.send(MAGIC_PLEXUS_LINKS_FETCH, {});
            ProtocolClient::Frame f;
            const QString fp = c.await(MAGIC_PLEXUS_LINKS_FETCH_RESPONSE, &f, 5000) ? f.payload.value("ownFingerprint").toString() : QString();
            if (!fp.isEmpty()) return fp;
            QThread::msleep(300);
        } while (c.connected() && clock.elapsed() < timeoutMs);
        return {};
    }
}
