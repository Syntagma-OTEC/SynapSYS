/**
 * @file tst_imageprep.cpp
 * @brief What leaves the machine with an image, and what a received one may be.
 *
 * Every fixture is built here and carries a marker in the metadata that must
 * not survive: a location in EXIF, a comment, an XMP packet. The files are
 * small enough to read in a hex dump, which is the point.
 */

#include <QtTest>
#include <QBuffer>
#include <QImageWriter>

#include "src/media/ImagePrep.h"

namespace ImagePrep = synapsys::utils::ImagePrep;

namespace {
    const QByteArray kSecret = "GPS-52.52N-13.40E";

    quint32 crc32(const QByteArray& data) {
        quint32 crc = 0xFFFFFFFFu;
        for (char ch : data) {
            crc ^= static_cast<quint8>(ch);
            for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
        return ~crc;
    }

    QByteArray be32(quint32 v) {
        QByteArray b(4, '\0');
        for (int i = 0; i < 4; ++i) b[i] = char((v >> (24 - 8 * i)) & 0xFF);
        return b;
    }

    QByteArray le32(quint32 v) {
        QByteArray b(4, '\0');
        for (int i = 0; i < 4; ++i) b[i] = char((v >> (8 * i)) & 0xFF);
        return b;
    }

    QByteArray pngChunk(const QByteArray& type, const QByteArray& data) {
        return be32(quint32(data.size())) + type + data + be32(crc32(type + data));
    }

    QImage picture(int w, int h) {
        QImage img(w, h, QImage::Format_RGB32);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                img.setPixel(x, y, qRgb(x * 255 / w, y * 255 / h, (x / 8 + y / 8) % 2 ? 200 : 40));
        return img;
    }

    QByteArray encoded(const QImage& img, const char* format, int quality = -1) {
        QByteArray out;
        QBuffer b(&out);
        b.open(QIODevice::WriteOnly);

        QImageWriter w(&b, format);
        w.setQuality(quality);
        w.write(img);
        return out;
    }

    // EXIF with an orientation of 6 (turn 90 degrees clockwise to view) and
    // a trailing marker standing in for the GPS block.
    QByteArray exifApp1() {
        QByteArray tiff("MM\0*\0\0\0\x08", 8);
        tiff += QByteArray("\0\x01", 2);                                  // one entry
        tiff += QByteArray("\x01\x12\0\x03\0\0\0\x01\0\x06\0\0", 12);     // Orientation = 6
        tiff += QByteArray(4, '\0');                                      // no next IFD
        tiff += kSecret;

        const QByteArray payload = QByteArray("Exif\0\0", 6) + tiff;
        const int len = payload.size() + 2;
        return QByteArray("\xFF\xE1", 2) + char(len >> 8) + char(len & 0xFF) + payload;
    }

    QByteArray segment(quint8 marker, const QByteArray& payload) {
        const int len = payload.size() + 2;
        return QByteArray(1, char(0xFF)) + char(marker) + char(len >> 8) + char(len & 0xFF) + payload;
    }
}

class TestImagePrep : public QObject {
    Q_OBJECT

private slots:
    void sniffingGoesByContentNotName() {
        QCOMPARE(ImagePrep::sniff(encoded(picture(4, 4), "png")), QStringLiteral("png"));
        QCOMPARE(ImagePrep::sniff(encoded(picture(4, 4), "jpeg")), QStringLiteral("jpeg"));
        QCOMPARE(ImagePrep::sniff(QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\"/>")), QString());
        QCOMPARE(ImagePrep::sniff(QByteArray("BM")), QString());

        QCOMPARE(ImagePrep::prepare(QByteArray("<svg/>")).error, ImagePrep::Error::Unsupported);
    }

    void aJpegLosesItsExifAndKeepsItsRotation() {
        const QByteArray plain = encoded(picture(40, 20), "jpeg", 90);
        // EXIF right after SOI, a comment, and a second picture after the end,
        // the way phones append a preview with metadata of its own.
        QByteArray jpeg = plain.left(2) + exifApp1() + segment(0xFE, kSecret) + plain.mid(2);
        jpeg += QByteArray("\xFF\xD8", 2) + segment(0xE1, QByteArray("Exif\0\0", 6) + kSecret) + QByteArray("\xFF\xD9", 2);

        const auto out = ImagePrep::prepare(jpeg);
        QCOMPARE(out.error, ImagePrep::Error::None);
        QCOMPARE(out.type, QStringLiteral("jpeg"));
        QVERIFY(!out.bytes.contains(kSecret));
        QVERIFY(!out.bytes.contains("Exif"));
        // Turned for real, so it stands the same way without the tag.
        QCOMPARE(out.size, QSize(20, 40));
        QCOMPARE(ImagePrep::decode(out.bytes, QStringLiteral("jpeg")).size(), QSize(20, 40));
    }

    void anUprightJpegIsNotRecompressed() {
        const QByteArray plain = encoded(picture(40, 20), "jpeg", 90);
        const QByteArray withComment = plain.left(2) + segment(0xFE, kSecret) + plain.mid(2);

        const auto out = ImagePrep::prepare(withComment);
        QCOMPARE(out.error, ImagePrep::Error::None);
        QCOMPARE(out.bytes, ImagePrep::stripJpeg(plain));
        QCOMPARE(out.size, QSize(40, 20));
    }

    void theIccProfileSurvives() {
        const QByteArray plain = encoded(picture(8, 8), "jpeg", 90);
        const QByteArray icc = segment(0xE2, QByteArray("ICC_PROFILE\0", 12) + QByteArray("\x01\x01profile", 9));
        const QByteArray stripped = ImagePrep::stripJpeg(plain.left(2) + icc + plain.mid(2));
        QVERIFY(stripped.contains("ICC_PROFILE"));
    }

    void aPngBecomesLosslessWebpWithoutItsText() {
        QImage img(300, 200, QImage::Format_ARGB32);
        img.fill(QColor(30, 31, 34, 255));
        for (int x = 10; x < 290; ++x) img.setPixel(x, 100, qRgba(255, 255, 255, 128));

        QByteArray png = encoded(img, "png");

        // A text chunk right after IHDR, as editors write them.
        const qsizetype afterIhdr = 8 + 12 + 13;
        png.insert(afterIhdr, pngChunk("tEXt", QByteArray("Comment\0", 8) + kSecret));
        QVERIFY(png.contains(kSecret));

        const auto out = ImagePrep::prepare(png);
        QCOMPARE(out.error, ImagePrep::Error::None);
        QCOMPARE(out.type, QStringLiteral("webp"));
        QVERIFY(!out.bytes.contains(kSecret));
        QVERIFY(out.bytes.size() < png.size());

        const QImage back = ImagePrep::decode(out.bytes, QStringLiteral("webp")).convertToFormat(QImage::Format_ARGB32);
        QCOMPARE(back.size(), img.size());
        QVERIFY(back == img);
    }

    void aPngKeepsOnlyWhatDrawsIt() {
        QByteArray png = encoded(picture(16, 16), "png");
        png.insert(8 + 12 + 13, pngChunk("gAMA", be32(45455)));
        QByteArray tagged = png;
        // Known metadata and chunks nobody listed go alike: a keep-list, not a deny-list.
        tagged.insert(8 + 12 + 13, pngChunk("eXIf", kSecret) + pngChunk("tIME", QByteArray(7, '\x01')) + pngChunk("prVt", kSecret));
        QCOMPARE(ImagePrep::stripPng(tagged), png);
    }

    void aWebpLosesItsExifChunkAndItsFlag() {
        const QByteArray simple = encoded(picture(10, 6), "webp", 100);
        QVERIFY(simple.startsWith("RIFF"));
        const QByteArray image = simple.mid(12);   // the VP8L chunk

        QByteArray vp8x("VP8X", 4);
        vp8x += le32(10);
        vp8x += char(0x08);                              // "has EXIF"
        vp8x += QByteArray(3, '\0');
        vp8x += QByteArray("\x09\0\0\x05\0\0", 6);       // canvas 10 x 6, minus one each

        QByteArray exif("EXIF", 4);
        exif += le32(quint32(kSecret.size())) + kSecret;
        if (kSecret.size() & 1) exif += '\0';

        QByteArray unknown("ZZZZ", 4);
        unknown += le32(quint32(kSecret.size())) + kSecret;
        if (kSecret.size() & 1) unknown += '\0';

        const QByteArray body = vp8x + image + exif + unknown;
        const QByteArray webp = QByteArray("RIFF", 4) + le32(quint32(4 + body.size())) + QByteArray("WEBP", 4) + body;
        QVERIFY(!ImagePrep::decode(webp, QStringLiteral("webp")).isNull());

        const QByteArray stripped = ImagePrep::stripWebp(webp);
        QVERIFY(!stripped.isEmpty());
        QVERIFY(!stripped.contains(kSecret));
        QCOMPARE(quint8(stripped[20]) & 0x08, 0);
        QCOMPARE(ImagePrep::decode(stripped, QStringLiteral("webp")).size(), QSize(10, 6));
    }

    void aGifKeepsItsLoopAndLosesItsComments() {
        QByteArray gif("GIF89a\x01\0\x01\0\x80\0\0", 13);
        gif += QByteArray("\0\0\0\xFF\xFF\xFF", 6);                                        // two colours
        gif += QByteArray("\x21\xFE", 2) + char(kSecret.size()) + kSecret + '\0';          // comment
        gif += QByteArray("\x21\xFF\x0BNETSCAPE2.0\x03\x01\0\0\0", 19);                    // loop forever
        gif += QByteArray("\x21\xFF\x0BXMP DataXMP", 14) + char(kSecret.size()) + kSecret + '\0';
        gif += QByteArray("\x2C\0\0\0\0\x01\0\x01\0\0\x02\x02\x44\x01\0\x3B", 16);

        QVERIFY(!ImagePrep::decode(gif, QStringLiteral("gif")).isNull());

        const auto out = ImagePrep::prepare(gif);
        QCOMPARE(out.error, ImagePrep::Error::None);
        QVERIFY(!out.bytes.contains(kSecret));
        QVERIFY(!out.bytes.contains("XMP"));
        QVERIFY(out.bytes.contains("NETSCAPE2.0"));
        QCOMPARE(ImagePrep::decode(out.bytes, QStringLiteral("gif")).size(), QSize(1, 1));
    }

    void truncatedFilesAreRefusedNotRead() {
        const QByteArray jpeg = encoded(picture(40, 20), "jpeg", 90);
        QVERIFY(ImagePrep::stripJpeg(jpeg.left(jpeg.size() / 2)).isEmpty());

        const QByteArray png = encoded(picture(16, 16), "png");
        QVERIFY(ImagePrep::stripPng(png.left(40)).isEmpty());
        QVERIFY(ImagePrep::stripGif(QByteArray("GIF89a\x01\0", 8)).isEmpty());
    }

    void aReceivedFileMustBeWhatTheMessageSays() {
        const QByteArray png = encoded(picture(16, 16), "png");
        QVERIFY(ImagePrep::decode(png, QStringLiteral("jpeg")).isNull());
        QVERIFY(ImagePrep::decode(png, QString()).isNull());

        QCOMPARE(ImagePrep::decode(png, QStringLiteral("png")).size(), QSize(16, 16));
        QCOMPARE(ImagePrep::decode(encoded(picture(400, 200), "png"), QStringLiteral("png"), QSize(100, 100)).size(),
                 QSize(100, 50));
    }

    void aPixelBombIsNotDecoded() {
        // A valid header for 20000 x 20000, and no pixels.
        QByteArray ihdr = be32(20000) + be32(20000) + QByteArray("\x08\x02\0\0\0", 5);
        const QByteArray png = QByteArray("\x89PNG\r\n\x1a\n", 8) + pngChunk("IHDR", ihdr)
                             + pngChunk("IDAT", QByteArray("\x78\x9c\x03\0\0\0\0\x01", 8)) + pngChunk("IEND", {});

        QVERIFY(ImagePrep::decode(png, QStringLiteral("png")).isNull());
        QCOMPARE(ImagePrep::prepare(png).error, ImagePrep::Error::TooManyPixels);
    }

    void aJpegOfTooManyScansIsNotDecoded() {
        // A real picture, then thousands of empty scans before its end: each
        // would be decoded over the whole image.
        const QByteArray plain = encoded(picture(16, 16), "jpeg", 90);
        QVERIFY(!ImagePrep::decode(plain, QStringLiteral("jpeg")).isNull());

        QByteArray bomb = plain.left(plain.size() - 2);
        const QByteArray scan = segment(0xDA, QByteArray("\x01\x01\x00\x00\x3F\x00", 6)) + QByteArray(1, '\0');
        for (int i = 0; i < 2000; ++i) bomb += scan;
        bomb += QByteArray("\xFF\xD9", 2);

        QVERIFY(ImagePrep::decode(bomb, QStringLiteral("jpeg")).isNull());
        QCOMPARE(ImagePrep::prepare(bomb).error, ImagePrep::Error::TooManyPixels);
    }

    void anAnimationIsHeldToMuchSmallerLimits() {
        // A GIF whose frames are 3000 x 3000, 9 MP: within the limit for a
        // picture, over the one for an animation, which is decoded again for
        // every frame for as long as it plays.
        auto gif = [](int edge, int frames) {
            QByteArray g("GIF89a", 6);
            g += char(edge & 0xFF); g += char(edge >> 8); g += char(edge & 0xFF); g += char(edge >> 8);
            g += QByteArray("\x80\0\0", 3) + QByteArray("\0\0\0\xFF\xFF\xFF", 6);
            for (int i = 0; i < frames; ++i) g += QByteArray("\x2C\0\0\0\0\x01\0\x01\0\0\x02\x02\x44\x01\0", 15);
            return g + char(0x3B);
        };

        QVERIFY(!ImagePrep::decode(gif(3000, 1), QStringLiteral("gif"), QSize(64, 64)).isNull());   // a still is fine
        QVERIFY(ImagePrep::decode(gif(3000, 2), QStringLiteral("gif"), QSize(64, 64)).isNull());    // animated is not
        QCOMPARE(ImagePrep::prepare(gif(3000, 2)).error, ImagePrep::Error::TooManyPixels);

        // Qt reports a GIF's first frame, 1 x 1 here, but decodes onto the
        // screen the header declares; that is what is held to the limits.
        QVERIFY(ImagePrep::decode(gif(20000, 1), QStringLiteral("gif"), QSize(64, 64)).isNull());
        QCOMPARE(ImagePrep::imageSize(gif(3000, 2), QStringLiteral("gif")), QSize(3000, 3000));

        // A small animation plays.
        QVERIFY(!ImagePrep::decode(gif(100, 2), QStringLiteral("gif")).isNull());
        QVERIFY(ImagePrep::isAnimated(gif(100, 2), QStringLiteral("gif")));

        // The limits themselves: a frame, the frames, and all of it together.
        QVERIFY(ImagePrep::animationWithinLimits(QSize(2000, 2000), 100));
        QVERIFY(!ImagePrep::animationWithinLimits(QSize(3000, 3000), 2));
        QVERIFY(!ImagePrep::animationWithinLimits(QSize(10, 10), ImagePrep::kMaxAnimationFrames + 1));
        QVERIFY(!ImagePrep::animationWithinLimits(QSize(2000, 2000), 101));   // 404 MP in all
        QVERIFY(!ImagePrep::animationWithinLimits(QSize(), 2));
        // A thousand-frame flood of tiny frames is fine; a pixel count is what costs.
        QVERIFY(ImagePrep::animationWithinLimits(QSize(64, 64), 1000));
    }

    void tooLargeIsRefused() {
        QCOMPARE(ImagePrep::prepare(QByteArray(ImagePrep::kMaxSourceBytes + 1, 'x')).error, ImagePrep::Error::TooLarge);
    }
};

QTEST_GUILESS_MAIN(TestImagePrep)
#include "tst_imageprep.moc"
