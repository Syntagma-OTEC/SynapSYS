/**
 * @file tst_voicetunnel.cpp
 * @brief The voice signalling tunnel: the Host line is set, a pinned certificate is trusted, any other gets nothing.
 */

#include <QtTest>

#include <QCryptographicHash>
#include <QSslCertificate>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpSocket>

#include "src/voice/VoiceTunnel.h"

using synapsys::voice::VoiceTunnel;

namespace {
    // A throwaway self-signed certificate for this test only.
    const char* kCertificate =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIBkDCCATWgAwIBAgIULVMISG9Zk4jf6kT/I6Ntj/qR6AcwCgYIKoZIzj0EAwIw\n"
    "HDEaMBgGA1UEAwwRdm9pY2UtdHVubmVsLXRlc3QwIBcNMjYxMDI5MDgzNjI2WhgP\n"
    "MjEyNjEwMDUwODM2MjZaMBwxGjAYBgNVBAMMEXZvaWNlLXR1bm5lbC10ZXN0MFkw\n"
    "EwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEzz208auZKzFWGRJkwVAEdgiGxOeRHpQ5\n"
    "oyRTrNxSWBQxcqpVO3kKjDo6KklNoii2kyiTXMaSPDwyaPhFyFc9bKNTMFEwHQYD\n"
    "VR0OBBYEFDA5IU49zmQuCWiK/FNhV1dGwQISMB8GA1UdIwQYMBaAFDA5IU49zmQu\n"
    "CWiK/FNhV1dGwQISMA8GA1UdEwEB/wQFMAMBAf8wCgYIKoZIzj0EAwIDSQAwRgIh\n"
    "AJhn6POFluAPr3Df7PbtfCc/t9W9dEWxGhwIMZ0f7kKPAiEAnVlApA+7NY0BSYk/\n"
    "AdKFjuVDRaqE6fbgdmmPpkJGI74=\n"
    "-----END CERTIFICATE-----\n";

    const char* kKey =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgJKGCfZZzYK9ytaCO\n"
    "pHBFbNX3iTn058ThqMv7E5CZHjGhRANCAATPPbTxq5krMVYZEmTBUAR2CIbE55Ee\n"
    "lDmjJFOs3FJYFDFyqlU7eQqMOjoqSU2iKLaTKJNcxpI8PDJo+EXIVz1s\n"
    "-----END PRIVATE KEY-----\n";

    const QByteArray kRequest = "GET /rtc?access_token=t HTTP/1.1\r\nHost: 127.0.0.1:1\r\nUpgrade: websocket\r\n\r\n";

    /** @return kRequest as the SDK sends it to @p local, the tunnel's address with its token path. */
    QByteArray requestTo(const QUrl& local) {
        return "GET " + local.path().toLatin1() + "/rtc?access_token=t HTTP/1.1\r\nHost: 127.0.0.1:1\r\nUpgrade: websocket\r\n\r\n";
    }
}

class TestVoiceTunnel : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void hostLineIsReplaced();
    void hostHeaderNamesThePort();
    void opensOnlyForPinnedTls();
    void pinnedCertificatePasses();
    void otherCertificateGetsNothing();
    void theTokenIsTakenOffAndRequiredFirst();
    void requestsWithoutTheTokenAreDroppedUncounted();
    void closingWithAConnectionOpenIsSafe();

private:
    /** @brief A TLS server with the test certificate; what it reads lands in @p got. */
    QSslServer* tlsServer(QByteArray* got, const QByteArray& answer);

    QSslCertificate certificate_;
    QSslKey key_;
};

void TestVoiceTunnel::initTestCase() {
    if (!QSslSocket::supportsSsl()) QSKIP("no TLS backend");
    certificate_ = QSslCertificate(QByteArray(kCertificate));
    key_ = QSslKey(QByteArray(kKey), QSsl::Ec);
    QVERIFY(!certificate_.isNull());
    QVERIFY(!key_.isNull());
}

void TestVoiceTunnel::hostLineIsReplaced() {
    const QByteArray out = VoiceTunnel::rewriteHost(kRequest, "media.example.org:7443");
    QCOMPARE(out, QByteArray("GET /rtc?access_token=t HTTP/1.1\r\nHost: media.example.org:7443\r\nUpgrade: websocket\r\n\r\n"));

    // Missing or written in another case, there is one afterwards all the same.
    QCOMPARE(VoiceTunnel::rewriteHost("GET / HTTP/1.1\r\n\r\n", "h"), QByteArray("GET / HTTP/1.1\r\nHost: h\r\n\r\n"));
    QCOMPARE(VoiceTunnel::rewriteHost("GET / HTTP/1.1\r\nhOsT: x\r\nHOST: y\r\n\r\n", "h"),
             QByteArray("GET / HTTP/1.1\r\nHost: h\r\n\r\n"));

    // Only a GET request's head.
    QVERIFY(VoiceTunnel::rewriteHost("POST / HTTP/1.1\r\n\r\n", "h").isEmpty());
    QVERIFY(VoiceTunnel::rewriteHost("GET / HTTP/1.1\r\n", "h").isEmpty());
}

void TestVoiceTunnel::hostHeaderNamesThePort() {
    QCOMPARE(VoiceTunnel::hostHeader(QUrl(QStringLiteral("wss://media.example.org"))), QByteArray("media.example.org"));
    QCOMPARE(VoiceTunnel::hostHeader(QUrl(QStringLiteral("wss://203.0.113.5:7443"))), QByteArray("203.0.113.5:7443"));
    QCOMPARE(VoiceTunnel::hostHeader(QUrl(QStringLiteral("wss://[2001:db8::1]:7443"))), QByteArray("[2001:db8::1]:7443"));
}

void TestVoiceTunnel::opensOnlyForPinnedTls() {
    VoiceTunnel tunnel;
    const QList<QByteArray> pin{ QByteArray(32, 'x') };
    QVERIFY(tunnel.open(QUrl(QStringLiteral("ws://127.0.0.1:1")), pin).isEmpty());
    QVERIFY(tunnel.open(QUrl(QStringLiteral("wss://127.0.0.1:1")), {}).isEmpty());
    QVERIFY(!tunnel.isOpen());

    const QString local = tunnel.open(QUrl(QStringLiteral("wss://127.0.0.1:1")), pin);
    QVERIFY(local.startsWith(QStringLiteral("ws://127.0.0.1:")));
    QVERIFY(tunnel.isOpen());
    tunnel.close();
    QVERIFY(!tunnel.isOpen());
}

QSslServer* TestVoiceTunnel::tlsServer(QByteArray* got, const QByteArray& answer) {
    auto* server = new QSslServer(this);
    QSslConfiguration config = QSslConfiguration::defaultConfiguration();
    config.setLocalCertificate(certificate_);
    config.setPrivateKey(key_);
    config.setPeerVerifyMode(QSslSocket::VerifyNone);
    server->setSslConfiguration(config);
    connect(server, &QSslServer::pendingConnectionAvailable, server, [server, got, answer] {
        while (QTcpSocket* socket = server->nextPendingConnection()) {
            connect(socket, &QTcpSocket::readyRead, socket, [socket, got, answer] {
                *got += socket->readAll();
                if (got->contains("hello")) socket->write(answer);
            });
        }
    });
    server->listen(QHostAddress::LocalHost, 0);
    return server;
}

void TestVoiceTunnel::pinnedCertificatePasses() {
    QByteArray got;
    QSslServer* server = tlsServer(&got, "world");
    QVERIFY(server->isListening());

    VoiceTunnel tunnel;
    QSignalSpy refused(&tunnel, &VoiceTunnel::certificateRefused);
    const QUrl upstream(QStringLiteral("wss://127.0.0.1:%1").arg(server->serverPort()));
    const QUrl local(tunnel.open(upstream, { certificate_.digest(QCryptographicHash::Sha256) }));
    QVERIFY(local.isValid());

    // What the SDK sends arrives with the real address in its Host line, and the answer comes back.
    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, quint16(local.port()));
    QVERIFY(client.waitForConnected(3000));
    client.write(requestTo(local) + "hello");
    QByteArray back;
    QTRY_VERIFY_WITH_TIMEOUT((back += client.readAll()).contains("world"), 5000);

    // The token stays on this side: upstream sees the path the SDK meant.
    QVERIFY(got.startsWith("GET /rtc?access_token=t HTTP/1.1\r\n"));
    const QByteArray expected = "Host: 127.0.0.1:" + QByteArray::number(server->serverPort()) + "\r\n";
    QVERIFY(got.contains(expected));
    QVERIFY(!got.contains("Host: 127.0.0.1:1\r\n"));
    QVERIFY(got.endsWith("hello"));
    QCOMPARE(refused.size(), 0);
    delete server;
}

void TestVoiceTunnel::otherCertificateGetsNothing() {
    QByteArray got;
    QSslServer* server = tlsServer(&got, "world");
    QVERIFY(server->isListening());

    VoiceTunnel tunnel;
    QSignalSpy refused(&tunnel, &VoiceTunnel::certificateRefused);
    const QUrl upstream(QStringLiteral("wss://127.0.0.1:%1").arg(server->serverPort()));
    const QUrl local(tunnel.open(upstream, { QCryptographicHash::hash("another certificate", QCryptographicHash::Sha256) }));
    QVERIFY(local.isValid());

    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, quint16(local.port()));
    QVERIFY(client.waitForConnected(3000));
    client.write(requestTo(local) + "hello");

    // Refused after the handshake, before a byte of the request: the server never reads the token.
    QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QAbstractSocket::UnconnectedState, 5000);
    QTest::qWait(200);
    QVERIFY(got.isEmpty());
    delete server;
}

void TestVoiceTunnel::theTokenIsTakenOffAndRequiredFirst() {
    const QByteArray out = VoiceTunnel::rewriteHost("GET /abc123/rtc?x=1 HTTP/1.1\r\nHost: a\r\n\r\n", "h", "abc123");
    QCOMPARE(out, QByteArray("GET /rtc?x=1 HTTP/1.1\r\nHost: h\r\n\r\n"));
    QCOMPARE(VoiceTunnel::rewriteHost("GET /abc123 HTTP/1.1\r\n\r\n", "h", "abc123"), QByteArray("GET / HTTP/1.1\r\nHost: h\r\n\r\n"));
    QCOMPARE(VoiceTunnel::rewriteHost("GET /abc123?x HTTP/1.1\r\n\r\n", "h", "abc123"), QByteArray("GET /?x HTTP/1.1\r\nHost: h\r\n\r\n"));

    // Not the first segment, not whole, not there.
    QVERIFY(VoiceTunnel::rewriteHost("GET /rtc/abc123 HTTP/1.1\r\n\r\n", "h", "abc123").isEmpty());
    QVERIFY(VoiceTunnel::rewriteHost("GET /abc1234/rtc HTTP/1.1\r\n\r\n", "h", "abc123").isEmpty());
    QVERIFY(VoiceTunnel::rewriteHost("GET /abc12 HTTP/1.1\r\n\r\n", "h", "abc123").isEmpty());
    QVERIFY(VoiceTunnel::rewriteHost("GET /rtc HTTP/1.1\r\n\r\n", "h", "abc123").isEmpty());
}

void TestVoiceTunnel::requestsWithoutTheTokenAreDroppedUncounted() {
    QByteArray got;
    QSslServer* server = tlsServer(&got, "world");
    QVERIFY(server->isListening());

    VoiceTunnel tunnel;
    const QUrl upstream(QStringLiteral("wss://127.0.0.1:%1").arg(server->serverPort()));
    const QUrl local(tunnel.open(upstream, { certificate_.digest(QCryptographicHash::Sha256) }));
    QVERIFY(local.isValid());
    QVERIFY(local.path().size() > 8);

    // More strangers than the tunnel serves, each without the token: all gone, none answered.
    QList<QTcpSocket*> strangers;
    for (int i = 0; i < VoiceTunnel::kMaxConnections * 2; ++i) {
        auto* s = new QTcpSocket(this);
        s->connectToHost(QHostAddress::LocalHost, quint16(local.port()));
        QVERIFY(s->waitForConnected(3000));
        s->write(kRequest + "hello");
        strangers.append(s);
    }
    for (QTcpSocket* s : std::as_const(strangers)) {
        QTRY_COMPARE_WITH_TIMEOUT(s->state(), QAbstractSocket::UnconnectedState, 5000);
        QVERIFY(s->readAll().isEmpty());
    }
    qDeleteAll(strangers);
    QVERIFY(got.isEmpty());

    // The SDK's own request still goes through.
    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, quint16(local.port()));
    QVERIFY(client.waitForConnected(3000));
    client.write(requestTo(local) + "hello");
    QByteArray back;
    QTRY_VERIFY_WITH_TIMEOUT((back += client.readAll()).contains("world"), 5000);
    delete server;
}

void TestVoiceTunnel::closingWithAConnectionOpenIsSafe() {
    QByteArray got;
    QSslServer* server = tlsServer(&got, "world");
    QVERIFY(server->isListening());

    VoiceTunnel tunnel;
    const QUrl upstream(QStringLiteral("wss://127.0.0.1:%1").arg(server->serverPort()));
    const QUrl local(tunnel.open(upstream, { certificate_.digest(QCryptographicHash::Sha256) }));
    QVERIFY(local.isValid());

    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, quint16(local.port()));
    QVERIFY(client.waitForConnected(3000));
    client.write(requestTo(local) + "hello");
    QTRY_VERIFY_WITH_TIMEOUT(got.contains("hello"), 5000);

    // Both ends are connected: closing must neither touch a freed link nor leave anything open.
    tunnel.close();
    QVERIFY(!tunnel.isOpen());
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QAbstractSocket::UnconnectedState, 5000);

    // And a tunnel that closed opens again, with a token of its own.
    const QUrl again(tunnel.open(upstream, { certificate_.digest(QCryptographicHash::Sha256) }));
    QVERIFY(again.isValid());
    QVERIFY(again.path() != local.path());
    delete server;
}

QTEST_MAIN(TestVoiceTunnel)
#include "tst_voicetunnel.moc"
