#include "ChannelBar.h"

#include "src/theme/WallpaperSurface.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>

#include <algorithm>

namespace {
    constexpr int kPad   = 14;
    constexpr int kGlyph = 18;
}

ChannelBar::ChannelBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("channelBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    // Framed like the panels around it, so a wallpaper shows through it the same way.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(kPad, 0, 8, 0);
    row->addStretch(1);
    action_ = new QPushButton(this);
    action_->setObjectName(QStringLiteral("channelBarAction"));
    action_->setCursor(Qt::PointingHandCursor);
    action_->hide();
    row->addWidget(action_, 0, Qt::AlignVCenter);
}

void ChannelBar::setChannel(synapsys::model::ChannelType type, const QString& name) {
    shows_ = Shows::Channel;
    type_ = type;
    name_ = name;
    trail_.clear();
    setToolTip(synapsys::ui::plainToolTip(name_));
    update();
}

void ChannelBar::setConversation(const QString& peerName) {
    shows_ = Shows::Conversation;
    name_ = peerName;
    trail_.clear();
    setToolTip(synapsys::ui::plainToolTip(name_));
    update();
}

void ChannelBar::clear() {
    shows_ = Shows::Nothing;
    name_.clear();
    trail_.clear();
    setToolTip(QString());
    update();
}

void ChannelBar::setTrail(const QString& place) {
    if (place == trail_) return;
    trail_ = place;
    setToolTip(synapsys::ui::plainToolTip(trail_.isEmpty() ? name_ : trail_));
    setMouseTracking(!trail_.isEmpty());
    if (trail_.isEmpty()) unsetCursor();
    back_ = QRect();
    update();
}

void ChannelBar::mousePressEvent(QMouseEvent* event) {
    if (!trail_.isEmpty() && event->button() == Qt::LeftButton && back_.contains(event->position().toPoint())) {
        emit backRequested();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void ChannelBar::mouseMoveEvent(QMouseEvent* event) {
    if (!trail_.isEmpty()) setCursor(back_.contains(event->position().toPoint()) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    QWidget::mouseMoveEvent(event);
}

void ChannelBar::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);
    if (shows_ == Shows::Nothing) return;

    // Inside a channel: the way back to it, by its name, then where.
    if (!trail_.isEmpty() && shows_ == Shows::Channel) {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        QColor muted = palette().text().color();
        muted.setAlpha(160);
        const int mid = height() / 2;
        int x = kPad;
        p.setPen(QPen(muted, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(QPolygon({ QPoint(x + 9, mid - 6), QPoint(x + 3, mid), QPoint(x + 9, mid + 6) }));
        x += 16;
        QFont small = font();
        small.setPointSizeF(std::max(7.0, font().pointSizeF() - 1.0));
        const QFontMetrics sm(small);
        const QString name = sm.elidedText(name_, Qt::ElideRight, 160);
        p.setFont(small);
        p.drawText(QRect(x, 0, sm.horizontalAdvance(name), height()), Qt::AlignLeft | Qt::AlignVCenter, name);
        back_ = QRect(kPad - 4, 0, x + sm.horizontalAdvance(name) - kPad + 8, height());
        x += sm.horizontalAdvance(name) + 8;
        QColor faint = muted;
        faint.setAlpha(100);
        p.setPen(faint);
        p.drawText(QRect(x, 0, sm.horizontalAdvance(QStringLiteral("/")), height()), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("/"));
        x += sm.horizontalAdvance(QStringLiteral("/")) + 8;
        QFont placeFont = font();
        placeFont.setWeight(QFont::DemiBold);
        const QFontMetrics fm(placeFont);
        const int right = action_->isVisible() ? action_->x() - 12 : this->width() - kPad;
        const int width = std::max(0, right - x);
        p.setFont(placeFont);
        p.setPen(palette().text().color());
        p.drawText(QRect(x, 0, width, height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(trail_, Qt::ElideRight, width));
        return;
    }

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    QColor muted = palette().text().color();
    muted.setAlpha(150);

    int x = kPad;
    const QRect glyph(x, (height() - kGlyph) / 2, kGlyph, kGlyph);
    if (shows_ == Shows::Channel) {
        p.drawPixmap(glyph, ChannelItemDelegate::typeGlyph(type_, kGlyph, muted, devicePixelRatioF()));
    } else {
        // A conversation is with someone: '@' and their name.
        QFont at = font();
        at.setPixelSize(kGlyph);
        at.setWeight(QFont::DemiBold);
        p.setFont(at);
        p.setPen(muted);
        p.drawText(glyph, Qt::AlignCenter, QStringLiteral("@"));
    }
    x = glyph.right() + 9;

    QFont nameFont = font();
    nameFont.setWeight(QFont::DemiBold);
    const QFontMetrics fm(nameFont);
    p.setFont(nameFont);
    p.setPen(palette().text().color());
    // Clear of the action button at the right end.
    const int right = action_->isVisible() ? action_->x() - 12 : this->width() - kPad;
    const int width = std::max(0, right - x);
    p.drawText(QRect(x, 0, width, height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(name_, Qt::ElideRight, width));
}
