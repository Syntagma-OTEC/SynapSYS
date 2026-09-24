/**
 * @file CenteredIconTabBar.h
 * @brief QTabBar subclass that centers icon-only tabs instead of left-aligning them.
 * @author SashexSRB
 */

#pragma once

#include <QTabBar>

/**
 * @class CenteredIconTabBar
 * @brief A tab bar whose icons sit in the middle of each tab.
 */
class CenteredIconTabBar : public QTabBar {
    Q_OBJECT

public:
    /**
     * @brief Builds the tab bar.
     * @param parent Parent widget.
     */
    explicit CenteredIconTabBar(QWidget *parent = nullptr);

protected:
    /**
     * @brief Draws every tab with its icon centred.
     * @param event The paint event.
     */
    void paintEvent(QPaintEvent *event) override;
};
