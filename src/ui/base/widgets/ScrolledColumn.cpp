/**
 * @file ScrolledColumn.cpp
 * @brief Implementation of ScrolledColumn.h.
 * @author SashexSRB
 */

#include "ScrolledColumn.h"

#include <QScrollArea>
#include <QVBoxLayout>

namespace synapsys::ui {

ScrolledColumn scrolledColumn(QWidget* parent, int spacing, int rightMargin) {
    // The object names the stylesheet keeps see-through, so a wallpaper shows behind the rows.
    auto* scroll = new QScrollArea(parent);
    scroll->setObjectName(QStringLiteral("formBuilderQuestions"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("formBuilderInner"));
    auto* rows = new QVBoxLayout(inner);
    rows->setContentsMargins(0, 0, rightMargin, 0);
    rows->setSpacing(spacing);
    rows->addStretch(1);
    scroll->setWidget(inner);
    return { scroll, rows };
}

}
