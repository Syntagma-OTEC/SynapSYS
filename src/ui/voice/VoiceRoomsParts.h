/** @file VoiceRoomsParts.h @brief Sizes, colors and words shared by VoiceRoomsPanel.cpp and VoiceRoomsList.h; internal to them. */

#pragma once

#include "src/theme/ThemeColors.h"
#include "src/ui/base/Style.h"

#include <QColor>
#include <QCoreApplication>
#include <QString>

namespace {
    // Board VCRooms.
    constexpr int kHeaderHeight = 28;
    constexpr int kRoomHeight = 32;
    constexpr int kPersonHeight = 30;
    constexpr int kPersonIndent = 50;
    constexpr int kFace = 22;
    constexpr int kStateIcon = 15;
    constexpr int kBadge = 14;         ///< A linked server's badge after a name.
    constexpr int kAddHeight = 34;      ///< 32 and the 2 above it.
    constexpr int kBannerHeight = 48;   ///< 40 and 4 above and below.

    // Board R15cRoom: a stage room's box under it.
    constexpr int kStageIndent = 26;    ///< Where the box starts, under the room's name.
    constexpr int kStageHead = 24;      ///< ON STAGE, HANDS UP: a heading row.
    constexpr int kSpeakerHeight = 44;
    constexpr int kSpeakerFace = 30;
    constexpr int kHandHeight = 36;
    constexpr int kAudienceHeight = 34;
    constexpr int kStageEnd = 8;        ///< Room under the last row, and the gap after the box.
    constexpr int kMaxHandsShown = 25;
    constexpr int kAudienceFaces = 7;
    constexpr int kStageBarHeight = 64;

    using synapsys::ui::token;

    QColor surface(const char* name) {
        return synapsys::theme::ThemeColors::instance().surface(QString::fromLatin1(name));
    }

    /** @brief The panel's words; its painted parts are not QObjects of their own. */
    QString t(const char* key, int n = -1) {
        return QCoreApplication::translate("VoiceRoomsPanel", key, nullptr, n);
    }
}
