/**
 * @file EmptyState.h
 * @brief The words in place of an empty list or page: an optional icon, a title and a muted hint, centered.
 * @author SashexSRB
 */

#pragma once

#include <QWidget>

class QLabel;
class QPixmap;
class QVBoxLayout;

namespace synapsys::ui {

    /** @brief Centered in its room; whoever shows it sets the words and the icon. */
    class EmptyState : public QWidget {
        Q_OBJECT

    public:
        /** @brief Named @p objectName. */
        explicit EmptyState(const QString& objectName, QWidget* parent = nullptr);

        /** @brief Plain words, wrapping; an empty part hides. */
        void setWords(const QString& title, const QString& hint = QString());

        /** @brief @p icon centered in a @p box px square above the words; a null pixmap hides it. */
        void setIcon(const QPixmap& icon, int box);

        /** @brief Puts @p widget under the words, centered. */
        void addBelow(QWidget* widget);

    private:
        QVBoxLayout* column_ = nullptr;
        QLabel* icon_ = nullptr;
        QLabel* title_ = nullptr;
        QLabel* hint_ = nullptr;
    };
}
