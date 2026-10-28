#pragma once

#include "VoiceRoomsPanel.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"

#include <QPainter>
#include <QPixmap>
#include <QStringView>
#include <QVector>

/**
 * @brief What a person in a call looks like, alike in the rooms panel and the channel list.
 */
namespace voicepaint {

    /** @return Their picture, or their initial on their colour, round. */
    inline QPixmap face(const VoiceFace& f, int size, qreal) {
        return MemberItemDelegate::avatarFor(f.username.isEmpty() ? f.name : f.username, f.avatar, size, QColor(), QColor());
    }

    /** @brief The green ring of someone talking: two pixels of the panel, then two of green (board VCRooms). */
    inline void speakingRing(QPainter& p, const QRectF& faceRect) {
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-online")), 2));
        p.drawEllipse(faceRect.adjusted(-3, -3, 3, 3));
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
