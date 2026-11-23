#include "RolePill.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "src/theme/ThemeColors.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>

namespace {
    QColor mix(const QColor& a, const QColor& b, qreal t) {
        return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t,
                                a.blueF() * (1 - t) + b.blueF() * t);
    }
}

RolePill::RolePill(const QString& name, const QColor& colour, std::function<void()> remove, QWidget* parent)
    : QWidget(parent), name_(name), colour_(colour), remove_(std::move(remove))
{
    // Named, so the theme can leave it unfilled: a plain widget gets
    // the page's square background, which showed at the rounded corners.
    setObjectName("memberCardRole");
    setMouseTracking(remove_ != nullptr);

    QFont f = font();
    f = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, f);
    f.setWeight(QFont::Medium);
    setFont(f);
}

QSize RolePill::sizeHint() const {
    const QFontMetrics fm(font());

    // A pixel or two over the advance: text measured to the exact width can still be cut.
    const int end = remove_ ? kCross + 4 : 9;
    return { std::min(kMaxWidth, 8 + kDotSize + 5 + fm.horizontalAdvance(name_) + 2 + end), fm.height() + 8 };
}

QSize RolePill::chipSize(const QString& name, const QFont& font) {
    const QFontMetrics fm(font);
    return { std::min(kMaxWidth, 8 + kDotSize + 5 + fm.horizontalAdvance(name) + 2 + 9), fm.height() + 8 };
}

void RolePill::paintChip(QPainter* painter, const QRectF& rect, const QString& name, const QColor& colour,
                         const QFont& font, const QColor& text, int end) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    // Mixed from the panel it sits on.
    const QColor base = synapsys::theme::ThemeColors::instance().color(QStringLiteral("bg-panel"));
    const QRectF r = rect.adjusted(0.5, 0.5, -0.5, -0.5);
    painter->setPen(QPen(mix(base, text, 0.14), 1));
    painter->setBrush(mix(base, text, 0.06));
    painter->drawRoundedRect(r, rect.height() / 2.0, rect.height() / 2.0);

    // A role without a colour of its own shows the one every name has.
    const QColor dot = colour.isValid() ? colour : mix(base, text, 0.55);
    const QRectF dotRect(rect.left() + 8, rect.top() + (rect.height() - kDotSize) / 2.0, kDotSize, kDotSize);
    painter->setPen(Qt::NoPen);
    painter->setBrush(dot);
    painter->drawEllipse(dotRect);

    const int right = end > 0 ? end : 9;
    const QRectF words(dotRect.right() + 5, rect.top(), rect.right() - dotRect.right() - 5 - right, rect.height());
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

bool RolePill::event(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(event);
        const QString removing = removeTip_.isEmpty() ? QCoreApplication::translate("MemberCardView", "tooltip.removeRole").arg(name_)
                                                      : removeTip_;
        const QString text = overCross(help->pos()) ? removing : name_;

        // A tooltip decides for itself whether it is rich text; escaped, it never is.
        QString shown = text.toHtmlEscaped();
        if (!note_.isEmpty() && !overCross(help->pos())) shown += QStringLiteral("<br>") + note_.toHtmlEscaped();
        QToolTip::showText(help->globalPos(), QStringLiteral("<p>%1</p>").arg(shown), this);
        return true;
    }
    return QWidget::event(event);
}

void RolePill::changeEvent(QEvent* event) {
    // The theme's font lands at polish, after the chip was first measured.
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) updateGeometry();
    QWidget::changeEvent(event);
}

void RolePill::mouseMoveEvent(QMouseEvent* event) {
    const bool over = overCross(event->position().toPoint());
    if (over != hovered_) {
        hovered_ = over;
        setCursor(over ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void RolePill::leaveEvent(QEvent* event) {
    hovered_ = false;
    update();
    QWidget::leaveEvent(event);
}

void RolePill::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && overCross(event->position().toPoint())) {
        // Last thing done here: what it asks for may rebuild the card around this pill.
        remove_();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

QRectF RolePill::crossRect() const {
    return QRectF(width() - kCross - 3, (height() - kCross) / 2.0, kCross, kCross);
}

bool RolePill::overCross(const QPoint& at) const {
    return remove_ && crossRect().adjusted(-2, -2, 2, 2).contains(at);
}

void RolePill::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QColor text = palette().text().color();
    const QColor base = synapsys::theme::ThemeColors::instance().color(QStringLiteral("bg-panel"));
    paintChip(&p, QRectF(rect()), name_, colour_, font(), text, remove_ ? kCross + 4 : 0);

    if (!remove_) return;

    // The X, brighter with a round behind it while the pointer is on it.
    const QRectF cross = crossRect();
    if (hovered_) {
        p.setPen(Qt::NoPen);
        p.setBrush(mix(base, text, 0.16));
        p.drawEllipse(cross);
    }

    p.setPen(QPen(hovered_ ? text : mix(base, text, 0.6), 1.4, Qt::SolidLine, Qt::RoundCap));
    const QRectF arms = cross.adjusted(5, 5, -5, -5);
    p.drawLine(arms.topLeft(), arms.bottomRight());
    p.drawLine(arms.topRight(), arms.bottomLeft());
}
