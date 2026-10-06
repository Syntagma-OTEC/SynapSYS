#include "ChannelBar.h"

#include "src/theme/WallpaperSurface.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"

#include <QHBoxLayout>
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
    setToolTip(synapsys::ui::plainToolTip(name_));
    update();
}

void ChannelBar::setConversation(const QString& peerName) {
    shows_ = Shows::Conversation;
    name_ = peerName;
    setToolTip(synapsys::ui::plainToolTip(name_));
    update();
}

void ChannelBar::clear() {
    shows_ = Shows::Nothing;
    name_.clear();
    setToolTip(QString());
    update();
}

void ChannelBar::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);
    if (shows_ == Shows::Nothing) return;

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
