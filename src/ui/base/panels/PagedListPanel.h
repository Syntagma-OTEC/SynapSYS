/**
 * @file PagedListPanel.h
 * @brief A right-column panel listing rows a page at a time: its title and close, the list, the words when it is empty.
 * @author SashexSRB
 */

#pragma once

#include "SidePanel.h"

class QListView;

namespace synapsys::ui {

    /** @brief The list panel skeleton; the subclass sets the model and the delegate and says what is empty. */
    class PagedListPanel : public SidePanel {
        Q_OBJECT

    public:
        /** @brief Named @p objectName, titled @p title, closed by a cross that says @p closeTip. */
        PagedListPanel(const QString& objectName, const QString& title, const QString& closeTip, QWidget* parent = nullptr);

    signals:
        /** @brief The list was scrolled near its end while more pages are there; once until setMore(). */
        void moreWanted();

    protected:
        /** @return The list, without frame, focus or a horizontal bar. */
        QListView* list() const { return list_; }

        /** @return The column holding the list, for what goes above it. */
        QVBoxLayout* column() const { return column_; }

        /** @brief @p title, and under it @p hint (none when empty), in place of the list. */
        void showEmpty(const QString& title, const QString& hint = QString());

        /** @brief The list in place of the empty words. */
        void showRows();

        /** @brief Neither the list nor the empty words, for a page of the subclass's own. */
        void hideRows();

        /** @brief Whether more pages are there; arms the near-end trigger again. */
        void setMore(bool more);

        /** @brief How near the end, in pixels, asks for more. */
        void setRowStep(int px) { rowStep_ = px; }

    private:
        QVBoxLayout* column_ = nullptr;
        QListView* list_ = nullptr;
        QWidget* empty_ = nullptr;
        QLabel* emptyTitle_ = nullptr;
        QLabel* emptyHint_ = nullptr;
        bool more_ = false;
        bool asked_ = false;
        int rowStep_ = 60;
    };
}
