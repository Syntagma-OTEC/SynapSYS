#include "RolePill.h"
#include "src/theme/Typography.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/PlainText.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>

#include <algorithm>

namespace {
    /** @brief A role's dot in @p box: its color, or the muted one every name has. */
    void paintDot(QPainter* painter, const QRectF& box, const QColor& colour) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(colour.isValid() ? colour : synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")));
        painter->drawEllipse(box);
    }
}

synapsys::ui::Chip* RolePill::chip(const QString& name, const QColor& colour, QWidget* parent, const QString& note, bool clickable) {
    // The dot 3 px into its picture, so it sits 8 px in from the chip's edge, 6 px before the name.
    const qreal ratio = parent ? parent->devicePixelRatioF() : 1;
    QPixmap dot((QSizeF(3 + kDotSize, 16) * ratio).toSize());
    dot.setDevicePixelRatio(ratio);
    dot.fill(Qt::transparent);
    QPainter p(&dot);
    p.setRenderHint(QPainter::Antialiasing, true);
    paintDot(&p, QRectF(3, 3, kDotSize, kDotSize), colour);
    p.end();
    auto* picture = new QLabel;
    picture->setFixedSize(3 + kDotSize, 16);
    picture->setPixmap(dot);

    auto* chip = new synapsys::ui::Chip(name, picture, clickable, parent);
    chip->setMaximumWidth(kMaxWidth);
    chip->setTone(synapsys::ui::Tone::Quiet);
    chip->setAttribute(Qt::WA_TransparentForMouseEvents, false);
    chip->setToolTip(synapsys::ui::plainToolTip(note.isEmpty() ? name : name + QLatin1Char('\n') + note));
    return chip;
}

QString RolePill::removeTip(const QString& name) {
    return QCoreApplication::translate("MemberCardView", "tooltip.removeRole").arg(name);
}

QSize RolePill::chipSize(const QString& name, const QFont& font) {
    const QFontMetrics fm(font);
    return { std::min(kMaxWidth, 8 + kDotSize + 5 + fm.horizontalAdvance(name) + 2 + 9), fm.height() + 8 };
}

void RolePill::paintChip(QPainter* painter, const QRectF& rect, const QString& name, const QColor& colour,
                         const QFont& font, const QColor& text) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    // As a role chip widget draws it: the quiet tone's ground, no edge.
    painter->setPen(Qt::NoPen);
    painter->setBrush(synapsys::theme::ThemeColors::instance().color(QStringLiteral("hover-surface")));
    painter->drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), rect.height() / 2.0, rect.height() / 2.0);

    const QRectF dotRect(rect.left() + 8, rect.top() + (rect.height() - kDotSize) / 2.0, kDotSize, kDotSize);
    paintDot(painter, dotRect, colour);

    const QRectF words(dotRect.right() + 5, rect.top(), rect.right() - dotRect.right() - 5 - 9, rect.height());
    painter->setFont(font);
    painter->setPen(text);
    painter->drawText(words, Qt::AlignVCenter | Qt::AlignLeft,
                      QFontMetrics(font).elidedText(name, Qt::ElideRight, int(words.width())));
    painter->restore();
}

QWidget* RolePill::dividerHeading(const QString& name, QWidget* parent) {
    auto* row = new QWidget(parent);
    row->setObjectName("memberCardDividerRow");

    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 2, 0, 0);
    h->setSpacing(8);

    // Whoever named the divider did so through the server: plain text only.
    auto* label = new QLabel(name.toUpper(), row);
    label->setObjectName("memberCardDivider");
    label->setTextFormat(Qt::PlainText);

    QFont small = label->font();
    small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
    small.setWeight(QFont::DemiBold);
    small.setLetterSpacing(QFont::PercentageSpacing, 106);
    label->setFont(small);

    auto* line = new QFrame(row);
    line->setObjectName("memberCardDividerLine");
    line->setFixedHeight(1);

    h->addWidget(label);
    h->addWidget(line, 1, Qt::AlignVCenter);
    return row;
}
