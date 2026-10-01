/**
 * @file LoginFields.h
 * @brief The pieces the login page's forms are built from, so they all look alike.
 * @author SashexSRB
 */

#pragma once

#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace synapsys::ui::login {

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

}
