#include "PresenceMenu.h"
#include "src/ui/base/Menu.h"

#include <QAction>
#include <QCoreApplication>
#include <QKeySequence>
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

void popUp(QWidget* parent, const QPoint& globalPos, Presence current, const std::function<void(Presence)>& chosen,
           const std::function<void()>& shortcuts, const std::function<void()>& shareContact) {
    // On the heap and shown without waiting: the parent can be torn down while the menu is open,
    // and a stack menu under it would be deleted by its parent.
    auto* menu = new synapsys::ui::Menu(parent);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setObjectName(QStringLiteral("presenceMenu"));
    menu->setToolTipsVisible(true);
    const qreal dpr = parent ? parent->devicePixelRatioF() : 1.0;

    for (Presence p : { Presence::Online, Presence::Idle, Presence::DoNotDisturb, Presence::Invisible }) {
        QAction* action = menu->addAction(icon(p, 16, dpr), label(p));
        action->setToolTip(description(p));
        action->setCheckable(true);
        action->setChecked(p == current);
        action->setData(static_cast<int>(p));
    }

    // One's contact link, to start a conversation verified from the first message (17b).
    QAction* share = nullptr;
    if (shareContact) {
        menu->addSeparator();
        share = menu->addAction(synapsys::ui::menuIcon(u"qr-code"), QCoreApplication::translate("PresenceMenu", "action.shareContact"));
    }

    // Help, under the presences: the keys the chat knows.
    QAction* keys = nullptr;
    if (shortcuts) {
        if (!share) menu->addSeparator();
        keys = menu->addAction(synapsys::ui::menuIcon(u"keyboard"),
                              synapsys::ui::withHint(QCoreApplication::translate("PresenceMenu", "action.shortcuts"),
                                                     QKeySequence(Qt::CTRL | Qt::Key_Slash).toString(QKeySequence::NativeText)));
    }

    QObject::connect(menu, &QMenu::triggered, menu, [keys, share, chosen, shortcuts, shareContact](QAction* picked) {
        if (picked == keys) shortcuts();
        else if (picked == share) shareContact();
        else if (chosen) chosen(synapsys::model::presenceFromStored(picked->data().toInt()));
    });
    menu->popup(globalPos);
}

}
