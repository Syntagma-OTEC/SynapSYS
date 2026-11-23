/**
 * @file EmptyStateIcon.h
 * @brief The icon over an empty state's words.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/Icons.h"

#include <QLabel>
#include <QPainter>

namespace synapsys::ui {

    /** @brief An icon in the theme's muted colour, looked up whenever it is painted, so a theme change reaches it. */
    class EmptyStateIcon : public QLabel {
    public:
        static constexpr int kEdge = 28; ///< Its square's edge.

        /** @brief The icon called @p name; see iconPath(). */
        EmptyStateIcon(QStringView name, QWidget* parent) : QLabel(parent), icon_(themedIcon(name)) { setFixedSize(kEdge, kEdge); }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter painter(this);
            icon_.paint(&painter, rect());
        }

    private:
        QIcon icon_;
    };
}
