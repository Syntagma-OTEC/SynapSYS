/**
 * @file PageStack.h
 * @brief Opens pages over the main window's login or chat page, and closes them back.
 * @author SashexSRB
 *
 * The main window shows one of two base pages, login or chat. Pages open on
 * top of whichever it is, one above the other, and each close goes back to
 * what was under it, with the focus where it was. Switching the base page
 * while pages are open, as logging in does, changes what they close back to
 * without closing them.
 */

#pragma once

#include "Page.h"

#include <QObject>
#include <QPointer>
#include <QVector>

class QStackedWidget;

namespace synapsys::ui {

    /**
     * @class PageStack
     * @brief The pages open in the main window, topmost last.
     */
    class PageStack : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Takes over page switching for a stacked widget.
         *
         * The stack is the host's child, made after the base pages and before
         * any page, so the host deletes it before the pages it holds: nothing
         * is left to react to a page going while the host itself goes.
         *
         * @param host The main window's stacked widget, holding the base pages.
         */
        explicit PageStack(QStackedWidget* host);

        /**
         * @brief Sets the base page, shown under the pages and when none is open.
         * @param base One of the host's widgets.
         */
        void setBase(QWidget* base);

        /** @return The base page. */
        QWidget* base() const { return base_; }

        /**
         * @brief Opens a page on top of everything else open.
         *
         * Use raise() first: a page whose key is already open is not opened
         * twice, and the new one is deleted instead.
         *
         * @param page The page, which the stack takes ownership of.
         */
        void open(Page* page);

        /**
         * @brief Brings an open page to the top.
         * @param key The page's key.
         * @return false if no page with that key is open.
         */
        bool raise(const QString& key);

        /**
         * @brief Opens a page that stays on top until it closes.
         *
         * For the app lock: whatever opens or is raised meanwhile goes in
         * under it, out of sight, and shows once it has closed.
         *
         * @param page The page, which the stack takes ownership of.
         */
        void openPinned(Page* page);

        /**
         * @brief Finds an open page.
         * @param key The page's key.
         * @return The page, or nullptr.
         */
        Page* find(const QString& key) const;

        /** @return The page on top, or nullptr when none is open. */
        Page* top() const;

        /** @return How many pages are open. */
        int count() const { return entries_.size(); }

        /**
         * @brief Closes a page and shows what was under it.
         * @param page An open page.
         * @param force true to close it without asking canClose().
         * @return false if the page said no, or is not open here.
         */
        bool close(Page* page, bool force = false);

        /**
         * @brief Closes every page of a scope, without asking.
         * @param scope Session when the login ends.
         */
        void closeAll(Scope scope);

    signals:
        /**
         * @brief The page on top changed: one opened, closed or was raised.
         * @param top The page now on top; nullptr when the base page shows.
         */
        void topChanged(synapsys::ui::Page* top);

    private:
        /** @brief An open page and what had the focus when it opened. */
        struct Entry {
            QPointer<Page>    page;
            /** @brief The page as a QObject, to compare with while it is being destroyed. */
            const QObject*    identity = nullptr;
            QPointer<QWidget> focusBefore;
        };

        /** @brief Shows the top page, or the base page when none is open. */
        void showTop();

        /**
         * @brief Drops the entry of a page deleted from elsewhere.
         * @param gone The page, being destroyed.
         */
        void forget(QObject* gone);

        /**
         * @brief Gives the focus to where the page wants it, else its first control, else the page.
         * @param page The page just shown.
         */
        static void focusInto(Page* page);

        /** @brief The main window's stacked widget. */
        QStackedWidget* host_;

        /** @brief See base(). */
        QPointer<QWidget> base_;

        /** @brief The open pages, topmost last. */
        QVector<Entry> entries_;

        /** @brief See openPinned(). */
        QPointer<Page> pinned_;
    };

}
