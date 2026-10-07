/**
 * @file tst_gifencoder.cpp
 * @brief GifEncoder's output, read back by Qt's own GIF reader.
 *
 * What it writes is uploaded as an avatar or a banner and decoded by every
 * other client, so it has to come back as it went in: the frame count, the
 * timing, the loop, see-through parts, and colours close to the source.
 */

#include <QtTest>
#include <QBuffer>
#include <QImageReader>
#include <QPainter>

#include "src/utils/GifEncoder.h"

using synapsys::utils::GifEncoder::Frame;
using synapsys::utils::GifEncoder::encode;

namespace {
    struct Decoded { QVector<QImage> frames; QVector<int> delays; int loops = -2; };

    Decoded decodeAll(const QByteArray& gif) {
        Decoded d;
        QByteArray copy = gif;
        QBuffer buffer(&copy);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "gif");
        reader.setAutoDetectImageFormat(false);

        d.loops = reader.loopCount();
        while (true) {
            QImage img = reader.read();
            if (img.isNull()) break;
            d.frames.append(img.convertToFormat(QImage::Format_ARGB32));
            d.delays.append(reader.nextImageDelay());
        }

        return d;
    }

    /** @brief Mean difference per channel, over opaque pixels of @p a. */
    double meanError(const QImage& a, const QImage& b) {
        double sum = 0; qint64 n = 0;
        for (int y = 0; y < a.height(); ++y)
            for (int x = 0; x < a.width(); ++x) {
                const QRgb p = a.pixel(x, y), q = b.pixel(x, y);
                if (qAlpha(p) < 128) continue;
                sum += std::abs(qRed(p) - qRed(q)) + std::abs(qGreen(p) - qGreen(q)) + std::abs(qBlue(p) - qBlue(q));
                n += 3;
            }
        return n ? sum / n : 0;
    }

    QImage gradient(int w, int h, int shift) {
        QImage img(w, h, QImage::Format_ARGB32);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                img.setPixel(x, y, qRgb((x * 255 / w + shift) % 256, y * 255 / h, (x + y + shift) % 256));
        return img;
    }

    /** @brief A grey field with a red square moving across it. */
    QVector<Frame> movingSquare(int frames, int size) {
        QVector<Frame> out;
        for (int i = 0; i < frames; ++i) {
            QImage img(size, size, QImage::Format_ARGB32);
            img.fill(qRgb(40, 44, 52));
            QPainter p(&img);
            p.fillRect(QRect(i * 8 % (size - 24), 20, 24, 24), QColor(200, 20, 30));
            p.end();
            out.append({ img, 40 + i });
        }

        return out;
    }
}

class TestGifEncoder : public QObject {
    Q_OBJECT
private slots:
    void aStillFrameComesBack() {
        const QImage src = gradient(64, 48, 0);
        const Decoded d = decodeAll(encode({ { src, 0 } }));

        QCOMPARE(d.frames.size(), 1);
        QCOMPARE(d.frames.first().size(), src.size());
        QVERIFY2(meanError(src, d.frames.first()) < 6.0, qPrintable(QString::number(meanError(src, d.frames.first()))));
    }

    void framesTimingAndTheLoopComeBack() {
        const QVector<Frame> src = movingSquare(12, 128);
        const QByteArray gif = encode(src, 256, 3);
        const Decoded d = decodeAll(gif);

        QCOMPARE(d.frames.size(), 12);
        QCOMPARE(d.loops, 3);

        for (int i = 0; i < 12; ++i) {
            QCOMPARE(d.delays[i], (src[i].delayMs + 5) / 10 * 10);
            QVERIFY2(meanError(src[i].image, d.frames[i]) < 2.0, qPrintable(QString::number(i)));
        }
    }

    void foreverIsTheDefault() {
        QCOMPARE(decodeAll(encode(movingSquare(3, 64))).loops, -1);
    }

    void onlyWhatChangesIsWrittenAgain() {
        // A noisy background, so that writing a frame whole would cost what the first did.
        QVector<Frame> moving;
        const QImage field = gradient(256, 256, 0);
        for (int i = 0; i < 20; ++i) {
            QImage img = field;
            QPainter p(&img);
            p.fillRect(QRect(i * 8, 20, 24, 24), QColor(200, 20, 30));
            p.end();
            moving.append({ img, 40 });
        }

        const QByteArray gif = encode(moving);
        const QByteArray firstOnly = encode({ moving.first() });

        // Each later frame is the box around the square's old and new place,
        // a small part of the frame: together far less than nineteen whole ones.
        QVERIFY2(gif.size() - firstOnly.size() < 19 * firstOnly.size() / 5,
                 qPrintable(QString("%1 vs %2").arg(gif.size()).arg(firstOnly.size())));

        const Decoded d = decodeAll(gif);
        QCOMPARE(d.frames.size(), 20);
        for (int i = 0; i < 20; ++i) QVERIFY2(meanError(moving[i].image, d.frames[i]) < 6.0, qPrintable(QString::number(i)));
    }

    void anUnchangedFrameStillKeepsItsTime() {
        QVector<Frame> src = movingSquare(2, 64);
        src.insert(1, { src[0].image, 500 });
        const Decoded d = decodeAll(encode(src));

        QCOMPARE(d.frames.size(), 3);
        QCOMPARE(d.delays[1], 500);
        QVERIFY(meanError(src[0].image, d.frames[1]) < 2.0);
    }

    void seeThroughPartsStaySeeThrough() {
        QVector<Frame> src;
        for (int i = 0; i < 4; ++i) {
            QImage img(32, 32, QImage::Format_ARGB32);
            img.fill(Qt::transparent);
            QPainter p(&img);
            p.fillRect(QRect(i * 6, 8, 10, 10), QColor(10, 200, 90));
            p.end();
            src.append({ img, 50 });
        }

        const Decoded d = decodeAll(encode(src));
        QCOMPARE(d.frames.size(), 4);

        for (int i = 0; i < 4; ++i) {
            // Where the square was a frame ago is clear again, not left behind.
            QCOMPARE(qAlpha(d.frames[i].pixel(31, 31)), 0);
            QCOMPARE(qAlpha(d.frames[i].pixel(i * 6 + 5, 13)), 255);
            if (i > 0) QCOMPARE(qAlpha(d.frames[i].pixel((i - 1) * 6, 8)), 0);
        }
    }

    void fewerColoursMakeASmallerFile() {
        QVector<Frame> src;
        for (int i = 0; i < 6; ++i) src.append({ gradient(160, 120, i * 9), 60 });
        const QByteArray full = encode(src, 256), fewer = encode(src, 48);

        QVERIFY(!decodeAll(fewer).frames.isEmpty());
        QVERIFY2(fewer.size() < full.size(), qPrintable(QString("%1 vs %2").arg(fewer.size()).arg(full.size())));
    }

    void aLongNoisyFrameFillsTheCodeTable() {
        // Enough distinct runs that the LZW table fills and is cleared mid-frame.
        QImage noise(300, 300, QImage::Format_ARGB32);
        quint32 seed = 7;
        for (int y = 0; y < 300; ++y)
            for (int x = 0; x < 300; ++x) {
                seed = seed * 1664525u + 1013904223u;
                noise.setPixel(x, y, qRgb(seed >> 24, (seed >> 16) & 0xFF, (seed >> 8) & 0xFF));
            }

        const Decoded d = decodeAll(encode({ { noise, 0 } }, 16));
        QCOMPARE(d.frames.size(), 1);
        QCOMPARE(d.frames.first().size(), QSize(300, 300));
    }

    void framesOfDifferentSizesAreRefused() {
        QCOMPARE(encode({ { gradient(10, 10, 0), 0 }, { gradient(11, 10, 0), 0 } }), QByteArray());
        QCOMPARE(encode({}), QByteArray());
    }
};

QTEST_MAIN(TestGifEncoder)
#include "tst_gifencoder.moc"
