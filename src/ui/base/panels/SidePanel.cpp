#include "SidePanel.h"
#include "src/ui/base/widgets/BoldSafe.h"

#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/Icons.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

SidePanel::SidePanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("sidePanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 10, 0, 6);
    column->setSpacing(8);

    auto* top = new QVBoxLayout;
    top->setContentsMargins(12, 0, 12, 0);
    top->setSpacing(8);

    // Its title, what may be done beside it, and the way out: the inbox's row.
    // As tall as a button, with one or none, so every title sits at the same height.
    header_ = new QWidget(this);
    header_->setObjectName(QStringLiteral("sidePanelHeader"));
    header_->setMinimumHeight(32);
    auto* row = new QHBoxLayout(header_);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);

    title_ = new QLabel(header_);
    title_->setObjectName(QStringLiteral("sidePanelTitle"));
    title_->setTextFormat(Qt::PlainText);
    title_->setWordWrap(true);
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(title_, 1);

    actions_ = new QHBoxLayout;
    actions_->setSpacing(6);
    row->addLayout(actions_);

    close_ = new QToolButton(header_);
    close_->setObjectName(QStringLiteral("searchPanelClose"));
    close_->setIcon(synapsys::ui::themedIcon(u"close"));
    close_->setAutoRaise(true);
    close_->setCursor(Qt::PointingHandCursor);
    close_->setFixedHeight(32);
    close_->hide();
    row->addWidget(close_, 0, Qt::AlignTop);
    top->addWidget(header_);
    header_->hide();

    // Its parts, one at a time: words over a hairline, the one shown underscored.
    tabBar_ = new QWidget(this);
    tabBar_->setObjectName(QStringLiteral("sidePanelTabs"));
    tabRow_ = new QHBoxLayout(tabBar_);
    tabRow_->setContentsMargins(0, 0, 0, 0);
    tabRow_->setSpacing(12);
    tabRow_->addStretch(1);
    top->addWidget(tabBar_);
    tabBar_->hide();
    column->addLayout(top);

    tabs_ = new QButtonGroup(this);
    tabs_->setExclusive(true);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("sidePanelPages"));
    column->addWidget(pages_, 1);

    connect(close_, &QToolButton::clicked, this, &SidePanel::closeRequested);
    connect(tabs_, &QButtonGroup::idClicked, this, [this](int tab) {
        if (tab < 0 || tab >= parts_.size()) return;
        picked_ = parts_[tab].name;
        showPart(tab);
    });
}

void SidePanel::setTitle(const QString& title) {
    title_->setText(title);
    refreshHeader();
}

QPushButton* SidePanel::addAction(const QString& words) {
    auto* b = new QPushButton(words, header_);
    b->setObjectName(QStringLiteral("sidePanelAction"));
    b->setProperty("class", "link");
    b->setCursor(Qt::PointingHandCursor);
    actions_->addWidget(b, 0, Qt::AlignTop);
    refreshHeader();
    return b;
}

void SidePanel::setClosable(bool closable, const QString& toolTip) {
    close_->setVisible(closable);
    close_->setToolTip(toolTip);
    refreshHeader();
}

void SidePanel::clear() {
    // Every part, with everything in it; what was picked stays picked for when it is back.
    for (const Part& part : std::as_const(parts_)) {
        pages_->removeWidget(part.scroll);
        part.scroll->deleteLater();
        if (part.tab) {
            tabs_->removeButton(part.tab);
            part.tab->deleteLater();
        }
    }
    parts_.clear();

    while (QLayoutItem* item = actions_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    refreshHeader();
}

int SidePanel::addTab(const QString& name, const QString& key) {
    Part part;
    part.name = key.isEmpty() ? name : key;

    auto* scroll = new QScrollArea(pages_);
    scroll->setObjectName(QStringLiteral("sidePanelScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);

    // Its sections at the top, its foot at the bottom, room between.
    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("sidePanelInner"));
    // As wide as the panel, never wider: a long unbroken word in someone's text is cut, not every row stretched with it.
    inner->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* column = new QVBoxLayout(inner);
    column->setContentsMargins(12, 0, 12, 8);
    column->setSpacing(0);

    part.sections = new QVBoxLayout;
    part.sections->setSpacing(4);
    column->addLayout(part.sections);
    column->addStretch(1);

    part.foot = new QVBoxLayout;
    part.foot->setContentsMargins(0, 12, 0, 0);
    part.foot->setSpacing(4);
    column->addLayout(part.foot);

    scroll->setWidget(inner);
    part.scroll = scroll;
    part.inner = inner;
    pages_->addWidget(scroll);

    const int index = static_cast<int>(parts_.size());
    auto* tab = new synapsys::ui::BoldSafe<QPushButton>(name, tabBar_);
    tab->setObjectName(QStringLiteral("sidePanelTab"));
    tab->setCheckable(true);
    tab->setCursor(Qt::PointingHandCursor);
    tabs_->addButton(tab, index);
    tabRow_->insertWidget(tabRow_->count() - 1, tab);
    part.tab = tab;
    parts_.append(part);

    // The first part, until the one picked last is back.
    if (index == 0 || (!picked_.isEmpty() && part.name == picked_)) showPart(index);
    refreshHeader();
    return index;
}

void SidePanel::showTab(int tab) {
    if (tab < 0 || tab >= parts_.size() || !parts_[tab].visible) return;
    picked_ = parts_[tab].name;
    showPart(tab);
}

void SidePanel::reveal(QWidget* widget) {
    if (auto* scroll = qobject_cast<QScrollArea*>(pages_->currentWidget()); scroll && widget) scroll->ensureWidgetVisible(widget, 0, 24);
}

void SidePanel::setTabVisible(int tab, bool visible) {
    if (tab < 0 || tab >= parts_.size() || parts_[tab].visible == visible) return;
    parts_[tab].visible = visible;
    parts_[tab].tab->setVisible(visible);

    // The one picked back when it shows again; the first there is when the one shown goes.
    if (visible && parts_[tab].name == picked_) showPart(tab);
    else if (!visible && pages_->currentWidget() == parts_[tab].scroll) {
        for (int i = 0; i < parts_.size(); ++i)
            if (parts_[i].visible) {
                showPart(i);
                break;
            }
    }
    refreshHeader();
}

QVBoxLayout* SidePanel::addSection(const QString& heading, int tab) {
    Part& part = partAt(tab);

    // A widget of its own: whatever goes in it goes with it.
    auto* section = new QWidget(part.inner);
    section->setObjectName(QStringLiteral("sidePanelSection"));

    auto* column = new QVBoxLayout(section);
    column->setContentsMargins(0, part.sections->count() > 0 ? 16 : 8, 0, 0);
    column->setSpacing(6);

    // As written, as the inbox's are: a quieter line over the part it heads.
    if (!heading.isEmpty()) {
        auto* title = new QLabel(heading, section);
        title->setObjectName(QStringLiteral("sidePanelHeading"));
        title->setTextFormat(Qt::PlainText);
        title->setWordWrap(true);
        column->addWidget(title);
    }

    part.sections->addWidget(section);
    return column;
}

QVBoxLayout* SidePanel::foot(int tab) {
    return partAt(tab).foot;
}

QWidget* SidePanel::page(int tab) {
    return partAt(tab).inner;
}

void SidePanel::setBody(QWidget* body) {
    pages_->addWidget(body);
    pages_->setCurrentWidget(body);
}

void SidePanel::addHeaderWidget(QWidget* widget, int stretch) {
    actions_->addWidget(widget, stretch, Qt::AlignVCenter);
    refreshHeader();
}

SidePanel::Part& SidePanel::partAt(int tab) {
    if (parts_.isEmpty()) addTab(QString());
    if (tab < 0 || tab >= parts_.size()) return parts_.last();
    return parts_[tab];
}

void SidePanel::showPart(int tab) {
    pages_->setCurrentWidget(parts_[tab].scroll);
    parts_[tab].tab->setChecked(true);
}

void SidePanel::refreshHeader() {
    header_->setVisible(!title_->text().isEmpty() || actions_->count() > 0 || !close_->isHidden());
    title_->setVisible(!title_->text().isEmpty());

    int shown = 0;
    for (const Part& part : std::as_const(parts_)) shown += part.visible ? 1 : 0;
    tabBar_->setVisible(shown > 1);
}
