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

    QSize sizeHint() const override { return { 40, 22 }; }

    /** @brief How far the knob sits inside the track, px (3 by default; 2 for a 36 × 20 switch with a 16 px knob). */
    void setKnobInset(qreal inset) { inset_ = inset; update(); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    qreal inset_ = 3;
};
