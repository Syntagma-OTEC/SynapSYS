#include "RoundedPopups.h"

#include <QApplication>
#include <QEvent>
#include <QMenu>
#include <QWidget>

using synapsys::ui::RoundedPopups;

void RoundedPopups::install(QObject* app) {
    app->installEventFilter(new RoundedPopups(app));
}

bool RoundedPopups::isRoundedPopup(const QObject* object) {
    const auto* widget = qobject_cast<const QWidget*>(object);
    if (!widget || !widget->isWindow()) return false;
    if (qobject_cast<const QMenu*>(widget)) return true;
    // Qt's own, without a public class: the tooltip and a combo box's list.
    if (widget->inherits("QTipLabel") || widget->inherits("QComboBoxPrivateContainer")) return true;
    const QString name = widget->objectName();
    return name == QLatin1String("emojiPicker") || name == QLatin1String("gifPicker");
}

bool RoundedPopups::eventFilter(QObject* watched, QEvent* event) {
    // Polished before it is first shown, which is before its window is made:
    // translucency has to be asked for by then.
    if (event->type() == QEvent::Polish && isRoundedPopup(watched)) {
        auto* widget = static_cast<QWidget*>(watched);
        if (!widget->testAttribute(Qt::WA_TranslucentBackground) && !widget->testAttribute(Qt::WA_WState_Created))
            widget->setAttribute(Qt::WA_TranslucentBackground);
    }
    return QObject::eventFilter(watched, event);
}
