/**
 * @file Page.h
 * @brief A screen that takes over the main window, over the chat.
 * @author SashexSRB
 */

#pragma once

#include "Scope.h"

#include <QString>
#include <QWidget>

class QAbstractButton;
class QBoxLayout;
class QHBoxLayout;
class QLabel;
class QSpacerItem;
class QVBoxLayout;

namespace synapsys::ui {

    /** @brief Base class of everything PageStack shows: a heading, a body and a close button. */
    class Page : public QWidget {
        Q_OBJECT
    public:
        /**
         * @brief Builds an empty page.
         * @param key What it is, so the same page is brought forward rather than opened twice.
         * @param scope Session for a page that acts on the server, App for one that does not.
         */
        explicit Page(const QString& key, Scope scope = Scope::Session, QWidget* parent = nullptr);

        /** @return What the page is, as given to the constructor. */
        QString key() const { return key_; }

        /** @return What the page belongs to. */
        Scope scope() const { return scope_; }

        /** @brief Sets the heading at the top of the page. */
        void setTitle(const QString& title);

        /** @return The heading. */
        QString title() const;

        /** @brief Where the subclass builds its content. @return The body, owned by the page. */
        QWidget* body() const { return body_; }

        /** @brief How wide the heading and the body may grow. */
        void setContentMaximumWidth(int width);

        /**
         * @brief Whether the heading and the body take all the width the window has.
         *
         * For a page that is worked in rather than read, as settings are: the
         * panel keeps the width of what it holds, against the window's left
         * edge, and the close button goes to its right edge.
         *
         * @param full true to fill the window; false, the default, to centre
         *        them no wider than setContentMaximumWidth().
         */
        void setFullWidth(bool full);

        /** @brief Whether the user can close the page with Esc or the close button. */
        void setClosable(bool closable);

        /** @brief Puts a navigation column on a panel along the page's left side. */
        void setNavigation(QWidget* navigation);

        /** @brief Puts a button before the title, as the one that opens a folded navigation. */
        void setTitleButton(QWidget* button);

        /** @brief Where the focus goes when the page opens. */
        virtual QWidget* initialFocus() { return nullptr; }

        /**
         * @brief Whether the page may close now.
         *
         * Asked before the user closes it, not when it has to close because
         * the login ended. Override to ask about unsaved changes.
         *
         * @return true to let it close; the default.
         */
        virtual bool canClose() { return true; }

    public slots:
        /** @brief Asks for the page to be closed, as Esc and the close button do. */
        void requestClose();

    signals:
        /** @brief The user asked to close the page; PageStack decides, asking canClose(). */
        void closeRequested();

    protected:
        /** @brief Re-reads the page's own text after a language switch. */
        virtual void retranslate() {}

        /** @brief Closes the page on Esc, when nothing inside it took the key. */
        void keyPressEvent(QKeyEvent* event) override;

        /** @brief Retranslates the frame, then calls retranslate(). */
        void changeEvent(QEvent* event) override;

        /** @brief Narrower margins in a narrow or short window. A page that overrides it calls it first. */
        void resizeEvent(QResizeEvent* event) override;

        /** @return The panel down the left side that holds the navigation, for a page that folds it away. */
        QWidget* navigationPanel() const { return side_; }

        /** @brief Draws the page as two panels on the window's ground, the list and the main part, as settings are. */
        void setPanelFrame();

        /** @brief Shows the title over the body, or keeps it only as the page's name, as when the body has its own. */
        void setTitleShown(bool shown);

    private:
        /** @brief Re-reads the close button's tooltip and its key hint. */
        void retranslateFrame();

        /** @brief The margins, and the share of the space beside the main part, for the page's size. */
        void fitMargins();

        /** @brief See key(). */
        QString key_;

        /** @brief See scope(). */
        Scope scope_;

        /** @brief See setClosable(). */
        bool closable_ = true;

        /** @brief The panel on the left, holding the navigation if there is one. */
        QWidget* side_ = nullptr;

        /** @brief The heading, the body and the close button, beside the panel. */
        QWidget* main_ = nullptr;

        /** @brief The heading and the body, one above the other. */
        QWidget* column_ = nullptr;

        /** @brief The space right of the main part, which keeps it centred. */
        QSpacerItem* trailing_ = nullptr;

        /** @brief See setContentMaximumWidth(). */
        int contentMaximumWidth_;

        /** @brief See setFullWidth(). */
        bool fullWidth_ = false;

        /** @brief See setPanelFrame(). */
        bool panelFrame_ = false;

        /** @brief See setTitleShown(). */
        bool titleShown_ = true;

        /** @brief The heading, and the row it is in with a button before it, if any. */
        QLabel* title_ = nullptr;
        QHBoxLayout* titleRow_ = nullptr;

        /** @brief The column down the right holding the close button, and whether it is at the title's end instead. */
        QVBoxLayout* closeColumn_ = nullptr;
        bool closeInTitle_ = false;

        /** @brief See body(). */
        QWidget* body_ = nullptr;

        /** @brief Closes the page. */
        QAbstractButton* close_ = nullptr;

        /** @brief The key that closes it, under the button. */
        QLabel* closeHint_ = nullptr;
    };

}
