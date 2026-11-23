/**
 * @file PageShade.h
 * @brief Dims a page behind a column opened over it; a click on it closes the column.
 * @author SashexSRB
 *
 * A side column folded away for a narrow window opens over the rest of the
 * page, which stays where it is under this shade. The shade takes the click
 * meant for what it covers, so a click beside the column only closes it.
 */

#pragma once

#include <QWidget>

namespace synapsys::ui {

    /**
     * @class PageShade
     * @brief A translucent cover over a page, hidden until a column opens over it.
     */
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
