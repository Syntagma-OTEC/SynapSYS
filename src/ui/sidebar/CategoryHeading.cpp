#include "CategoryHeading.h"

#include "ChannelItemDelegate.h"
#include "ChannelTreeView.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/PlainText.h"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

CategoryHeading::CategoryHeading(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::PointingHandCursor);
    setFixedHeight(synapsys::theme::DisplayPrefs::textPx(ChannelItemDelegate::kCategoryRowHeight));
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

void CategoryHeading::setName(const QString& name) {
    name_ = name;
    setAccessibleName(name);
    update();
}

void CategoryHeading::setAddTip(const QString& tip) {
    addTip_ = tip;
    update();
}

QRect CategoryHeading::addBox() const {
    return addTip_.isEmpty() ? QRect() : ChannelTreeView::createBox(rect());
}

bool CategoryHeading::event(QEvent* event) {
    if (event->type() == QEvent::HoverEnter || event->type() == QEvent::HoverMove || event->type() == QEvent::HoverLeave) update();
    if (event->type() != QEvent::ToolTip) return QWidget::event(event);
    auto* help = static_cast<QHelpEvent*>(event);
    if (addBox().contains(help->pos())) QToolTip::showText(help->globalPos(), synapsys::ui::plainToolTip(addTip_), this, addBox());
    else QToolTip::hideText();
    return true;
}

void CategoryHeading::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    const bool pointed = underMouse();
    const auto& theme = synapsys::theme::ThemeColors::instance();
    ChannelItemDelegate::paintCategoryHeader(&painter, rect(), 8, name_, open_, theme.color(pointed ? QStringLiteral("text-primary") : QStringLiteral("text-muted")),
                                             font(), addTip_.isEmpty() ? 0 : ChannelTreeView::kCreateRoom);
    if (pointed && !addTip_.isEmpty()) ChannelTreeView::paintCreate(&painter, addBox(), addBox().contains(mapFromGlobal(QCursor::pos())));
}

void CategoryHeading::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !rect().contains(event->position().toPoint())) return QWidget::mouseReleaseEvent(event);
    if (addBox().contains(event->position().toPoint())) {
        emit addClicked(mapToGlobal(addBox().bottomLeft()));
        return;
    }
    open_ = !open_;
    update();
    emit toggled(open_);
}
