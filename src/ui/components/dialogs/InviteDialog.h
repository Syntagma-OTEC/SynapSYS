/**
 * @file InviteDialog.h
 * @brief Mints a single-use invite code and shows it for copying.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

/**
 * @class InviteDialog
 * @brief Asks how long the code should last, then shows the code the server minted.
 */
class InviteDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Builds the dialog.
     * @param parent Parent widget.
     */
    explicit InviteDialog(QWidget* parent = nullptr);

    /**
     * @brief Shows a code the server minted.
     * @param code The code.
     * @param expiresAt When it stops working, ISO 8601.
     */
    void onInviteCreated(const QString& code, const QString& expiresAt);

    /**
     * @brief Shows why no code came.
     * @param error The translated reason.
     */
    void onInviteFailed(const QString& error);

signals:
    /**
     * @brief The user asked for a code.
     * @param hours How long it should be redeemable for.
     */
    void requestInvite(int hours);

private:
    QSpinBox*    hours_   = nullptr;
    QPushButton* create_  = nullptr;
    QLineEdit*   code_    = nullptr;
    QPushButton* copy_    = nullptr;
    QLabel*      expires_ = nullptr;
};
