/**
 * @file Menu.cpp
 * @brief Implementation of Menu.h.
 * @author SashexSRB
 */

#include "Menu.h"

#include <QAction>
#include <QLabel>
#include <QStyleOptionMenuItem>
#include <QWidgetAction>

namespace synapsys::ui {

namespace {
    const char* const kDangerProperty = "synapsysDanger";
}

QIcon menuIcon(QStringView name, IconTone tone) {
    return themedIcon(name, tone);
}

const QStringList& reflexIcons() {
    static const QStringList names{
        QStringLiteral("bolt"), QStringLiteral("flag"), QStringLiteral("quote"), QStringLiteral("star"),
        QStringLiteral("heart"), QStringLiteral("trophy"), QStringLiteral("gift"), QStringLiteral("check"),
        QStringLiteral("ticket"), QStringLiteral("dice"), QStringLiteral("shield"), QStringLiteral("bell"),
        QStringLiteral("note"), QStringLiteral("pin"), QStringLiteral("link"), QStringLiteral("user"),
        QStringLiteral("roles"), QStringLiteral("timeout"), QStringLiteral("save"), QStringLiteral("thread"),
        QStringLiteral("react"), QStringLiteral("copy"), QStringLiteral("read"), QStringLiteral("gear")
    };
    return names;
}

QString reflexIcon(const QString& name) {
    return reflexIcons().contains(name) ? name : QStringLiteral("bolt");
}

QString withHint(const QString& text, const QString& hint) {
    return hint.isEmpty() ? text : text + QLatin1Char('\t') + hint;
}

Menu::Menu(QWidget* parent)
    : QMenu(parent)
{
    setMaximumWidth(kMaxWidth);
}

QAction* Menu::markDanger(QAction* action, QStringView icon) {
    action->setProperty(kDangerProperty, true);
    action->setIcon(menuIcon(icon, IconTone::Danger));
    return action;
}

QString Menu::fitted(const QMenu& menu, const QString& text) {
    // The icon, its gap, the row's padding and the hint column take the rest.
    return menu.fontMetrics().elidedText(text, Qt::ElideRight, kMaxWidth - 120);
}

void Menu::addHeading(QMenu& menu, const QString& text) {
    menu.addSeparator();

    // Words, not an entry: never picked, passed over by the arrow keys.
    auto* label = new QLabel(text, &menu);
    label->setObjectName(QStringLiteral("menuHeading"));
    label->setTextFormat(Qt::PlainText);
    auto* heading = new QWidgetAction(&menu);
    heading->setDefaultWidget(label);
    heading->setEnabled(false);
    menu.addAction(heading);
}

void Menu::initStyleOption(QStyleOptionMenuItem* option, const QAction* action) const {
    QMenu::initStyleOption(option, action);
    if (!action || !action->property(kDangerProperty).toBool()) return;

    option->checkType = QStyleOptionMenuItem::Exclusive;
    option->checked = false;
}

}
