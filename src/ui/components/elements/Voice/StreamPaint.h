#pragma once

#include "StreamPanel.h"
#include "src/theme/Typography.h"
#include "VoicePainting.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/Icons.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFontMetrics>
#include <QPainter>

#include <algorithm>

/**
 * @brief What the streaming channel's painted parts share: sizes from the boards, the theme's colours,
 *        the small pills and the LIVE mark (StreamPanel, StreamGrid).
 */
namespace streampaint {
    // Boards VCStreamJoin and VCStream.
    inline constexpr int kCardPicture = 128;
    inline constexpr int kCardFace = 52;
    inline constexpr int kTileGap = 10;
    inline constexpr int kTileFace = 18;
    inline constexpr int kControl = 46;
    inline constexpr int kControlIcon = 24;  ///< A round control's icon; larger than the board's 20, as asked.

    inline QColor token(const char* name) {
        return synapsys::theme::ThemeColors::instance().color(QString::fromLatin1(name));
    }

    inline QString t(const char* key, int n = -1) {
        return QCoreApplication::translate("StreamPanel", key, nullptr, n);
    }

    /** @return How long someone has been live, as the cards say it: "42 min", "2 h 5 min". */
    inline QString liveFor(qint64 sinceMs) {
        const qint64 minutes = std::max<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - sinceMs) / 60000);
        if (minutes < 60) return t("label.streamLiveMinutes").arg(minutes);
        return t("label.streamLiveHours").arg(minutes / 60).arg(minutes % 60);
    }

    /** @brief A small pill on a picture: dark glass, light words, an icon first when given. */
    inline int pill(QPainter& p, const QPointF& at, const QString& text, QStringView icon, const QFont& font, qreal ratio,
             const QColor& background) {
        const QFontMetrics fm(font);
        const int iconSize = icon.isEmpty() ? 0 : 12;
        const int w = 12 + iconSize + (iconSize ? 4 : 0) + fm.horizontalAdvance(text);
        const QRectF box(at, QSizeF(w, 20));
        p.setPen(Qt::NoPen);
        p.setBrush(background);
        p.drawRoundedRect(box, 4, 4);
        qreal x = box.left() + 6;
        if (iconSize) {
            p.drawPixmap(QPointF(x, box.top() + 4), synapsys::ui::iconPixmap(icon, iconSize, token("text-primary"), ratio));
            x += iconSize + 4;
        }
        p.setFont(font);
        p.setPen(token("text-primary"));
        p.drawText(QRectF(x, box.top(), w, box.height()), Qt::AlignVCenter | Qt::AlignLeft, text);
        return w;
    }

    inline QColor glass() {
        QColor c = token("bg-base");
        c.setAlphaF(0.85);
        return c;
    }

    /** @brief The red LIVE mark. */
    inline void liveMark(QPainter& p, const QPointF& at) {
        QFont f = QFont();
        f = synapsys::theme::textFont(synapsys::theme::Text::Badge, f);
        f.setWeight(QFont::Bold);
        f.setLetterSpacing(QFont::PercentageSpacing, 104);
        const QString text = t("label.streamLive");
        const QRectF box(at, QSizeF(QFontMetrics(f).horizontalAdvance(text) + 12, 18));
        p.setPen(Qt::NoPen);
        p.setBrush(token("accent"));
        p.drawRoundedRect(box, 4, 4);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, text);
    }

    inline VoiceFace faceOf(const StreamView& s) {
        VoiceFace f;
        f.userId = s.userId;
        f.name = s.name;
        f.username = s.username;
        f.avatar = s.avatar;
        return f;
    }
}
