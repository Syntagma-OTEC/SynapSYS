/**
 * @file tst_secureprotocol.cpp
 * @brief Wire-format tests for the framed request header.
 *
 * SecureProtocol.h is maintained as byte-identical copies in the client and
 * server repos. These tests pin the on-wire byte layout so a change on one
 * side cannot silently desynchronise the other: byteLayoutIsStable() will
 * fail before anyone gets as far as debugging a mysterious parse error.
 *
 * On the wire is only a frame's length, its nonce and its ciphertext: what
 * a frame is, is sealed inside it (see SecureLayer and network::frame).
 */

#include <QtTest>
#include "src/shared/SecureProtocol.h"

using synapsys::network::SecureRequest;

class TestSecureProtocol : public QObject {
    Q_OBJECT

private slots:
    void roundTrip();
    void byteLayoutIsStable();
    void drainsSeveralRequestsFromOneBuffer();
    void partialHeaderIsRejected();
    void partialBodyIsRejected();
    void emptyBodyIsValid();
    void anOversizedLengthIsRefusedOutright();
};

namespace {
    SecureRequest make(const QByteArray& body) {
        SecureRequest r;
        for (int i = 0; i < AEAD_NONCE_SIZE; ++i)
            r.header.nonce[i] = static_cast<quint8>(i + 1);
        r.body = body;
        return r;
    }
    constexpr int kHeaderSize = 4;   // bodySize(4)
}

void TestSecureProtocol::roundTrip() {
    SecureRequest sent = make(QByteArray("{\"a\":1}"));
    sent.header.magic = Magic::Login;   // not carried in clear
    QByteArray buffer = sent.serialize();

    SecureRequest got;
    QVERIFY(SecureRequest::deserialize(buffer, got));

    QCOMPARE(got.header.magic,    Magic::None);
    QCOMPARE(got.header.status,   quint8(0));
    QCOMPARE(got.header.bodySize, static_cast<quint32>(sent.body.size()));
    QCOMPARE(got.body,            sent.body);
    QCOMPARE(memcmp(got.header.nonce, sent.header.nonce, AEAD_NONCE_SIZE), 0);
    QCOMPARE(buffer.size(), 0);   // deserialize() consumes what it parsed
}

void TestSecureProtocol::byteLayoutIsStable() {
    const QByteArray wire = make(QByteArray("hi")).serialize();

    QCOMPARE(wire.size(), kHeaderSize + AEAD_NONCE_SIZE + 2);

    // bodySize, big-endian
    QCOMPARE(static_cast<quint8>(wire[0]), quint8(0x00));
    QCOMPARE(static_cast<quint8>(wire[1]), quint8(0x00));
    QCOMPARE(static_cast<quint8>(wire[2]), quint8(0x00));
    QCOMPARE(static_cast<quint8>(wire[3]), quint8(0x02));
    // nonce, then body
    QCOMPARE(static_cast<quint8>(wire[kHeaderSize]), quint8(0x01));
    QCOMPARE(wire.mid(kHeaderSize + AEAD_NONCE_SIZE), QByteArray("hi"));
}

void TestSecureProtocol::drainsSeveralRequestsFromOneBuffer() {
    // One TCP read can carry several framed requests; the dispatch loop walks
    // them with an offset instead of shifting the buffer per message.
    QByteArray buffer;
    buffer += make(QByteArray("one")).serialize();
    buffer += make(QByteArray("two")).serialize();
    buffer += make(QByteArray()).serialize();

    QVector<QByteArray> bodies;
    int offset = 0, consumed = 0;
    SecureRequest req;
    while (SecureRequest::deserializeAt(buffer, offset, req, consumed)) {
        offset += consumed;
        bodies.push_back(req.body);
    }

    QCOMPARE(offset, buffer.size());
    QCOMPARE(bodies,  QVector<QByteArray>({ QByteArray("one"), QByteArray("two"), QByteArray() }));
}

void TestSecureProtocol::partialHeaderIsRejected() {
    const QByteArray full = make(QByteArray("body")).serialize();

    SecureRequest req;
    int consumed = 0;
    for (int n = 0; n < kHeaderSize + AEAD_NONCE_SIZE; ++n)
        QVERIFY(!SecureRequest::deserializeAt(full.left(n), 0, req, consumed));
}

void TestSecureProtocol::partialBodyIsRejected() {
    const QByteArray full = make(QByteArray("0123456789")).serialize();

    SecureRequest req;
    int consumed = 0;
    QVERIFY(!SecureRequest::deserializeAt(full.left(full.size() - 1), 0, req, consumed));
    QVERIFY(SecureRequest::deserializeAt(full, 0, req, consumed));
    QCOMPARE(consumed, full.size());
}

void TestSecureProtocol::emptyBodyIsValid() {
    QByteArray buffer = make(QByteArray()).serialize();

    SecureRequest got;
    QVERIFY(SecureRequest::deserialize(buffer, got));
    QCOMPARE(got.header.bodySize, quint32(0));
    QCOMPARE(got.body.size(), 0);
}

void TestSecureProtocol::anOversizedLengthIsRefusedOutright() {
    QByteArray wire(kHeaderSize + AEAD_NONCE_SIZE, '\0');
    qToBigEndian<quint32>(synapsys::network::kMaxFrameBody + 1, reinterpret_cast<uchar*>(wire.data()));

    SecureRequest req;
    int consumed = 0;
    QVERIFY(!SecureRequest::deserializeAt(wire, 0, req, consumed));
    QCOMPARE(consumed, -1);
}

QTEST_APPLESS_MAIN(TestSecureProtocol)
#include "tst_secureprotocol.moc"
