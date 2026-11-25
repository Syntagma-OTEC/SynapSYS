/**
 * @file FloatingPopup.h
 * @brief A pop-up window over the main one: frameless, see-through around its card, closed by a click beside it.
 * @author SashexSRB
 */

#pragma once

#include <QFrame>

namespace synapsys::ui {

    /** @brief The floating pop-up's window and, when given a ground, its rounded bordered card; openPopup() places it. */
    class FloatingPopup : public QFrame {
        Q_OBJECT

    public:
        /** @brief A pop-up of @p parent's window; @p ground names the card's colour token (none: the subclass paints). */
        explicit FloatingPopup(QWidget* parent = nullptr, const char* ground = nullptr, int radius = 10);

    protected:
        void paintEvent(QPaintEvent* event) override;

    private:
        const char* ground_;
        int radius_;
    };
}
