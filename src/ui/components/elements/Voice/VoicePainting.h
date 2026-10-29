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

/**
 * @brief What a person in a call looks like, alike in the rooms panel and the channel list.
 */
namespace voicepaint {

    /**
     * @brief The faces drawn so far, by who and how large, so a repaint does not draw them again.
     *
     * Emptied whenever a decoded picture lands or an animated one moves on, and when it grows past kMaxFaces.
     */
    class FaceCache : public QObject {
    public:
        static constexpr int kMaxFaces = 256;

        static FaceCache& instance() {
            static FaceCache* cache = new FaceCache(QCoreApplication::instance());
            return *cache;
        }

        QPixmap get(const QString& who, const QString& avatar, int size) {
            const QString key = who + QLatin1Char('|') + QString::number(size);
            const auto it = faces_.constFind(key);
            if (it != faces_.cend() && sameAvatar(it->avatar, avatar)) return it->pixmap;

            const QPixmap made = MemberItemDelegate::avatarFor(who, avatar, size, QColor(), QColor());
            if (faces_.size() >= kMaxFaces) faces_.clear();
            faces_.insert(key, { avatar, made });
            return made;
        }

    private:
        struct Face {
            QString avatar;  ///< What it was drawn from: a changed picture is a new face.
            QPixmap pixmap;
        };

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
    };

    /** @return Their deafen and mute, rightmost first; a moderator's over their own, deafened over muted. */
    inline QVector<StateIcon> stateIcons(const VoiceFace& f) {
        QVector<StateIcon> out;
        if (f.serverDeafened) out.append({ u"headphones-off", true });
        else if (f.deafened) out.append({ u"headphones-off", false });
        if (f.serverMuted) out.append({ u"mic-off", true });
        else if (f.muted && !f.deafened) out.append({ u"mic-off", false });
        return out;
    }

}
