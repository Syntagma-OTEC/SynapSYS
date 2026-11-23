#include "FieldGrid.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>
#include <QWidgetItem>

#include <algorithm>

namespace synapsys::ui::reflexes {

    FieldGridLayout::FieldGridLayout(QWidget* parent, int columnGap, int rowGap)
        : QLayout(parent), columnGap_(columnGap), rowGap_(rowGap) {
        setContentsMargins(0, 0, 0, 0);
    }

    FieldGridLayout::~FieldGridLayout() {
        while (QLayoutItem* item = takeAt(0)) delete item;
    }

    void FieldGridLayout::addItem(QLayoutItem* item) { entries_.append({ item, false }); }

    void FieldGridLayout::addCell(QWidget* widget) {
        addChildWidget(widget);
        entries_.append({ new QWidgetItem(widget), false });
        invalidate();
    }

    void FieldGridLayout::addCheck(QWidget* widget) {
        addChildWidget(widget);
        entries_.append({ new QWidgetItem(widget), false, true });
        invalidate();
    }

    void FieldGridLayout::addFullRow(QWidget* widget) {
        addChildWidget(widget);
        entries_.append({ new QWidgetItem(widget), true });
        invalidate();
    }

    int FieldGridLayout::count() const { return int(entries_.size()); }

    QLayoutItem* FieldGridLayout::itemAt(int index) const {
        return index >= 0 && index < entries_.size() ? entries_.at(index).item : nullptr;
    }

    QLayoutItem* FieldGridLayout::takeAt(int index) {
        if (index < 0 || index >= entries_.size()) return nullptr;
        return entries_.takeAt(index).item;
    }

    Qt::Orientations FieldGridLayout::expandingDirections() const { return {}; }

    bool FieldGridLayout::hasHeightForWidth() const { return true; }

    int FieldGridLayout::heightForWidth(int width) const { return arrange(QRect(0, 0, width, 0), false); }

    QSize FieldGridLayout::minimumSize() const {
        // One column is the narrowest: nothing is wider than that, so nothing pushes the card wider.
        const QMargins m = contentsMargins();
        return QSize(kMinColumn + m.left() + m.right(), m.top() + m.bottom());
    }

    QSize FieldGridLayout::sizeHint() const { return minimumSize(); }

    void FieldGridLayout::setGeometry(const QRect& rect) {
        QLayout::setGeometry(rect);
        arrange(rect, true);
    }

    int FieldGridLayout::arrange(const QRect& rect, bool apply) const {
        const QRect area = rect.marginsRemoved(contentsMargins());
        const int columns = std::max(1, (area.width() + columnGap_) / (kMinColumn + columnGap_));
        const int cell = std::max(1, (area.width() - columnGap_ * (columns - 1)) / columns);

        // What a field's name takes above its box: a checkbox beside fields sits level with their boxes.
        constexpr int kNameRow = 18;
        constexpr int kBoxHeight = 28;   // a field's box, which a checkbox beside it is centred on
        constexpr int kCheckGap = 18;

        int y = area.y();
        int column = 0;
        int rowHeight = 0;
        bool rowHasField = false;
        bool any = false;

        // The row being filled, placed once its height is known: cells as tall as the row, checkboxes as they are.
        struct Placed {
            QLayoutItem* item;
            QRect rect;
            bool stretch;
        };
        QList<Placed> row;
        const auto finish = [&] {
            if (row.isEmpty()) return;
            if (apply)
                for (const Placed& p : row)
                    p.item->setGeometry(QRect(p.rect.x(), y + p.rect.y(), p.rect.width(), p.stretch ? rowHeight : p.rect.height()));
            y += rowHeight + rowGap_;
            row.clear();
            column = 0;
            rowHeight = 0;
            rowHasField = false;
        };

        const auto heightOf = [](const QLayoutItem* item, int width) {
            return item->hasHeightForWidth() ? item->heightForWidth(width) : item->sizeHint().height();
        };

        for (int i = 0; i < entries_.size(); ++i) {
            const Entry& e = entries_.at(i);
            if (e.item->isEmpty()) continue;
            any = true;

            if (e.check) {
                // Beside fields: in the next cell, level with their boxes.
                if (rowHasField && column < columns) {
                    const int height = heightOf(e.item, cell);
                    const int top = kNameRow + std::max(0, (kBoxHeight - height) / 2);
                    row.append({ e.item, QRect(area.x() + column * (cell + columnGap_), top, cell, height), false });
                    rowHeight = std::max(rowHeight, std::max(top + height, kNameRow + kBoxHeight));
                    if (++column >= columns) finish();
                    continue;
                }

                // Alone: this and the checkboxes after it, side by side while they fit.
                finish();
                int x = area.x();
                int lineHeight = 0;
                int lineTop = 0;
                for (; i < entries_.size() && (entries_.at(i).check || entries_.at(i).item->isEmpty()); ++i) {
                    QLayoutItem* item = entries_.at(i).item;
                    if (item->isEmpty()) continue;
                    const QSize hint = item->sizeHint();
                    if (x > area.x() && x + hint.width() > area.right() + 1) {
                        lineTop += lineHeight + rowGap_ / 2;
                        x = area.x();
                        lineHeight = 0;
                    }
                    row.append({ item, QRect(x, lineTop, std::min(hint.width(), area.width()), hint.height()), false });
                    x += hint.width() + kCheckGap;
                    lineHeight = std::max(lineHeight, hint.height());
                }
                --i;
                rowHeight = lineTop + lineHeight;
                finish();
                continue;
            }

            // The whole row: its own line, as wide as the grid.
            const int span = e.full ? columns : 1;
            if (column > 0 && (e.full || column + span > columns)) finish();

            const int width = e.full ? area.width() : cell;
            const int height = heightOf(e.item, width);
            row.append({ e.item, QRect(area.x() + column * (cell + columnGap_), 0, width, height), true });
            rowHeight = std::max(rowHeight, height);
            rowHasField = true;
            column += span;
            if (column >= columns) finish();
        }
        finish();

        const QMargins m = contentsMargins();
        return any ? y - rowGap_ - rect.y() + m.bottom() : m.top() + m.bottom();
    }

    FieldGrid::FieldGrid(QWidget* parent, bool compact) : QWidget(parent) {
        setObjectName(QStringLiteral("reflexSentence"));
        grid_ = new FieldGridLayout(this, compact ? 8 : 12, compact ? 6 : 10);
        // Its height follows its width. Not Minimum: that makes the size hint, which is the height of one narrow
        // column, the least it takes, and every card under it grew by the rows it does not have.
        QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }

    void FieldGrid::fit(QWidget* control) {
        // Shrinks to its column: a box never asks for more room than there is.
        QSizePolicy policy = control->sizePolicy();
        policy.setHorizontalPolicy(QSizePolicy::Ignored);
        control->setSizePolicy(policy);
        if (auto* combo = qobject_cast<QComboBox*>(control)) {
            combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            combo->setMinimumContentsLength(4);
        }
    }

    QWidget* FieldGrid::addField(const QString& label, QWidget* control, bool full, QLabel** counter) {
        // A checkbox carries its own words, without a name above it.
        if (label.isEmpty() && qobject_cast<QCheckBox*>(control)) {
            control->setParent(this);
            grid_->addCheck(control);
            return control;
        }

        auto* field = new QWidget(this);
        field->setObjectName(QStringLiteral("reflexSentence"));
        auto* column = new QVBoxLayout(field);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(4);

        // Its name, with a small note at the right of it when there is one; kept (empty) for a box that has none, so
        // a checkbox sits level with the boxes beside it.
        auto* head = new QWidget(field);
        head->setObjectName(QStringLiteral("reflexSentence"));
        auto* headRow = new QHBoxLayout(head);
        headRow->setContentsMargins(0, 0, 0, 0);
        headRow->setSpacing(8);
        auto* name = new QLabel(label, head);
        name->setObjectName(QStringLiteral("reflexHint"));
        name->setTextFormat(Qt::PlainText);
        name->setWordWrap(true);
        name->setMinimumHeight(14);
        headRow->addWidget(name, 1);
        if (counter) {
            *counter = new QLabel(head);
            (*counter)->setObjectName(QStringLiteral("reflexHint"));
            headRow->addWidget(*counter, 0, Qt::AlignRight | Qt::AlignTop);
        }
        column->addWidget(head);

        fit(control);
        control->setParent(field);
        column->addWidget(control);

        if (full) grid_->addFullRow(field);
        else grid_->addCell(field);
        return field;
    }

    void FieldGrid::addWidget(QWidget* widget, bool full) {
        widget->setParent(this);
        if (full) grid_->addFullRow(widget);
        else grid_->addCell(widget);
    }

    void FieldGrid::release(QWidget* widget) {
        if (widget) grid_->removeWidget(widget);
    }

    void FieldGrid::clear() {
        while (QLayoutItem* item = grid_->takeAt(0)) {
            if (QWidget* w = item->widget()) {
                w->hide();
                w->deleteLater();
            }
            delete item;
        }
    }

    void FieldGrid::setFieldLabel(QWidget* control, const QString& label) {
        // A checkbox without a name has no field to rename; the grid is its parent.
        if (!control || !control->parentWidget() || qobject_cast<FieldGrid*>(control->parentWidget())) return;
        if (auto* name = control->parentWidget()->findChild<QLabel*>(QStringLiteral("reflexHint"))) name->setText(label);
    }

    void FieldGrid::setFieldVisible(QWidget* control, bool visible) {
        if (!control) return;

        // The field is the control's parent: its name goes with it, and the grid closes the gap. A checkbox
        // without a name has no field: the grid itself is its parent, and must stay.
        QWidget* field = control->parentWidget();
        if (field && !qobject_cast<FieldGrid*>(field)) field->setVisible(visible);
        control->setVisible(visible);
    }
}
