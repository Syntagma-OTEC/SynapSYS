/**
 * @file Chip.h
 * @brief A chip: a rounded pill with an optional picture before its words, a button when it can be picked.
 * @author SashexSRB
 */

#pragma once

#include <QPushButton>

class QLabel;

namespace synapsys::ui {

    /** @brief A pill of words with a picture before them (a server's icon); clickable chips show hover, focus and "on". */
    class Chip : public QPushButton {
        Q_OBJECT

    public:
        static constexpr int kHeight = 26; ///< Every chip's height.

        /** @brief A chip saying @p text after @p picture (taken over; may be null), a button only when @p clickable. */
        Chip(const QString& text, QWidget* picture, bool clickable, QWidget* parent = nullptr);

        /** @return Its words. */
        QString words() const;

        /** @brief Marks it chosen, for the style sheet. */
        void setOn(bool on);

        /** @return As wide as its picture and words. */
        QSize sizeHint() const override;
        QSize minimumSizeHint() const override { return sizeHint(); }

    private:
        QLabel* words_ = nullptr;
    };
}
