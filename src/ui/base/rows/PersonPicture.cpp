/**
 * @file PersonPicture.cpp
 * @brief Implementation of PersonPicture.h.
 * @author SashexSRB
 */

#include "PersonPicture.h"

#include "src/media/AvatarCache.h"
#include "src/store/AvatarStore.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/Avatars.h"

#include <QPaintDevice>
#include <QPainter>

#include <algorithm>

namespace synapsys::ui {

namespace personpicture {

QString linkedKey(const QString& pictureHash) {
    return pictureHash.isEmpty() ? QString() : QStringLiteral("plexus:") + pictureHash;
}

PersonFace linked(const QString& name, const QString& alias, const QString& pictureHash) {
    const QString picture = pictureHash.isEmpty() ? QString() : utils::AvatarStore::instance().get(pictureHash);
    return { name, picture, picture.isEmpty() ? QString() : linkedKey(pictureHash), servericon::linked(alias) };
}

int reach(int badge) {
    // Out past the picture's edge by a fifth of the square, as the boards set it (-3 px of a 14-18 px badge).
    return badge > 0 ? std::max(2, (badge + 2) / 5) : 0;
}

void paint(QPainter* painter, const QRect& box, const PersonFace& face, int badge, const QColor& ring) {
    const QPixmap picture = avatar::of(face.name, face.picture, box.width(), false, face.pictureKey);
    if (face.presence != PresenceAvatar::Mark::None) {
        const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        PresenceAvatar::paint(painter, box, picture, face.presence, ratio);
        return;
    }
    painter->drawPixmap(box, picture);
    if (face.server.name.isEmpty()) return;

    const int out = reach(badge);
    const QRectF place(box.right() + 1 + out - badge, box.bottom() + 1 + out - badge, badge, badge);
    servericon::paint(painter, place, face.server, badge >= 22 ? 6 : badge >= 18 ? 5 : 4, ring, badge >= 22 ? 3 : 2);
}

}

PersonPicture::PersonPicture(int side, int badge, const QString& ringRole, QWidget* parent)
    : QWidget(parent), side_(side), badge_(badge), ringRole_(ringRole) {
    setFixedSize(sizeHint());
    setAttribute(Qt::WA_TranslucentBackground, true);
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] { update(); });
}

void PersonPicture::setPerson(const PersonFace& face) {
    face_ = face;
    update();
}

QSize PersonPicture::sizeHint() const {
    const int out = personpicture::reach(badge_);
    return QSize(side_ + out, side_ + out);
}

void PersonPicture::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    personpicture::paint(&p, QRect(0, 0, side_, side_), face_, badge_, theme::ThemeColors::instance().color(ringRole_));
}

}
