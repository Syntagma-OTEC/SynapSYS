/**
 * @file tst_voicetunnel.cpp
 * @brief The voice signalling tunnel: the Host line is set, a pinned certificate is trusted, any other gets nothing;
 *        in home mode (17g-4) the head is cleaned, /rtc/v1 answered 404 here, and connections go as frames.
 */

#include <QtTest>

#include <QCryptographicHash>
#include <QJsonObject>
#include <QSslCertificate>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpSocket>

#include "src/voice/net/VoiceTunnel.h"

using synapsys::voice::VoiceTunnel;
namespace voice = synapsys::voice;

namespace {
    // A throwaway self-signed certificate for this test only.
    const char* kCertificate =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIC+zCCAeOgAwIBAgIUFrug3wYq3rA9jPDk6DKIbR5sCiMwDQYJKoZIhvcNAQEL\n"
    "BQAwFDESMBAGA1UEAwwJMTI3LjAuMC4xMCAXDTI2MTIxMTEwMzkyM1oYDzIxMjYx\n"
    "MTE3MTAzOTIzWjAUMRIwEAYDVQQDDAkxMjcuMC4wLjEwggEiMA0GCSqGSIb3DQEB\n"
    "AQUAA4IBDwAwggEKAoIBAQDV9flKRVTMnUxU4jH/BHAW1TD6ediOr5ygB4WBV1HI\n"
    "zbdpmHjjg3DLl/MNEX/9bc1bCzn5evFYVbGrOJ+fwOY5R04z94ORd/KeB+uriPaO\n"
    "XaP+WF9rBz/LpFaYuECH5q251XoH0ixvuJd1On6XfWTSEH60xOif3f4PJfSwG/Hi\n"
    "nw1jlEZ8AMLOietlnPxrF50oxnrUAeW9CvApiM0cpxIk4XAXdPQFtdXzw+264/1L\n"
    "UTsxMwy2/v758qudZllOad5R93COMqwtV9OwJUw9qefgv8wP3/gBSuOFVeQMzDT+\n"
    "ypQDK8jR2eDmpua0oWVXMrUlf+rzyLDcxqI5auV3V/mdAgMBAAGjQzBBMB0GA1Ud\n"
    "DgQWBBQ3bOYeHDgA92UCNs2Gju2STzHOgDAPBgNVHREECDAGhwR/AAABMA8GA1Ud\n"
    "EwEB/wQFMAMBAf8wDQYJKoZIhvcNAQELBQADggEBAE+xRYvSL+VfBgeFSah0VrLQ\n"
    "5Hxq9Z6/GLQETdWA6Ef5w9E/+c40AArLsIHLsSeSU3KQzPiNJIrgeLRJZ2REfvy3\n"
    "+VJ9Z1aQKXKsT4lhprDO6yrkUjOBmlhplKSkCJIPyfh6JsNswTFcsMTFPRKU76vU\n"
    "1EUNTqHQP8qmDUvU+PFNwj0GpiA3P3Dmiq3NooONXwmy9qUsV1Vq2wKDXzO2v6kx\n"
    "yIKJgyyucwBGRkCdS9E0FZxVXN+KaBn52KSCXbrw4TSvtqeYJbjlOY9Xn/VzKhUL\n"
    "Dax8oL07OAA2w94rLTqlZkhLp2I8460YrnnQpfiylrEoyElPE9JepFbKzYRXe+g=\n"
    "-----END CERTIFICATE-----\n";

    const char* kKey =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "MIIEowIBAAKCAQEA1fX5SkVUzJ1MVOIx/wRwFtUw+nnYjq+coAeFgVdRyM23aZh4\n"
    "44Nwy5fzDRF//W3NWws5+XrxWFWxqzifn8DmOUdOM/eDkXfyngfrq4j2jl2j/lhf\n"
    "awc/y6RWmLhAh+atudV6B9Isb7iXdTp+l31k0hB+tMTon93+DyX0sBvx4p8NY5RG\n"
    "fADCzonrZZz8axedKMZ61AHlvQrwKYjNHKcSJOFwF3T0BbXV88PtuuP9S1E7MTMM\n"
    "tv7++fKrnWZZTmneUfdwjjKsLVfTsCVMPann4L/MD9/4AUrjhVXkDMw0/sqUAyvI\n"
    "0dng5qbmtKFlVzK1JX/q88iw3MaiOWrld1f5nQIDAQABAoIBACBWUbwQ6HUYXP4D\n"
    "Rc0mLY613/YrTjiagBCLsnjO6rRvqwXRnou8ROLwbzKNb4us+bmF49g55ZoVMYoQ\n"
    "P8fUTrdfeIlQIlltCIUr60l8pM71hiCd2KYDbXfouZHRXydrDNymUBA4irDD9Fgq\n"
    "ZBGfSQqapZvKmuH2mjxN30Jypsc6PbZB7CvwfTIkh+ELKTKhmubKZfBnOdE7oHON\n"
    "5zs1AjvumXTVyUZVR97ukabB87E8sambKSaODgbTQoKcLA9RS72SMytkUXnullci\n"
    "I9RZUO5v266T/WatqYgpPq4la1K5G0vGRj/WOESOCNc5Zlrytwvq1kWYMKR5w91o\n"
    "9rMIKd0CgYEA/4nXXMAV71BzaGmTbvieyzL6DZ5TiZ58BuKo1d6zPCT/z3/of3ZH\n"
    "8gN0A7ghZeN5XXhcuvZazXon++VoyyhlsTaOxcMN/wmPIFbuLOcBEw0TOTGbw6DW\n"
    "1VtS36bYkitVjoo/VZ8lw8R6o33RjT8yW13UWRBOedWwJIHMmbWjKssCgYEA1ljo\n"
    "S+y/jqZI6O4oQDNCRbZJz22HbkbkQueMIOBVcW+kSSvRdcWc7IovYqY3r5eYhXOn\n"
    "PC3IISReYowc6hggySPWBryUYlYahT9OQVAQq+TXSxV7IHv6KZCf030HeSjJt3k+\n"
    "sJqrA3LoEmKdJWOFK8jPduUKw0zO/liQGpk8WDcCgYEA0ErfTS8Vshh1ueo0zwPB\n"
    "DAjlYixoE4knt8URsiLxHllaWxz7usoDIvZFnrJ8Jr0gtFvj2lHs+ghUhzMcFF09\n"
    "ZxH9lp3DzttP2yCAzAEQEyNZRAl32iJEe20RRFSPu7Wu650suvIaqlSBUrrAEM4u\n"
    "keMNr/tmvFC+X0OeLryr37kCgYAtMzppKFeMwUwGspISV7zV7obKExLIEnL4GNPX\n"
    "6vaZoS1HsNHOwAlDaDBt4RdFE/a5zZWqfw0A0CaHKXy/cK8ZO1FawlGYGwgkqSDb\n"
    "bQLW/L7ZuoHoa7xpH3JUqrz0s8E1y3+IxlThuU1u8xSoWcAvZ304WTxXys6rnAln\n"
    "UoEDKQKBgBntvwMhhqUVbHhC5IC3z1u97F1AmP/jxWLDaBkGagRl4h/2mD75QojB\n"
    "eBKtlFGbF+wvYj1ASjkhuYWJUCI1wcgrClJAAyJhYTUSiuCSRh2ZMkkLy5i4MZCA\n"
    "aoXgHyu208OymH+9KBXStKaHO68zCld+j3EXVvzaTqBjBUknwY6s\n"
    "-----END RSA PRIVATE KEY-----\n";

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

    // Home mode (17g-4).
    void homeHeadIsCleaned();
    void homeHeadRefusesOtherPaths();
    void homeModeCarriesAConnection();
    void homeModeAnswersV1Locally();
    void homeModeLimitsConnections();
    void homeModeClosesAndSilences();

private:
    /** @brief A TLS server with the test certificate; what it reads lands in @p got. */
    QSslServer* tlsServer(QByteArray* got, const QByteArray& answer);

    QSslCertificate certificate_;
    QSslKey key_;
};

void TestVoiceTunnel::initTestCase() {
    if (!QSslSocket::supportsSsl()) QSKIP("no TLS backend");
    certificate_ = QSslCertificate(QByteArray(kCertificate));
    key_ = QSslKey(QByteArray(kKey), QSsl::Rsa);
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

// --- Home mode ----------------------------------------------------------------------------------

namespace {
    /** @brief What the SDK 1.12.2 sends for /rtc, with its device details (as the spike recorded them). */
    QByteArray sdkRequest(const QByteArray& token, const QByteArray& path = "/rtc") {
        return "GET /" + token + path + "?sdk=cpp&os=Arch%20Linux&os_version=6.9&device_model=Laptop%20X&protocol=16"
               "&client_protocol=1&auto_subscribe=0&adaptive_stream=0&version=1.12.2&capabilities=1 HTTP/1.1\r\n"
               "Host: 127.0.0.1:4242\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\n"
               "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nAuthorization: Bearer a.b.c\r\nUser-Agent: some-agent/1\r\n"
               "Origin: http://x\r\n\r\n";
    }

    /** @brief Frames a home-mode tunnel sent, in order. */
    struct Sent {
        QList<QJsonObject> frames;
        voice::VoiceTunnel::HomeSender sender() { return [this](const QJsonObject& f) { frames.append(f); }; }
        QList<QJsonObject> ofOp(const QString& op) const {
            QList<QJsonObject> out;
            for (const QJsonObject& f : frames)
                if (f.value("op").toString() == op) out.append(f);
            return out;
        }
    };

    QByteArray decoded(const QJsonObject& frame) {
        return QByteArray::fromBase64(frame.value("data").toString().toLatin1());
    }

    /** @brief The token in a tunnel address: the path's first segment. */
    QByteArray tokenOf(const QUrl& local) {
        return local.path().mid(1).toLatin1();
    }
}

void TestVoiceTunnel::homeHeadIsCleaned() {
    QByteArray out;
    QCOMPARE(VoiceTunnel::homeHead(sdkRequest("tok"), "tok", &out), VoiceTunnel::HeadVerdict::Pass);

    // The device's details never leave, nor the Host line, the agent or the origin; the upgrade and the placeholder do.
    QCOMPARE(out, QByteArray("GET /rtc?sdk=cpp&protocol=16&client_protocol=1&auto_subscribe=0&adaptive_stream=0&version=1.12.2"
                             "&capabilities=1 HTTP/1.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\n"
                             "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nAuthorization: Bearer a.b.c\r\n\r\n"));
    for (const char* gone : { "os", "device_model", "Arch", "Laptop", "Host:", "User-Agent", "Origin", "tok" })
        QVERIFY2(!out.contains(gone), gone);

    // /rtc/validate goes the same way; a resume keeps its own parameters.
    QCOMPARE(VoiceTunnel::homeHead(sdkRequest("tok", "/rtc/validate"), "tok", &out), VoiceTunnel::HeadVerdict::Pass);
    QVERIFY(out.startsWith("GET /rtc/validate?sdk=cpp&protocol=16"));
    QCOMPARE(VoiceTunnel::homeHead("GET /tok/rtc?reconnect=1&sid=PA_x1y2&reconnect_reason=3&access_token=t HTTP/1.1\r\n\r\n", "tok", &out),
             VoiceTunnel::HeadVerdict::Pass);
    QCOMPARE(out, QByteArray("GET /rtc?reconnect=1&sid=PA_x1y2&reconnect_reason=3 HTTP/1.1\r\n\r\n"));

    // sdk only as a bare name, version only as a bare number; values that are not URL-safe go.
    QCOMPARE(VoiceTunnel::homeHead("GET /tok/rtc?sdk=cpp1&version=1.2-beta&protocol=16 HTTP/1.1\r\n\r\n", "tok", &out),
             VoiceTunnel::HeadVerdict::Pass);
    QCOMPARE(out, QByteArray("GET /rtc?protocol=16 HTTP/1.1\r\n\r\n"));
    QCOMPARE(VoiceTunnel::homeHead("GET /tok/rtc?sid=a\"b&protocol=16 HTTP/1.1\r\n\r\n", "tok", &out), VoiceTunnel::HeadVerdict::Pass);
    QCOMPARE(out, QByteArray("GET /rtc?protocol=16 HTTP/1.1\r\n\r\n"));
    QCOMPARE(VoiceTunnel::homeHead("GET /tok/rtc HTTP/1.1\r\n\r\n", "tok", &out), VoiceTunnel::HeadVerdict::Pass);
    QCOMPARE(out, QByteArray("GET /rtc HTTP/1.1\r\n\r\n"));
}

void TestVoiceTunnel::homeHeadRefusesOtherPaths() {
    QByteArray out;

    // The token, but a path that never leaves: /rtc/v1 packs the device into its join request.
    for (const char* path : { "/rtc/v1", "/rtc/v1/validate", "/rtc/v1?join_request=abc", "/", "", "/rtcx", "/rtc/", "/twirp/x" }) {
        const QByteArray head = "GET /tok" + QByteArray(path) + " HTTP/1.1\r\n\r\n";
        QVERIFY2(VoiceTunnel::homeHead(head, "tok", &out) == VoiceTunnel::HeadVerdict::NotFound, path);
    }

    // Not the SDK's: dropped without a word.
    for (const char* head : { "GET /rtc HTTP/1.1\r\n\r\n", "GET /tokx/rtc HTTP/1.1\r\n\r\n", "GET /to/rtc HTTP/1.1\r\n\r\n",
                              "POST /tok/rtc HTTP/1.1\r\n\r\n", "GET /tok/rtc HTTP/1.0\r\n\r\n", "GET /tok/rtc HTTP/1.1\r\n",
                              "GET  /tok/rtc HTTP/1.1\r\n\r\n", "GET /tok/rtc HTTP/1.1\r\nA: b\rc\r\n\r\n" })
        QVERIFY2(VoiceTunnel::homeHead(head, "tok", &out) == VoiceTunnel::HeadVerdict::Drop, head);
    QVERIFY(VoiceTunnel::homeHead("GET /tok/rtc HTTP/1.1\r\n\r\n", "", &out) == VoiceTunnel::HeadVerdict::Drop);
}

void TestVoiceTunnel::homeModeCarriesAConnection() {
    Sent sent;
    VoiceTunnel tunnel;
    QVERIFY(tunnel.openHome(QString(), sent.sender()).isEmpty());
    const QString callId(32, QLatin1Char('a'));
    const QUrl local(tunnel.openHome(callId, sent.sender()));
    QVERIFY(local.isValid());
    QCOMPARE(tunnel.homeCall(), callId);

    // The SDK's request opens channel 1 with the cleaned head; what follows goes as data.
    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, quint16(local.port()));
    QVERIFY(client.waitForConnected(3000));
    client.write(sdkRequest(tokenOf(local)) + "hello");
    QTRY_VERIFY_WITH_TIMEOUT(sent.ofOp("data").size() >= 1, 5000);
    const QJsonObject open = sent.ofOp("open").value(0);
    QCOMPARE(open.value("callId").toString(), callId);
    QCOMPARE(open.value("conn").toInt(), 1);
    QVERIFY(decoded(open).startsWith("GET /rtc?sdk=cpp&protocol=16"));
    QVERIFY(!decoded(open).contains("device_model"));
    QCOMPARE(decoded(sent.ofOp("data").value(0)), QByteArray("hello"));

    // The home server's answer reaches the SDK; another call's, or another channel's, does not.
    tunnel.fromHome({ {"callId", QString(32, QLatin1Char('b'))}, {"conn", 1}, {"op", "data"}, {"data", QString::fromLatin1(QByteArray("no").toBase64())} });
    tunnel.fromHome({ {"callId", callId}, {"conn", 2}, {"op", "data"}, {"data", QString::fromLatin1(QByteArray("no").toBase64())} });
    tunnel.fromHome({ {"callId", callId}, {"conn", 1}, {"op", "data"}, {"data", QString::fromLatin1(QByteArray("world").toBase64())} });
    QByteArray back;
    QTRY_VERIFY_WITH_TIMEOUT((back += client.readAll()).contains("world"), 5000);
    QCOMPARE(back, QByteArray("world"));

    // Large writes go in chunks no larger than one frame carries.
    const QByteArray big(VoiceTunnel::kHomeChunkBytes * 2 + 10, 'x');
    client.write(big);
    QByteArray carried;
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        carried.clear();
        for (const QJsonObject& f : sent.ofOp("data")) carried += decoded(f);
        return carried.size() >= 5 + big.size();
    })(), 5000);
    for (const QJsonObject& f : sent.ofOp("data")) QVERIFY(decoded(f).size() <= VoiceTunnel::kHomeChunkBytes);
    QCOMPARE(carried, QByteArray("hello") + big);

    // Closed by the home server: the SDK's connection goes, and nothing is said back.
    const int before = sent.frames.size();
    tunnel.fromHome({ {"callId", callId}, {"conn", 1}, {"op", "close"} });
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QAbstractSocket::UnconnectedState, 5000);
    QCOMPARE(sent.frames.size(), before);

    // Closed by the SDK: the home server hears of it.
    QTcpSocket second;
    second.connectToHost(QHostAddress::LocalHost, quint16(local.port()));
    QVERIFY(second.waitForConnected(3000));
    second.write(sdkRequest(tokenOf(local)));
    QTRY_COMPARE_WITH_TIMEOUT(sent.ofOp("open").size(), 2, 5000);
    const int conn = sent.ofOp("open").value(1).value("conn").toInt();
    QVERIFY(conn >= 1 && conn <= VoiceTunnel::kMaxConnections);
    second.disconnectFromHost();
    QTRY_COMPARE_WITH_TIMEOUT(sent.ofOp("close").size(), 1, 5000);
    QCOMPARE(sent.ofOp("close").value(0).value("conn").toInt(), conn);

    // Bad base64 from the home server ends that channel.
    QTcpSocket third;
    third.connectToHost(QHostAddress::LocalHost, quint16(local.port()));
    QVERIFY(third.waitForConnected(3000));
    third.write(sdkRequest(tokenOf(local)));
    QTRY_COMPARE_WITH_TIMEOUT(sent.ofOp("open").size(), 3, 5000);
    tunnel.fromHome({ {"callId", callId}, {"conn", sent.ofOp("open").value(2).value("conn").toInt()}, {"op", "data"}, {"data", "!!"} });
    QTRY_COMPARE_WITH_TIMEOUT(third.state(), QAbstractSocket::UnconnectedState, 5000);
}

void TestVoiceTunnel::homeModeAnswersV1Locally() {
    Sent sent;
    VoiceTunnel tunnel;
    const QUrl local(tunnel.openHome(QString(32, QLatin1Char('c')), sent.sender()));
    QVERIFY(local.isValid());

    // /rtc/v1 is answered here, so the SDK falls back to /rtc; nothing of it reaches the home server.
    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, quint16(local.port()));
    QVERIFY(client.waitForConnected(3000));
    client.write("GET /" + tokenOf(local) + "/rtc/v1?join_request=CgRvcz1Y HTTP/1.1\r\nUpgrade: websocket\r\n\r\n");
    QByteArray back;
    QTRY_VERIFY_WITH_TIMEOUT((back += client.readAll()).contains("\r\n\r\n"), 5000);
    QVERIFY(back.startsWith("HTTP/1.1 404 Not Found\r\n"));
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QAbstractSocket::UnconnectedState, 5000);
    QVERIFY(sent.frames.isEmpty());

    // A stranger without the token: no answer, nothing sent.
    QTcpSocket stranger;
    stranger.connectToHost(QHostAddress::LocalHost, quint16(local.port()));
    QVERIFY(stranger.waitForConnected(3000));
    stranger.write(sdkRequest("not-the-token"));
    QTRY_COMPARE_WITH_TIMEOUT(stranger.state(), QAbstractSocket::UnconnectedState, 5000);
    QVERIFY(stranger.readAll().isEmpty());
    QVERIFY(sent.frames.isEmpty());
}

void TestVoiceTunnel::homeModeLimitsConnections() {
    Sent sent;
    VoiceTunnel tunnel;
    const QUrl local(tunnel.openHome(QString(32, QLatin1Char('d')), sent.sender()));
    QVERIFY(local.isValid());

    // Four channels, numbered 1 to 4; the fifth is closed unanswered.
    QList<QTcpSocket*> clients;
    for (int i = 0; i < VoiceTunnel::kMaxConnections + 1; ++i) {
        auto* c = new QTcpSocket(this);
        c->connectToHost(QHostAddress::LocalHost, quint16(local.port()));
        QVERIFY(c->waitForConnected(3000));
        c->write(sdkRequest(tokenOf(local)));
        clients.append(c);
        if (i < VoiceTunnel::kMaxConnections) QTRY_COMPARE_WITH_TIMEOUT(sent.ofOp("open").size(), i + 1, 5000);
    }
    QTRY_COMPARE_WITH_TIMEOUT(clients.last()->state(), QAbstractSocket::UnconnectedState, 5000);
    QCOMPARE(sent.ofOp("open").size(), VoiceTunnel::kMaxConnections);
    QSet<int> conns;
    for (const QJsonObject& f : sent.ofOp("open")) conns.insert(f.value("conn").toInt());
    QCOMPARE(conns, QSet<int>({ 1, 2, 3, 4 }));
    qDeleteAll(clients);
}

void TestVoiceTunnel::homeModeClosesAndSilences() {
    Sent sent;
    VoiceTunnel tunnel;
    const QUrl local(tunnel.openHome(QString(32, QLatin1Char('e')), sent.sender()));
    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, quint16(local.port()));
    QVERIFY(client.waitForConnected(3000));
    client.write(sdkRequest(tokenOf(local)));
    QTRY_COMPARE_WITH_TIMEOUT(sent.ofOp("open").size(), 1, 5000);

    // The call ends: each open channel is closed at the home server too, and the tunnel is gone.
    tunnel.close();
    QCOMPARE(sent.ofOp("close").size(), 1);
    QVERIFY(!tunnel.isOpen());
    QVERIFY(tunnel.homeCall().isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QAbstractSocket::UnconnectedState, 5000);

    // Silenced (the connection to the server, or the app, is going): nothing more is sent.
    Sent quiet;
    const QUrl again(tunnel.openHome(QString(32, QLatin1Char('f')), quiet.sender()));
    QTcpSocket second;
    second.connectToHost(QHostAddress::LocalHost, quint16(again.port()));
    QVERIFY(second.waitForConnected(3000));
    second.write(sdkRequest(tokenOf(again)));
    QTRY_COMPARE_WITH_TIMEOUT(quiet.ofOp("open").size(), 1, 5000);
    tunnel.silence();
    tunnel.close();
    QCOMPARE(quiet.ofOp("close").size(), 0);
}

QTEST_MAIN(TestVoiceTunnel)
#include "tst_voicetunnel.moc"
