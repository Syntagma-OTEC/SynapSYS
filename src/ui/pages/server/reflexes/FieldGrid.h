/**
 * @file FieldGrid.h
 * @brief The one way a reflex editor part lays out its fields: labelled boxes in a grid of equal columns.
 * @author SashexSRB
 *
 * Every card of the reflex editor (the When card, an Only if condition, a step, a button's sub-card) puts its
 * choices in a FieldGrid, each under a small name of its own. The grid has as many columns as its width holds at
 * kMinColumn each, so the same card has three columns in a wide editor, two in a middle one and one when narrow.
 * A field never forces the card wider: its box shrinks to the room it has, and its words are cut with an
 * ellipsis. Text boxes and long lists ask for the whole row.
 */
#pragma once

#include <QLayout>
#include <QList>
#include <QWidget>

class QLabel;

namespace synapsys::ui::reflexes {

    /** @brief The narrowest a column of fields is, in pixels. */
    inline constexpr int kMinColumn = 168;

    /**
     * @class FieldGridLayout
     * @brief Equal columns, each at least kMinColumn wide, as many as fit; an item may take the whole row.
     */
    class FieldGridLayout : public QLayout {
    public:
        explicit FieldGridLayout(QWidget* parent, int columnGap = 12, int rowGap = 10);
        ~FieldGridLayout() override;

        /** @brief Adds an item taking one cell; see addFullRow(). */
        void addItem(QLayoutItem* item) override;

        /** @brief Adds a widget that takes one cell. */
        void addCell(QWidget* widget);

        /**
         * @brief Adds a checkbox. Beside fields it takes a cell, level with their boxes; otherwise it flows with the
         *        checkboxes next to it in one row, wrapping when the room runs out.
         */
        void addCheck(QWidget* widget);

        /** @brief Adds a widget that takes the whole row instead of one cell. */
        void addFullRow(QWidget* widget);

        int count() const override;
        QLayoutItem* itemAt(int index) const override;
        QLayoutItem* takeAt(int index) override;
        Qt::Orientations expandingDirections() const override;
        bool hasHeightForWidth() const override;
        int heightForWidth(int width) const override;
        QSize minimumSize() const override;
        QSize sizeHint() const override;
        void setGeometry(const QRect& rect) override;

    private:
        struct Entry {
            QLayoutItem* item = nullptr;
            bool full = false;
            bool check = false;
        };

        /** @brief Places every item for a width; @return the height it takes. */
        int arrange(const QRect& rect, bool apply) const;

        QList<Entry> entries_;
        int columnGap_;
        int rowGap_;
    };

    /**
     * @class FieldGrid
     * @brief A card's body: labelled fields in a FieldGridLayout.
     */
    class FieldGrid : public QWidget {
        Q_OBJECT
    public:
        /** @param compact Less space between fields: for a card inside a card. */
        explicit FieldGrid(QWidget* parent = nullptr, bool compact = false);

        /**
         * @brief Adds a field: its name above it, then its box.
         * @param label The name; empty for a checkbox, which carries its own words and takes a row of its own.
         * @param control The box. Its width follows the column, whatever it asks for.
         * @param full Whether it takes the whole row: a text box, a long list.
         * @param counter Set to the small note at the right of the name ("46 / 2000"), when asked for.
         * @return The field, name and box together.
         */
        QWidget* addField(const QString& label, QWidget* control, bool full = false, QLabel** counter = nullptr);

        /** @brief Adds a widget as it is, in one cell or the whole row. */
        void addWidget(QWidget* widget, bool full = false);

        /** @brief Takes every field out, for a grid built again. */
        void clear();

        /** @brief Takes a widget out of the grid without deleting it: it can be added again. */
        void release(QWidget* widget);

        /** @brief Sets the name above a control: it says something else for another kind. */
        static void setFieldLabel(QWidget* control, const QString& label);

        /** @brief Shows or hides a control with its name: a field that does not apply. */
        static void setFieldVisible(QWidget* control, bool visible);

        /** @brief Gives a control the shrinkable look every field has: as wide as its column, words cut by an ellipsis. */
        static void fit(QWidget* control);

    private:
        FieldGridLayout* grid_ = nullptr;
    };
}
