#include "src/ui/components/CenteredIconTabBar.h"

#include <QStylePainter>
#include <QStyleOptionTab>

CenteredIconTabBar::CenteredIconTabBar(QWidget *parent)
    : QTabBar(parent) {
}

void CenteredIconTabBar::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QStylePainter painter(this);

    for (int i = 0; i < count(); ++i) {
        QStyleOptionTab opt;
        initStyleOption(&opt, i);

        // Draw the tab shape (background, border, selection highlight) without
        // the style's built-in icon/text label, so it doesn't left-align the icon.
        opt.icon = QIcon();
        opt.text.clear();
        painter.drawControl(QStyle::CE_TabBarTab, opt);

        const QRect rect = tabRect(i);
        const QIcon icon = tabIcon(i);
        if (icon.isNull())
            continue;

        const QSize iconSz = iconSize();
        QRect iconRect(0, 0, iconSz.width(), iconSz.height());
        iconRect.moveCenter(rect.center());

        const QIcon::Mode mode = (i == currentIndex()) ? QIcon::Selected : QIcon::Normal;
        painter.drawItemPixmap(iconRect, Qt::AlignCenter, icon.pixmap(iconSz, mode));
    }
}