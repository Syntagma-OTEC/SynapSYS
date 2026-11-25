#include "PopupArea.h"

#include <QApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QWidget>

#include <algorithm>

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

namespace {
    /** @brief Makes @p popup no wider or taller than @p area, keeping a fixed size fixed. */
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

void openPopup(QWidget* popup, QPoint at, const QRect& anchor, std::optional<int> flipTo) {
    // Inside the window it opens over, and no larger than it; the other side of what it opens from when it does not fit.
    const QRect area = popupArea(popup, anchor.center());
    fitInto(popup, area);
    if (flipTo && (at.y() < area.top() || at.y() + popup->height() > area.bottom())) at.setY(*flipTo);
    at.setX(std::clamp(at.x(), area.left(), std::max(area.left(), area.right() - popup->width())));
    at.setY(std::clamp(at.y(), area.top(), std::max(area.top(), area.bottom() - popup->height())));
    popup->move(at);
    popup->show();
    popup->raise();
}

}
