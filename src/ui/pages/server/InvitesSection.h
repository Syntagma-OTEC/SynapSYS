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
class QFrame;
class QJsonObject;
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

    /**
     * @brief What the viewer may do here, as the server checks it.
     * @param mayCreate Create Invites: the card that mints them.
     * @param mayPause Ban Members: pausing and resuming invites.
     */
    void setPermissions(bool mayCreate, bool mayPause);

    /** @brief Shows whether invites are paused, as the server said: {paused, until, indefinite, by}. */
    void setPause(const QJsonObject& state);

    /** @brief A pause or resume was refused. */
    void onPauseFailed(const QString& error);

signals:
    /**
     * @brief The user asked for a code.
     * @param hours How long it should be redeemable for.
     */
    void requestInvite(int hours);

    /** @brief Pause invites, for minutes; 0 until someone resumes them. */
    void requestInvitePause(int minutes);

    /** @brief Resume invites now. */
    void requestInviteResume();

    /** @brief Ask whether invites are paused; sent whenever the page is shown. */
    void requestInvitePauseState();

protected:
    void showEvent(QShowEvent* event) override;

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

    /** @brief Shows the pause card for what is set and who is looking. */
    void refreshPause();

    QFrame* createCard_ = nullptr;      ///< Minting invites; Create Invites only.
    QFrame* pauseCard_ = nullptr;       ///< Pausing them, or that they are paused.
    QLabel* pauseTitle_ = nullptr;
    QLabel* pauseNote_ = nullptr;
    QWidget* pauseChoices_ = nullptr;   ///< The lengths and the Pause button, while not paused.
    QButtonGroup* pauseLengths_ = nullptr;
    QPushButton* pause_ = nullptr;
    QPushButton* resume_ = nullptr;
    bool mayPause_ = false;
    bool paused_ = false;
    bool pausedIndefinitely_ = false;
    qint64 pausedUntil_ = 0;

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
