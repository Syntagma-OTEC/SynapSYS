/**
 * @file TabStrip.cpp
 * @brief Implementation of TabStrip.h.
 * @author SashexSRB
 */

#include "TabStrip.h"

#include "BoldSafe.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QPushButton>

namespace synapsys::ui {

TabStrip::TabStrip(const QString& objectName, const QString& tabName, int spacing, bool packed, QWidget* parent)
    : QWidget(parent), tabName_(tabName), packed_(packed) {
    setObjectName(objectName);
    setProperty("tabStrip", true);
    setAttribute(Qt::WA_StyledBackground, true);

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

void TabStrip::addTab(QPushButton* tab, int id, int stretch) {
    tab->setObjectName(tabName_);
    tab->setCheckable(true);
    tab->setCursor(Qt::PointingHandCursor);
    tab->setFocusPolicy(Qt::TabFocus);
    tab->setAutoDefault(false);
    group_->addButton(tab, id);
    row_->insertWidget(packed_ ? row_->count() - 1 : row_->count(), tab, stretch);
}

TabStrip* TabStrip::segmented(QWidget* parent) {
    auto* strip = new TabStrip(QStringLiteral("reflexSegments"), QStringLiteral("reflexSegment"), 2, false, parent);
    strip->setContentsMargins(3, 3, 3, 3);
    return strip;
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
