/**
 * @file TabStrip.cpp
 * @brief Implementation of TabStrip.h.
 * @author SashexSRB
 */

#include "TabStrip.h"

#include "BoldSafe.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QPushButton>

namespace synapsys::ui {

TabStrip::TabStrip(const QString& objectName, const QString& tabName, int spacing, bool packed, QWidget* parent)
    : QWidget(parent), tabName_(tabName), packed_(packed) {
    setObjectName(objectName);
    setProperty("tabStrip", true);
    setAttribute(Qt::WA_StyledBackground, true);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    row_ = new QHBoxLayout(this);
    row_->setContentsMargins(0, 0, 0, 0);
    row_->setSpacing(spacing);
    if (packed_) row_->addStretch(1);

    group_ = new QButtonGroup(this);
    group_->setExclusive(true);
}

QPushButton* TabStrip::addTab(const QString& text, int id, int stretch) {
    auto* tab = new BoldSafe<QPushButton>(text, this);
    addTab(tab, id, stretch);
    return tab;
}

QPushButton* TabStrip::addIconTab(QStringView icon, const QString& name, int id) {
    QPushButton* tab = addTab(QString(), id);
    tab->setIcon(themedIcon(icon));
    tab->setToolTip(plainToolTip(name));
    tab->setAccessibleName(name);
    tab->setProperty("iconOnly", true);
    return tab;
}

void TabStrip::addTab(QPushButton* tab, int id, int stretch) {
    tab->setObjectName(tabName_);
    tab->setCheckable(true);
    tab->setCursor(Qt::PointingHandCursor);
    tab->setFocusPolicy(Qt::TabFocus);
    tab->setAutoDefault(false);
    if (tabHeight_ > 0) tab->setFixedHeight(tabHeight_);
    group_->addButton(tab, id);
    row_->insertWidget(packed_ ? row_->count() - 1 : row_->count(), tab, stretch);
}

TabStrip* TabStrip::track(const QString& objectName, QWidget* parent) {
    auto* strip = new TabStrip(objectName, QStringLiteral("channelBarTab"), 2, false, parent);
    strip->setContentsMargins(3, 3, 3, 3);
    return strip;
}

TabStrip* TabStrip::segmented(QWidget* parent) {
    TabStrip* strip = track(QStringLiteral("reflexSegments"), parent);
    strip->setTabHeight(22);
    return strip;
}

void TabStrip::setTabHeight(int px) {
    tabHeight_ = px;
    for (QAbstractButton* tab : group_->buttons()) tab->setFixedHeight(px);
}

void TabStrip::clear() {
    // Out of the row at once, not when deleted: until then the row would be measured with them.
    for (QAbstractButton* tab : group_->buttons()) {
        group_->removeButton(tab);
        row_->removeWidget(tab);
        tab->hide();
        tab->deleteLater();
    }
}

}
