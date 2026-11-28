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

        /** @brief A tab showing @p icon, @p name its tooltip and accessible name. */
        QPushButton* addIconTab(QStringView icon, const QString& name, int id = -1);

        /** @brief @p tab made elsewhere, set up and added as addTab's are. */
        void addTab(QPushButton* tab, int id = -1, int stretch = 0);

        /** @brief The channel bar's view-tab look: tabs on a track, 3 px in, 2 px apart. */
        static TabStrip* track(const QString& objectName, QWidget* parent);

        /** @brief A two- or three-way switch, shaped and sized as the fields beside it (28 px). */
        static TabStrip* segmented(QWidget* parent);

        /** @brief Every tab @p px tall, now and later (the track 6 px more). */
        void setTabHeight(int px);

        /** @brief Takes every tab out at once, deleted later. */
        void clear();

        /** @return The tabs' group. */
        QButtonGroup* group() const { return group_; }

    protected:
        /** @brief Fits the tabs again when the strip is resized or a tab's words changed. */
        bool event(QEvent* event) override;

    private:
        /** @brief Packed tabs wider than the strip: the gaps closer, then each tab's words cut short, the whole in its tooltip. */
        void fit();

        QString tabName_;
        QHBoxLayout* row_ = nullptr;
        QButtonGroup* group_ = nullptr;
        bool packed_ = false;
        int tabHeight_ = 0;
        int spacing_ = 0;
    };
}
