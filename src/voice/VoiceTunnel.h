#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QUrl>

class QSslCertificate;
class QSslSocket;
class QTcpServer;
class QTcpSocket;
class QTimer;

namespace synapsys::voice {

    /**
     * @class VoiceTunnel
     * @brief Carries the media server's signalling over TLS to a pinned certificate.
     *
     * The LiveKit SDK checks a wss:// certificate against the system's
     * authorities only, so a self-signed one (a LiveKit reached by IP address)
     * would fail, and a pin could not be enforced. With pins from the ticket
     * the SDK connects to this tunnel instead, a plain ws:// listener on
     * 127.0.0.1, and the tunnel opens the TLS connection itself: it accepts the
     * certificate whose SHA-256 is pinned and no other, whoever signed it, and
     * passes nothing on before that. Media goes beside it (encrypted by
     * WebRTC and the call's key); only signalling passes here.
     *
     * Each connection's first request head is read (at most kMaxHeadBytes) and
     * its Host line set to the real address, so a TLS front that routes by host
     * name finds LiveKit; after that bytes pass both ways untouched. At most
     * kMaxConnections at once, kMaxPendingBytes waiting either way.
     *
     * Another program on this machine can reach the port, so the address given
     * to the SDK has a random token as the first part of its path, which the
     * SDK keeps on its requests (/token/rtc). A request without it is dropped
     * unanswered and never counts against kMaxConnections; with it, the token
     * is taken off again before the request goes upstream.
     */
    class VoiceTunnel : public QObject {
        Q_OBJECT

    public:
        static constexpr int kMaxConnections = 4;
        static constexpr int kMaxUnchecked = 8;  ///< Connections whose head was not read yet: the oldest goes for a new one.
        static constexpr int kMaxHeadBytes = 16 * 1024;
        static constexpr qint64 kMaxPendingBytes = 4 * 1024 * 1024;
        static constexpr int kSetupTimeoutMs = 10'000;

        explicit VoiceTunnel(QObject* parent = nullptr);
        ~VoiceTunnel() override;

        /**
         * @brief Starts a tunnel to @p upstream (wss://host[:port]) that trusts only @p pins.
         * @param pins SHA-256 of each certificate (DER) to accept; must not be empty.
         * @return The ws://127.0.0.1:port/token address to give the SDK in its place; empty when it could not start.
         */
        QString open(const QUrl& upstream, const QList<QByteArray>& pins);

        /** @brief Drops every connection and stops listening. */
        void close();

        bool isOpen() const;

        /** @return The Host line's value for @p url: host, and the port unless it is 443. */
        static QByteArray hostHeader(const QUrl& url);

        /**
         * @brief @p head (a request head, up to and including its blank line) with its Host line set to @p host.
         * @param token When not empty, the request's path must start with "/" and it, and loses it.
         * @return Empty when @p head is not a GET request head, or its path lacks @p token.
         */
        static QByteArray rewriteHost(const QByteArray& head, const QByteArray& host, const QByteArray& token = {});

    signals:
        /** @brief The media server showed a certificate that is not pinned; nothing was sent to it. */
        void certificateRefused();

    private:
        struct Link {
            QPointer<QTcpSocket> local;
            QPointer<QSslSocket> remote;
            QTimer* setup = nullptr;
            QByteArray head;         ///< The request head, until it is complete.
            QByteArray toRemote;     ///< What waits for the checked TLS connection.
            bool headDone = false;
            bool trusted = false;    ///< The certificate was checked.
        };

        void accept();
        void fromLocal(Link* link);
        void fromRemote(Link* link);
        void onEncrypted(Link* link);
        void drop(Link* link);
        bool pinned(const QSslCertificate& certificate) const;

        QTcpServer* server_ = nullptr;
        QUrl upstream_;
        QList<QByteArray> pins_;
        QByteArray token_;      ///< The first path segment of the address the SDK was given.
        QList<Link*> links_;
    };

}
