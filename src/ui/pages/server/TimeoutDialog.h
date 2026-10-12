/**
 * @file TimeoutDialog.h
 * @brief How long to time a member out, and why.
 * @author SashexSRB
 */
#pragma once

#include <QDialog>

class QButtonGroup;
class QLabel;
class QLineEdit;

/**
 * @class TimeoutDialog
 * @brief Asks for a time-out's length, one of a few fixed ones, and an optional reason.
 *
 * Accepted means time them out; seconds() and reason() say for how long and
 * why. The server checks both again.
 */
class TimeoutDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param shownName The member as they are shown, for the title.
     * @param parent For ownership; shown with Overlay::open.
     */
    explicit TimeoutDialog(const QString& shownName, QWidget* parent = nullptr);

    /** @return The chosen length in seconds. */
    int seconds() const;

    /** @return The reason as typed, trimmed; empty for none. */
    QString reason() const;

private:
    /** @brief Says when the chosen length would end. */
    void refreshEnd();

    QButtonGroup* lengths_ = nullptr;
    QLineEdit* reason_ = nullptr;
    QLabel* ends_ = nullptr;
};
