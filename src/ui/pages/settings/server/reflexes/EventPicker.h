/**
 * @file EventPicker.h
 * @brief A popup listing a calendar's events, filtered as the user types: one click picks one.
 * @author SashexSRB
 */

#pragma once

#include <QFrame>
#include <QString>
#include <QVector>

class QLabel;
class QLineEdit;
class QListWidget;

namespace synapsys::ui::reflexes {

    /**
     * @class EventPicker
     * @brief Event titles with when they happen under them; closes when anything else is clicked.
     */
    class EventPicker : public QFrame {
        Q_OBJECT
    public:
        /** @brief One event as listed. Both texts are anyone's: drawn as they are, never as markup. */
        struct Choice {
            quint64 id = 0;
            QString title;   ///< What the event is called.
            QString detail;  ///< When, and how often; the calendar's name when more than one is listed.
        };

        /** @brief Builds the popup, hidden. */
        explicit EventPicker(QWidget* parent = nullptr);

        /**
         * @brief Fills the list and shows it under an anchor, its right edge to the anchor's.
         * @param choices What may be picked, in the order to list them.
         * @param note A line under the list, such as that only the first were listed; may be empty.
         * @param anchor What was clicked, in global coordinates.
         */
        void popUp(const QVector<Choice>& choices, const QString& note, const QRect& anchor);

    signals:
        /** @brief An event was clicked; the popup has closed. */
        void picked(quint64 id);

    protected:
        /** @brief Paints the rounded panel. */
        void paintEvent(QPaintEvent* event) override;

    private:
        /** @brief Lists the choices that hold the typed words. */
        void applyFilter();

        QLineEdit*   search_ = nullptr;
        QListWidget* list_ = nullptr;
        QLabel*      empty_ = nullptr;
        QLabel*      note_ = nullptr;
        QVector<Choice> choices_;

        friend class EventChoiceDelegate;
    };

}
