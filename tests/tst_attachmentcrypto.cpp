/**
 * @file tst_attachmentcrypto.cpp
 * @brief An attachment opens with its own key and nothing else.
 */

#include <QtTest>
#include <sodium.h>

#include "src/crypto/AttachmentCrypto.h"

using synapsys::crypto::AttachmentCrypto;

class TestAttachmentCrypto : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QVERIFY(sodium_init() >= 0); }

    void aBlobOpensWithItsKey() {
        const QByteArray file = QByteArray("\x89PNG\r\n\x1a\n", 8) + QByteArray(100000, 'p');
        const auto sealed = AttachmentCrypto::seal(file);

        QCOMPARE(sealed.key.size(), 32);
        QCOMPARE(sealed.blob.size(), file.size() + AttachmentCrypto::kOverhead);
        QVERIFY(!sealed.blob.contains(QByteArray(64, 'p')));

        QCOMPARE(AttachmentCrypto::open(sealed.blob, sealed.key), file);
    }

    void everyFileGetsItsOwnKeyAndNonce() {
        const auto a = AttachmentCrypto::seal("same");
        const auto b = AttachmentCrypto::seal("same");

        QVERIFY(a.key != b.key);
        QVERIFY(a.blob != b.blob);
        QVERIFY(AttachmentCrypto::open(a.blob, b.key).isEmpty());
    }

    void anAlteredBlobDoesNotOpen() {
        auto sealed = AttachmentCrypto::seal("the picture");
        sealed.blob[30] = char(sealed.blob[30] ^ 1);

        QVERIFY(AttachmentCrypto::open(sealed.blob, sealed.key).isEmpty());
        QVERIFY(AttachmentCrypto::open(sealed.blob.left(10), sealed.key).isEmpty());
        QVERIFY(AttachmentCrypto::open(sealed.blob, sealed.key.left(16)).isEmpty());
    }
};

QTEST_APPLESS_MAIN(TestAttachmentCrypto)
#include "tst_attachmentcrypto.moc"
