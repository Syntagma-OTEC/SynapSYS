/**
* @file CenteredIconTabBar.h
 * @brief QTabBar subclass that centers icon-only tabs instead of left-aligning them.
 * @author SashexSRB
 */

#pragma once

#include <QTabBar>

class CenteredIconTabBar : public QTabBar {
    Q_OBJECT

public:
    explicit CenteredIconTabBar(QWidget *parent = nullptr);

protected:
    void paintEvent(QPaintEvent *event) override;
};