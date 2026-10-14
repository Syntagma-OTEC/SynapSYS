/**
 * @file CurrentPageStack.h
 * @brief A stacked widget as large as the page it shows, not as its largest page.
 * @author SashexSRB
 *
 * QStackedWidget asks for the room of its largest page, shown or not. The
 * window's pages and the kinds of channel in the middle sit on stacks, so a
 * docs editor or a media viewer nobody has open kept the whole window from
 * getting small. This one asks only for what the page on top needs, and
 * says so again whenever another page comes up.
 */

#pragma once

#include <QStackedWidget>

namespace synapsys::ui {

    /**
     * @class CurrentPageStack
     * @brief A QStackedWidget sized by its current page alone.
     */
    class CurrentPageStack : public QStackedWidget {
    public:
        /** @param parent Parent widget. */
        explicit CurrentPageStack(QWidget* parent = nullptr);

        /** @return The current page's size hint; an empty stack's own. */
        QSize sizeHint() const override;

        /** @return The current page's minimum, never under the floor; an empty stack's own. */
        QSize minimumSizeHint() const override;

        /**
         * @brief Sets the least the stack asks for, whatever its page needs.
         *
         * Unlike a minimum size set on a window, which stops its layout from
         * asking for more, a floor still lets a page that needs more room get it.
         */
        void setFloor(const QSize& floor);

    private:
        QSize floor_;
    };

}
