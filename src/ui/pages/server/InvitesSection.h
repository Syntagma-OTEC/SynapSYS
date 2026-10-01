/**
 * @file InvitesSection.h
 * @brief The server settings section that mints single-use invite codes and shows them for copying.
 * @author SashexSRB
 *
 * How long a code lasts is picked from a row of common lengths, or typed in
 * hours. The newest code is shown large on a card of its own. The server
 * keeps no list of the codes it has handed out, so the ones minted earlier
 * while the page is open are listed under it, to be copied again.
 */

#pragma once

#include <QWidget>

class QButtonGroup;
class QLabel;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QVBoxLayout;

/**
 * @class InvitesSection
 * @brief Asks how long a code should last, then shows the codes the server minted.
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
     * @brief Shows a code the server minted, and moves the one before it to the list.
     * @param code The code.
     * @param expiresAt When it stops working, ISO 8601.
     */
    void onInviteCreated(const QString& code, const QString& expiresAt);

    /**
     * @brief Shows why no code came.
     * @param error The translated reason.
     */
    void onInviteFailed(const QString& error);

    /** @return How long the next code should last, in hours. */
    int hours() const;

signals:
    /**
     * @brief The user asked for a code.
     * @param hours How long it should be redeemable for.
     */
    void requestInvite(int hours);

private:
    /**
     * @brief Copies a code and says so on the button for a moment.
     * @param button The button that was clicked.
     * @param code The code.
     */
    void copy(QPushButton* button, const QString& code);

    /**
     * @brief Adds a code to the top of the list of earlier ones.
     * @param code The code.
     * @param expires When it stops working, as shown.
     */
    void addEarlier(const QString& code, const QString& expires);

    /** @brief The lengths to choose from, one checked at a time. */
    QButtonGroup* lengths_ = nullptr;

    /** @brief The length in hours, shown while Custom is checked. */
    QSpinBox* hours_ = nullptr;

    QPushButton* create_ = nullptr;

    /** @brief What the newest code's card shows: nothing yet, or the code. */
    QStackedWidget* latest_ = nullptr;

    QLabel*      code_    = nullptr;
    QPushButton* copy_    = nullptr;
    QLabel*      expires_ = nullptr;

    /** @brief The codes minted before the newest, with their heading. */
    QWidget*     earlier_       = nullptr;
    QVBoxLayout* earlierLayout_ = nullptr;
};
