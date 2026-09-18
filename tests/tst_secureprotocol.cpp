/**
 * @file tst_secureprotocol.cpp
 * @brief Wire-format tests for the framed request header.
 *
 * SecureProtocol.h is maintained as byte-identical copies in the client and
 * server repos. These tests pin the on-wire byte layout so a change on one
 * side cannot silently desynchronise the other: byteLayoutIsStable() will
 * fail before anyone gets as far as debugging a mysterious parse error.
 */

#include <QtTest>
#include "src/network/SecureProtocol.h"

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
};

namespace {
    SecureRequest make(quint32 magic, quint8 status, const QByteArray& body) {
        SecureRequest r;
        r.header.magic  = magic;
        r.header.status = status;
        r.header.flags  = LAYER_AEAD;
        for (int i = 0; i < AEAD_NONCE_SIZE; ++i)
            r.header.nonce[i] = static_cast<quint8>(i + 1);
        r.body = body;
        return r;
    }
    constexpr int kHeaderSize = 10;   // magic(4) + status(1) + bodySize(4) + flags(1)
}

void TestSecureProtocol::roundTrip() {
    const SecureRequest sent = make(MAGIC_LOGIN, 3, QByteArray("{\"a\":1}"));
    QByteArray buffer = sent.serialize();

    SecureRequest got;
    QVERIFY(SecureRequest::deserialize(buffer, got));

    QCOMPARE(got.header.magic,    sent.header.magic);
    QCOMPARE(got.header.status,   sent.header.status);
    QCOMPARE(got.header.flags,    sent.header.flags);
    QCOMPARE(got.header.bodySize, static_cast<quint32>(sent.body.size()));
    QCOMPARE(got.body,            sent.body);
    QCOMPARE(memcmp(got.header.nonce, sent.header.nonce, AEAD_NONCE_SIZE), 0);
    QCOMPARE(buffer.size(), 0);   // deserialize() consumes what it parsed
}

void TestSecureProtocol::byteLayoutIsStable() {
    const QByteArray wire = make(0x00010001, 0x03, QByteArray("hi")).serialize();

    QCOMPARE(wire.size(), kHeaderSize + AEAD_NONCE_SIZE + 2);

    // magic, big-endian
    QCOMPARE(static_cast<quint8>(wire[0]), quint8(0x00));
    QCOMPARE(static_cast<quint8>(wire[1]), quint8(0x01));
    QCOMPARE(static_cast<quint8>(wire[2]), quint8(0x00));
    QCOMPARE(static_cast<quint8>(wire[3]), quint8(0x01));
    // status
    QCOMPARE(static_cast<quint8>(wire[4]), quint8(0x03));
    // bodySize, big-endian
    QCOMPARE(static_cast<quint8>(wire[5]), quint8(0x00));
    QCOMPARE(static_cast<quint8>(wire[6]), quint8(0x00));
    QCOMPARE(static_cast<quint8>(wire[7]), quint8(0x00));
    QCOMPARE(static_cast<quint8>(wire[8]), quint8(0x02));
    // flags
    QCOMPARE(static_cast<quint8>(wire[9]), quint8(LAYER_AEAD));
    // nonce, then body
    QCOMPARE(static_cast<quint8>(wire[kHeaderSize]), quint8(0x01));
    QCOMPARE(wire.mid(kHeaderSize + AEAD_NONCE_SIZE), QByteArray("hi"));
}

void TestSecureProtocol::drainsSeveralRequestsFromOneBuffer() {
    // One TCP read can carry several framed requests; the dispatch loop walks
    // them with an offset instead of shifting the buffer per message.
    QByteArray buffer;
    buffer += make(MAGIC_LOGIN,     0, QByteArray("one")).serialize();
    buffer += make(MAGIC_CHAT_SEND, 1, QByteArray("two")).serialize();
    buffer += make(MAGIC_LOGOUT,    2, QByteArray()).serialize();

    QVector<QByteArray> bodies;
    QVector<quint32> magics;
    int offset = 0, consumed = 0;
    SecureRequest req;
    while (SecureRequest::deserializeAt(buffer, offset, req, consumed)) {
        offset += consumed;
        magics.push_back(req.header.magic);
        bodies.push_back(req.body);
    }

    QCOMPARE(offset, buffer.size());
    QCOMPARE(magics,  QVector<quint32>({ MAGIC_LOGIN, MAGIC_CHAT_SEND, MAGIC_LOGOUT }));
    QCOMPARE(bodies,  QVector<QByteArray>({ QByteArray("one"), QByteArray("two"), QByteArray() }));
}

void TestSecureProtocol::partialHeaderIsRejected() {
    const QByteArray full = make(MAGIC_LOGIN, 0, QByteArray("body")).serialize();

    SecureRequest req;
    int consumed = 0;
    for (int n = 0; n < kHeaderSize + AEAD_NONCE_SIZE; ++n)
        QVERIFY(!SecureRequest::deserializeAt(full.left(n), 0, req, consumed));
}

void TestSecureProtocol::partialBodyIsRejected() {
    const QByteArray full = make(MAGIC_LOGIN, 0, QByteArray("0123456789")).serialize();

    SecureRequest req;
    int consumed = 0;
    QVERIFY(!SecureRequest::deserializeAt(full.left(full.size() - 1), 0, req, consumed));
    QVERIFY(SecureRequest::deserializeAt(full, 0, req, consumed));
    QCOMPARE(consumed, full.size());
}

void TestSecureProtocol::emptyBodyIsValid() {
    QByteArray buffer = make(MAGIC_LOGOUT, 0, QByteArray()).serialize();

    SecureRequest got;
    QVERIFY(SecureRequest::deserialize(buffer, got));
    QCOMPARE(got.header.bodySize, quint32(0));
    QCOMPARE(got.body.size(), 0);
}

QTEST_APPLESS_MAIN(TestSecureProtocol)
#include "tst_secureprotocol.moc"
