/**
 * @file InvitesSection.h
 * @brief The server settings section that mints single-use invite codes and shows them for copying.
 * @author SashexSRB
 *
 * Three cards: pausing invites against a raid, a new invite with how long it
 * lasts (a row of common lengths, or typed in hours), and the invites made
 * here. The server keeps no list of the codes it has handed out, so the list
 * holds the ones minted while the page is open, newest first, to be copied
 * again.
 */

#pragma once

#include <QWidget>

class QButtonGroup;
class QDateTime;
class QJsonObject;
class QLabel;
class QPushButton;
class QSpinBox;
class QVBoxLayout;

namespace synapsys::ui { class SettingsCard; }

/**
 * @class InvitesSection
 * @brief Asks how long a code should last, then lists the codes the server minted.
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
     * @brief Puts a code the server minted at the top of the list, marked as the newest.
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
     * @param mayCreate Create Invites: the cards that mint and list them.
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
     * @brief Adds a code to the top of the list, and drops the oldest past the ones kept.
     * @param code The code.
     * @param expires When it stops working; invalid when the server did not say.
     */
    void addInvite(const QString& code, const QDateTime& expires);

    /** @brief Marks the top row as the newest, says how many there are, and shows the list or the empty state. */
    void refreshList();

    /** @brief Shows the pause card for what is set and who is looking. */
    void refreshPause();

    /** @brief Asks for a code of the chosen length. */
    void create();

    synapsys::ui::SettingsCard* pauseCard_ = nullptr;   ///< Pausing invites, or that they are paused.
    QLabel* pauseNote_ = nullptr;
    QWidget* pauseChoices_ = nullptr;   ///< The lengths, while not paused.
    QButtonGroup* pauseLengths_ = nullptr;
    QPushButton* pause_ = nullptr;
    QPushButton* resume_ = nullptr;
    bool mayCreate_ = false;
    bool mayPause_ = false;
    bool paused_ = false;
    bool pausedIndefinitely_ = false;
    qint64 pausedUntil_ = 0;

    /** @brief Minting invites; Create Invites only. */
    synapsys::ui::SettingsCard* createCard_ = nullptr;

    /** @brief The lengths to choose from, one checked at a time. */
    QButtonGroup* lengths_ = nullptr;

    /** @brief The length in hours, shown while Custom is checked. */
    QSpinBox* hours_ = nullptr;

    QPushButton* create_ = nullptr;

    /** @brief The invites made here, newest first, or the empty state while there are none. */
    synapsys::ui::SettingsCard* listCard_ = nullptr;
    QWidget*     list_       = nullptr;
    QVBoxLayout* listLayout_ = nullptr;
    QWidget*     empty_      = nullptr;
};
