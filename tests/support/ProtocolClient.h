/**
 * @file ProtocolClient.h
 * @brief Speaks the wire protocol directly, so tests can assert what the server replies.
 *
 * Deliberately not SocketManager. That class drags in MessageController, the
 * message model and a QListView, and it interprets replies before a test can
 * see them. This does the handshake and the framing and hands back exactly what
 * arrived, which is the thing under test.
 *
 * Frames that were not asked for are kept rather than discarded. The server
 * pushes rosters, broadcasts and relayed messages whenever it likes, so a test
 * waiting for a login response will routinely see a roster first, and will
 * often want to assert about it afterwards.
 */

#pragma once

#include "src/network/SecureLayer.h"
#include "src/network/SecureProtocol.h"

#include <sodium.h>

#include <QByteArray>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QTcpSocket>
#include <QThread>

namespace synapsys::test {

    class ProtocolClient {
    public:
        struct Frame {
            quint32     magic  = 0;
            quint8      status = 0;
            QJsonObject payload;
        };

        ~ProtocolClient() { close(); }

        /**
         * @brief Connects and completes the handshake, verifying the signature.
         * @param port Port the fixture's server is listening on.
         * @param error Set when this returns false.
         * @return false if the connection, the handshake or the signature failed.
         */
        bool open(quint16 port, QString* error) {
            // Retried, because a burst of disconnects can starve the server's
            // accept thread of ServerState::mutex for long enough that a new
            // connection is accepted by the kernel and then never picked up.
            // A real client retries too - that is what the reconnect backoff
            // is for - so a test that gave up on the first try would be
            // stricter than the product.
            for (int attempt = 0; attempt < 4; ++attempt) {
                if (attempt > 0) {
                    socket_.abort();
                    rx_.clear();
                    received_.clear();
                    QThread::msleep(500);
                }
                if (tryOpen(port, error)) return true;
            }
            return false;
        }

        /**
         * @brief Connects from @p address instead of the default loopback one.
         *
         * Any of 127.0.0.0/8 reaches the server, which keeps its per-address
         * budgets apart for each: a case that spends one does not spend the
         * suite's.
         */
        void setSourceAddress(const QHostAddress& address) { source_ = address; }

    private:
        bool tryOpen(quint16 port, QString* error) {
            // A new connection's roster is the one it is sent.
            roster_ = QJsonObject();
            if (!source_.isNull() && !socket_.bind(source_)) {
                *error = QStringLiteral("bind failed: %1").arg(socket_.errorString());
                return false;
            }
            socket_.connectToHost(QHostAddress::LocalHost, port);
            if (!socket_.waitForConnected(5000)) {
                *error = QStringLiteral("connect failed: %1").arg(socket_.errorString());
                return false;
            }

            nonce_.resize(32);
            randombytes_buf(nonce_.data(), nonce_.size());

            QJsonObject hello;
            hello["type"]   = "HANDSHAKE";
            hello["pubkey"] = QString::fromLatin1(layer_.getPublicKey().toBase64());
            hello["nonce"]  = QString::fromLatin1(nonce_.toBase64());
            socket_.write(QJsonDocument(hello).toJson(QJsonDocument::Compact));

            QByteArray plain;
            QElapsedTimer clock;
            clock.start();
            QJsonObject ack;
            while (clock.elapsed() < 8000) {
                if (!socket_.waitForReadyRead(500) && socket_.state() != QAbstractSocket::ConnectedState) {
                    plain.append(socket_.readAll());
                    *error = QStringLiteral("server closed during the handshake after %1 byte(s): %2")
                                 .arg(plain.size()).arg(QString::fromUtf8(plain.left(200)));
                    return false;
                }
                plain.append(socket_.readAll());

                const QJsonDocument doc = QJsonDocument::fromJson(plain);
                if (!doc.isObject()) continue;
                ack = doc.object();
                break;
            }

            if (ack.value("type").toString() == QLatin1String("SERVER_FULL")) {
                *error = QStringLiteral("server refused: at capacity");
                return false;
            }
            if (ack.value("type").toString() != QLatin1String("HANDSHAKE_OK")) {
                *error = QStringLiteral("no HANDSHAKE_OK, got: %1")
                             .arg(QString::fromUtf8(QJsonDocument(ack).toJson(QJsonDocument::Compact)));
                return false;
            }

            if (ack.value("proto").toInt(-1) != static_cast<int>(network::kProtocolVersion)) {
                *error = QStringLiteral("server speaks protocol %1").arg(ack.value("proto").toInt(-1));
                return false;
            }
            serverPub_ = QByteArray::fromBase64(ack.value("pubkey").toString().toLatin1());
            try {
                layer_.deriveSessionKey(serverPub_);
            } catch (const std::exception& e) {
                *error = QStringLiteral("key agreement failed: %1").arg(e.what());
                return false;
            }

            // Who the server is comes inside the session, and its signature
            // over this handshake proves the key is shared with it.
            send(MAGIC_SERVER_INFO_REQUEST, {});
            Frame info;
            if (!await(MAGIC_SERVER_INFO, &info, 8000)) {
                *error = QStringLiteral("no MAGIC_SERVER_INFO after the handshake");
                return false;
            }
            identityKey_ = QByteArray::fromBase64(info.payload.value("identityKey").toString().toLatin1());
            serverName_  = info.payload.value("serverName").toString();
            codesArmed_  = info.payload.value("apoptosis").toObject().value("armed").toBool(false);
            iconB64_     = info.payload.value("icon").toString();
            lastSignature_ = QByteArray::fromBase64(info.payload.value("signature").toString().toLatin1());

            if (!verifySignature(lastSignature_)) {
                *error = QStringLiteral("server identity signature did not verify");
                return false;
            }
            return true;
        }

    public:
        /**
         * @brief Whether mailbox rows are acknowledged as they arrive, as the app does.
         *
         * On by default, so rows do not pile up for the test accounts from one
         * case to the next; off for a case about what is not acknowledged.
         */
        void setMailboxAcks(bool on) { mailboxAcks_ = on; }

        /** @brief The device this connection named (DEVICE_HELLO, linked), empty before; see ProtocolCase::bindDevice(). */
        QString deviceId;

        /**
         * @brief The nonce the next DEVICE_HELLO signs, as the last login, resume or HELLO answer handed it out.
         *
         * Kept as the app keeps it; a test that replays one sets it back itself.
         */
        QByteArray deviceNonce;

        /** @brief The account the last successful login answer named, decimal; what a HELLO signs for. */
        QString loggedInUserId;

        /** @brief Encrypts and sends one request. */
        void send(quint32 magic, const QJsonObject& payload) {
            const QByteArray plain = QJsonDocument(payload).toJson(QJsonDocument::Compact);
            const QByteArray packet = layer_.sealFrame(magic, 0, plain);
            lastSent_ = packet;
            socket_.write(packet);
            socket_.flush();
        }

        /** @brief The last frame send() put on the wire, for replay and tamper tests. */
        QByteArray lastSent() const { return lastSent_; }

        /**
         * @brief Seals a frame without sending it, so a test can alter it first.
         * @param magic Protocol identifier.
         * @param plain Body to seal.
         * @return The frame as send() would have written it.
         */
        QByteArray layerSealForTest(quint32 magic, const QByteArray& plain) {
            return layer_.sealFrame(magic, 0, plain);
        }

        /**
         * @brief Writes bytes to the socket exactly as given, bypassing the layer.
         *
         * For tests that need to be a bad peer: a replayed frame, a tampered
         * header, a frame that was never sealed.
         *
         * @param bytes What to write.
         */
        void sendRaw(const QByteArray& bytes) {
            socket_.write(bytes);
            socket_.flush();
        }

        /**
         * @brief Waits for a frame with this magic, keeping any others that arrive.
         * @param magic What to wait for.
         * @param out Receives the frame.
         * @param timeoutMs How long to wait.
         * @return false if it did not arrive in time.
         */
        bool await(quint32 magic, Frame* out, int timeoutMs = 8000) {
            for (int i = 0; i < received_.size(); ++i) {
                if (received_[i].magic == magic) {
                    if (out) *out = received_[i];
                    received_.removeAt(i);
                    return true;
                }
            }

            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < timeoutMs) {
                if (!pump(200)) {
                    if (socket_.state() != QAbstractSocket::ConnectedState) return false;
                    continue;
                }
                for (int i = 0; i < received_.size(); ++i) {
                    if (received_[i].magic == magic) {
                        if (out) *out = received_[i];
                        received_.removeAt(i);
                        return true;
                    }
                }
            }
            return false;
        }

        /** @brief Collects everything that arrives in the next @p quietMs. */
        QVector<Frame> collect(int quietMs = 700) {
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < quietMs) pump(100);

            QVector<Frame> all = received_;
            received_.clear();
            return all;
        }

        /** @brief True if a frame with this magic is already buffered. */
        bool sawAny(quint32 magic) const {
            for (const Frame& f : received_) if (f.magic == magic) return true;
            return false;
        }

        void forget() { received_.clear(); }

        /**
         * @brief Reads whatever is waiting without blocking and keeps it, as await() would: a client a test leaves idle while
         *        pushes keep coming still drains its socket, so the server never gives up on it as a peer that stopped reading.
         */
        void drain() { pump(0); }


        bool connected() const { return socket_.state() == QAbstractSocket::ConnectedState; }

        /**
         * @brief The roster as the client would hold it: the last full one, every change since applied.
         *
         * Kept whatever forget() drops; empty until the first full roster.
         */
        QJsonObject roster() const { return roster_; }

        /** @brief Moved on by every roster or change folded into roster(). */
        int rosterVersion() const { return rosterVersion_; }

        /**
         * @brief Waits until the roster, as the client would hold it, changes.
         * @return false if nothing came within @p timeoutMs.
         */
        bool awaitRosterChange(int timeoutMs = 8000) {
            const int before = rosterVersion_;
            QElapsedTimer clock;
            clock.start();
            while (rosterVersion_ == before && clock.elapsed() < timeoutMs) pump(50);
            return rosterVersion_ != before;
        }

        /**
         * @brief Pins the kernel's receive buffer for this socket.
         *
         * For the case that plays a peer which has stopped reading. Left to
         * itself the kernel grows the buffer as the socket is read, by
         * megabytes on loopback, so how much a silent peer can absorb before
         * the server notices would depend on what it read before falling
         * silent. Pinned, it is a known amount. Kept above the loopback
         * segment size, or the window would never reopen once it closed.
         *
         * @param bytes The buffer to ask for; the kernel doubles it.
         */
        void pinReceiveBuffer(int bytes) {
            socket_.setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, bytes);
        }

        /** @brief What the socket looks like right now, for a failing case to report. */
        QString describe() const {
            return QStringLiteral("state %1, %2 bytes buffered, %3 frames received, %4 bytes unparsed")
                .arg(int(socket_.state())).arg(socket_.bytesAvailable()).arg(received_.size()).arg(rx_.size());
        }

        /** @brief Waits for the server to hang up. Used by the kick and ban cases. */
        bool awaitDisconnect(int timeoutMs = 8000) {
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < timeoutMs) {
                if (socket_.state() != QAbstractSocket::ConnectedState) return true;
                pump(100);
            }
            return socket_.state() != QAbstractSocket::ConnectedState;
        }

        void close() {
            if (socket_.state() == QAbstractSocket::UnconnectedState) return;

            socket_.disconnectFromHost();

            // Only wait if it did not go immediately. disconnectFromHost()
            // completes synchronously when there is nothing buffered, and
            // waitForDisconnected() on an already closed socket warns.
            if (socket_.state() != QAbstractSocket::UnconnectedState)
                socket_.waitForDisconnected(1000);
        }

        QByteArray serverIdentityKey() const { return identityKey_; }
        QString    serverName()        const { return serverName_; }
        bool       codesArmed()        const { return codesArmed_; }
        QByteArray serverSignature()   const { return lastSignature_; }
        QString    serverIconBase64()  const { return iconB64_; }

    private:
        bool verifySignature(const QByteArray& signature) const {
            QByteArray iconHash;
            const QByteArray iconBytes = iconB64_.isEmpty()
                ? QByteArray() : QByteArray::fromBase64(iconB64_.toLatin1());
            if (!iconBytes.isEmpty()) {
                iconHash.resize(crypto_generichash_BYTES);
                crypto_generichash(reinterpret_cast<unsigned char*>(iconHash.data()), iconHash.size(),
                                   reinterpret_cast<const unsigned char*>(iconBytes.constData()),
                                   iconBytes.size(), nullptr, 0);
            }

            const QByteArray signed_ = network::handshakeTranscript(
                nonce_, layer_.getPublicKey(), serverPub_, serverName_.toUtf8(), iconHash);
            return identityKey_.size() == crypto_sign_PUBLICKEYBYTES
                && signature.size() == crypto_sign_BYTES
                && crypto_sign_verify_detached(
                       reinterpret_cast<const unsigned char*>(signature.constData()),
                       reinterpret_cast<const unsigned char*>(signed_.constData()), signed_.size(),
                       reinterpret_cast<const unsigned char*>(identityKey_.constData())) == 0;
        }

        /** @brief Keeps roster_ as the client does: a full roster replaces it, a change is applied to it. */
        void foldRoster(const Frame& frame) {
            if (frame.magic == MAGIC_USER_LIST_UPDATE) {
                roster_ = frame.payload;
                ++rosterVersion_;
                return;
            }
            if (frame.magic != MAGIC_USER_LIST_DELTA || roster_.isEmpty()) return;

            QSet<QString> replaced;
            for (const QJsonValue& v : frame.payload.value("removed").toArray()) replaced.insert(v.toString());
            for (const QJsonValue& v : frame.payload.value("changed").toArray()) replaced.insert(v.toObject().value("userId").toString());

            QJsonArray active, inactive;
            for (const QJsonValue& v : roster_.value("activeUsers").toArray())
                if (!replaced.contains(v.toObject().value("userId").toString())) active.append(v);
            for (const QJsonValue& v : roster_.value("inactiveUsers").toArray())
                if (!replaced.contains(v.toObject().value("userId").toString())) inactive.append(v);
            for (const QJsonValue& v : frame.payload.value("changed").toArray()) {
                QJsonObject entry = v.toObject();
                const bool online = entry.value("online").toBool();
                entry.remove("online");
                (online ? active : inactive).append(entry);
            }

            roster_["activeUsers"] = active;
            roster_["inactiveUsers"] = inactive;
            ++rosterVersion_;
        }

        /** @brief Reads whatever is waiting and decodes every whole frame in it. */
        bool pump(int waitMs) {
            socket_.waitForReadyRead(waitMs);
            rx_.append(socket_.readAll());

            bool gotAny = false;
            quint64 messagesRow = 0, controlsRow = 0;
            network::SecureRequest req;
            int offset = 0, consumed = 0;
            while (network::SecureRequest::deserializeAt(rx_, offset, req, consumed)) {
                offset += consumed;

                Frame frame;
                try {
                    const QByteArray plain = layer_.openFrame(req);
                    // Known only once open: the magic and status are sealed too.
                    frame.magic  = req.header.magic;
                    frame.status = req.header.status;
                    frame.payload = QJsonDocument::fromJson(plain).object();
                } catch (const std::exception&) {
                    // Kept with an empty payload rather than dropped: a frame
                    // that will not decrypt is itself worth failing a test on.
                }
                foldRoster(frame);
                if ((frame.magic == MAGIC_LOGIN_RESPONSE || frame.magic == MAGIC_DEVICE_HELLO_RESPONSE)
                    && frame.payload.contains("deviceNonce"))
                    deviceNonce = QByteArray::fromBase64(frame.payload.value("deviceNonce").toString().toLatin1());
                if (frame.magic == MAGIC_LOGIN_RESPONSE && frame.status == 0)
                    loggedInUserId = frame.payload.value("user").toObject().value("userId").toString();
                if (const quint64 row = frame.payload.value("mailboxId").toString().toULongLong(); row != 0) {
                    quint64& highest = frame.payload.value("mailbox").toString() == QLatin1String("controls") ? controlsRow : messagesRow;
                    highest = qMax(highest, row);
                }
                received_.append(frame);
                gotAny = true;
            }
            if (offset > 0) rx_.remove(0, offset);

            // One acknowledgement for all a read brought, as the app coalesces them.
            if (mailboxAcks_ && (messagesRow != 0 || controlsRow != 0)) {
                QJsonObject ack;
                if (messagesRow != 0) ack["messages"] = QString::number(messagesRow);
                if (controlsRow != 0) ack["controls"] = QString::number(controlsRow);
                socket_.write(layer_.sealFrame(MAGIC_DM_MAILBOX_ACK, 0, QJsonDocument(ack).toJson(QJsonDocument::Compact)));
            }
            return gotAny;
        }

        QTcpSocket socket_;
        QHostAddress source_;
        QJsonObject roster_;
        int rosterVersion_ = 0;
        network::SecureLayer layer_;
        QByteArray nonce_;
        QByteArray serverPub_;
        QByteArray identityKey_;
        QByteArray lastSignature_;
        QString    serverName_;
        bool       codesArmed_ = false;
        QString    iconB64_;
        QByteArray rx_;
        QByteArray lastSent_;
        QVector<Frame> received_;
        bool       mailboxAcks_ = true;
    };

}
