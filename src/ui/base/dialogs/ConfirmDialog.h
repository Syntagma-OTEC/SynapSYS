/**
 * @file ConfirmDialog.h
 * @brief A question before an action: its words, its points, Cancel (the default) and the way on.
 * @author SashexSRB
 */

#pragma once

#include "PopupDialog.h"

#include <QFrame>
#include <QPushButton>
#include <QVBoxLayout>

namespace synapsys::ui {

    /** @brief A pop-up asking before an action; accepted by its confirm button, Cancel is the default. */
    class ConfirmDialog : public PopupDialog {
        Q_OBJECT

    public:
        /** @brief Asks @p text under @p title, @p points in a box under it; @p destructive draws the way on in red; @p cancel names staying. */
        ConfirmDialog(const QString& objectName, const QString& title, const QString& text, const QString& confirm,
                      const QStringList& points = {}, bool destructive = false, const QString& cancel = QString(),
                      QWidget* parent = nullptr)
            : PopupDialog(objectName, title, true, parent) {
            addText(text);
            if (!points.isEmpty()) body()->addWidget(notes(points, this));
            connect(addButtons(confirm, cancel, destructive, false), &QPushButton::clicked, this, &QDialog::accept);
        }
    };
}
