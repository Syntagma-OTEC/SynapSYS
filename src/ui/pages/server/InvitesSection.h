/**
 * @file InvitesSection.h
 * @brief The server settings section that mints a single-use invite code and shows it for copying.
 * @author SashexSRB
 */

#pragma once

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

/**
 * @class InvitesSection
 * @brief Asks how long the code should last, then shows the code the server minted.
 */
class InvitesSection : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Builds the section.
     * @param parent Parent widget.
     */
    explicit InvitesSection(QWidget* parent = nullptr);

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
