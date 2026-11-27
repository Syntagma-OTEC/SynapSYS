/**
 * @file PostAcksDialog.h
 * @brief Who has not pressed Got it on a post yet, for its author and whoever manages posts, with a way to remind them.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QStringList>

class QPushButton;

/** @brief Their names, A to Z, and Remind them while it may be. */
class PostAcksDialog : public QDialog {
    Q_OBJECT
public:
    PostAcksDialog(const QString& title, QStringList names, const QString& counted, const QString& remind, bool mayRemind,
                   QWidget* parent = nullptr);

signals:
    void remindRequested();
};
