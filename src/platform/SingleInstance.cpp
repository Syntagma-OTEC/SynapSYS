/**
 * @file SingleInstance.cpp
 * @brief Implementation of SingleInstance.h.
 * @author SashexSRB
 */

#include "SingleInstance.h"

#include "AppPaths.h"

#include <sodium.h>

#include <QDebug>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QTimer>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#endif

namespace synapsys::utils {

namespace {
    /** @brief A Unix socket path longer than this does not fit sockaddr_un everywhere. */
    constexpr int kMaxSocketPath = 100;

    /** @brief A link longer than this is not one (ContactLink::kMaxChars). */
    constexpr int kMaxLinkChars = 400;

    /** @brief A connection that says nothing for this long is closed. */
    constexpr int kIdleMs = 3000;

    bool isLink(const QString& text) {
        return text.size() <= kMaxLinkChars && text.startsWith(QLatin1String("synapsys://"), Qt::CaseInsensitive);
    }

    /** @return The first @p bytes bytes of BLAKE2b over @p text, as hex. */
    QString hashed(const QString& text, int bytes) {
        const QByteArray utf8 = text.toUtf8();
        QByteArray out(bytes, '\0');
        crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), static_cast<size_t>(out.size()),
                           reinterpret_cast<const unsigned char*>(utf8.constData()), static_cast<unsigned long long>(utf8.size()),
                           nullptr, 0);
        return QString::fromLatin1(out.toHex());
    }

#if defined(Q_OS_WIN)
    /** @return This user's SID as text; the domain and name if it cannot be read. */
    QString userTag() {
        QString sid;
        HANDLE token = nullptr;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
            DWORD size = 0;
            GetTokenInformation(token, TokenUser, nullptr, 0, &size);
            if (size > 0) {
                QByteArray buffer(static_cast<int>(size), '\0');
                if (GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
                    LPWSTR text = nullptr;
                    if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &text)) {
                        sid = QString::fromWCharArray(text);
                        LocalFree(text);
                    }
                }
            }
            CloseHandle(token);
        }
        if (!sid.isEmpty()) return sid;
        return qEnvironmentVariable("USERDOMAIN") + QLatin1Char('\\') + qEnvironmentVariable("USERNAME");
    }
#endif
}

SingleInstance::SingleInstance(QObject* parent) : QObject(parent) {}

SingleInstance::~SingleInstance() {
    if (server_) server_->close();
}

QString SingleInstance::serverName() {
    const QString dir = QDir::cleanPath(appDataDir());

#if defined(Q_OS_UNIX)
    // In this user's runtime folder ($XDG_RUNTIME_DIR, or the 0700 one Qt makes for this user), never the shared
    // temp folder: nobody else can sit on the name first. One per profile, named after its data folder.
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty()) return {};
    const QString base = QDir::cleanPath(runtime);
    const QString path = base + QStringLiteral("/synapsys-") + hashed(dir, 16) + QStringLiteral(".sock");
    if (path.toUtf8().size() <= kMaxSocketPath) return path;

    // A long runtime path: a shorter name in the same folder, else no channel at all.
    const QString shorter = base + QStringLiteral("/sy-") + hashed(dir, 8);
    return shorter.toUtf8().size() <= kMaxSocketPath ? shorter : QString();
#else
    // A named pipe: one per user (the SID in the hashed name) and profile; only this user may open it
    // (QLocalServer::UserAccessOption).
    return QStringLiteral("synapsys-client-") + hashed(userTag() + QLatin1Char('\n') + dir, 16);
#endif
}

QStringList SingleInstance::linksFrom(const QStringList& arguments) {
    QStringList out;
    for (const QString& a : arguments) {
        if (out.size() >= kMaxLinks) break;
        const QString t = a.trimmed();
        if (isLink(t)) out << t;
    }
    return out;
}

bool SingleInstance::listen() {
    if (server_) return server_->isListening();

    // This process holds the lock file: a socket left by one that crashed is its to clear.
    const QString name = serverName();
    if (name.isEmpty()) {
        qWarning() << "SingleInstance: no private folder for the channel; links are not handed over";
        return false;
    }
    QLocalServer::removeServer(name);

    server_ = new QLocalServer(this);
    server_->setSocketOptions(QLocalServer::UserAccessOption);
    server_->setMaxPendingConnections(4);
    connect(server_, &QLocalServer::newConnection, this, &SingleInstance::onConnection);
    if (!server_->listen(name)) {
        qWarning() << "SingleInstance: could not listen:" << server_->errorString();
        return false;
    }
    return true;
}

void SingleInstance::onConnection() {
    while (QLocalSocket* socket = server_->nextPendingConnection()) {
        buffers_.insert(socket, QByteArray());

        // Read as it comes; all of it once the other end has written and gone.
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] { read(socket, false); });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket] { read(socket, true); });

        // One that says nothing goes after a while; none is kept for long.
        QTimer::singleShot(kIdleMs, socket, [socket] { socket->abort(); });
    }
}

void SingleInstance::read(QLocalSocket* socket, bool finished) {
    const auto it = buffers_.find(socket);
    if (it == buffers_.end()) return;

    it->append(socket->readAll());
    if (it->size() > kMaxBytes) {
        buffers_.erase(it);
        socket->abort();
        socket->deleteLater();
        return;
    }
    if (!finished) return;

    // One link a line, read only as a link; the rest is nothing.
    const QByteArray all = std::move(*it);
    buffers_.erase(it);
    socket->deleteLater();

    int handed = 0;
    for (const QByteArray& line : all.split('\n')) {
        if (handed >= kMaxLinks) break;
        const QString text = QString::fromUtf8(line).trimmed();
        if (!isLink(text)) continue;
        ++handed;
        emit linkReceived(text);
    }
}

bool SingleInstance::handOver(const QStringList& links, int timeoutMs) {
    const QString name = serverName();
    if (name.isEmpty()) return false;

    // Read and write: on Windows a write-only pipe socket drops as its write completes, reported as unwritten.
    QLocalSocket socket;
    socket.connectToServer(name);
    if (!socket.waitForConnected(timeoutMs)) return false;

    QByteArray out;
    for (const QString& link : linksFrom(links)) out += link.toUtf8() + '\n';
    socket.write(out);
    if (!socket.waitForBytesWritten(timeoutMs)) return false;
    socket.disconnectFromServer();
    if (socket.state() != QLocalSocket::UnconnectedState) socket.waitForDisconnected(timeoutMs);
    return true;
}

}
