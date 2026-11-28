/**
 * @file PersonPicture.cpp
 * @brief Implementation of PersonPicture.h.
 * @author SashexSRB
 */

#include "PersonPicture.h"

#include "src/media/AvatarCache.h"
#include "src/store/AvatarStore.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/base/Avatars.h"

#include <QPaintDevice>
#include <QPainter>
#include <QTextLayout>

#include <algorithm>
#include <cmath>

namespace synapsys::ui {

namespace personpicture {

QString linkedKey(const QString& pictureHash) {
    return pictureHash.isEmpty() ? QString() : QStringLiteral("plexus:") + pictureHash;
}

PersonFace linked(const QString& name, const QString& alias, const QString& pictureHash) {
    const QString picture = pictureHash.isEmpty() ? QString() : utils::AvatarStore::instance().get(pictureHash);
    return { name, picture, picture.isEmpty() ? QString() : linkedKey(pictureHash), servericon::linked(alias) };
}

int reach(int badge) {
    // Out past the picture's edge by a fifth of the square, as the boards set it (-3 px of a 14-18 px badge).
    return badge > 0 ? std::max(2, (badge + 2) / 5) : 0;
}

void paint(QPainter* painter, const QRect& box, const PersonFace& face, int badge) {
    const QPixmap picture = avatar::of(face.name, face.picture, box.width(), false, face.pictureKey);
    if (face.presence != PresenceAvatar::Mark::None) {
        const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        PresenceAvatar::paint(painter, box, picture, face.presence, ratio);
        return;
    }
    if (face.server.name.isEmpty()) return painter->drawPixmap(box, picture);

    // The gap round the server's square is cut out of the picture, as a presence dot's is: whatever is behind shows through.
    const int out = reach(badge);
    const qreal radius = badge >= 22 ? 6 : badge >= 18 ? 5 : 4, gap = badge >= 22 ? 3 : 2;
    const QRectF place(box.right() + 1 + out - badge, box.bottom() + 1 + out - badge, badge, badge);
    QPixmap cut = picture;
    {
        QPainter p(&cut);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setCompositionMode(QPainter::CompositionMode_Clear);
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::black);
        p.drawRoundedRect(place.translated(-box.topLeft()).adjusted(-gap, -gap, gap, gap), radius + gap / 2, radius + gap / 2);
    }
    painter->drawPixmap(box, cut);
    servericon::paint(painter, place, face.server, radius);
}

}

PersonPicture::PersonPicture(int side, int badge, QWidget* parent) : QWidget(parent), side_(side), badge_(badge) {
    setFixedSize(sizeHint());
    setAttribute(Qt::WA_TranslucentBackground, true);
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] { update(); });
}

void PersonPicture::setPerson(const PersonFace& face) {
    face_ = face;
    update();
}

QSize PersonPicture::sizeHint() const {
    const int out = personpicture::reach(badge_);
    return QSize(side_ + out, side_ + out);
}

void PersonPicture::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    personpicture::paint(&p, QRect(0, 0, side_, side_), face_, badge_);
}

namespace {
    /** @brief Text wrapped to a width, cut after a number of lines with an ellipsis. @return The lines, joined by line breaks. */
    QString wrapLines(const QString& text, const QFont& font, int width, int maxLines, int* widest) {
        QTextLayout layout(text, font);
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        layout.setTextOption(option);

        const QFontMetrics fm(font);
        QStringList lines;
        qreal most = 0;

        layout.beginLayout();
        for (;;) {
            QTextLine line = layout.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(width);

            QString piece = text.mid(line.textStart(), line.textLength());
            if (lines.size() == maxLines - 1 && line.textStart() + line.textLength() < text.size()) {
                // The last line kept takes the rest of the text, cut to fit.
                piece = fm.elidedText(text.mid(line.textStart()), Qt::ElideRight, width);
                lines << piece;
                most = std::max<qreal>(most, fm.horizontalAdvance(piece));
                break;
            }

            piece = piece.trimmed();
            lines << piece;
            most = std::max<qreal>(most, fm.horizontalAdvance(piece));
        }

        layout.endLayout();
        if (widest) *widest = int(std::ceil(most));
        return lines.join(QLatin1Char('\n'));
    }
}

StatusBubble::StatusBubble(QWidget* parent) : QLabel(parent) {
    // Another account's words, by way of the server: shown as text, never read as markup.
    setObjectName(QStringLiteral("statusBubble"));
    setTextFormat(Qt::PlainText);
    setTextInteractionFlags(Qt::TextSelectableByMouse);
    // Set here, not in the theme: the bubble is measured with it before it is shown.
    setFont(theme::textFont(theme::Text::Meta, font()));
    hide();
}

QRect StatusBubble::place(const QString& text, const QPoint& at, int width) {
    if (text.isEmpty()) {
        hide();
        return bubble_ = QRect();
    }

    // As wide as the text needs, 9 by 6 px in, three lines at most.
    const int maxText = width - 18;
    int widest = 0;
    const QString wrapped = wrapLines(text, font(), maxText, 3, &widest);
    const int lines = int(wrapped.count(QLatin1Char('\n'))) + 1;
    bubble_ = QRect(at, QSize(std::min(maxText, widest + 1) + 18, lines * QFontMetrics(font()).lineSpacing() + 12));
    setText(wrapped);

    // A tooltip decides for itself whether it is rich text; escaped, it never is.
    setToolTip(QStringLiteral("<p style=\"white-space:pre-wrap\">%1</p>").arg(text.toHtmlEscaped()));
    setGeometry(bubble_.adjusted(9, 6, -9, -6));
    show();
    raise();
    return bubble_;
}

void StatusBubble::paintBehind(QPainter* p, const QColor& surface) const {
    if (bubble_.isEmpty()) return;
    const QColor text = palette().text().color();
    p->save();
    p->setPen(QPen(theme::mix(surface, text, 0.16), 1));
    p->setBrush(theme::mix(surface, text, 0.07));
    p->drawEllipse(QPointF(bubble_.left() - 5, bubble_.top() - 13), 3, 3);
    p->drawEllipse(QPointF(bubble_.left() + 4, bubble_.top() - 5), 5.5, 5.5);
    p->drawRoundedRect(QRectF(bubble_).adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);
    p->restore();
}

}
