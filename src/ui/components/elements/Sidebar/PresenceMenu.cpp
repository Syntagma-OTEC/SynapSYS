#include "PresenceMenu.h"

#include <QAction>
#include <QCoreApplication>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QWidget>

using synapsys::model::Presence;

namespace PresenceMenu {

QString label(Presence presence) {
    switch (presence) {
        case Presence::Idle:         return QCoreApplication::translate("PresenceMenu", "label.presenceIdle");
        case Presence::DoNotDisturb: return QCoreApplication::translate("PresenceMenu", "label.presenceDoNotDisturb");
        case Presence::Invisible:    return QCoreApplication::translate("PresenceMenu", "label.presenceInvisible");
        case Presence::Online:       break;
    }
    return QCoreApplication::translate("PresenceMenu", "label.presenceOnline");
}

QString description(Presence presence) {
    switch (presence) {
        case Presence::Idle:         return QCoreApplication::translate("PresenceMenu", "tooltip.presenceIdle");
        case Presence::DoNotDisturb: return QCoreApplication::translate("PresenceMenu", "tooltip.presenceDoNotDisturb");
        case Presence::Invisible:    return QCoreApplication::translate("PresenceMenu", "tooltip.presenceInvisible");
        case Presence::Online:       break;
    }
    return QCoreApplication::translate("PresenceMenu", "tooltip.presenceOnline");
}

PresenceAvatar::Mark markFor(Presence presence) {
    switch (presence) {
        case Presence::Idle:         return PresenceAvatar::Mark::Idle;
        case Presence::DoNotDisturb: return PresenceAvatar::Mark::DoNotDisturb;
        case Presence::Invisible:    return PresenceAvatar::Mark::Invisible;
        case Presence::Online:       break;
    }
    return PresenceAvatar::Mark::Online;
}

QIcon icon(Presence presence, int size, qreal dpr) {
    QPixmap pixmap(QSize(size, size) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);

    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal d = size * 0.7;
    PresenceAvatar::drawMark(&p, QRectF((size - d) / 2, (size - d) / 2, d, d), markFor(presence), true);
    return QIcon(pixmap);
}

void popUp(QWidget* parent, const QPoint& globalPos, Presence current, const std::function<void(Presence)>& chosen) {
    QMenu menu(parent);
    menu.setObjectName(QStringLiteral("presenceMenu"));
    menu.setToolTipsVisible(true);
    const qreal dpr = parent ? parent->devicePixelRatioF() : 1.0;

    for (Presence p : { Presence::Online, Presence::Idle, Presence::DoNotDisturb, Presence::Invisible }) {
        QAction* action = menu.addAction(icon(p, 16, dpr), label(p));
        action->setToolTip(description(p));
        action->setCheckable(true);
        action->setChecked(p == current);
        action->setData(static_cast<int>(p));
    }

    QAction* picked = menu.exec(globalPos);
    if (picked && chosen) chosen(synapsys::model::presenceFromStored(picked->data().toInt()));
}

}
