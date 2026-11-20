/**
 * @file Menu.cpp
 * @brief Implementation of Menu.h.
 * @author SashexSRB
 */

#include "Menu.h"
#include "src/theme/Typography.h"

#include "src/theme/ThemeColors.h"
#include "PlainText.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QPaintEvent>
#include <QPainter>
#include <QSlider>
#include <QStyleOptionMenuItem>
#include <QVBoxLayout>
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

QSlider* Menu::addVolume(QMenu& menu, const QString& words, double now, double most) {
    auto* box = new QWidget(&menu);
    box->setObjectName(QStringLiteral("voiceMenuVolume"));
    auto* column = new QVBoxLayout(box);
    column->setContentsMargins(10, 4, 10, 4);
    column->setSpacing(6);
    auto* row = new QHBoxLayout;
    auto* label = plainLabel(new QLabel(box));
    label->setText(fitted(menu, words));
    auto* value = new QLabel(box);
    row->addWidget(label, 1);
    row->addWidget(value);
    column->addLayout(row);

    auto* slider = new QSlider(Qt::Horizontal, box);
    slider->setRange(0, int(most * 100));
    slider->setSingleStep(5);
    slider->setPageStep(25);
    slider->setValue(int(now * 100 + 0.5));
    slider->setAccessibleName(words);
    value->setText(QStringLiteral("%1 %").arg(slider->value()));
    connect(slider, &QSlider::valueChanged, value, [value](int v) { value->setText(QStringLiteral("%1 %").arg(v)); });
    column->addWidget(slider);
    auto* volume = new QWidgetAction(&menu);
    volume->setDefaultWidget(box);
    menu.addAction(volume);
    return slider;
}

void Menu::initStyleOption(QStyleOptionMenuItem* option, const QAction* action) const {
    QMenu::initStyleOption(option, action);

    // Measured with the hint, so its column is kept; drawn without it, as paintEvent() draws it.
    if (painting_) {
        const qsizetype tab = option->text.indexOf(QLatin1Char('\t'));
        if (tab >= 0) option->text.truncate(tab);
    }
    if (!action || !action->property(kDangerProperty).toBool()) return;

    option->checkType = QStyleOptionMenuItem::Exclusive;
    option->checked = false;
}

void Menu::paintEvent(QPaintEvent* event) {
    painting_ = true;
    QMenu::paintEvent(event);
    painting_ = false;

    // A step smaller than the words and faded: something to know, not something to read first.
    QFont small = font();
    small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);

    const auto& colours = synapsys::theme::ThemeColors::instance();
    QPainter painter(this);
    painter.setFont(small);
    for (QAction* action : actions()) {
        if (action->isSeparator() || !action->isVisible()) continue;

        const QString text = action->text();
        const qsizetype tab = text.indexOf(QLatin1Char('\t'));
        if (tab < 0) continue;

        const QRect row = actionGeometry(action);
        if (!event->rect().intersects(row)) continue;

        // On the highlight, the highlight's own text colour, faded; elsewhere the faintest text.
        QColor colour = !action->isEnabled() ? colours.color(QStringLiteral("text-disabled"))
                      : action == activeAction() ? colours.color(QStringLiteral("selected-text"))
                                                 : colours.color(QStringLiteral("text-faint"));
        if (action == activeAction()) colour.setAlphaF(0.75);
        painter.setPen(colour);
        // Clear of a submenu's arrow, where there is one.
        painter.drawText(row.adjusted(0, 0, action->menu() ? -28 : -12, 0), Qt::AlignRight | Qt::AlignVCenter, text.mid(tab + 1));
    }
}

}
