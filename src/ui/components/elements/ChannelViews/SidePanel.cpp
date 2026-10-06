#include "SidePanel.h"

#include "src/theme/WallpaperSurface.h"

#include <QLabel>
#include <QScrollArea>
#include <QVBoxLayout>

SidePanel::SidePanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("sidePanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 6, 0, 6);
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("sidePanelScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("sidePanelInner"));
    sections_ = new QVBoxLayout(inner);
    sections_->setContentsMargins(14, 8, 14, 8);
    sections_->setSpacing(4);
    sections_->addStretch(1);
    scroll->setWidget(inner);
    column->addWidget(scroll);
}

void SidePanel::clear() {
    // Every section, with everything in it; the stretch at the end stays.
    while (sections_->count() > 1) {
        QLayoutItem* item = sections_->takeAt(0);
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
}

QVBoxLayout* SidePanel::addSection(const QString& heading) {
    // A widget of its own: whatever goes in it goes with it.
    auto* section = new QWidget(this);
    section->setObjectName(QStringLiteral("sidePanelSection"));
    auto* column = new QVBoxLayout(section);
    column->setContentsMargins(0, sections_->count() > 1 ? 12 : 0, 0, 0);
    column->setSpacing(4);
    auto* title = new QLabel(heading, section);
    title->setObjectName(QStringLiteral("sidePanelHeading"));
    title->setTextFormat(Qt::PlainText);
    column->addWidget(title);
    sections_->insertWidget(sections_->count() - 1, section);
    return column;
}
