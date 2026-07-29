#pragma once

#include <QCache>
#include <QPixmap>
#include <QByteArray>
#include <QString>

class AvatarCache {
public:
    static AvatarCache& instance() {
        static AvatarCache cache;
        return cache;
    }

    QPixmap get(const QString& key, const QString& base64Source, int size) {
        if (QPixmap* cached = m_cache.object(key))
            return *cached;

        QPixmap pixmap;
        if (!base64Source.isEmpty()) {
            pixmap.loadFromData(QByteArray::fromBase64(base64Source.toUtf8()));
            if (!pixmap.isNull()) {
                pixmap = pixmap.scaled(size, size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
            }
        }

        const int cost = qMax(pixmap.width() * pixmap.height() * 4, 1);
        m_cache.insert(key, new QPixmap(pixmap), cost);
        return pixmap;
    }

    void invalidate(const QString& key) {
        m_cache.remove(key);
    }
private:
    AvatarCache() { m_cache.setMaxCost(16*1024*1024); }
    QCache<QString, QPixmap> m_cache;
};