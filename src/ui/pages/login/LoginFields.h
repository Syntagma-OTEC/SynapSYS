/**
 * @file LoginFields.h
 * @brief The pieces the login page's forms are built from, so they all look alike.
 * @author SashexSRB
 */

#pragma once

#include <QAction>
#include <QCoreApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

#include "src/theme/ThemeColors.h"

namespace synapsys::ui::login {

    /** @brief How many steps making an account takes: the form, the recovery details, then the Apoptosis Code. */
    inline constexpr int kRegistrationSteps = 3;

    /**
     * @brief A label over the field it names.
     * @param text What the field is, already translated.
     * @param parent The form.
     * @return The label.
     */
    inline QLabel* fieldLabel(const QString& text, QWidget* parent) {
        auto* label = new QLabel(text, parent);
        label->setProperty("class", "fieldLabel");
        return label;
    }

    /**
     * @brief Adds a field under its label, with the space that keeps fields apart.
     * @param into The form's layout.
     * @param label The label.
     * @param field The field.
     */
    inline void addField(QVBoxLayout* into, QLabel* label, QWidget* field) {
        into->addWidget(label);
        into->addWidget(field);
        label->setBuddy(field);
        into->addSpacing(10);
    }

    /**
     * @brief A quiet button that reads as a link, for going elsewhere on the page.
     * @param text What it says, already translated.
     * @param parent The form.
     * @return The button.
     */
    inline QPushButton* linkButton(const QString& text, QWidget* parent) {
        auto* button = new QPushButton(text, parent);
        button->setProperty("class", "link");
        button->setCursor(Qt::PointingHandCursor);
        return button;
    }

    /**
     * @brief An eye, open or struck through, for showing or hiding what a password field holds.
     * @param shown Whether the field shows its text now.
     * @param ratio The screen's device pixel ratio.
     * @return The icon.
     */
    inline QIcon revealIcon(bool shown, qreal ratio) {
        constexpr int kSize = 18;
        QPixmap pm(QSize(kSize, kSize) * ratio);
        pm.setDevicePixelRatio(ratio);
        pm.fill(Qt::transparent);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")), 1.6,
                      Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));

        // The eye's outline, its pupil, and a stroke across it while hidden.
        QPainterPath eye;
        eye.moveTo(2, 9);
        eye.quadTo(9, 1.5, 16, 9);
        eye.quadTo(9, 16.5, 2, 9);
        p.drawPath(eye);
        p.drawEllipse(QPointF(9, 9), 2.4, 2.4);
        if (!shown) p.drawLine(QPointF(3.5, 15), QPointF(14.5, 3));
        return QIcon(pm);
    }

    /**
     * @brief Puts a button in a password field that shows what it holds, and hides it again.
     *
     * Hidden is how it starts, and how it is again whenever the form is left.
     *
     * @param field The field.
     */
    inline void addRevealToggle(QLineEdit* field) {
        auto* reveal = field->addAction(revealIcon(false, field->devicePixelRatioF()), QLineEdit::TrailingPosition);
        reveal->setCheckable(true);
        reveal->setToolTip(QCoreApplication::translate("LoginFields", "tooltip.showPassword"));

        QObject::connect(reveal, &QAction::toggled, field, [field, reveal](bool shown) {
            field->setEchoMode(shown ? QLineEdit::Normal : QLineEdit::Password);
            reveal->setIcon(revealIcon(shown, field->devicePixelRatioF()));
            reveal->setToolTip(QCoreApplication::translate("LoginFields", shown ? "tooltip.hidePassword" : "tooltip.showPassword"));
        });
    }

    /**
     * @brief Hides what a field with a reveal button shows, as a form being left does.
     * @param field The field.
     */
    inline void hideRevealed(QLineEdit* field) {
        for (QAction* action : field->actions())
            if (action->isCheckable()) action->setChecked(false);
    }

}
