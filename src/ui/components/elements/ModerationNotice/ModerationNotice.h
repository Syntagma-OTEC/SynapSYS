/**
 * @file ModerationNotice.h
 * @brief The channel bar's slow mode and lock chips, and the notice that stands in for the composer.
 * @author SashexSRB
 *
 * Both paint themselves: a tint of the warning colour over whatever is under
 * them, which the theme's flat colours can't say, and which stays right over
 * a wallpaper.
 */
#pragma once

#include <QPushButton>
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

    /**
     * @class ComposerNotice
     * @brief Why the composer is closed and until when, where the composer was.
     */
    class ComposerNotice : public QWidget {
        Q_OBJECT
    public:
        explicit ComposerNotice(QWidget* parent = nullptr);

        /**
         * @brief Sets what it says.
         * @param tone Locked, TimedOut, Blocking or BlockedBy.
         * @param text Plain text; it wraps.
         * @param action A button's words, such as Unblock; none when empty. Its clicks are actionClicked().
         */
        void setNotice(ModerationTone tone, const QString& text, const QString& action = QString());

        bool hasHeightForWidth() const override { return true; }
        int heightForWidth(int width) const override;
        QSize sizeHint() const override;

    signals:
        /** @brief The notice's button was clicked. */
        void actionClicked();

    protected:
        void paintEvent(QPaintEvent* event) override;
        void resizeEvent(QResizeEvent* event) override;

    private:
        /** @return Where the text goes in a rectangle of the notice's size. */
        QRect textRect(const QRect& all) const;

        /** @brief Puts the button at the right, centred on the notice's height. */
        void placeAction();

        QPushButton* action_ = nullptr;
        ModerationTone tone_ = ModerationTone::Locked;
        QString text_;
    };

}
