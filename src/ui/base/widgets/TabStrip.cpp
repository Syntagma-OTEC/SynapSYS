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
#include <QEvent>
#include <QHBoxLayout>
#include <QPushButton>

namespace synapsys::ui {

TabStrip::TabStrip(const QString& objectName, const QString& tabName, int spacing, bool packed, QWidget* parent)
    : QWidget(parent), tabName_(tabName), packed_(packed), spacing_(spacing) {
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

bool TabStrip::event(QEvent* event) {
    if (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest) fit();
    return QWidget::event(event);
}

void TabStrip::fit() {
    const QList<QAbstractButton*> tabs = group_->buttons();
    if (!packed_ || tabs.size() < 2) return;

    // A text set from outside since the last fit is the tab's whole text now (a language change, say).
    int chrome = 0, words = 0;
    for (QAbstractButton* tab : tabs) {
        if (tab->text() != tab->property("shownText").toString()) tab->setProperty("fullText", tab->text());
        const QString full = tab->property("fullText").toString();
        chrome += std::max(tab->sizeHint().width(), tab->minimumSizeHint().width()) - tab->fontMetrics().horizontalAdvance(tab->text())
                  - semiboldExtra(tab->font(), tab->text());
        words += tab->fontMetrics().horizontalAdvance(full) + semiboldExtra(tab->font(), full);
    }
    const int gaps = int(tabs.size()) - 1, over = chrome + words + spacing_ * gaps - width();
    const int gap = over > 0 ? std::max(2, spacing_ - (over + gaps - 1) / gaps) : spacing_;
    const int cut = std::max(0, chrome + words + gap * gaps - width());
    row_->setSpacing(gap);
    for (QAbstractButton* tab : tabs) {
        const QString full = tab->property("fullText").toString();
        const int own = tab->fontMetrics().horizontalAdvance(full) + semiboldExtra(tab->font(), full);
        const QString shown = cut > 0 && words > 0 ? tab->fontMetrics().elidedText(full, Qt::ElideRight, own - (cut * own + words - 1) / words) : full;
        tab->setProperty("shownText", shown);
        if (tab->text() != shown) tab->setText(shown);
        // Only the tooltip a cut put there goes again: one its owner set stays.
        if (shown != full) tab->setToolTip(plainToolTip(full));
        else if (tab->property("cutTip").toBool()) tab->setToolTip(QString());
        tab->setProperty("cutTip", shown != full);
    }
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
