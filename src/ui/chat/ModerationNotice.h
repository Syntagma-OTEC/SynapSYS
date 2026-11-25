/**
 * @file ModerationNotice.h
 * @brief The channel bar's slow mode and lock chips, and the icon a moderation notice shows.
 * @author SashexSRB
 *
 * The chip paints itself: a tint of the warning colour over whatever is under
 * it, which the theme's flat colours can't say, and which stays right over
 * a wallpaper.
 */
#pragma once

#include <QWidget>

namespace synapsys::ui {

    /** @brief What a chip or notice is about, which picks its glyph and colour. */
    enum class ModerationTone {
        Slow,       ///< Slow mode: the clock, quiet.
        Lock,       ///< A lock that leaves this account writing: the crossed pen, quiet.
        Locked,     ///< A lock that keeps this account from writing: the crossed pen, in the warning colour.
        TimedOut,   ///< This account's time-out: the clock, in amber.
        Blocking,   ///< A conversation with someone this account blocked: the barred circle, quiet.
        BlockedBy,  ///< A conversation with someone who blocked this account: the barred circle, in the warning colour.
    };

    /**
     * @class ModerationChip
     * @brief A small pill: a glyph and one line of plain text.
     */
    class ModerationChip : public QWidget {
        Q_OBJECT
    public:
        explicit ModerationChip(ModerationTone tone, QWidget* parent = nullptr);

        /** @brief Sets the text, drawn as given. */
        void setText(const QString& text);

        /** @brief Sets the tone; repaints only when it changes. */
        void setTone(ModerationTone tone);

        QSize sizeHint() const override;
        QSize minimumSizeHint() const override { return sizeHint(); }

    protected:
        void paintEvent(QPaintEvent* event) override;

    private:
        ModerationTone tone_;
        QString text_;
    };

    /** @return The icon for @p tone: the clock, the crossed pen or the barred circle. */
    QStringView moderationIcon(ModerationTone tone);

}
