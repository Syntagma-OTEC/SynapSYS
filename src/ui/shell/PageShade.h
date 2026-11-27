/**
 * @file PageShade.h
 * @brief Dims a page behind a column opened over it; a click on it closes the column.
 * @author SashexSRB
 */

#pragma once

#include <QWidget>

namespace synapsys::ui {

    /** @brief A translucent cover over a page, hidden until a column opens over it. */
    class PageShade : public QWidget {
        Q_OBJECT
    public:
        /** @param page The page it covers, and its parent. */
        explicit PageShade(QWidget* page);

        /** @brief Covers the whole page, under @p column, and shows. */
        void cover(QWidget* column);

    signals:
        /** @brief Somewhere beside the column was clicked. */
        void clicked();

    protected:
        void paintEvent(QPaintEvent* event) override;
        void mousePressEvent(QMouseEvent* event) override;
    };

}
