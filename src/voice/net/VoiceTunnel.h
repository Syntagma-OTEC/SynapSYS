#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QUrl>

#include <functional>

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
     *
     * Home mode (17g-4, openHome()): a DM call hosted by a linked server. There
     * is no upstream to dial: each connection the SDK makes becomes one channel
     * of PLEXUS_CALL_TUNNEL frames to the home server (conn 1 to 4), which
     * carries it over the link to the host's LiveKit. The request head is
     * cleaned here first (homeHead()), so neither server ever sees what the SDK
     * says about this device: only GET /rtc and /rtc/validate go, with an
     * allowlist of query parameters and headers; /rtc/v1 and any other path
     * are answered 404 here and never sent. The token the SDK holds is a
     * placeholder: the host puts in a real one per connection.
     */
    class VoiceTunnel : public QObject {
        Q_OBJECT

    public:
        static constexpr int kMaxConnections = 4;
        static constexpr int kMaxUnchecked = 8;  ///< Connections whose head was not read yet: the oldest goes for a new one.
        static constexpr int kMaxHeadBytes = 16 * 1024;
        static constexpr qint64 kMaxPendingBytes = 4 * 1024 * 1024;
        static constexpr int kSetupTimeoutMs = 10'000;

        /** @brief The most bytes one home-mode data frame carries: 48 KiB once base64 encoded. */
        static constexpr int kHomeChunkBytes = 36 * 1024;

        /** @brief Where a home-mode frame goes: PLEXUS_CALL_TUNNEL's body, {callId, conn, op, data?}. */
        using HomeSender = std::function<void(const QJsonObject&)>;

        /** @brief What becomes of a request head in home mode. */
        enum class HeadVerdict {
            Pass,       ///< Cleaned and sent on.
            NotFound,   ///< The tunnel's token, but a path that never leaves: answered 404 here.
            Drop        ///< Not the SDK's (no token, not a GET, not HTTP/1.1): closed without a word.
        };

        explicit VoiceTunnel(QObject* parent = nullptr);
        ~VoiceTunnel() override;

        /**
         * @brief Starts a tunnel to @p upstream (wss://host[:port]) that trusts only @p pins.
         * @param pins SHA-256 of each certificate (DER) to accept; must not be empty.
         * @return The ws://127.0.0.1:port/token address to give the SDK in its place; empty when it could not start.
         */
        QString open(const QUrl& upstream, const QList<QByteArray>& pins);

        /**
         * @brief Starts a home-mode tunnel for the call @p callId hosted by a linked server (see the class).
         * @param send Takes each frame for the home server; never called after close() or silence().
         * @return The ws://127.0.0.1:port/token address to give the SDK; empty when it could not start.
         */
        QString openHome(const QString& callId, HomeSender send);

        /** @brief A PLEXUS_CALL_TUNNEL frame from the home server: data for, or the close of, one connection. */
        void fromHome(const QJsonObject& frame);

        /** @return The call a home-mode tunnel is open for; empty otherwise. */
        QString homeCall() const { return homeCall_; }

        /** @brief Drops every connection and stops listening; in home mode the home server is told of each. */
        void close();

        /** @brief From now on nothing more goes to the home server (its connection, or the app, is going). */
        void silence() { send_ = nullptr; }

        bool isOpen() const;

        /** @return The Host line's value for @p url: host, and the port unless it is 443. */
        static QByteArray hostHeader(const QUrl& url);

        /**
         * @brief @p head (a request head, up to and including its blank line) with its Host line set to @p host.
         * @param token When not empty, the request's path must start with "/" and it, and loses it.
         * @return Empty when @p head is not a GET request head, or its path lacks @p token.
         */
        static QByteArray rewriteHost(const QByteArray& head, const QByteArray& host, const QByteArray& token = {});

        /**
         * @brief Cleans a request head for home mode.
         *
         * Passes only "GET /<token>/rtc" and "GET /<token>/rtc/validate" over HTTP/1.1, without the token; of the query
         * only LiveKit's own parameters (protocol, auto_subscribe, the resume's sid ...), never os, os_version,
         * device_model, and sdk or version only as a bare name and number; of the headers only those a WebSocket
         * upgrade needs and Authorization (the placeholder). No Host line: the host sets its own.
         * @param out The cleaned head, up to and including its blank line, when Pass.
         */
        static HeadVerdict homeHead(const QByteArray& head, const QByteArray& token, QByteArray* out);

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
            int conn = 0;            ///< Home mode: its channel number, once open.
            bool homeClosed = false; ///< Home mode: the home server closed it, nothing to tell it.
        };

        void accept();
        void fromLocal(Link* link);
        /** @brief Home mode: the head of @p link is complete in its buffer; sent on, answered 404, or dropped. */
        void openHomeLink(Link* link, qsizetype headEnd);
        void sendHome(Link* link, const QByteArray& data);
        void fromRemote(Link* link);
        void onEncrypted(Link* link);
        void drop(Link* link);
        bool pinned(const QSslCertificate& certificate) const;

        QTcpServer* server_ = nullptr;
        QUrl upstream_;
        QList<QByteArray> pins_;
        QByteArray token_;      ///< The first path segment of the address the SDK was given.
        QList<Link*> links_;
        QString homeCall_;      ///< Home mode: the call's id; empty in the pinned TLS mode.
        HomeSender send_;
        int nextConn_ = 1;      ///< Home mode: channel numbers go round, so a late frame rarely meets a new one.
    };

}
