#pragma once

#include <QByteArray>
#include <QHash>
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
     * room. Who is in which room is up to the case (admit()): no media ever
     * flows. Every call must carry an admin token for its room signed with
     * kSecret, or it gets 401, as from LiveKit; each one is recorded.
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
            call.authorized = claims.value("iss").toString() == QLatin1String(kKey) && video.value("roomAdmin").toBool()
                           && video.value("room").toString() == call.room;

            QMutexLocker lock(&mutex_);
            calls_.append(call);
            if (!call.authorized) {
                *status = 401;
                return R"({"code":"unauthenticated","msg":"invalid token"})";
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

        void serve(QTcpSocket* s) {
            QObject::connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            QObject::connect(s, &QTcpSocket::readyRead, s, [this, s] {
                QByteArray& buffer = buffers_[s];
                buffer += s->readAll();
                const int end = buffer.indexOf("\r\n\r\n");
                if (end < 0) return;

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
        QHash<QTcpSocket*, QByteArray> buffers_;
    };

}
