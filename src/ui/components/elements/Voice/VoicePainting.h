#pragma once

#include "VoiceRoomsPanel.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"
#include "src/utils/AvatarCache.h"

#include <QCoreApplication>
#include <QHash>
#include <QPainter>
#include <QPixmap>
#include <QStringView>
#include <QVector>

#include <algorithm>
#include <iterator>

/**
 * @brief What a person in a call looks like, alike in the rooms panel and the channel list.
 */
namespace voicepaint {

    /**
     * @brief The faces drawn so far, by who and how large, so a repaint does not draw them again.
     *
     * Emptied whenever a decoded picture lands or an animated one moves on, and, past kMaxFaces, of the quarter least lately used.
     */
    class FaceCache : public QObject {
    public:
        static constexpr int kMaxFaces = 1024;

        static FaceCache& instance() {
            static FaceCache* cache = new FaceCache(QCoreApplication::instance());
            return *cache;
        }

        QPixmap get(const QString& who, const QString& avatar, int size) {
            const QString key = who + QLatin1Char('|') + QString::number(size);
            const auto it = faces_.find(key);
            if (it != faces_.end() && sameAvatar(it->avatar, avatar)) {
                it->used = ++clock_;
                return it->pixmap;
            }

            const QPixmap made = MemberItemDelegate::avatarFor(who, avatar, size, QColor(), QColor());
            if (it == faces_.end() && faces_.size() >= kMaxFaces) evict();
            faces_.insert(key, { avatar, made, ++clock_ });
            return made;
        }

    private:
        struct Face {
            QString avatar;  ///< What it was drawn from: a changed picture is a new face.
            QPixmap pixmap;
            quint64 used = 0;   ///< When it was last asked for, by the cache's clock.
        };

        /** @brief Lets go of the quarter least lately used: a stage's audience does not make every paint start over. */
        void evict() {
            QVector<quint64> stamps;
            stamps.reserve(faces_.size());
            for (const Face& f : std::as_const(faces_)) stamps.append(f.used);

            const auto cut = stamps.begin() + stamps.size() / 4;
            std::nth_element(stamps.begin(), cut, stamps.end());
            const quint64 below = *cut;
            for (auto it = faces_.begin(); it != faces_.end();)
                it = it->used <= below ? faces_.erase(it) : std::next(it);
        }

        explicit FaceCache(QObject* parent) : QObject(parent) {
            auto forget = [this] { faces_.clear(); };
            connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, forget);
            connect(&AvatarCache::instance(), &AvatarCache::framesAdvanced, this, forget);
        }

        /** @brief Whether @p held is @p now, by its data first: it is nearly always the very same string. */
        static bool sameAvatar(const QString& held, const QString& now) {
            return (held.constData() == now.constData() && held.size() == now.size()) || held == now;
        }

        QHash<QString, Face> faces_;
        quint64 clock_ = 0;
    };

    /** @return Their picture, or their initial on their colour, round. */
    inline QPixmap face(const VoiceFace& f, int size, qreal) {
        return FaceCache::instance().get(f.username.isEmpty() ? f.name : f.username, f.avatar, size);
    }

    /** @brief The green ring of someone talking: two pixels of green right around the face. */
    inline void speakingRing(QPainter& p, const QRectF& faceRect) {
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-online")), 2));
        p.drawEllipse(faceRect.adjusted(-1, -1, 1, 1));
        p.restore();
    }

    /** @brief One of the small icons after a name. */
    struct StateIcon {
        QStringView name;
        bool danger = false;  ///< A moderator's doing, in the danger colour.
        bool bright = false;  ///< Something they do, not something off: as bright as names.
    };

    /** @return Their deafen and mute, rightmost first; a moderator's over their own, deafened over muted. */
    inline QVector<StateIcon> stateIcons(const VoiceFace& f) {
        QVector<StateIcon> out;
        if (f.serverDeafened) out.append({ u"headphones-off", true });
        else if (f.deafened) out.append({ u"headphones-off", false });
        if (f.serverMuted) out.append({ u"mic-off", true });
        else if (f.muted && !f.deafened) out.append({ u"mic-off", false });
        // Sharing a screen with their voice room (board VSShare), at the left of the rest.
        if (f.live) out.append({ u"screen", false, true });
        return out;
    }

}
