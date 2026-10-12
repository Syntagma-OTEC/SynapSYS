#include "NoticeBar.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/PlainText.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
    /** @brief Room on the left for the shield. */
    constexpr int kShieldSpace = 44;
}

NoticeBar::NoticeBar(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("noticeBar"));
    setAttribute(Qt::WA_StyledBackground, true);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(kShieldSpace, 10, 14, 10);
    row->setSpacing(14);

    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    title_ = synapsys::ui::plainLabel(new QLabel(this));
    title_->setObjectName(QStringLiteral("noticeBarTitle"));
    title_->setWordWrap(true);
    body_ = synapsys::ui::plainLabel(new QLabel(this));
    body_->setObjectName(QStringLiteral("noticeBarBody"));
    body_->setWordWrap(true);
    words->addWidget(title_);
    words->addWidget(body_);
    row->addLayout(words, 1);

    later_ = new QPushButton(this);
    later_->setProperty("class", "secondary");
    action_ = new QPushButton(this);
    action_->setProperty("class", "primary");
    row->addWidget(later_, 0, Qt::AlignVCenter);
    row->addWidget(action_, 0, Qt::AlignVCenter);

    connect(later_, &QPushButton::clicked, this, &QWidget::hide);
    connect(action_, &QPushButton::clicked, this, [this] {
        hide();
        emit acted();
    });

    hide();
}

void NoticeBar::showNotice(const QString& title, const QString& body, const QString& action, const QString& later,
                           const QString& key) {
    key_ = key;
    title_->setText(title);
    body_->setText(body);
    action_->setText(action);
    later_->setText(later);
    show();
}

void NoticeBar::paintEvent(QPaintEvent* event) {
    QFrame::paintEvent(event);

    // A shield with an exclamation in it, in the colour of a warning.
    const QColor ink = synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-idle"));
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));

    const QPointF at(14, height() / 2.0 - 10);
    QPainterPath shield;
    shield.moveTo(at + QPointF(9, 0));
    shield.lineTo(at + QPointF(17, 3));
    shield.lineTo(at + QPointF(17, 9));
    shield.cubicTo(at + QPointF(17, 14.5), at + QPointF(13.5, 18.5), at + QPointF(9, 20));
    shield.cubicTo(at + QPointF(4.5, 18.5), at + QPointF(1, 14.5), at + QPointF(1, 9));
    shield.lineTo(at + QPointF(1, 3));
    shield.closeSubpath();
    p.drawPath(shield);
    p.drawLine(at + QPointF(9, 6), at + QPointF(9, 11.5));
    p.drawPoint(at + QPointF(9, 15));
}
