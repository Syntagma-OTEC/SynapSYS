#include "PopupArea.h"

#include <QApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QWidget>

namespace {
    /** @brief How far in from the window's edges a popup stays. */
    constexpr int kInset = 8;
}

namespace synapsys::ui {

QRect popupArea(const QWidget* popup, const QPoint& near) {
    const QScreen* screen = QGuiApplication::screenAt(near);
    if (!screen) screen = QGuiApplication::primaryScreen();
    QRect area = screen ? screen->availableGeometry() : QRect();

    // The window it belongs to, when there is one to keep inside.
    const QWidget* owner = popup && popup->parentWidget() ? popup->parentWidget()->window() : QApplication::activeWindow();
    if (owner && owner->isVisible()) {
        const QRect window = QRect(owner->mapToGlobal(QPoint(0, 0)), owner->size()).adjusted(kInset, kInset, -kInset, -kInset);
        const QRect both = area.isValid() ? area.intersected(window) : window;
        if (!both.isEmpty()) area = both;
    }
    return area;
}

void fitInto(QWidget* popup, const QRect& area) {
    if (!popup || area.isEmpty()) return;

    if (popup->width() > area.width()) {
        if (popup->minimumWidth() == popup->maximumWidth()) popup->setFixedWidth(area.width());
        else popup->resize(area.width(), popup->height());
    }
    if (popup->height() > area.height()) {
        if (popup->minimumHeight() == popup->maximumHeight()) popup->setFixedHeight(area.height());
        else popup->resize(popup->width(), area.height());
    }
}

}
