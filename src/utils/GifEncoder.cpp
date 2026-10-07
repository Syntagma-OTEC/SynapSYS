#include "GifEncoder.h"

#include <QHash>

#include <algorithm>
#include <array>
#include <unordered_map>
#include <vector>

namespace synapsys::utils::GifEncoder {

namespace {
    /** @brief Below this a pixel counts as see-through; GIF has nothing in between. */
    constexpr int kOpaque = 128;

    void put16(QByteArray& out, int v) {
        out.append(char(v & 0xFF));
        out.append(char((v >> 8) & 0xFF));
    }

    // --- Palette -----------------------------------------------------------

    /** @brief A box of colours, split along its widest channel until there are enough. */
    struct Box {
        int begin, end;   // into the colour list
        int widest;       // 0 red, 1 green, 2 blue
        int range;
    };

    int channel(QRgb c, int which) { return which == 0 ? qRed(c) : which == 1 ? qGreen(c) : qBlue(c); }

    void measure(Box& box, const std::vector<QRgb>& colours) {
        int lo[3] = { 255, 255, 255 }, hi[3] = { 0, 0, 0 };
        for (int i = box.begin; i < box.end; ++i)
            for (int c = 0; c < 3; ++c) {
                const int v = channel(colours[i], c);
                lo[c] = std::min(lo[c], v);
                hi[c] = std::max(hi[c], v);
            }

        box.widest = 0;
        box.range = hi[0] - lo[0];
        for (int c = 1; c < 3; ++c)
            if (hi[c] - lo[c] > box.range) {
                box.range = hi[c] - lo[c];
                box.widest = c;
            }
    }

    /** @brief Median cut over the pixels, weighted by how often each colour appears. */
    std::vector<QRgb> cutPalette(std::vector<QRgb> colours, int size) {
        std::vector<QRgb> palette;
        if (colours.empty()) return palette;

        std::vector<Box> boxes{ Box{ 0, int(colours.size()), 0, 0 } };
        measure(boxes[0], colours);

        while (int(boxes.size()) < size) {
            auto pick = std::max_element(boxes.begin(), boxes.end(),
                                         [](const Box& a, const Box& b) { return a.range < b.range; });
            if (pick->range == 0 || pick->end - pick->begin < 2) break;

            Box box = *pick;
            const int c = box.widest;
            const int mid = box.begin + (box.end - box.begin) / 2;
            std::nth_element(colours.begin() + box.begin, colours.begin() + mid, colours.begin() + box.end,
                             [c](QRgb a, QRgb b) { return channel(a, c) < channel(b, c); });
            Box left{ box.begin, mid, 0, 0 }, right{ mid, box.end, 0, 0 };
            measure(left, colours);
            measure(right, colours);
            *pick = left;
            boxes.push_back(right);
        }

        for (const Box& box : boxes) {
            qint64 r = 0, g = 0, b = 0;
            const qint64 n = box.end - box.begin;
            for (int i = box.begin; i < box.end; ++i) {
                r += qRed(colours[i]);
                g += qGreen(colours[i]);
                b += qBlue(colours[i]);
            }
            palette.push_back(qRgb(int(r / n), int(g / n), int(b / n)));
        }
        return palette;
    }

    int nearest(const std::vector<QRgb>& palette, QRgb c) {
        int best = 0, bestDistance = INT_MAX;
        for (int i = 0; i < int(palette.size()); ++i) {
            const int dr = qRed(c) - qRed(palette[i]), dg = qGreen(c) - qGreen(palette[i]), db = qBlue(c) - qBlue(palette[i]);
            const int d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
            if (d < bestDistance) {
                bestDistance = d;
                best = i;
                if (d == 0) break;
            }
        }
        return best;
    }

    // --- LZW ---------------------------------------------------------------

    /** @brief Packs codes least significant bit first, into sub-blocks of at most 255 bytes. */
    class BitWriter {
    public:
        explicit BitWriter(QByteArray& out) : out_(out) {}
        void write(int code, int bits) {
            acc_ |= quint32(code) << count_;
            count_ += bits;
            while (count_ >= 8) {
                byte(char(acc_ & 0xFF));
                acc_ >>= 8;
                count_ -= 8;
            }
        }
        void finish() {
            if (count_ > 0) byte(char(acc_ & 0xFF));
            flushBlock();
            out_.append('\0');
        }
    private:
        void byte(char b) { block_.append(b); if (block_.size() == 255) flushBlock(); }
        void flushBlock() {
            if (block_.isEmpty()) return;
            out_.append(char(block_.size()));
            out_.append(block_);
            block_.clear();
        }
        QByteArray& out_;
        QByteArray block_;
        quint32 acc_ = 0;
        int count_ = 0;
    };

    void lzw(QByteArray& out, const std::vector<quint8>& indices, int minCodeSize) {
        out.append(char(minCodeSize));
        BitWriter bits(out);
        const int clear = 1 << minCodeSize, end = clear + 1;
        int next = end + 1, width = minCodeSize + 1;
        std::unordered_map<quint32, int> table;
        table.reserve(4096);

        bits.write(clear, width);
        if (indices.empty()) {
            bits.write(end, width);
            bits.finish();
            return;
        }

        int prefix = indices[0];
        for (size_t i = 1; i < indices.size(); ++i) {
            const int k = indices[i];
            const quint32 key = (quint32(prefix) << 8) | quint32(k);
            const auto found = table.find(key);
            if (found != table.end()) { prefix = found->second; continue; }

            bits.write(prefix, width);
            if (next < 4096) {
                table.emplace(key, next);
                // The decoder widens as soon as the next code would not fit.
                if (next == (1 << width) && width < 12) ++width;
                ++next;
            } else {
                bits.write(clear, width);
                table.clear();
                next = end + 1;
                width = minCodeSize + 1;
            }
            prefix = k;
        }

        bits.write(prefix, width);
        bits.write(end, width);
        bits.finish();
    }
}

QByteArray encode(const QVector<Frame>& frames, int maxColours, int loopCount) {
    if (frames.isEmpty()) return {};
    const QSize size = frames.first().image.size();
    if (size.isEmpty() || size.width() > 65535 || size.height() > 65535) return {};
    maxColours = std::clamp(maxColours, 2, 256);

    QVector<QImage> images;
    images.reserve(frames.size());
    bool seeThrough = false;
    for (const Frame& f : frames) {
        if (f.image.size() != size) return {};

        QImage img = f.image.convertToFormat(QImage::Format_ARGB32);
        if (!seeThrough && img.hasAlphaChannel()) {
            for (int y = 0; y < img.height() && !seeThrough; ++y) {
                const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
                for (int x = 0; x < img.width(); ++x)
                    if (qAlpha(row[x]) < kOpaque) {
                        seeThrough = true;
                        break;
                    }
            }
        }
        images.append(img);
    }

    QByteArray out("GIF89a");
    put16(out, size.width());
    put16(out, size.height());
    out.append('\0');            // no global colour table: every frame has its own
    out.append('\0');
    out.append('\0');

    if (images.size() > 1) {
        out.append("\x21\xFF\x0BNETSCAPE2.0\x03\x01", 16);
        put16(out, std::clamp(loopCount, 0, 65535));
        out.append('\0');
    }

    for (int i = 0; i < images.size(); ++i) {
        const QImage& img = images[i];
        const QImage* prev = i > 0 ? &images[i - 1] : nullptr;

        // What is written: the whole frame, or the box around what changed.
        QRect area(QPoint(0, 0), size);
        if (!seeThrough && prev) {
            int left = size.width(), top = size.height(), right = -1, bottom = -1;
            for (int y = 0; y < size.height(); ++y) {
                const QRgb* a = reinterpret_cast<const QRgb*>(img.constScanLine(y));
                const QRgb* b = reinterpret_cast<const QRgb*>(prev->constScanLine(y));
                for (int x = 0; x < size.width(); ++x) {
                    if (a[x] == b[x]) continue;
                    left = std::min(left, x); right = std::max(right, x);
                    top = std::min(top, y); bottom = std::max(bottom, y);
                }
            }
            area = right < 0 ? QRect(0, 0, 1, 1) : QRect(QPoint(left, top), QPoint(right, bottom));
        }

        // The colours to cut a palette from, and which pixels need none.
        std::vector<QRgb> colours;
        colours.reserve(size_t(area.width()) * area.height());
        auto skipped = [&](int x, int y, QRgb c) {
            if (seeThrough) return qAlpha(c) < kOpaque;
            return prev && reinterpret_cast<const QRgb*>(prev->constScanLine(y))[x] == c;
        };

        bool anySkipped = false;
        for (int y = area.top(); y <= area.bottom(); ++y) {
            const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = area.left(); x <= area.right(); ++x) {
                if (skipped(x, y, row[x])) { anySkipped = true; continue; }
                colours.push_back(row[x] | 0xFF000000u);
            }
        }

        // A see-through picture marks every frame's index, so that disposing
        // of a frame clears to nothing rather than to a background colour
        // there is no table for.
        const bool transparent = seeThrough || anySkipped || colours.empty();
        std::vector<QRgb> palette = cutPalette(colours, transparent ? maxColours - 1 : maxColours);
        const int transparentIndex = int(palette.size());
        if (transparent) palette.push_back(0);
        if (palette.size() < 2) palette.push_back(0);

        int tableBits = 1;
        while ((1 << tableBits) < int(palette.size())) ++tableBits;

        std::vector<quint8> indices;
        indices.reserve(size_t(area.width()) * area.height());
        QHash<QRgb, quint8> mapped;
        const std::vector<QRgb> opaque(palette.begin(), palette.begin() + (transparent ? transparentIndex : int(palette.size())));

        for (int y = area.top(); y <= area.bottom(); ++y) {
            const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = area.left(); x <= area.right(); ++x) {
                if (transparent && skipped(x, y, row[x])) {
                    indices.push_back(quint8(transparentIndex));
                    continue;
                }
                const QRgb c = row[x] | 0xFF000000u;
                auto it = mapped.constFind(c);
                if (it == mapped.constEnd()) it = mapped.insert(c, quint8(nearest(opaque, c)));
                indices.push_back(*it);
            }
        }

        // Graphic control: disposal, timing, and the see-through index.
        const int delay = frames[i].delayMs > 0 ? std::max(2, (frames[i].delayMs + 5) / 10) : 10;
        const int disposal = seeThrough ? 2 : 1;
        out.append("\x21\xF9\x04", 3);
        out.append(char((disposal << 2) | (transparent ? 1 : 0)));
        put16(out, std::min(delay, 65535));
        out.append(char(transparent ? transparentIndex : 0));
        out.append('\0');

        out.append('\x2C');
        put16(out, area.left());
        put16(out, area.top());
        put16(out, area.width());
        put16(out, area.height());
        out.append(char(0x80 | (tableBits - 1)));

        for (int p = 0; p < (1 << tableBits); ++p) {
            const QRgb c = p < int(palette.size()) ? palette[p] : 0;
            out.append(char(qRed(c)));
            out.append(char(qGreen(c)));
            out.append(char(qBlue(c)));
        }

        lzw(out, indices, std::max(2, tableBits));
    }

    out.append('\x3B');
    return out;
}

}
