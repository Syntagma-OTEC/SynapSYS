#include "Wallpaper.h"

#include "ThemeColors.h"
#include "src/platform/AppPaths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QSaveFile>
#include <QSettings>
#include <QFutureWatcher>
#include <QtConcurrent>

#include <algorithm>
#include <utility>
#include <vector>

namespace synapsys::theme {

namespace {
    constexpr auto kOpacityKey = "wallpaper/opacity";
    constexpr auto kBlurKey    = "wallpaper/blur";

    // Enough for any screen; a larger source is refused before it is decoded.
    constexpr int     kMaxSourceEdge  = 16384;
    constexpr qint64  kMaxSourceBytes = 64ll * 1024 * 1024;

    // One horizontal box pass over every row: the running sum of a window
    // 2r+1 wide, edges clamped, each channel apart.
    void boxPassRows(QImage& img, int r) {
        const int w = img.width(), h = img.height();
        const int span = 2 * r + 1;
        std::vector<quint32> line(static_cast<size_t>(w));
        for (int y = 0; y < h; ++y) {
            auto* row = reinterpret_cast<quint32*>(img.scanLine(y));
            std::copy(row, row + w, line.begin());
            quint32 sa = 0, sr = 0, sg = 0, sb = 0;
            auto add = [&](quint32 p, int sign) {
                sa += sign * int(qAlpha(p)); sr += sign * int(qRed(p)); sg += sign * int(qGreen(p)); sb += sign * int(qBlue(p));
            };

            for (int i = -r; i <= r; ++i) add(line[size_t(std::clamp(i, 0, w - 1))], 1);
            for (int x = 0; x < w; ++x) {
                row[x] = qRgba(int(sr / span), int(sg / span), int(sb / span), int(sa / span));
                add(line[size_t(std::clamp(x - r, 0, w - 1))], -1);
                add(line[size_t(std::clamp(x + r + 1, 0, w - 1))], 1);
            }
        }
    }
}

Wallpaper& Wallpaper::instance() {
    static Wallpaper wallpaper;
    return wallpaper;
}

Wallpaper::Wallpaper() {
    QSettings settings;
    opacity_ = std::clamp(settings.value(kOpacityKey, kDefaultOpacity).toInt(), kMinOpacity, 100);
    blur_ = std::clamp(settings.value(kBlurKey, 0).toInt(), 0, kMaxBlur);

    // Our own copy, written by setImage(); read with the same limits as any picture.
    if (QFile::exists(storedPath())) {
        QImageReader reader(storedPath());
        reader.setAutoTransform(true);
        const QSize size = reader.size();
        if (size.isValid() && size.width() <= kStoredEdge && size.height() <= kStoredEdge) image_ = reader.read();
    }

    rebuild();
}

QString Wallpaper::storedPath() {
    return QDir(utils::appDataDir()).filePath(QStringLiteral("wallpaper.jpg"));
}

bool Wallpaper::setImage(const QString& path) {
    const QFileInfo info(path);
    if (!info.isFile() || info.size() <= 0 || info.size() > kMaxSourceBytes) return false;

    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0
        || size.width() > kMaxSourceEdge || size.height() > kMaxSourceEdge) return false;

    // Decoded straight to the size it is kept at, so a huge photo never sits in memory whole.
    if (size.width() > kStoredEdge || size.height() > kStoredEdge)
        reader.setScaledSize(size.scaled(kStoredEdge, kStoredEdge, Qt::KeepAspectRatio));
    QImage image = reader.read();
    if (image.isNull()) return false;
    image = image.convertToFormat(QImage::Format_RGB32);

    // Re-encoded, not copied: what is kept is a plain JPEG this app wrote.
    QSaveFile out(storedPath());
    if (!out.open(QIODevice::WriteOnly) || !image.save(&out, "JPEG", 90) || !out.commit()) return false;

    // The new picture unblurred until its blur is in, never the old one's blur.
    image_ = image;
    blurred_ = QImage();
    rebuild();
    emit changed();
    return true;
}

void Wallpaper::clear() {
    if (image_.isNull() && !QFile::exists(storedPath())) return;

    QFile::remove(storedPath());
    image_ = QImage();
    rebuild();
    emit changed();
}

void Wallpaper::setOpacity(int percent) {
    percent = std::clamp(percent, kMinOpacity, 100);
    if (percent == opacity_) return;
    opacity_ = percent;
    QSettings().setValue(kOpacityKey, opacity_);
    ThemeColors::instance().setSurfaceOpacity(enabled() ? opacity_ / 100.0 : 1.0);
    emit changed();
}

void Wallpaper::setBlur(int radius) {
    radius = std::clamp(radius, 0, kMaxBlur);
    if (radius == blur_) return;
    blur_ = radius;
    QSettings().setValue(kBlurKey, blur_);
    rebuild();
    emit changed();
}

void Wallpaper::boxBlur(QImage& image, int radius) {
    if (radius <= 0 || image.isNull()) return;
    if (image.format() != QImage::Format_ARGB32_Premultiplied)
        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);

    // Three box passes each way approach a Gaussian a little wider than the radius.
    const int r = std::max(1, radius);
    for (int pass = 0; pass < 3; ++pass) boxPassRows(image, r);

    QTransform turn;
    turn.rotate(90);
    image = image.transformed(turn);
    for (int pass = 0; pass < 3; ++pass) boxPassRows(image, r);
    image = image.transformed(turn.inverted());
}

void Wallpaper::rebuild() {
    cover_ = QPixmap();
    coverSize_ = QSize();
    ThemeColors::instance().setSurfaceOpacity(enabled() ? opacity_ / 100.0 : 1.0);
    ++generation_;

    if (image_.isNull()) { blurred_ = QImage(); blurAgain_ = false; return; }
    if (blur_ <= 0) { blurred_ = image_; blurAgain_ = false; return; }

    // Until the blur is in, what was shown stays: the picture itself the first time.
    if (blurred_.isNull()) blurred_ = image_;

    // One at a time; a slider dragged meanwhile gets the last place it stopped at.
    if (blurring_) { blurAgain_ = true; return; }
    startBlur();
}

void Wallpaper::startBlur() {
    blurring_ = true;
    blurAgain_ = false;

    const QImage source = image_;
    const int radius = std::max(1, blur_ / 2);
    const quint64 generation = generation_;

    auto* watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, generation] {
        const QImage done = watcher->result();
        watcher->deleteLater();
        blurring_ = false;

        if (generation == generation_) {
            blurred_ = done;
            cover_ = QPixmap();
            coverSize_ = QSize();
            emit changed();
            return;
        }
        if (std::exchange(blurAgain_, false)) startBlur();
    });

    // Blurred at half size: the blur hides the difference, and it is a quarter of the work.
    watcher->setFuture(QtConcurrent::run([source, radius] {
        QImage half = source.scaled(source.size() / 2, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        boxBlur(half, radius);
        return half;
    }));
}

QPixmap Wallpaper::coverFor(const QSize& size, qreal ratio) {
    if (blurred_.isNull() || size.isEmpty()) return QPixmap();
    if (!cover_.isNull() && coverSize_ == size && qFuzzyCompare(coverRatio_, ratio)) return cover_;

    const QSize device = size * ratio;
    const QImage filled = blurred_.scaled(device, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    const QRect crop((filled.width() - device.width()) / 2, (filled.height() - device.height()) / 2,
                     device.width(), device.height());
    cover_ = QPixmap::fromImage(filled.copy(crop));
    cover_.setDevicePixelRatio(ratio);
    coverSize_ = size;
    coverRatio_ = ratio;
    return cover_;
}

}
