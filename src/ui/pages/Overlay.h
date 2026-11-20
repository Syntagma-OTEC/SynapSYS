/**
 * @file Overlay.h
 * @brief A popup inside the main window: its content on a card, the window dimmed behind.
 * @author SashexSRB
 *
 * What has to be dealt with before going on, an image viewer, a
 * confirmation, a form of a few fields, opens here over the window it belongs
 * to instead of in a window of its own. While it is open nothing behind it
 * can be clicked, typed into, tabbed to or triggered by a shortcut, and when
 * it closes the focus goes back to where it was.
 *
 * Any widget can be the content. A QDialog works unchanged: it stops being a
 * window of its own, and accept(), reject(), Esc, Enter for the default button
 * and finished() all behave as they did, so a dialog moves into an overlay by
 * opening it with open() and reading its result in finished() instead of
 * after exec(). Its window title, which no title bar shows any more, heads
 * the card instead, and the control it gave the focus to has it. The overlay
 * closes when its content hides, whatever hid it.
 *
 * The heading and a QMessageBox's text are shown as plain text, never as
 * markup, since either can hold a name or a message from a server or a peer.
 */

#pragma once

#include "Scope.h"

#include <QPointer>
#include <QWidget>

class QScrollArea;
class QFrame;
class QLabel;

namespace synapsys::ui {

    class CardScroll;

    /**
     * @brief How an overlay behaves.
     */
    struct OverlayOptions {
        /** @brief Session for one that acts on the server, closed when the login ends. */
        Scope scope = Scope::Session;

        /**
         * @brief Whether Esc and a click beside the card close it.
         *
         * Esc reaches a dialog first either way, and does what the dialog
         * makes of it. false is for what has to be answered.
         */
        bool dismissible = true;

        /** @brief true to fill the window, less a margin, instead of fitting the content. */
        bool fill = false;

        /** @brief false for content that shows its own title, so the card has no heading. */
        bool heading = true;
    };

    /**
     * @class Overlay
     * @brief Dims a window and shows one widget over it until that widget hides.
     */
    class Overlay : public QWidget {
        Q_OBJECT
    public:
        /**
         * @brief Opens content over the window a widget is in.
         * @param content What to show; the overlay takes ownership of it.
         * @param over Any widget of the window to cover.
         * @param options How it behaves.
         * @return The overlay, which deletes itself once closed.
         */
        static Overlay* open(QWidget* content, QWidget* over, const OverlayOptions& options = {});

        /** @brief open() for content that shows its own title. */
        static Overlay* openSelfTitled(QWidget* content, QWidget* over) {
            OverlayOptions options;
            options.heading = false;
            return open(content, over, options);
        }

        /**
         * @brief The overlay in front in a window.
         * @param window A top-level widget.
         * @return The overlay, or nullptr when none is open there.
         */
        static Overlay* topmost(QWidget* window);

        /**
         * @brief Closes every overlay of a scope in a window, without asking their content.
         *
         * A dialog closed this way does not emit finished(); closed() still comes.
         *
         * @param window A top-level widget.
         * @param scope Session when the login ends.
         */
        static void closeAll(QWidget* window, Scope scope);

        /** @brief Stops listening to the content before it is deleted with the overlay. */
        ~Overlay() override;

        /** @return What it shows; nullptr once that is gone. */
        QWidget* content() const { return content_; }

        /** @return What it belongs to. */
        Scope scope() const { return options_.scope; }

        /** @brief Closes it as Esc would: rejects a dialog, closes anything else. */
        void dismiss();

        /** @brief Closes it now, without asking its content. */
        void finish();

    signals:
        /** @brief It closed, by whatever means; it is deleted soon after. */
        void closed();

    protected:
        /** @brief Follows the window's size, the content's title, and the content hiding. */
        bool eventFilter(QObject* watched, QEvent* event) override;

        /** @brief Dims what is behind. */
        void paintEvent(QPaintEvent* event) override;

        /** @brief A click beside the card dismisses it, if it may. */
        void mousePressEvent(QMouseEvent* event) override;

        /** @brief Esc dismisses it, if it may; no key gets past it. */
        void keyPressEvent(QKeyEvent* event) override;

        /** @brief Keeps Tab going round inside the card. */
        bool focusNextPrevChild(bool next) override;

    private:
        Overlay(QWidget* window, QWidget* content, const OverlayOptions& options);

        /** @brief Puts the focus on the first control in the card, unless it is in there already. */
        void focusFirst();

        /**
         * @brief Keeps the card inside the window: smaller margins in a small one, the content's own least
         *        size held to the room there is, and the rest scrolled.
         */
        void fitToWindow();

        /**
         * @brief Whether a widget is in the card.
         * @param widget Any widget, or nullptr.
         * @return true if it is the overlay, the card, or inside it.
         */
        bool holds(const QWidget* widget) const;

        friend class OverlayGuard;

        /** @brief The window it covers. */
        QPointer<QWidget> window_;

        /** @brief See content(). */
        QPointer<QWidget> content_;

        /** @brief The panel the content sits on, and what scrolls the content when the window is too small. */
        QFrame* card_ = nullptr;
        CardScroll* scroll_ = nullptr;

        /** @brief The least size the content set for itself, before it was held to the window. */
        QSize contentMinimum_;

        /** @brief The least size last given to the content here; one it differs from, the content set itself. */
        QSize heldMinimum_ { -1, -1 };

        /** @brief The content's window title, over it; hidden while there is none. */
        QLabel* title_ = nullptr;

        /** @brief The control the content had given the focus to, before it was shown here. */
        QPointer<QWidget> initialFocus_;

        /** @brief What had the focus before it opened. */
        QPointer<QWidget> focusBefore_;

        /** @brief How it behaves. */
        OverlayOptions options_;

        /** @brief True once it is closing, so it is no longer anyone's topmost. */
        bool finishing_ = false;
    };

}
