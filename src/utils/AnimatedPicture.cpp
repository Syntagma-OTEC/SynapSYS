#include "AnimatedPicture.h"

#include "GifEncoder.h"
#include "ImagePrep.h"

#include <QBuffer>
#include <QImageReader>

namespace synapsys::utils::AnimatedPicture {

bool isAnimation(const QByteArray& bytes) {
    const QString type = ImagePrep::sniff(bytes);
    if (type != QLatin1String("gif") && type != QLatin1String("webp")) return false;
    // decode() refuses an animation outside the limits, its first frame too.
    return ImagePrep::isAnimated(bytes, type) && !ImagePrep::decode(bytes, type, QSize(64, 64)).isNull();
}

Result make(const QByteArray& source, const QRectF& crop, const QSize& size, qint64 maxBytes) {
    Result result;
    result.bytes = 0;

    const QString type = ImagePrep::sniff(source);
    if (source.size() > kMaxSourceBytes || size.isEmpty() || !isAnimation(source)) {
        result.error = Error::Unreadable;
        return result;
    }

    QByteArray copy = source;
    QBuffer buffer(&copy);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, type.toLatin1());
    reader.setAutoDetectImageFormat(false);
    reader.setDecideFormatFromContent(false);
    reader.setAutoTransform(false);

    const int count = reader.imageCount();
    if (count > kMaxFrames || qint64(size.width()) * size.height() * count > kMaxOutputPixels) {
        result.error = Error::TooManyFrames;
        return result;
    }

    const int loops = reader.loopCount();

    QVector<GifEncoder::Frame> frames;
    frames.reserve(count);
    const QRect area = crop.toAlignedRect();
    while (frames.size() < count) {
        const QImage frame = reader.read();
        if (frame.isNull()) break;

        const QRect clipped = area.intersected(frame.rect());
        if (clipped.isEmpty()) { result.error = Error::Unreadable; return result; }
        frames.append({ frame.copy(clipped).scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                            .convertToFormat(QImage::Format_ARGB32),
                        reader.nextImageDelay() });
    }

    if (frames.size() < 2) { result.error = Error::Unreadable; return result; }

    // Fewer colours first cost the gradients, and only if the file has to shrink.
    for (const int colours : { 256, 96, 48 }) {
        result.gif = GifEncoder::encode(frames, colours, loops < 0 ? 0 : loops);
        if (result.gif.isEmpty()) { result.error = Error::Unreadable; return result; }
        result.bytes = result.gif.size();
        if (result.bytes <= maxBytes) return result;
    }

    result.gif.clear();
    result.error = Error::TooLarge;
    return result;
}

}
