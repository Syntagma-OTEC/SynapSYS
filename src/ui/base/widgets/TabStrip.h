/**
 * @file TabStrip.h
 * @brief A row of tabs, one picked at a time; each row's look is its names' in the style sheet.
 * @author SashexSRB
 */

#pragma once

#include <QWidget>

class QButtonGroup;
class QHBoxLayout;
class QPushButton;

namespace synapsys::ui {

    /** @brief The tab row skeleton; whoever shows it names the tabs and listens to the group. */
    class TabStrip : public QWidget {
        Q_OBJECT

    public:
        /** @brief Named @p objectName, its tabs @p tabName, @p spacing px apart; @p packed keeps them left. */
        TabStrip(const QString& objectName, const QString& tabName, int spacing, bool packed, QWidget* parent = nullptr);

        /** @brief A tab saying @p text, picked as @p id, taking @p stretch of the width. */
        QPushButton* addTab(const QString& text, int id = -1, int stretch = 0);

        /** @brief @p tab made elsewhere, set up and added as addTab's are. */
        void addTab(QPushButton* tab, int id = -1, int stretch = 0);

        /** @brief A two- or three-way switch: its halves on a raised track. */
        static TabStrip* segmented(QWidget* parent);

        /** @brief Takes every tab out at once, deleted later. */
        void clear();

        /** @return The tabs' group. */
        QButtonGroup* group() const { return group_; }

    private:
        QString tabName_;
        QHBoxLayout* row_ = nullptr;
        QButtonGroup* group_ = nullptr;
        bool packed_ = false;
    };
}
