/** @file PersonPicture.cpp @brief Implementation of PersonPicture.h. */

#include "PersonPicture.h"

#include "PlexusBadge.h"
#include "src/media/AvatarCache.h"
#include "src/theme/ThemeColors.h"

#include <QPainter>

PersonPicture::PersonPicture(int side, int badge, const QString& ringRole, QWidget* parent)
    : QWidget(parent), side_(side), badge_(badge), ringRole_(ringRole) {
    setFixedSize(sizeHint());
    setAttribute(Qt::WA_TranslucentBackground, true);

    // A picture is decoded off the paint, then drawn again.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] {
        if (!pictureHash_.isEmpty()) update();
    });
}

void PersonPicture::setPerson(const QString& name, const QString& server, const QString& pictureHash) {
    name_ = name;
    server_ = server;
    pictureHash_ = pictureHash;
    update();
}

QSize PersonPicture::sizeHint() const {
    // Room for the badge where it reaches past the picture.
    const int out = std::max(2, (badge_ + 2) / 5);
    return QSize(side_ + out, side_ + out);
}

void PersonPicture::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    synapsys::ui::plexus::paintPersonWithBadge(&p, QRect(0, 0, side_, side_), name_, server_, badge_,
                                               synapsys::theme::ThemeColors::instance().color(ringRole_), pictureHash_);
}
