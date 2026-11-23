#include "ImagePrep.h"

#include <QBuffer>
#include <QColorSpace>
#include <QImageReader>
#include <QImageWriter>

#include <algorithm>

namespace synapsys::utils::ImagePrep {

namespace {
    quint8 at(const QByteArray& d, qsizetype i) { return static_cast<quint8>(d[i]); }

    quint32 be16(const QByteArray& d, qsizetype i) { return (at(d, i) << 8) | at(d, i + 1); }

    quint32 be32(const QByteArray& d, qsizetype i) {
        return (quint32(at(d, i)) << 24) | (quint32(at(d, i + 1)) << 16) | (quint32(at(d, i + 2)) << 8) | at(d, i + 3);
    }

    quint32 le32(const QByteArray& d, qsizetype i) {
        return quint32(at(d, i)) | (quint32(at(d, i + 1)) << 8) | (quint32(at(d, i + 2)) << 16) | (quint32(at(d, i + 3)) << 24);
    }

    QByteArray le32Bytes(quint32 v) {
        QByteArray out(4, '\0');
        for (int i = 0; i < 4; ++i) out[i] = static_cast<char>((v >> (8 * i)) & 0xFF);
        return out;
    }

    /**
     * @brief The size an image is decoded at.
     *
     * Qt's GIF reader reports its first frame's size, but decodes every frame
     * onto the logical screen the header declares, which can be far larger:
     * the limits are held against the larger of the two.
     */
    QSize decodedSize(const QByteArray& d, const QString& type, const QSize& reported) {
        if (type != QLatin1String("gif") || d.size() < 10) return reported;
        const QSize screen(int(at(d, 6) | (at(d, 7) << 8)), int(at(d, 8) | (at(d, 9) << 8)));
        if (!reported.isValid()) return screen;
        return QSize(std::max(screen.width(), reported.width()), std::max(screen.height(), reported.height()));
    }

    bool withinLimits(const QSize& s) {
        return s.isValid() && s.width() > 0 && s.height() > 0
            && s.width() <= kMaxEdge && s.height() <= kMaxEdge
            && qint64(s.width()) * s.height() <= kMaxPixels;
    }

    /**
     * @brief Most scans a JPEG may have.
     *
     * A progressive JPEG is decoded once per scan, each over the whole image:
     * thousands of tiny scans hold a decoder thread for minutes. Real ones
     * have a dozen or so.
     */
    constexpr qsizetype kMaxJpegScans = 100;

    /**
     * @brief Whether a JPEG's scans are within kMaxJpegScans; anything else passes.
     *
     * Counted as start-of-scan markers: inside coded data a 0xFF is always
     * followed by 0x00 or a restart, so each one found is a marker (or one
     * of an embedded thumbnail's, which only counts against it).
     */
    bool scansWithinLimits(const QByteArray& bytes, const QString& type) {
        if (type != QLatin1String("jpeg")) return true;
        return bytes.count(QByteArrayView("\xFF\xDA", 2)) <= kMaxJpegScans;
    }

    /** @brief A reader pinned to one decoder, never guessing from the bytes. */
    template <typename F>
    auto withReader(const QByteArray& bytes, const QString& type, F&& use) {
        QByteArray copy = bytes;
        QBuffer buffer(&copy);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, type.toLatin1());
        reader.setAutoDetectImageFormat(false);
        reader.setDecideFormatFromContent(false);
        reader.setAutoTransform(false);
        return use(reader);
    }

    /** @brief The pixels alone: no text keys, which Qt's writers would put back into the file. */
    QImage withoutText(const QImage& img) {
        QImage clean(img.constBits(), img.width(), img.height(), img.bytesPerLine(), img.format());
        clean = clean.copy();
        clean.setColorSpace(img.colorSpace());
        return clean;
    }

    QByteArray encode(const QImage& img, const char* format, int quality) {
        QByteArray out;
        QBuffer buffer(&out);
        buffer.open(QIODevice::WriteOnly);
        QImageWriter writer(&buffer, format);
        writer.setQuality(quality);
        return writer.write(img) ? out : QByteArray();
    }

    bool keepJpegSegment(quint8 marker, const QByteArray& segment) {
        if (marker == 0xFE) return false;                       // COM
        if (marker < 0xE0 || marker > 0xEF) return true;        // tables, frames, scans
        if (marker == 0xE0 || marker == 0xEE) return true;      // JFIF, Adobe colour transform
        if (marker == 0xE2) return segment.mid(4, 12) == QByteArray("ICC_PROFILE\0", 12);
        return false;                                           // EXIF, XMP, IPTC and the rest
    }

    bool pngHasChunk(const QByteArray& png, const char* type) {
        for (qsizetype pos = 8; pos + 12 <= png.size();) {
            const quint32 len = be32(png, pos);
            if (len > quint32(png.size() - pos - 12)) return false;
            if (png.mid(pos + 4, 4) == type) return true;
            if (png.mid(pos + 4, 4) == "IDAT") return false;
            pos += 12 + len;
        }
        return false;
    }

    /** @brief Walks GIF data sub-blocks from @p pos, copying them to @p sink if given. */
    bool gifSubBlocks(const QByteArray& d, qsizetype& pos, QByteArray* sink) {
        while (true) {
            if (pos >= d.size()) return false;
            const int len = at(d, pos);
            if (sink) sink->append(d[pos]);
            ++pos;
            if (len == 0) return true;
            if (pos + len > d.size()) return false;
            if (sink) sink->append(d.mid(pos, len));
            pos += len;
        }
    }
}

QString sniff(const QByteArray& bytes) {
    if (bytes.startsWith("\x89PNG\r\n\x1a\n")) return QStringLiteral("png");
    if (bytes.startsWith("\xFF\xD8\xFF")) return QStringLiteral("jpeg");
    if (bytes.startsWith("GIF87a") || bytes.startsWith("GIF89a")) return QStringLiteral("gif");
    if (bytes.size() >= 12 && bytes.startsWith("RIFF") && bytes.mid(8, 4) == "WEBP") return QStringLiteral("webp");
    return {};
}

QByteArray stripJpeg(const QByteArray& d) {
    const qsizetype n = d.size();
    if (n < 4 || at(d, 0) != 0xFF || at(d, 1) != 0xD8) return {};

    QByteArray out = d.left(2);
    qsizetype pos = 2;
    bool inScan = false, sawScan = false;

    while (pos < n) {
        if (inScan) {
            // Entropy-coded data: FF 00 is a stuffed byte and FF D0-D7 a restart,
            // both part of it; any other marker ends it.
            const qsizetype start = pos;
            while (pos + 1 < n) {
                if (at(d, pos) == 0xFF) {
                    const quint8 next = at(d, pos + 1);
                    if (next == 0x00 || (next >= 0xD0 && next <= 0xD7)) { pos += 2; continue; }
                    if (next != 0xFF) break;
                }
                ++pos;
            }

            if (pos + 1 >= n) return {};

            out.append(d.mid(start, pos - start));
            inScan = false;
            continue;
        }

        if (at(d, pos) != 0xFF) return {};
        while (pos + 1 < n && at(d, pos + 1) == 0xFF) ++pos;   // fill bytes
        if (pos + 1 >= n) return {};
        const quint8 marker = at(d, pos + 1);

        // The end of the main image. What a phone appends after it, depth
        // maps, previews, each with metadata of its own, is left behind.
        if (marker == 0xD9) {
            if (!sawScan) return {};
            out.append("\xFF\xD9", 2);
            return out;
        }

        if (marker == 0xD8) return {};
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
            out.append(d.mid(pos, 2));
            pos += 2;
            continue;
        }

        if (pos + 4 > n) return {};
        const quint32 len = be16(d, pos + 2);
        if (len < 2 || pos + 2 + qsizetype(len) > n) return {};

        const QByteArray segment = d.mid(pos, 2 + len);
        if (keepJpegSegment(marker, segment)) out.append(segment);
        pos += 2 + len;
        if (marker == 0xDA) inScan = sawScan = true;
    }
    return {};
}

QByteArray stripPng(const QByteArray& d) {
    if (sniff(d) != QLatin1String("png")) return {};
    static const QByteArrayList kDropped = { "tEXt", "zTXt", "iTXt", "eXIf", "tIME" };

    QByteArray out = d.left(8);
    for (qsizetype pos = 8; pos + 12 <= d.size();) {
        const quint32 len = be32(d, pos);
        if (len > quint32(d.size() - pos - 12)) return {};
        const QByteArray type = d.mid(pos + 4, 4);
        if (!kDropped.contains(type)) out.append(d.mid(pos, 12 + len));
        pos += 12 + len;
        if (type == "IEND") return out;
    }
    return {};
}

QByteArray stripWebp(const QByteArray& d) {
    if (sniff(d) != QLatin1String("webp")) return {};
    const qsizetype end = std::min<qsizetype>(d.size(), 8 + qsizetype(le32(d, 4)));

    QByteArray body;
    qsizetype pos = 12;
    while (pos + 8 <= end) {
        const QByteArray fourcc = d.mid(pos, 4);
        const qsizetype size = le32(d, pos + 4);
        if (size > end - pos - 8) return {};
        const qsizetype padded = std::min<qsizetype>(size + (size & 1), end - pos - 8);
        if (fourcc != "EXIF" && fourcc != "XMP ") body.append(d.mid(pos, 8 + padded));
        pos += 8 + padded;
    }

    if (body.isEmpty()) return {};

    // The extended header announces which chunks follow; it must stop
    // announcing the ones that are gone.
    if (body.startsWith("VP8X") && body.size() >= 9)
        body[8] = static_cast<char>(at(body, 8) & ~0x0C);

    return QByteArray("RIFF") + le32Bytes(quint32(4 + body.size())) + QByteArray("WEBP") + body;
}

QByteArray stripGif(const QByteArray& d) {
    if (sniff(d) != QLatin1String("gif") || d.size() < 13) return {};

    QByteArray out = d.left(13);
    qsizetype pos = 13;
    const quint8 screen = at(d, 10);
    if (screen & 0x80) {
        const qsizetype table = 3 * (1 << ((screen & 7) + 1));
        if (pos + table > d.size()) return {};
        out.append(d.mid(pos, table));
        pos += table;
    }

    bool sawImage = false;
    while (true) {
        // A missing trailer is common and harmless once there is a picture.
        if (pos >= d.size()) {
            if (!sawImage) return {};
            out.append(char(0x3B));
            return out;
        }

        const quint8 block = at(d, pos);
        if (block == 0x3B) {
            out.append(char(0x3B));
            return out;
        }

        if (block == 0x2C) {
            if (pos + 10 > d.size()) return {};
            out.append(d.mid(pos, 10));
            const quint8 local = at(d, pos + 9);
            pos += 10;

            if (local & 0x80) {
                const qsizetype table = 3 * (1 << ((local & 7) + 1));
                if (pos + table > d.size()) return {};
                out.append(d.mid(pos, table));
                pos += table;
            }

            if (pos >= d.size()) return {};
            out.append(d[pos++]);   // LZW minimum code size
            if (!gifSubBlocks(d, pos, &out)) return {};
            sawImage = true;
            continue;
        }

        if (block == 0x21) {
            if (pos + 2 > d.size()) return {};
            const quint8 label = at(d, pos + 1);
            qsizetype p = pos + 2;
            bool keep = label != 0xFE;   // comments go

            if (label == 0xFF) {
                // Only looping survives: XMP and the rest ride in application blocks.
                const QByteArray app = (p < d.size() && at(d, p) >= 11) ? d.mid(p + 1, 11) : QByteArray();
                keep = app == "NETSCAPE2.0" || app == "ANIMEXTS1.0";
            }

            if (keep) out.append(d.mid(pos, 2));
            if (!gifSubBlocks(d, p, keep ? &out : nullptr)) return {};
            pos = p;
            continue;
        }

        if (!sawImage) return {};
        out.append(char(0x3B));
        return out;
    }
}

Prepared prepare(const QByteArray& source) {
    Prepared out;
    if (source.size() > kMaxSourceBytes) {
        out.error = Error::TooLarge;
        return out;
    }

    out.type = sniff(source);
    if (out.type.isEmpty()) {
        out.error = Error::Unsupported;
        return out;
    }

    QImageIOHandler::Transformations turn = QImageIOHandler::TransformationNone;
    int frames = 1;
    QSize canvas;

    const bool readable = withReader(source, out.type, [&](QImageReader& r) {
        out.size = r.size();
        canvas = decodedSize(source, out.type, out.size);
        frames = r.supportsAnimation() ? r.imageCount() : 1;
        out.animated = frames > 1;
        turn = r.transformation();
        return r.canRead();
    });

    if (!readable || !out.size.isValid()) {
        out.error = Error::Unreadable;
        return out;
    }

    if (!withinLimits(out.size) || !withinLimits(canvas) || !scansWithinLimits(source, out.type)) {
        out.error = Error::TooManyPixels;
        return out;
    }

    // Nothing is sent that every other client would refuse to show.
    if (out.animated && !animationWithinLimits(canvas, frames)) {
        out.error = Error::TooManyPixels;
        return out;
    }

    if (out.type == QLatin1String("jpeg")) {
        out.bytes = stripJpeg(source);

        if (turn != QImageIOHandler::TransformationNone) {
            // The rotation is in the EXIF about to be dropped, so it is applied
            // to the pixels instead; the one case a JPEG is re-encoded.
            QImage img = withReader(source, out.type, [](QImageReader& r) {
                r.setAutoTransform(true);
                return r.read();
            });

            if (img.isNull()) {
                out.error = Error::Unreadable;
                return out;
            }

            out.bytes = stripJpeg(encode(withoutText(img), "jpeg", 92));
            out.size = img.size();
        }
    } else if (out.type == QLatin1String("png")) {
        out.bytes = stripPng(source);

        // Lossless WebP, pixel for pixel, when it is smaller. An animated PNG
        // stays one: Qt reads only its first frame.
        if (!out.bytes.isEmpty() && !pngHasChunk(out.bytes, "acTL")
            && QImageWriter::supportedImageFormats().contains("webp")) {
            const QImage img = withReader(out.bytes, out.type, [](QImageReader& r) { return r.read(); });
            if (!img.isNull()) {
                const QByteArray webp = encode(withoutText(img), "webp", 100);
                if (!webp.isEmpty() && webp.size() < out.bytes.size() * 95 / 100) {
                    out.bytes = webp;
                    out.type = QStringLiteral("webp");
                }
            }
        }
    } else if (out.type == QLatin1String("webp")) {
        out.bytes = stripWebp(source);
    } else {
        out.bytes = stripGif(source);
    }

    if (out.bytes.isEmpty()) {
        out.error = Error::Unreadable;
        return out;
    }

    if (out.bytes.size() > kMaxBytes) {
        out.error = Error::TooLarge;
        out.bytes.clear();
        return out;
    }
    return out;
}

QImage decode(const QByteArray& bytes, const QString& type, const QSize& bound) {
    if (type.isEmpty() || sniff(bytes) != type || !scansWithinLimits(bytes, type)) return {};
    return withReader(bytes, type, [&](QImageReader& r) -> QImage {
        const QSize size = r.size();
        const QSize canvas = decodedSize(bytes, type, size);
        if (!withinLimits(size) || !withinLimits(canvas)) return {};

        // An animation is refused whole, its first frame too: it would be
        // played from the same file, frame after frame.
        if (r.supportsAnimation()) {
            const int frames = r.imageCount();
            if (frames > 1 && !animationWithinLimits(canvas, frames)) return {};
        }

        if (bound.isValid() && !bound.isEmpty() && (size.width() > bound.width() || size.height() > bound.height()))
            r.setScaledSize(size.scaled(bound, Qt::KeepAspectRatio).expandedTo(QSize(1, 1)));
        return r.read();
    });
}

bool isAnimated(const QByteArray& bytes, const QString& type) {
    if (type != QLatin1String("gif") && type != QLatin1String("webp")) return false;
    if (sniff(bytes) != type) return false;
    return withReader(bytes, type, [](QImageReader& r) { return r.supportsAnimation() && r.imageCount() > 1; });
}

QSize imageSize(const QByteArray& bytes, const QString& type) {
    if (type.isEmpty() || sniff(bytes) != type) return {};
    return withReader(bytes, type, [&](QImageReader& r) { return decodedSize(bytes, type, r.size()); });
}

bool animationWithinLimits(const QSize& frameSize, int frames) {
    if (!frameSize.isValid() || frames < 1 || frames > kMaxAnimationFrames) return false;
    const qint64 pixels = qint64(frameSize.width()) * frameSize.height();
    return pixels <= kMaxAnimatedPixels && pixels * frames <= kMaxAnimationTotalPixels;
}

}
