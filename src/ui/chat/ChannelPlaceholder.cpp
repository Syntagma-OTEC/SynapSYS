#include "ChannelPlaceholder.h"

#include "src/theme/WallpaperSurface.h"
#include "src/ui/sidebar/ChannelItemDelegate.h"

#include <QEvent>
#include <QLayout>

namespace {
    constexpr int kGlyph = 40;
}

ChannelPlaceholder::ChannelPlaceholder(QWidget* parent) : EmptyState(QStringLiteral("channelPlaceholder"), parent) {
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    // Wide margins keep the lines short; a width cap instead would stop the
    // wrapped text growing taller, and cut it off.
    layout()->setContentsMargins(120, 40, 120, 40);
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

    setIcon(ChannelItemDelegate::typeGlyph(type_, kGlyph, muted, devicePixelRatioF()), kGlyph + 32);
    setWords(type_ == ChannelType::Streaming ? tr("label.streamingComingLater") : tr("label.voiceComingLater"),
             tr("label.placeholderChannelKept"));
}

void ChannelPlaceholder::changeEvent(QEvent* event) {
    EmptyState::changeEvent(event);
    if (event->type() == QEvent::LanguageChange || event->type() == QEvent::PaletteChange
        || event->type() == QEvent::StyleChange)
        refresh();
}
