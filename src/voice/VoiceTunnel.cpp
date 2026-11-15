#include "VoiceTunnel.h"

#include <QCryptographicHash>
#include <QHostAddress>
#include <QJsonValue>
#include <QRandomGenerator>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <cstring>

using synapsys::voice::VoiceTunnel;

namespace {
    /** @brief How long a closing connection may take to send what it still holds. */
    constexpr int kCloseTimeoutMs = 3000;

    /** @brief The longest query value or header line home mode passes on, and the most header lines it reads. */
    constexpr int kMaxValueChars = 256;
    constexpr int kMaxHeaderLines = 64;

    /** @brief The most a home-mode data frame from the home server may carry, decoded. */
    constexpr int kMaxHomeFrameBytes = 64 * 1024;

    /** @brief Query parameters of LiveKit's own that home mode passes on (SDK 1.12.2's join and resume, nothing about the device). */
    bool keptParameter(const QByteArray& key) {
        static const QList<QByteArray> kKept{ "protocol", "client_protocol", "auto_subscribe", "adaptive_stream", "capabilities",
                                              "reconnect", "sid", "reconnect_reason", "sdk", "version" };
        return kKept.contains(key);
    }

    /** @brief Headers a WebSocket upgrade (and /rtc/validate) needs; every other is dropped (User-Agent, Origin ...). */
    bool keptHeader(const QByteArray& lowerName) {
        static const QList<QByteArray> kKept{ "authorization", "upgrade", "connection", "sec-websocket-key", "sec-websocket-version",
                                              "sec-websocket-extensions", "sec-websocket-protocol", "accept" };
        return kKept.contains(lowerName);
    }

    /** @return Whether every byte of @p v is in @p allowed or a letter or digit, and there is at least one. */
    bool plain(const QByteArray& v, const char* allowed) {
        if (v.isEmpty()) return false;
        for (const char c : v) {
            const bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
            if (!alnum && !std::strchr(allowed, c)) return false;
        }
        return true;
    }

    /** @return Whether @p value may go with @p key: sdk a bare name, version a bare number, the rest URL-safe. */
    bool keptValue(const QByteArray& key, const QByteArray& value) {
        if (value.size() > kMaxValueChars) return false;
        if (key == "sdk") {
            if (value.size() > 16 || !plain(value, "_")) return false;
            for (const char c : value)
                if (c >= '0' && c <= '9') return false;
            return true;
        }
        if (key == "version") {
            if (value.size() > 16) return false;
            for (const char c : value)
                if (!((c >= '0' && c <= '9') || c == '.')) return false;
            return !value.isEmpty();
        }
        return value.isEmpty() || plain(value, "-._~%+,");
    }

    const QByteArray kNotFound = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
}

VoiceTunnel::VoiceTunnel(QObject* parent) : QObject(parent) {}

VoiceTunnel::~VoiceTunnel() {
    close();
}

QString VoiceTunnel::open(const QUrl& upstream, const QList<QByteArray>& pins) {
    close();
    if (upstream.scheme() != QLatin1String("wss") || upstream.host().isEmpty() || pins.isEmpty()) return {};

    upstream_ = upstream;
    pins_ = pins;

    // 16 random bytes, in the path the SDK is given.
    QByteArray secret(16, Qt::Uninitialized);
    QRandomGenerator::system()->generate(secret.begin(), secret.end());
    token_ = secret.toHex();

    // Only this machine can reach it; the SDK is the one meant to.
    server_ = new QTcpServer(this);
    server_->setMaxPendingConnections(kMaxConnections);
    connect(server_, &QTcpServer::newConnection, this, &VoiceTunnel::accept);
    if (!server_->listen(QHostAddress::LocalHost, 0)) {
        close();
        return {};
    }
    return QStringLiteral("ws://127.0.0.1:%1/%2").arg(server_->serverPort()).arg(QString::fromLatin1(token_));
}

QString VoiceTunnel::openHome(const QString& callId, HomeSender send) {
    close();
    if (callId.isEmpty() || !send) return {};

    homeCall_ = callId;
    send_ = std::move(send);
    nextConn_ = 1;

    QByteArray secret(16, Qt::Uninitialized);
    QRandomGenerator::system()->generate(secret.begin(), secret.end());
    token_ = secret.toHex();

    server_ = new QTcpServer(this);
    server_->setMaxPendingConnections(kMaxConnections);
    connect(server_, &QTcpServer::newConnection, this, &VoiceTunnel::accept);
    if (!server_->listen(QHostAddress::LocalHost, 0)) {
        close();
        return {};
    }
    return QStringLiteral("ws://127.0.0.1:%1/%2").arg(server_->serverPort()).arg(QString::fromLatin1(token_));
}

void VoiceTunnel::close() {
    while (!links_.isEmpty()) {
        Link* link = links_.first();

        // Aborting a socket says "disconnected" at once, which would drop (and free) the link under this loop:
        // what listens is cut off first.
        for (QAbstractSocket* socket : { static_cast<QAbstractSocket*>(link->local.data()),
                                         static_cast<QAbstractSocket*>(link->remote.data()) }) {
            if (!socket) continue;
            disconnect(socket, nullptr, this, nullptr);
            socket->abort();
        }
        drop(link);
    }
    if (server_) {
        server_->close();
        server_->deleteLater();
        server_ = nullptr;
    }
    pins_.clear();
    token_.clear();
    homeCall_.clear();
    send_ = nullptr;
}

bool VoiceTunnel::isOpen() const {
    return server_ && server_->isListening();
}

QByteArray VoiceTunnel::hostHeader(const QUrl& url) {
    QByteArray host = url.host(QUrl::FullyEncoded).toLatin1();
    if (host.contains(':')) host = '[' + host + ']';
    const int port = url.port(443);
    if (port != 443) host += ':' + QByteArray::number(port);
    return host;
}

VoiceTunnel::HeadVerdict VoiceTunnel::homeHead(const QByteArray& head, const QByteArray& token, QByteArray* out) {
    if (token.isEmpty() || !head.endsWith("\r\n\r\n") || head.size() > kMaxHeadBytes || head.contains('\0')) return HeadVerdict::Drop;
    QList<QByteArray> lines = head.left(head.size() - 4).split('\n');
    for (QByteArray& line : lines) {
        if (line.endsWith('\r')) line.chop(1);
        if (line.contains('\r')) return HeadVerdict::Drop;
    }
    if (lines.size() > kMaxHeaderLines + 1) return HeadVerdict::Drop;

    // "GET /token/rtc?x HTTP/1.1", the token as the path's first segment, whole.
    const QList<QByteArray> request = lines.first().split(' ');
    if (request.size() != 3 || request[0] != "GET" || request[2] != "HTTP/1.1") return HeadVerdict::Drop;
    const QByteArray prefix = '/' + token;
    const QByteArray& target = request[1];
    if (!target.startsWith(prefix)) return HeadVerdict::Drop;
    const QByteArray rest = target.mid(prefix.size());
    if (!rest.isEmpty() && rest[0] != '/' && rest[0] != '?') return HeadVerdict::Drop;

    // Only the two paths of the protocol LiveKit speaks without packing the device into its request (/rtc/v1 does).
    const qsizetype mark = rest.indexOf('?');
    const QByteArray path = mark < 0 ? rest : rest.left(mark);
    if (path != "/rtc" && path != "/rtc/validate") return HeadVerdict::NotFound;

    // The query: LiveKit's own parameters, nothing about this device.
    QByteArrayList kept;
    if (mark >= 0) {
        for (const QByteArray& pair : rest.mid(mark + 1).split('&')) {
            const qsizetype eq = pair.indexOf('=');
            const QByteArray key = eq < 0 ? pair : pair.left(eq);
            const QByteArray value = eq < 0 ? QByteArray() : pair.mid(eq + 1);
            if (keptParameter(key) && keptValue(key, value)) kept.append(pair);
        }
    }

    QByteArray cleaned = "GET " + path + (kept.isEmpty() ? QByteArray() : '?' + kept.join('&')) + " HTTP/1.1\r\n";
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const QByteArray& line = lines[i];
        const qsizetype colon = line.indexOf(':');
        if (colon <= 0 || line.size() > kMaxValueChars * 32) continue;
        if (keptHeader(line.left(colon).trimmed().toLower())) cleaned += line + "\r\n";
    }
    *out = cleaned + "\r\n";
    return HeadVerdict::Pass;
}

QByteArray VoiceTunnel::rewriteHost(const QByteArray& head, const QByteArray& host, const QByteArray& token) {
    if (!head.startsWith("GET ") || !head.endsWith("\r\n\r\n")) return {};

    // The token is the path's first segment: "GET /token/rtc?x HTTP/1.1" goes on as "GET /rtc?x HTTP/1.1".
    qsizetype cut = -1;
    if (!token.isEmpty()) {
        const QByteArray prefix = '/' + token;
        const qsizetype after = 4 + prefix.size();
        if (!head.mid(4).startsWith(prefix) || after >= head.size()) return {};
        const char next = head[after];
        if (next != '/' && next != '?' && next != ' ') return {};
        cut = after;
    }

    // Every Host line goes; one with the real address follows the request line.
    QList<QByteArray> lines = head.left(head.size() - 4).split('\n');
    QByteArray out;
    for (int i = 0; i < lines.size(); ++i) {
        QByteArray line = lines[i];
        if (line.endsWith('\r')) line.chop(1);
        if (i == 0) {
            if (cut >= 0) {
                // What follows the token; a path that ends there is "/".
                const QByteArray rest = line.mid(cut);
                line = "GET " + (rest.startsWith('/') ? rest : '/' + rest);
            }
            out += line + "\r\nHost: " + host + "\r\n";
            continue;
        }
        if (line.left(5).toLower() == "host:") continue;
        out += line + "\r\n";
    }
    return out + "\r\n";
}

void VoiceTunnel::accept() {
    while (QTcpSocket* socket = server_->nextPendingConnection()) {
        if (!socket->peerAddress().isLoopback()) {
            socket->abort();
            socket->deleteLater();
            continue;
        }

        // Whoever has not shown the token yet does not count against kMaxConnections (fromLocal() counts those that
        // have); of the ones that have not, the oldest makes room, so the SDK is never kept out by others.
        int unchecked = 0;
        Link* oldest = nullptr;
        for (Link* other : std::as_const(links_)) {
            if (other->headDone) continue;
            ++unchecked;
            if (!oldest) oldest = other;
        }
        if (unchecked >= kMaxUnchecked && oldest) drop(oldest);

        auto* link = new Link;
        link->local = socket;
        socket->setParent(this);
        links_.append(link);

        // Head and checked certificate in time, or the connection goes.
        link->setup = new QTimer(this);
        link->setup->setSingleShot(true);
        connect(link->setup, &QTimer::timeout, this, [this, link] { drop(link); });
        link->setup->start(kSetupTimeoutMs);

        connect(socket, &QTcpSocket::readyRead, this, [this, link] { fromLocal(link); });
        connect(socket, &QTcpSocket::disconnected, this, [this, link] {
            fromLocal(link);
            drop(link);
        });
        connect(socket, &QTcpSocket::errorOccurred, this, [this, link] { drop(link); });

        // Home mode: no TLS to dial, the home server carries it.
        if (!homeCall_.isEmpty()) continue;

        auto* remote = new QSslSocket(this);
        link->remote = remote;
        remote->setProtocol(QSsl::TlsV1_2OrLater);

        // The pin is the trust: the chain and the name are not asked about, the certificate is (onEncrypted()).
        remote->setPeerVerifyMode(QSslSocket::QueryPeer);
        connect(remote, &QSslSocket::sslErrors, this, [this, link](const QList<QSslError>&) {
            if (link->remote && pinned(link->remote->peerCertificate())) link->remote->ignoreSslErrors();
        });
        connect(remote, &QSslSocket::encrypted, this, [this, link] { onEncrypted(link); });
        connect(remote, &QSslSocket::readyRead, this, [this, link] { fromRemote(link); });
        connect(remote, &QSslSocket::disconnected, this, [this, link] {
            fromRemote(link);
            drop(link);
        });
        connect(remote, &QSslSocket::errorOccurred, this, [this, link] { drop(link); });

        remote->connectToHostEncrypted(upstream_.host(), quint16(upstream_.port(443)));
    }
}

void VoiceTunnel::fromLocal(Link* link) {
    if (!links_.contains(link) || !link->local) return;
    const bool home = !homeCall_.isEmpty();
    if (!home && !link->remote) return;
    QByteArray data = link->local->readAll();

    // Home mode: the head is cleaned and opens a channel; what follows goes in data frames.
    if (home) {
        if (!link->headDone) {
            link->head += data;
            const qsizetype end = link->head.indexOf("\r\n\r\n");
            if (end < 0) {
                if (link->head.size() > kMaxHeadBytes) drop(link);
                return;
            }
            if (end + 4 > kMaxHeadBytes) {
                drop(link);
                return;
            }
            openHomeLink(link, end);
            return;
        }
        sendHome(link, data);
        return;
    }

    if (!link->headDone) {
        link->head += data;
        const qsizetype end = link->head.indexOf("\r\n\r\n");
        if (end < 0) {
            if (link->head.size() > kMaxHeadBytes) drop(link);
            return;
        }
        if (end + 4 > kMaxHeadBytes) {
            drop(link);
            return;
        }

        // Not a request with the token, or one too many: gone without an answer.
        const QByteArray head = rewriteHost(link->head.left(end + 4), hostHeader(upstream_), token_);
        int open = 0;
        for (const Link* other : std::as_const(links_))
            if (other != link && other->headDone) ++open;
        if (head.isEmpty() || open >= kMaxConnections) {
            drop(link);
            return;
        }
        data = head + link->head.mid(end + 4);
        link->head.clear();
        link->headDone = true;
    }

    link->toRemote += data;
    if (link->toRemote.size() > kMaxPendingBytes) {
        drop(link);
        return;
    }

    // Nothing goes out before the certificate was checked.
    if (!link->trusted) return;
    link->remote->write(link->toRemote);
    link->toRemote.clear();
    if (link->remote->bytesToWrite() > kMaxPendingBytes) drop(link);
    else link->setup->stop();
}

void VoiceTunnel::openHomeLink(Link* link, qsizetype headEnd) {
    QByteArray head;
    const HeadVerdict verdict = homeHead(link->head.left(headEnd + 4), token_, &head);
    if (verdict == HeadVerdict::Drop) {
        drop(link);
        return;
    }

    // Ours, but a path that never leaves this machine: the SDK falls back to /rtc at once.
    if (verdict == HeadVerdict::NotFound) {
        link->headDone = true;
        link->local->write(kNotFound);
        drop(link);
        return;
    }

    // One too many: gone without an answer, as in the TLS mode.
    QList<int> taken;
    for (const Link* other : std::as_const(links_))
        if (other != link && other->conn) taken.append(other->conn);
    if (taken.size() >= kMaxConnections) {
        drop(link);
        return;
    }
    int conn = nextConn_;
    while (taken.contains(conn)) conn = conn % kMaxConnections + 1;
    nextConn_ = conn % kMaxConnections + 1;

    const QByteArray rest = link->head.mid(headEnd + 4);
    link->head.clear();
    link->headDone = true;
    link->trusted = true;
    link->conn = conn;
    link->setup->stop();
    if (send_) {
        send_(QJsonObject{ {"callId", homeCall_}, {"conn", conn}, {"op", QStringLiteral("open")},
                           {"data", QString::fromLatin1(head.toBase64())} });
    }
    if (!rest.isEmpty()) sendHome(link, rest);
}

void VoiceTunnel::sendHome(Link* link, const QByteArray& data) {
    if (!link->conn || !send_) return;
    for (qsizetype at = 0; at < data.size(); at += kHomeChunkBytes) {
        const QByteArray chunk = data.mid(at, kHomeChunkBytes);
        send_(QJsonObject{ {"callId", homeCall_}, {"conn", link->conn}, {"op", QStringLiteral("data")},
                           {"data", QString::fromLatin1(chunk.toBase64())} });
    }
}

void VoiceTunnel::fromHome(const QJsonObject& frame) {
    if (homeCall_.isEmpty() || frame.value("callId").toString() != homeCall_) return;
    const int conn = frame.value("conn").toInt(0);
    if (conn < 1 || conn > kMaxConnections) return;
    Link* link = nullptr;
    for (Link* l : std::as_const(links_))
        if (l->conn == conn) link = l;
    if (!link || !link->local) return;

    const QString op = frame.value("op").toString();
    if (op == QLatin1String("close")) {
        link->homeClosed = true;
        drop(link);
        return;
    }
    if (op != QLatin1String("data")) return;

    // Strict base64 of a sane size, or the connection goes: whatever sent it is not speaking the protocol.
    const QByteArray encoded = frame.value("data").toString().toLatin1();
    const auto decoded = QByteArray::fromBase64Encoding(encoded, QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.size() > kMaxHomeFrameBytes) {
        drop(link);
        return;
    }
    link->local->write(decoded.decoded);
    if (link->local->bytesToWrite() > kMaxPendingBytes) drop(link);
}

void VoiceTunnel::onEncrypted(Link* link) {
    if (!link->remote) return;

    if (!pinned(link->remote->peerCertificate())) {
        link->remote->abort();
        drop(link);
        emit certificateRefused();
        return;
    }

    link->trusted = true;
    fromLocal(link);
}

void VoiceTunnel::fromRemote(Link* link) {
    if (!link->trusted || !link->local || !link->remote) return;
    link->local->write(link->remote->readAll());
    if (link->local->bytesToWrite() > kMaxPendingBytes) drop(link);
}

void VoiceTunnel::drop(Link* link) {
    if (!links_.contains(link)) return;

    // Home mode: the other end hears of it, unless it was the one that closed.
    if (link->conn && !link->homeClosed && send_)
        send_(QJsonObject{ {"callId", homeCall_}, {"conn", link->conn}, {"op", QStringLiteral("close")} });

    // Whatever came from one side still reaches the other, then both close.
    for (QAbstractSocket* socket : { static_cast<QAbstractSocket*>(link->local.data()),
                                     static_cast<QAbstractSocket*>(link->remote.data()) }) {
        if (!socket) continue;
        disconnect(socket, nullptr, this, nullptr);
        if (socket->state() == QAbstractSocket::ConnectedState && socket->bytesToWrite() > 0) {
            socket->disconnectFromHost();
            QTimer::singleShot(kCloseTimeoutMs, socket, &QAbstractSocket::abort);
            connect(socket, &QAbstractSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(kCloseTimeoutMs + 100, socket, &QObject::deleteLater);
        } else {
            socket->abort();
            socket->deleteLater();
        }
    }

    links_.removeOne(link);
    link->setup->stop();
    link->setup->deleteLater();
    delete link;
}

bool VoiceTunnel::pinned(const QSslCertificate& certificate) const {
    return !certificate.isNull() && pins_.contains(certificate.digest(QCryptographicHash::Sha256));
}
