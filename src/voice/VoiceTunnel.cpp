#include "VoiceTunnel.h"

#include <QCryptographicHash>
#include <QHostAddress>
#include <QRandomGenerator>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

using synapsys::voice::VoiceTunnel;

namespace {
    /** @brief How long a closing connection may take to send what it still holds. */
    constexpr int kCloseTimeoutMs = 3000;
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

        connect(socket, &QTcpSocket::readyRead, this, [this, link] { fromLocal(link); });
        connect(socket, &QTcpSocket::disconnected, this, [this, link] {
            fromLocal(link);
            drop(link);
        });
        connect(socket, &QTcpSocket::errorOccurred, this, [this, link] { drop(link); });

        remote->connectToHostEncrypted(upstream_.host(), quint16(upstream_.port(443)));
    }
}

void VoiceTunnel::fromLocal(Link* link) {
    if (!link->local || !link->remote) return;
    QByteArray data = link->local->readAll();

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
