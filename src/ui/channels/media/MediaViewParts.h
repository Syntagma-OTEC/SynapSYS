/** @file MediaViewParts.h @brief Measures, icons and helpers shared by MediaView.cpp and its widgets' headers; internal to them. */

#pragma once

#include "MediaView.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/Style.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"
#include "src/ui/chat/UiMessageDelegate.h"
#include "src/ui/chat/attachments/FileGlyph.h"
#include "CoverArt.h"
#include "src/store/AttachmentImages.h"

#include <QCoreApplication>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QScrollBar>
#include <QStyle>
#include <QStyledItemDelegate>

#include <algorithm>

using synapsys::utils::AttachmentImages;
using synapsys::utils::MessageMarkup::Attachment;

namespace {
    inline QString text(const char* key) { return QCoreApplication::translate("MediaView", key); }

    constexpr int kIdRole = Qt::UserRole + 1;

    /** @brief The gallery's tiles: never narrower than this, and as tall as a picture four by three. */
    constexpr int kTileMinWidth = 170;
    constexpr int kTileGap = 10;

    /** @brief The strip's tiles, under the viewer: sharing its width, within these. */
    constexpr int kStripTileMinWidth = 110;
    constexpr int kStripTileWidth = 220;
    constexpr int kStripHeight = 92;

    constexpr int kChipHeight = 24;
    constexpr int kChipEmoji = 16;

    /** @brief From this height the viewer has its strip and a link's description; under it they fold away. */
    constexpr int kRoomyHeight = 520;

    /** @brief The least the view asks for while it has room: about what the viewer needs with those folded away. */
    constexpr int kShortHeight = 260;

    /** @brief The least height of a picture on the stage, with room and without. */
    constexpr int kStageMinimum = 120;
    constexpr int kStageMinimumShort = 60;

    const QLatin1String kPlayIcon(":/icons/assets/icons/media/play.svg");
    const QLatin1String kPauseIcon(":/icons/assets/icons/pause.svg");
    const QLatin1String kExternalIcon(":/icons/assets/icons/media/external.svg");
    const QLatin1String kBackIcon(":/icons/assets/icons/media/back.svg");
    const QLatin1String kPictureIcon(":/icons/assets/icons/media/picture.svg");
    const QLatin1String kWaveIcon(":/icons/assets/icons/media/wave.svg");
    const QLatin1String kReactIcon(":/icons/assets/icons/react.svg");
    const QLatin1String kMoreIcon(":/icons/assets/icons/more.svg");

    using synapsys::ui::token;

    /** @return The size a picture of @p a is drawn at to fill @p box, cut to it, or to fit inside it whole. */
    QSize pictureSize(const Attachment& a, const QSize& box, bool fill) {
        const QSize natural(std::max(1, a.width), std::max(1, a.height));
        return natural.scaled(box, fill ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    }
}
