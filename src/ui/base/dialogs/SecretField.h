/**
 * @file SecretField.h
 * @brief A labelled field for a password or a code: hidden as typed, emptied whenever it is hidden.
 * @author SashexSRB
 */

#pragma once

#include <QWidget>

class QLabel;
class QLineEdit;

namespace synapsys::ui {

    /** @brief The label over a hidden field; hiding it (a pop-up's accept or reject, a page going) empties it. */
    class SecretField : public QWidget {
        Q_OBJECT

    public:
        enum class Look { Popup, Page }; ///< A pop-up's field (40 px, popupField) or a page's (the form's own field).

        /** @brief A field named by @p label. */
        explicit SecretField(const QString& label, QWidget* parent = nullptr, Look look = Look::Popup);

        /** @return The field itself, for its signals and focus. */
        QLineEdit* edit() const { return edit_; }

        /** @return The label, for words that change with the language. */
        QLabel* label() const { return label_; }

        /** @return What is typed, exactly as typed; take it at the confirm, never after the close. */
        QString text() const;

        /** @brief Empties the field and its undo history. */
        void clear();

    protected:
        void hideEvent(QHideEvent* event) override;

    private:
        QLabel* label_ = nullptr;
        QLineEdit* edit_ = nullptr;
    };
}
