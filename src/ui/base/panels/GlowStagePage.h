/**
 * @file GlowStagePage.h
 * @brief A startup page: one card in the middle of the window, on the accent's soft light.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/shell/Page.h"

class QScrollArea;
class QVBoxLayout;

namespace synapsys::ui {

    /** @brief A page closed only by what it asks for, its card centered on a stage that scrolls, the glow behind the card. */
    class GlowStagePage : public Page {
        Q_OBJECT

    public:
        /** @brief Paints the page's ground and the accent's light behind @p card, gone well before the edges. */
        static void paintGlow(QWidget* page, const QRect& card);

    protected:
        GlowStagePage(const QString& key, Scope scope, QWidget* parent);

        /** @return The stage's layout, the card put in it between two stretches. */
        QVBoxLayout* stageLayout() const { return stageLayout_; }

        /** @return The stage the card is on. */
        QWidget* stage() const;

        QScrollArea* scroll() const { return scroll_; }

        /** @return The card the light is behind. */
        virtual QWidget* glowCard() const = 0;

        /** @brief After a resize: @p room is the stage's width for a card, a scrollbar's width kept free. */
        virtual void fitCards(int room) { Q_UNUSED(room); }

        void paintEvent(QPaintEvent* event) override;
        void resizeEvent(QResizeEvent* event) override;

    private:
        QScrollArea* scroll_ = nullptr;
        QVBoxLayout* stageLayout_ = nullptr;
    };
}
