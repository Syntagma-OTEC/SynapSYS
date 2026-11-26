/**
 * @file StepCard.h
 * @brief A card of a startup step: as wide as the room within its bounds, as tall as its contents at that width.
 * @author SashexSRB
 */

#pragma once

#include <QFrame>

namespace synapsys::ui {

    /** @brief A card whose word-wrapped contents decide its height, which a layout does not ask for at its width. */
    class StepCard : public QFrame {
        Q_OBJECT

    public:
        /** @brief A card between @p minWidth and @p maxWidth wide. */
        StepCard(int minWidth, int maxWidth, QWidget* parent);

        /** @brief As wide as @p available within its bounds; past the least, the page scrolls across. */
        void fitTo(int available);

    protected:
        /** @brief Its height follows its own layout, as when the theme's fonts arrive or a note shows. */
        bool event(QEvent* event) override;
        void showEvent(QShowEvent* event) override;

    private:
        void refit();

        int minWidth_;
        int maxWidth_;
    };
}
