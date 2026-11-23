/**
 * @file ValueEntryDelegate.h
 * @brief One row of a saved value's table: who, how much, when, and the buttons to change it.
 * @author SashexSRB
 *
 * The rows are painted rather than built from widgets: a value kept for each
 * member can hold every member of the server. Each row looks as the old
 * widgets did: an initial in a circle and the name, the value, when and by
 * whom it last changed, then a pencil to change it and an arrow to reset it.
 */
#pragma once

#include <QHash>
#include <QPersistentModelIndex>
#include <QPixmap>
#include <QStyledItemDelegate>

#include <functional>

namespace synapsys::ui::reflexes {

    /**
     * @class ValueEntryDelegate
     * @brief Paints a saved value's entry and its Change and Reset buttons, and takes their clicks.
     */
    class ValueEntryDelegate : public QStyledItemDelegate {
    public:
        /** @brief On a row: the member's id, their name, the number held, its value and change lines. */
        static constexpr int UserRole = Qt::UserRole + 1;
        static constexpr int NameRole = Qt::UserRole + 2;
        static constexpr int NumberRole = Qt::UserRole + 3;
        static constexpr int ValueTextRole = Qt::UserRole + 4;
        static constexpr int ChangedTextRole = Qt::UserRole + 5;
        static constexpr int MemberRole = Qt::UserRole + 6;   ///< A member's row, with their initial; the server's has none.

        /** @brief Row height, and the widths of the columns after the name, as the heading above lays them out. */
        static constexpr int kRowHeight = 46;
        static constexpr int kPadding = 12;
        static constexpr int kGap = 12;
        static constexpr int kValueWidth = 70;
        static constexpr int kChangedWidth = 230;
        static constexpr int kActionsWidth = 64;

        /**
         * @param change Called with a row whose pencil was clicked.
         * @param reset Called with a row whose reset was clicked.
         * @param parent Usually the view.
         */
        ValueEntryDelegate(std::function<void(const QModelIndex&)> change, std::function<void(const QModelIndex&)> reset,
                           QObject* parent = nullptr);

        /** @param numbers Whether the value shown holds numbers: only those are changed by hand; anything is reset. */
        void setNumbers(bool numbers) { numbers_ = numbers; }

        /** @brief The pointer left the view: no button is lit any more. */
        void clearHover(QWidget* viewport);

        void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    protected:
        bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                         const QModelIndex& index) override;
        bool helpEvent(QHelpEvent* event, QAbstractItemView* view, const QStyleOptionViewItem& option,
                       const QModelIndex& index) override;

    private:
        enum Button { None = 0, Change = 1, Reset = 2 };

        /** @return Where a button sits in a row; empty for one the row does not have. */
        QRect buttonRect(const QRect& row, Button button) const;

        /** @return The button under a point of a row, if any. */
        Button buttonAt(const QRect& row, const QPoint& at) const;

        /** @return The initial in its circle for a name, drawn once. */
        QPixmap initialFor(const QString& name) const;

        std::function<void(const QModelIndex&)> change_;
        std::function<void(const QModelIndex&)> reset_;
        bool numbers_ = false;

        /** @brief The row and button under the pointer, lit. */
        QPersistentModelIndex hoveredRow_;
        Button hoveredButton_ = None;

        /** @brief Initials drawn so far, by name; started over past a few thousand. */
        mutable QHash<QString, QPixmap> initials_;
    };

}
