/**
 * @file Chip.h
 * @brief A chip: a rounded pill with an optional picture before its words, a button when it can be picked.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/panels/Banner.h"

#include <QPushButton>

#include <functional>

class ElidedLabel;

namespace synapsys::ui {

    /** @brief A pill of words, a picture before them if it has one (a server's icon); clickable chips show hover, focus and "on". */
    class Chip : public QPushButton {
        Q_OBJECT

    public:
        static constexpr int kHeight = 26; ///< Every chip's height.

        /** @brief A chip saying @p text after @p picture (taken over; may be null), a button only when @p clickable. */
        Chip(const QString& text, QWidget* picture, bool clickable, QWidget* parent = nullptr);

        /** @brief One of a group's choices: checkable, words only. */
        static Chip* choice(const QString& text, QWidget* parent);

        /** @brief A status: @p text in @p tone's colors, never clickable. */
        static Chip* status(const QString& text, Tone tone, QWidget* parent);

        /** @return Its words. */
        QString words() const;

        /** @brief Marks it chosen, for the style sheet. */
        void setOn(bool on);

        /** @brief Colors it by @p tone, for the style sheet. */
        void setTone(Tone tone);

        /** @brief An X at the end of a chip with a picture, @p tip its tooltip; using it runs @p onRemove on @p context, queued. */
        void addRemove(const QString& tip, QObject* context, std::function<void()> onRemove);

        /** @return As wide as its picture and words. */
        QSize sizeHint() const override;
        QSize minimumSizeHint() const override { return sizeHint(); }

    signals:
        /** @brief Its X was used; queued, so the receiver may rebuild the row the chip is in. */
        void removeRequested();

    private:
        ElidedLabel* words_ = nullptr;
    };
}
