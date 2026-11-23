/**
 * @file PlexusBadge.cpp
 * @brief Implementation of PlexusBadge.h.
 * @author SashexSRB
 */

#include "PlexusBadge.h"

#include "src/media/AvatarCache.h"
#include "src/store/AvatarStore.h"
#include "src/ui/base/Avatars.h"
#include "src/ui/base/rows/ServerIcon.h"

#include <QPainter>

#include <algorithm>

namespace synapsys::ui::plexus {

QString pictureKey(const QString& pictureHash) {
    return pictureHash.isEmpty() ? QString() : QStringLiteral("plexus:") + pictureHash;
}

void paintPersonWithBadge(QPainter* painter, const QRect& box, const QString& name, const QString& serverName, int badge,
                          const QColor& ringColor, const QString& pictureHash) {
    // Their picture once it is held and decoded (repainted on AvatarCache::avatarReady), their initial until then.
    // Kept under its hash: one picture is one entry, whoever shows it and whatever name it is shown with.
    const QString picture = pictureHash.isEmpty() ? QString() : synapsys::utils::AvatarStore::instance().get(pictureHash);
    painter->drawPixmap(box, avatar::of(name, picture, box.width(), false, picture.isEmpty() ? QString() : pictureKey(pictureHash)));
    if (serverName.isEmpty()) return;

    // Out past the picture's edge by a fifth of the badge, as the boards set it (-3 px of a 14-18 px badge).
    const int out = std::max(2, (badge + 2) / 5);
    const QRectF place(box.right() + 1 + out - badge, box.bottom() + 1 + out - badge, badge, badge);
    const qreal ringWidth = badge >= 22 ? 3 : 2;
    servericon::paint(painter, place, servericon::linked(serverName), badge >= 22 ? 6 : badge >= 18 ? 5 : 4, ringColor, ringWidth);
}

}
