/**
 * @file FakeKlipy.h
 * @brief A stand-in for KLIPY's API, so the server's GIF proxy can be tested.
 *
 * Plain HTTP on localhost, on a thread of its own: the protocol test blocks
 * on its socket while waiting for answers, and a server living on that same
 * thread would never get to reply.
 *
 * It answers the way KLIPY does in the parts the proxy relies on: results in
 * the {result, data: {data, has_next}} envelope, a sponsored item among them,
 * files under file.{hd,md,sm,xs}.gif, and a bad key as a 404 with result false.
 * One result points at a host that is not the API's, which the proxy has to
 * drop rather than ever fetch.
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>

namespace synapsys::test {

    class FakeKlipy {
    public:
        static constexpr const char* kKey = "test-key";

        FakeKlipy() {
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

        ~FakeKlipy() {
            QMetaObject::invokeMethod(&server_, [this] { server_.close(); }, Qt::BlockingQueuedConnection);
            thread_.quit();
            thread_.wait();
        }

        /** @return The base URL to configure as KLIPY_API_BASE. */
        QString base() const { return QStringLiteral("http://127.0.0.1:%1/api/v1").arg(port_); }

        /** @return Every path and query asked for so far. */
        QStringList requests() {
            QMutexLocker lock(&mutex_);
            return requests_;
        }

        /** @brief The smallest GIF there is, a single pixel, marked so each file is told apart. */
        static QByteArray gif(const QByteArray& tag) {
            return QByteArray("GIF89a\x01\0\x01\0\x80\0\0\0\0\0\xFF\xFF\xFF", 19)
                 + QByteArray("\x21\xFE", 2) + char(tag.size()) + tag + '\0'
                 + QByteArray("\x2C\0\0\0\0\x01\0\x01\0\0\x02\x02\x44\x01\0\x3B", 16);
        }

    private:
        QJsonObject file(const QString& name, int w, int h, qint64 size, const QString& host = {}) const {
            const QString origin = host.isEmpty() ? QStringLiteral("http://127.0.0.1:%1").arg(port_) : host;
            return QJsonObject{ {"gif", QJsonObject{ {"url", origin + "/media/" + name + ".gif"},
                                                    {"width", w}, {"height", h}, {"size", size} }} };
        }

        QJsonObject item(const QString& slug, const QString& title, const QString& host = {}) const {
            return QJsonObject{
                {"id", 1000 + int(qHash(slug) % 1000)}, {"slug", slug}, {"title", title}, {"type", "gif"},
                {"file", QJsonObject{
                    {"hd", file(slug + "-hd", 640, 480, 900000, host)},
                    {"md", file(slug + "-md", 320, 240, 300000, host)},
                    {"sm", file(slug + "-sm", 160, 120, 60000, host)},
                    {"xs", file(slug + "-xs", 80, 60, 20000, host)} }}
            };
        }

        QByteArray answer(const QString& target, QByteArray* type, int* status) {
            const QUrl url(target);
            const QString path = url.path();
            *type = "application/json";
            *status = 200;

            if (path.startsWith(QLatin1String("/media/"))) {
                *type = "image/gif";
                return gif(path.mid(7).toLatin1());
            }
            const QString prefix = QStringLiteral("/api/v1/%1/gifs/").arg(QLatin1String(kKey));
            if (!path.startsWith(prefix)) {
                *status = 404;
                return R"({"result":false,"errors":{"message":["Invalid app key"]}})";
            }

            const QUrlQuery q(url);
            const QString query = q.queryItemValue(QStringLiteral("q"));
            QJsonArray items;
            items.append(item(query.isEmpty() ? QStringLiteral("trending-one") : query + QStringLiteral("-one"), "First"));
            items.append(QJsonObject{ {"type", "ad"}, {"slug", "buy-now"}, {"file", QJsonObject{}} });
            items.append(item(query.isEmpty() ? QStringLiteral("trending-two") : query + QStringLiteral("-two"), "Second"));
            items.append(item(QStringLiteral("elsewhere"), "Off host", QStringLiteral("http://127.0.0.2:1")));
            const QJsonObject body{ {"result", true}, {"data", QJsonObject{
                {"data", items}, {"current_page", q.queryItemValue("page").toInt()}, {"per_page", 24}, {"has_next", true} }} };
            return QJsonDocument(body).toJson(QJsonDocument::Compact);
        }

        void serve(QTcpSocket* s) {
            QObject::connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            QObject::connect(s, &QTcpSocket::readyRead, s, [this, s] {
                QByteArray& buffer = buffers_[s];
                buffer += s->readAll();
                if (!buffer.contains("\r\n\r\n")) return;
                const QList<QByteArray> line = buffer.left(buffer.indexOf("\r\n")).split(' ');
                buffers_.remove(s);
                const QString target = line.size() > 1 ? QString::fromLatin1(line[1]) : QString();
                {
                    QMutexLocker lock(&mutex_);
                    requests_ << target;
                }
                QByteArray type;
                int status = 200;
                const QByteArray body = answer(target, &type, &status);
                s->write("HTTP/1.1 " + QByteArray::number(status) + (status == 200 ? " OK" : " Not Found")
                         + "\r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size())
                         + "\r\nConnection: close\r\n\r\n" + body);
                s->disconnectFromHost();
            });
        }

        QThread thread_;
        QTcpServer server_;
        quint16 port_ = 0;
        QMutex mutex_;
        QStringList requests_;
        QHash<QTcpSocket*, QByteArray> buffers_;
    };

}
