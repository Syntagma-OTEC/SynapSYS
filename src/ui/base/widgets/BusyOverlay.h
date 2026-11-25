/**
 * @file BusyOverlay.h
 * @brief A spinner and a line of text over a widget, while what it shows is on its way.
 * @author SashexSRB
 *
 * Laid over its target and kept the target's size, and opaque, so what is
 * underneath is neither seen nor used half-loaded: a blank page or panel
 * with the spinner on it. It appears only after a short delay: what arrives
 * at once never flashes it.
 */

#pragma once

#include <QPointer>
#include <QWidget>

#include <functional>

class QLabel;
class QPushButton;
class QTimer;
class QGraphicsOpacityEffect;
class QPropertyAnimation;
class QVariantAnimation;

/**
 * @class BusyOverlay
 * @brief Covers a widget with a spinner and a message, and optionally one button.
 */
class BusyOverlay : public QWidget {
    Q_OBJECT
public:
    /** @brief What the overlay looks like where it covers its target. */
    enum class Backdrop {
        Page,   ///< The window's own background, edge to edge.
        Panel   ///< A panel's: its colour, its border and its rounded corners.
    };

    /**
     * @brief Builds the overlay, hidden, over a widget.
     * @param target What it covers; it follows the target's size and is its child.
     * @param backdrop What it covers it with.
     */
    explicit BusyOverlay(QWidget* target, Backdrop backdrop = Backdrop::Page);

    /**
     * @brief Shows it, after @p delayMs unless it is already showing.
     * @param text The message, already translated; empty for the spinner alone.
     * @param delayMs How long to wait first.
     * @param fadeIn Whether it fades in over what it covers, or is there at once,
     *        for a target that must never be seen before it is ready.
     */
    void start(const QString& text, int delayMs = 250, bool fadeIn = true);

    /** @brief Changes the message without restarting anything. */
    void setText(const QString& text);

    /**
     * @brief Puts one button under the message.
     * @param label Its text, already translated.
     * @param onClick What it does.
     */
    void setAction(const QString& label, std::function<void()> onClick);

    /** @brief Takes the button away. */
    void clearAction();

    /** @brief Fades it out, or keeps it from appearing if it was still waiting to. */
    void stop();

    /** @return Whether it is showing or about to. */
    bool isBusy() const { return busy_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    QPointer<QWidget>   target_;
    Backdrop            backdrop_;
    bool                busy_ = false;
    QTimer*             delay_ = nullptr;
    QVariantAnimation*  spin_ = nullptr;
    QGraphicsOpacityEffect* opacity_ = nullptr;
    QPropertyAnimation* fade_ = nullptr;
    bool                fadeIn_ = true;

    /** @brief Fades from where it is to @p to; hides it after if that is 0. */
    void fadeTo(qreal to, int ms);

    /** @brief Puts it on screen, once its delay is over. */
    void appear();
    qreal               angle_ = 0;
    QLabel*             text_ = nullptr;
    QPushButton*        action_ = nullptr;
    std::function<void()> onAction_;
};

/** @brief The spinner over @p target from now until this goes, for work that holds the event loop. */
class BusyScope {
public:
    Q_DISABLE_COPY(BusyScope)
    explicit BusyScope(QWidget* target);
    ~BusyScope();

    /** @brief One turn of the spinner mid-work, inside a scope: paints and timers, no input, no network. */
    static void breathe();

private:
    QPointer<BusyOverlay> overlay_;
};
