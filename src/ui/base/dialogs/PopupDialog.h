/**
 * @file PopupDialog.h
 * @brief The pop-up skeleton every in-app pop-up shares: title row with its cross, the board's width, the button row.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QStringList>

class QFrame;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace synapsys::ui {

    /** @brief A pop-up: title (with a cross when asked), its parts in one column, Cancel and a confirm button. */
    class PopupDialog : public QDialog {
        Q_OBJECT

    public:
        static constexpr int kWidth = 480 - 2 * 8 - 2; ///< The board's 480 px less the overlay's 8 px padding and 1 px border each side.

        /** @brief A pop-up named @p objectName, titled @p title, with a cross beside the title when @p cross. */
        PopupDialog(const QString& objectName, const QString& title, bool cross, QWidget* parent = nullptr);

        /** @return The board's width: the wrapped lines' own wish for more is not taken. */
        QSize sizeHint() const override;

        /** @return A box with a thin border holding @p points, each after a small dot. */
        static QFrame* notes(const QStringList& points, QWidget* parent);

        /** @brief Says @p text on the error line; empty hides it. */
        void showError(const QString& text);

        /** @return Whether the pop-up waits for an answer. */
        bool busy() const { return busy_; }

        /** @brief Greys the confirm button out while an answer is awaited; pop-ups grey their own fields too. */
        virtual void setBusy(bool busy);

    protected:
        /** @return The column the pop-up's parts go into, under the title. */
        QVBoxLayout* body() const { return body_; }

        /** @return The title. */
        QLabel* title() const { return title_; }

        /** @return The title row: what stands before the title goes in at its start. */
        QHBoxLayout* head() const { return head_; }

        /** @return The column the title stands in: a line under the title goes in after it. */
        QVBoxLayout* titleColumn() const { return titles_; }

        /** @brief Sets the title, and the window title with it. */
        void setTitle(const QString& text);

        /** @return A wrapped plain paragraph added to the column. */
        QLabel* addText(const QString& text);

        /** @return The confirm of a row of Cancel (or @p cancel) and @p confirm (none when empty), red when @p destructive; Enter takes it if @p confirmDefault. */
        QPushButton* addButtons(const QString& confirm, const QString& cancel = QString(), bool destructive = false,
                                bool confirmDefault = true);

        /** @return The Cancel button of the row; null before addButtons(). */
        QPushButton* cancelButton() const { return cancel_; }

        /** @return The row of Cancel and the confirm button, for a button between them; null before addButtons(). */
        QHBoxLayout* buttonRow() const { return buttons_; }

        /** @return The line errors are said in, named @p name, made hidden on first use for the caller to place. */
        QLabel* errorLabel(const char* name = "stepError") const;

    private:
        QVBoxLayout* body_ = nullptr;
        QHBoxLayout* head_ = nullptr;
        QVBoxLayout* titles_ = nullptr;
        QLabel* title_ = nullptr;
        QPushButton* confirm_ = nullptr;
        QPushButton* cancel_ = nullptr;
        QHBoxLayout* buttons_ = nullptr;
        mutable QLabel* error_ = nullptr;
        bool busy_ = false;
    };
}
