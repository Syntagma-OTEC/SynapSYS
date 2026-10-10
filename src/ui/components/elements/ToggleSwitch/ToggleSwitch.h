/**
 * @file ToggleSwitch.h
 * @brief An on/off switch: a rounded track with a knob, in the accent when on.
 * @author SashexSRB
 */
#pragma once

#include <QAbstractButton>

/**
 * @class ToggleSwitch
 * @brief A checkable button drawn as a switch. Space and a click flip it, as any button.
 */
class ToggleSwitch : public QAbstractButton {
    Q_OBJECT
public:
    explicit ToggleSwitch(QWidget* parent = nullptr);

    QSize sizeHint() const override { return { 34, 20 }; }

protected:
    void paintEvent(QPaintEvent* event) override;
};
