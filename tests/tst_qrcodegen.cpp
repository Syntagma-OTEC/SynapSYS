/**
 * @file tst_qrcodegen.cpp
 * @brief The vendored QR Code generator (Nayuki), as the contact link uses it (Phase 17b-1).
 *
 * Encodes and reads back what a scanner reads first: the size for the
 * version, the three finder patterns, the timing lines, the dark module, and
 * both copies of the format bits (level M, a valid mask, a valid BCH code).
 * The capacities pin the tables: one byte more than a version holds moves
 * the code up one version.
 */

#include <QtTest>

#include <qrcodegen.hpp>

#include <string>
#include <vector>

using qrcodegen::QrCode;
using qrcodegen::QrSegment;

namespace {
    /** @return The code of @p text as the client makes it: one byte segment, level M held. */
    QrCode encode(const std::string& text) {
        const std::vector<std::uint8_t> bytes(text.begin(), text.end());
        return QrCode::encodeSegments({ QrSegment::makeBytes(bytes) }, QrCode::Ecc::MEDIUM, 1, 40, -1, false);
    }

    /** @return Whether a 7x7 finder pattern has its corner at (x, y): a dark ring, a light ring, a dark 3x3 core. */
    bool finderAt(const QrCode& q, int x, int y) {
        for (int dy = 0; dy < 7; ++dy)
            for (int dx = 0; dx < 7; ++dx) {
                const int ring = std::max(std::abs(dx - 3), std::abs(dy - 3));
                if (q.getModule(x + dx, y + dy) != (ring != 2)) return false;
            }
        return true;
    }

    /** @return The 15 format bits of the first copy, around the top-left finder. */
    int formatBitsFirst(const QrCode& q) {
        int bits = 0;
        auto put = [&](int i, int x, int y) { if (q.getModule(x, y)) bits |= 1 << i; };
        for (int i = 0; i <= 5; ++i) put(i, 8, i);
        put(6, 8, 7);
        put(7, 8, 8);
        put(8, 7, 8);
        for (int i = 9; i < 15; ++i) put(i, 14 - i, 8);
        return bits;
    }

    /** @return The second copy, split between the top-right and bottom-left finders. */
    int formatBitsSecond(const QrCode& q) {
        const int n = q.getSize();
        int bits = 0;
        for (int i = 0; i < 8; ++i) if (q.getModule(n - 1 - i, 8)) bits |= 1 << i;
        for (int i = 8; i < 15; ++i) if (q.getModule(8, n - 15 + i)) bits |= 1 << i;
        return bits;
    }

    /** @return Whether 15 format bits are a codeword of the format BCH(15,5) code, after the mask. */
    bool validFormat(int bits) {
        const int data = (bits ^ 0x5412) >> 10;
        int rem = data;
        for (int i = 0; i < 10; ++i) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
        return ((data << 10 | rem) ^ 0x5412) == bits;
    }
}

class TestQrCodeGen : public QObject {
    Q_OBJECT

private slots:
    void aContactLinkEncodesAtLevelM() {
        const std::string link = "synapsys://chat.syntagma.site/u/robin#a3f95c21e8d07b4419ce0f6ad53288b1.19ce0f6ad53288b1a3f95c21e8d07b44";
        const QrCode q = encode(link);
        QCOMPARE(q.getErrorCorrectionLevel(), QrCode::Ecc::MEDIUM);
        QCOMPARE(q.getSize(), q.getVersion() * 4 + 17);
        QCOMPARE(q.getVersion(), 6);   // 103 bytes: version 6 holds 106 at level M
        QVERIFY(q.getMask() >= 0 && q.getMask() <= 7);
    }

    void structureReadsBack() {
        for (const std::string& text : { std::string("hello"), std::string(120, 'x'), std::string(600, 'y') }) {
            const QrCode q = encode(text);
            const int n = q.getSize();

            // The three finders, and nothing at the fourth corner.
            QVERIFY(finderAt(q, 0, 0));
            QVERIFY(finderAt(q, n - 7, 0));
            QVERIFY(finderAt(q, 0, n - 7));
            QVERIFY(!finderAt(q, n - 7, n - 7));

            // Light separators beside them, the timing lines between, the dark module.
            for (int i = 0; i < 8; ++i) {
                QVERIFY(!q.getModule(7, i));
                QVERIFY(!q.getModule(i, 7));
                QVERIFY(!q.getModule(n - 8, i));
            }
            for (int i = 8; i < n - 8; ++i) {
                QCOMPARE(q.getModule(i, 6), i % 2 == 0);
                QCOMPARE(q.getModule(6, i), i % 2 == 0);
            }
            QVERIFY(q.getModule(8, n - 8));

            // Both copies of the format bits agree, are a valid code, and say M (00) and the mask used.
            const int first = formatBitsFirst(q);
            QCOMPARE(formatBitsSecond(q), first);
            QVERIFY(validFormat(first));
            const int data = (first ^ 0x5412) >> 10;
            QCOMPARE(data >> 3, 0);
            QCOMPARE(data & 7, q.getMask());

            // Out of bounds is light.
            QVERIFY(!q.getModule(-1, 0));
            QVERIFY(!q.getModule(n, n));
        }
    }

    void capacityPinsTheTables() {
        // Byte mode at level M: version 1 holds 14 bytes, 2 holds 26, 7 holds 122, 10 holds 213, 40 holds 2331.
        const struct { int bytes; int version; } table[] = { { 14, 1 }, { 15, 2 }, { 26, 2 }, { 27, 3 }, { 122, 7 },
                                                             { 123, 8 }, { 213, 10 }, { 214, 11 }, { 2331, 40 } };
        for (const auto& row : table) QCOMPARE(encode(std::string(row.bytes, 'a')).getVersion(), row.version);
        QVERIFY_THROWS_EXCEPTION(qrcodegen::data_too_long, encode(std::string(2332, 'a')));
    }

    void versionInfoFromSeven() {
        // From version 7 the version is written twice beside the finders; its 18 bits read back equal.
        const QrCode q = encode(std::string(122, 'v'));
        QCOMPARE(q.getVersion(), 7);
        const int n = q.getSize();
        int a = 0, b = 0;
        for (int i = 0; i < 18; ++i) {
            if (q.getModule(n - 11 + i % 3, i / 3)) a |= 1 << i;
            if (q.getModule(i / 3, n - 11 + i % 3)) b |= 1 << i;
        }
        QCOMPARE(a, b);
        QCOMPARE(a >> 12, 7);
    }

    void sameTextSameCode() {
        const QrCode a = encode("synapsys://syntagma.site/u/jules#00112233445566778899aabbccddeeff.ffeeddccbbaa99887766554433221100");
        const QrCode b = encode("synapsys://syntagma.site/u/jules#00112233445566778899aabbccddeeff.ffeeddccbbaa99887766554433221100");
        QCOMPARE(a.getSize(), b.getSize());
        QCOMPARE(a.getMask(), b.getMask());
        for (int y = 0; y < a.getSize(); ++y)
            for (int x = 0; x < a.getSize(); ++x) QCOMPARE(a.getModule(x, y), b.getModule(x, y));
    }
};

QTEST_GUILESS_MAIN(TestQrCodeGen)
#include "tst_qrcodegen.moc"
