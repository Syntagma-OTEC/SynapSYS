/**
 * @file HubBadgeIcon.cpp
 * @brief Implementation of HubBadgeIcon.h.
 * @author SashexSRB
 */

#include "HubBadgeIcon.h"

#include "src/ui/components/elements/Plexus/PlexusBadge.h"
#include "src/media/AvatarCache.h"

#include <QPainter>

HubBadgeIcon::HubBadgeIcon(int side, qreal radius, QWidget* parent) : QWidget(parent), radius_(radius) {
    setFixedSize(side, side);
    setAttribute(Qt::WA_TranslucentBackground, true);

    // A server's icon decodes off the paint: drawn again once it is there.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] { update(); });
}

void HubBadgeIcon::setServer(const QString& shownName, const QByteArray& serverKey, const QString& iconHash) {
    if (shownName == name_ && serverKey == key_ && iconHash == icon_) return;
    name_ = shownName;
    key_ = serverKey;
    icon_ = iconHash;
    update();
}

void HubBadgeIcon::paintEvent(QPaintEvent*) {
    QPainter p(this);
    synapsys::ui::plexus::paintHubBadge(&p, QRectF(rect()), name_, key_, icon_, radius_);
}
