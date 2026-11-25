/**
 * @file PickerPopup.h
 * @brief A picker over the composer: the stylesheet's card, a search field on top, opened over its button.
 * @author SashexSRB
 */

#pragma once

#include "FloatingPopup.h"

class QLineEdit;
class QVBoxLayout;

namespace synapsys::ui {

    /** @brief The picker skeleton; the subclass fills the column under the search. */
    class PickerPopup : public FloatingPopup {
        Q_OBJECT

    public:
        /** @brief Named @p objectName (its card in the stylesheet), its search field named @p searchName. */
        PickerPopup(const QString& objectName, const QString& searchName, QWidget* parent = nullptr);

        /** @brief Opens over @p button, right edges together, kept inside the window. */
        void popUpOver(QWidget* button);

    protected:
        /** @brief The stylesheet's card, which a see-through window would not draw itself. */
        void paintEvent(QPaintEvent* event) override;

        QVBoxLayout* column_ = nullptr;   ///< The search field first, then the subclass's parts.
        QLineEdit* search_ = nullptr;
    };
}
