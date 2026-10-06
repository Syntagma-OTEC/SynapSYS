#include "ChannelBar.h"

#include "src/theme/WallpaperSurface.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"

#include <QPainter>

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
    const int width = std::max(0, this->width() - x - kPad);
    p.drawText(QRect(x, 0, width, height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(name_, Qt::ElideRight, width));
}
