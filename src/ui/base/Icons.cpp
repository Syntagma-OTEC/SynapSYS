/**
 * @file Icons.cpp
 * @brief Implementation of Icons.h.
 * @author SashexSRB
 */

#include "Icons.h"

#include "src/theme/ThemeColors.h"

#include <QFile>
#include <QGuiApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPixmapCache>
#include <QSvgRenderer>

namespace synapsys::ui {

namespace {

    bool isIconName(QStringView name) {
        if (name.isEmpty() || name.size() > 64) return false;
        int folders = 0;
        for (const QChar c : name) {
            if (c == QLatin1Char('/')) {
                if (++folders > 1) return false;
                continue;
            }
            if (!(c >= QLatin1Char('a') && c <= QLatin1Char('z')) && !c.isDigit() && c != QLatin1Char('-')) return false;
        }
        return !name.startsWith(QLatin1Char('/')) && !name.endsWith(QLatin1Char('/'));
    }

    /** @brief Draws a themed icon in the colour its mode and tone ask for. */
    class ThemedIconEngine : public QIconEngine {
    public:
        /** @param normal Its colour's role; @p active, under the pointer or selected. */
        ThemedIconEngine(const QString& name, const QString& normal, const QString& active)
            : name_(name), normal_(normal), active_(active) {}

        QIconEngine* clone() const override { return new ThemedIconEngine(name_, normal_, active_); }

        void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
            const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
            painter->drawPixmap(rect, iconPixmap(name_, std::min(rect.width(), rect.height()), colourFor(mode), ratio));
        }

        QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
            return scaledPixmap(size, mode, state, 1.0);
        }

        QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State, qreal scale) override {
            return iconPixmap(name_, std::min(size.width(), size.height()), colourFor(mode), scale);
        }

        QString key() const override { return QStringLiteral("synapsys.themedIcon"); }

    private:
        QColor colourFor(QIcon::Mode mode) const {
            const auto& colors = theme::ThemeColors::instance();
            switch (mode) {
                case QIcon::Disabled: return colors.color(QStringLiteral("text-disabled"));
                case QIcon::Active:
                case QIcon::Selected: return colors.color(active_);
                case QIcon::Normal:   break;
            }
            return colors.color(normal_);
        }

        QString name_;
        QString normal_;
        QString active_;
    };
}

QString iconPath(QStringView name) {
    return isIconName(name) ? QStringLiteral(":/icons/assets/icons/") + name + QStringLiteral(".svg") : QString();
}

bool hasIcon(QStringView name) {
    // Looked up once per name: the resources do not change while the app runs.
    static QHash<QString, bool> known;
    const QString key = name.toString();
    if (const auto it = known.constFind(key); it != known.constEnd()) return *it;

    const QString path = iconPath(name);
    const bool there = !path.isEmpty() && QFile::exists(path);
    known.insert(key, there);
    return there;
}

QPixmap iconPixmap(QStringView name, int size, const QColor& colour, qreal ratio) {
    return tintedIcon(hasIcon(name) ? iconPath(name) : QString(), size, colour, ratio);
}

QPixmap tintedIcon(const QString& resource, int size, const QColor& colour, qreal ratio, qreal bleed) {
    if (ratio <= 0) ratio = qApp ? qApp->devicePixelRatio() : 1.0;
    const QSize device = QSize(size, size) * ratio;
    const QString key = QStringLiteral("tint|%1|%2|%3|%4").arg(resource, colour.name(QColor::HexArgb)).arg(device.width()).arg(bleed);

    QPixmap pm;
    if (!QPixmapCache::find(key, &pm)) {
        pm = QPixmap(device);
        pm.fill(Qt::transparent);
        QSvgRenderer renderer;
        if (!resource.isEmpty() && renderer.load(resource)) {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            const qreal over = device.width() * bleed;
            renderer.render(&p, QRectF(-over, -over, device.width() + 2 * over, device.height() + 2 * over));
            // The files carry their shape in one grey; the colour is painted over it.
            p.setCompositionMode(QPainter::CompositionMode_SourceIn);
            p.fillRect(QRect(QPoint(0, 0), device), colour);
        }
        QPixmapCache::insert(key, pm);
    }
    pm.setDevicePixelRatio(ratio);
    return pm;
}

QIcon themedIcon(QStringView name, IconTone tone) {
    if (!hasIcon(name)) return QIcon();
    const QString normal = tone == IconTone::Danger ? QStringLiteral("danger") : QStringLiteral("text-muted");
    return QIcon(new ThemedIconEngine(name.toString(), normal, QStringLiteral("selected-text")));
}

QIcon tintedIcon(QStringView name, const QString& role) {
    return hasIcon(name) ? QIcon(new ThemedIconEngine(name.toString(), role, role)) : QIcon();
}

}
