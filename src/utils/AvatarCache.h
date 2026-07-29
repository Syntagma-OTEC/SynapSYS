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
        if (Entry* cached = m_cache.object(key); cached && cached->source == base64Source)
            return cached->pixmap;

        QPixmap pixmap;
        if (!base64Source.isEmpty()) {
            pixmap.loadFromData(QByteArray::fromBase64(base64Source.toUtf8()));
            if (!pixmap.isNull()) {
                pixmap = pixmap.scaled(size, size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
            }
        }

        const int cost = qMax(pixmap.width() * pixmap.height() * 4, 1);
        m_cache.insert(key, new Entry{base64Source, pixmap}, cost);
        return pixmap;
    }
private:
    struct Entry { QString source; QPixmap pixmap; };
    QCache<QString, Entry> m_cache;
};