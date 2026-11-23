/**
 * @file BoldSafe.h
 * @brief A button whose words turn semibold when it is picked, as tabs do, with room kept for them.
 * @author SashexSRB
 *
 * The stylesheet draws a picked tab's words semibold, but a button is sized
 * for its words as they are when it is laid out: semibold, they are wider,
 * and run into the padding and are cut. A BoldSafe button asks for the
 * semibold width from the start, so it never has to grow, and the row it is
 * in never moves when another is picked.
 */

#pragma once

#include <QFont>
#include <QFontMetrics>
#include <QSize>
#include <QString>

#include <algorithm>

namespace synapsys::ui {

    /** @return How much wider @p text is in @p font made semibold than as it is; nothing for text already that heavy. */
    inline int semiboldExtra(const QFont& font, const QString& text) {
        if (text.isEmpty() || font.weight() >= QFont::DemiBold) return 0;

        QFont heavy = font;
        heavy.setWeight(QFont::DemiBold);
        return std::max(0, QFontMetrics(heavy).horizontalAdvance(text) - QFontMetrics(font).horizontalAdvance(text) + 1);
    }

    /**
     * @class BoldSafe
     * @brief @p Button, as wide as its words are semibold: for any button the stylesheet makes semibold when picked.
     */
    template <typename Button>
    class BoldSafe : public Button {
    public:
        using Button::Button;

        QSize sizeHint() const override { return widened(Button::sizeHint()); }
        QSize minimumSizeHint() const override { return widened(Button::minimumSizeHint()); }

    private:
        QSize widened(QSize size) const {
            size.rwidth() += semiboldExtra(this->font(), this->text());
            return size;
        }
    };
}
