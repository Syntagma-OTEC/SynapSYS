#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QMutex>
#include <QSet>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>

namespace synapsys::test {

    /**
     * @class FakeLiveKit
     * @brief LiveKit's server API as the SynapSYS server uses it, on a local port, for the protocol cases.
     *
     * Answers GetParticipant, RemoveParticipant and UpdateParticipant like
     * LiveKit's Twirp API: 200 with a body, or 404 for someone not in the
     * room; ListParticipants with whoever is in it (17g-4); ListRooms with
     * every room someone is in (17g-4b). Who is in which room is up to the
     * case (admit()): no media ever flows. Every call must carry an admin
     * token for its room signed with kSecret (ListRooms: one that may list
     * rooms), or it gets 401, as from LiveKit; each one is recorded.
     *
     * A GET (17g-4: a signal connection a host opens for a member of a linked
     * server) is recorded head and all: /rtc/validate is answered 200 and
     * closed, a path with deny=1 is answered 401 and left open (as a server
     * that would read a next request on it), anything else gets 101 Switching
     * Protocols, and every byte that follows is sent straight back, so a case
     * sees both ways of a tunnel. Every byte any connection brought is kept
     * (received()), so a case sees what should never have arrived.
     */
    class FakeLiveKit {
    public:
        static constexpr const char* kKey = "APItestkey";
        static constexpr const char* kSecret = "test-secret-at-least-thirty-two-chars-long";

        /** @brief One server API call that reached it. */
        struct Call {
            QString method;
            QString room;
            QString identity;
            QJsonObject body;
            bool authorized = false;
        };

        FakeLiveKit() {
            thread_.start();
            server_.moveToThread(&thread_);
            QMetaObject::invokeMethod(&server_, [this] {
                server_.listen(QHostAddress::LocalHost, 0);
                port_ = server_.serverPort();
                QObject::connect(&server_, &QTcpServer::newConnection, &server_, [this] {
                    while (QTcpSocket* s = server_.nextPendingConnection()) serve(s);
                });
            }, Qt::BlockingQueuedConnection);
        }

        ~FakeLiveKit() {
            QMetaObject::invokeMethod(&server_, [this] { server_.close(); }, Qt::BlockingQueuedConnection);
            thread_.quit();
            thread_.wait();
        }

        /** @brief What clients would connect to; the server API is the same place over http. */
        QString url() const { return QStringLiteral("ws://127.0.0.1:%1").arg(port_); }

        /** @brief One signal connection's request head, as it reached LiveKit. */
        struct Upgrade {
            QString path;                     ///< With its query.
            QHash<QString, QString> headers;  ///< By lower-case name.
            QByteArray raw;
            QByteArray early;                 ///< What came behind the head before it was answered.
        };

        /** @return Every byte every connection brought so far, in the order read (the first 16 MiB). */
        QByteArray received() {
            QMutexLocker lock(&mutex_);
            return received_;
        }

        /** @return The signal connections' heads so far, oldest first. */
        QVector<Upgrade> upgrades() {
            QMutexLocker lock(&mutex_);
            return upgrades_;
        }

        void forgetUpgrades() {
            QMutexLocker lock(&mutex_);
            upgrades_.clear();
        }

        /** @brief Takes @p identity out of @p room, as if they had left. */
        void leave(const QString& room, const QString& identity) {
            QMutexLocker lock(&mutex_);
            present_.remove(room + QLatin1Char('/') + identity);
        }

        /** @brief Says @p identity is in @p room, as if they had connected with their ticket. */
        void admit(const QString& room, const QString& identity) {
            QMutexLocker lock(&mutex_);
            present_.insert(room + QLatin1Char('/') + identity);
        }

        /** @return Whether @p identity is in @p room now. */
        bool isIn(const QString& room, const QString& identity) {
            QMutexLocker lock(&mutex_);
            return present_.contains(room + QLatin1Char('/') + identity);
        }

        /** @return Every call so far. */
        QVector<Call> calls() {
            QMutexLocker lock(&mutex_);
            return calls_;
        }

        /** @return The calls of one method for one identity. */
        QVector<Call> callsOf(const QString& method, const QString& identity) {
            QVector<Call> out;
            for (const Call& c : calls())
                if (c.method == method && c.identity == identity) out.append(c);
            return out;
        }

        void forget() {
            QMutexLocker lock(&mutex_);
            calls_.clear();
        }

        /** @return The payload of a token, if it is signed with kSecret; empty otherwise. */
        static QJsonObject verified(const QString& token) {
            const QStringList parts = token.split(QLatin1Char('.'));
            if (parts.size() != 3) return {};
            const QByteArray mac = QMessageAuthenticationCode::hash((parts[0] + QLatin1Char('.') + parts[1]).toLatin1(),
                                                                    QByteArray(kSecret), QCryptographicHash::Sha256);
            if (mac.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals) != parts[2].toLatin1()) return {};
            return QJsonDocument::fromJson(QByteArray::fromBase64(parts[1].toLatin1(), QByteArray::Base64UrlEncoding)).object();
        }

    private:
        /** @return The answer to one call, and its status. */
        QByteArray answer(const QString& path, const QByteArray& authorization, const QByteArray& body, int* status) {
            static const QString prefix = QStringLiteral("/twirp/livekit.RoomService/");
            Call call;
            call.method = path.startsWith(prefix) ? path.mid(prefix.size()) : path;
            call.body = QJsonDocument::fromJson(body).object();
            call.room = call.body.value("room").toString();
            call.identity = call.body.value("identity").toString();

            // An admin token for this very room, or nothing.
            const QJsonObject claims = authorization.startsWith("Bearer ") ? verified(QString::fromLatin1(authorization.mid(7))) : QJsonObject{};
            const QJsonObject video = claims.value("video").toObject();
            const bool listing = call.method == QLatin1String("ListRooms");
            call.authorized = claims.value("iss").toString() == QLatin1String(kKey)
                           && (listing ? video.value("roomList").toBool()
                                       : video.value("roomAdmin").toBool() && video.value("room").toString() == call.room);

            QMutexLocker lock(&mutex_);
            calls_.append(call);
            if (!call.authorized) {
                *status = 401;
                return R"({"code":"unauthenticated","msg":"invalid token"})";
            }

            // Every room with someone in it, as LiveKit lists a room (its name among other fields).
            if (listing) {
                QSet<QString> names;
                for (const QString& who : present_) names.insert(who.left(who.indexOf(QLatin1Char('/'))));
                QJsonArray rooms;
                for (const QString& name : names) rooms.append(QJsonObject{ {"sid", "RM_" + name}, {"name", name}, {"emptyTimeout", 300} });
                *status = 200;
                return QJsonDocument(QJsonObject{ {"rooms", rooms} }).toJson(QJsonDocument::Compact);
            }

            // Everyone in the room.
            if (call.method == QLatin1String("ListParticipants")) {
                QJsonArray participants;
                const QString prefix = call.room + QLatin1Char('/');
                for (const QString& who : present_)
                    if (who.startsWith(prefix)) participants.append(QJsonObject{ {"identity", who.mid(prefix.size())} });
                *status = 200;
                return QJsonDocument(QJsonObject{ {"participants", participants} }).toJson(QJsonDocument::Compact);
            }

            const QString who = call.room + QLatin1Char('/') + call.identity;
            if (!present_.contains(who)) {
                *status = 404;
                return R"({"code":"not_found","msg":"participant not found"})";
            }
            if (call.method == QLatin1String("RemoveParticipant")) present_.remove(who);
            *status = 200;
            return QJsonDocument(QJsonObject{ {"identity", call.identity} }).toJson(QJsonDocument::Compact);
        }

        /** @brief A GET: recorded, then answered as a signal connection is (validate: 200 and closed; else 101, then an echo). */
        void upgrade(QTcpSocket* s, const QByteArray& head, const QByteArray& rest) {
            Upgrade u;
            u.raw = head;
            u.early = rest;
            const QList<QByteArray> lines = head.split('\n');
            const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
            u.path = first.size() > 1 ? QString::fromLatin1(first[1]) : QString();
            for (int i = 1; i < lines.size(); ++i) {
                const QByteArray line = lines[i].trimmed();
                const int colon = line.indexOf(':');
                if (colon > 0) u.headers.insert(QString::fromLatin1(line.left(colon).trimmed().toLower()), QString::fromLatin1(line.mid(colon + 1).trimmed()));
            }
            {
                QMutexLocker lock(&mutex_);
                upgrades_.append(u);
            }

            if (u.path.startsWith(QLatin1String("/rtc/validate"))) {
                s->write("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
                s->disconnectFromHost();
                return;
            }
            if (u.path.contains(QLatin1String("deny=1"))) {
                s->write("HTTP/1.1 401 Unauthorized\r\nContent-Length: 6\r\n\r\ndenied");
                if (!rest.isEmpty()) buffers_[s] = rest;
                return;
            }
            const QByteArray accept = QCryptographicHash::hash(u.headers.value(QStringLiteral("sec-websocket-key")).toLatin1()
                                                                   + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", QCryptographicHash::Sha1).toBase64();
            s->write("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + accept + "\r\n\r\n");
            echoing_.insert(s);
            if (!rest.isEmpty()) s->write(rest);
        }

        void serve(QTcpSocket* s) {
            QObject::connect(s, &QTcpSocket::disconnected, s, [this, s] {
                echoing_.remove(s);
                buffers_.remove(s);
                s->deleteLater();
            });
            QObject::connect(s, &QTcpSocket::readyRead, s, [this, s] {
                const QByteArray chunk = s->readAll();
                {
                    QMutexLocker lock(&mutex_);
                    if (received_.size() < 16 * 1024 * 1024) received_ += chunk;
                }

                // A signal connection after its 101: what comes goes straight back.
                if (echoing_.contains(s)) {
                    s->write(chunk);
                    return;
                }

                QByteArray& buffer = buffers_[s];
                buffer += chunk;
                const int end = buffer.indexOf("\r\n\r\n");
                if (end < 0) return;

                if (buffer.startsWith("GET ")) {
                    const QByteArray head = buffer.left(end + 4);
                    const QByteArray rest = buffer.mid(end + 4);
                    buffers_.remove(s);
                    upgrade(s, head, rest);
                    return;
                }

                // Headers, then exactly the body they announce.
                QByteArray authorization;
                qsizetype length = 0;
                const QList<QByteArray> lines = buffer.left(end).split('\n');
                for (const QByteArray& raw : lines) {
                    const QByteArray line = raw.trimmed();
                    const int colon = line.indexOf(':');
                    if (colon < 0) continue;
                    const QByteArray name = line.left(colon).trimmed().toLower();
                    if (name == "content-length") length = line.mid(colon + 1).trimmed().toLongLong();
                    if (name == "authorization") authorization = line.mid(colon + 1).trimmed();
                }
                if (buffer.size() < end + 4 + length) return;

                const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
                const QString path = first.size() > 1 ? QString::fromLatin1(first[1]) : QString();
                const QByteArray body = buffer.mid(end + 4, length);
                buffers_.remove(s);

                int status = 200;
                const QByteArray reply = answer(path, authorization, body, &status);
                s->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Type: application/json\r\nContent-Length: "
                         + QByteArray::number(reply.size()) + "\r\nConnection: close\r\n\r\n" + reply);
                s->disconnectFromHost();
            });
        }

        QThread thread_;
        QTcpServer server_;
        quint16 port_ = 0;
        QMutex mutex_;
        QSet<QString> present_;
        QVector<Call> calls_;
        QVector<Upgrade> upgrades_;
        QByteArray received_;
        QHash<QTcpSocket*, QByteArray> buffers_;
        QSet<QTcpSocket*> echoing_;
    };

}
