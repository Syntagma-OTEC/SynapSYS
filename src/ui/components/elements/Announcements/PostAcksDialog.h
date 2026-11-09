/**
 * @file PostAcksDialog.h
 * @brief Who has not pressed Got it on a post yet, for its author and whoever manages posts, with a way to remind them.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QStringList>

class QPushButton;

/**
 * @class PostAcksDialog
 * @brief Their names, A to Z, and Remind them while it may be.
 */
class PostAcksDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param names Who has not, already named.
     * @param counted "14 of 40 got it".
     * @param remind What the reminder button says; disabled with @p mayRemind false.
     */
    PostAcksDialog(const QString& title, QStringList names, const QString& counted, const QString& remind, bool mayRemind,
                   QWidget* parent = nullptr);

signals:
    void remindRequested();
};
