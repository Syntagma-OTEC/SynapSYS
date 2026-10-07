#include "ChannelPlaceholder.h"

#include "src/theme/WallpaperSurface.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"

#include <QEvent>
#include <QLabel>
#include <QVBoxLayout>

namespace {
    constexpr int kGlyph = 40;
}

ChannelPlaceholder::ChannelPlaceholder(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("channelPlaceholder"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* layout = new QVBoxLayout(this);
    // Wide margins keep the lines short; a width cap instead would stop the
    // wrapped text growing taller, and cut it off.
    layout->setContentsMargins(120, 40, 120, 40);
    layout->setSpacing(12);
    layout->addStretch(1);

    glyph_ = new QLabel(this);
    glyph_->setObjectName(QStringLiteral("channelPlaceholderGlyph"));
    glyph_->setFixedSize(kGlyph + 32, kGlyph + 32);
    glyph_->setAlignment(Qt::AlignCenter);
    layout->addWidget(glyph_, 0, Qt::AlignHCenter);

    heading_ = new QLabel(this);
    heading_->setObjectName(QStringLiteral("channelPlaceholderHeading"));
    heading_->setAlignment(Qt::AlignCenter);
    heading_->setWordWrap(true);
    layout->addWidget(heading_);

    body_ = new QLabel(this);
    body_->setObjectName(QStringLiteral("channelPlaceholderBody"));
    body_->setAlignment(Qt::AlignCenter);
    body_->setWordWrap(true);
    layout->addWidget(body_);

    layout->addStretch(1);
    refresh();
}

void ChannelPlaceholder::setType(synapsys::model::ChannelType type) {
    if (type == type_) return;
    type_ = type;
    refresh();
}

void ChannelPlaceholder::refresh() {
    using synapsys::model::ChannelType;

    QColor muted = palette().text().color();
    muted.setAlpha(165);

    glyph_->setPixmap(ChannelItemDelegate::typeGlyph(type_, kGlyph, muted, devicePixelRatioF()));
    heading_->setText(type_ == ChannelType::Streaming ? tr("label.streamingComingLater") : tr("label.voiceComingLater"));
    body_->setText(tr("label.placeholderChannelKept"));
}

void ChannelPlaceholder::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange || event->type() == QEvent::PaletteChange
        || event->type() == QEvent::StyleChange)
        refresh();
}
