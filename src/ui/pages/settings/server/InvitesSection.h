/**
 * @file InvitesSection.h
 * @brief The server settings section that mints single-use invite codes and shows them for copying.
 * @author SashexSRB
 *
 * Three cards: pausing invites against a raid, a new invite with how long it
 * lasts (a row of common lengths, or typed in hours), and the invites still
 * waiting, newest first, as the server sends them to everyone who may make
 * them: copied again, or revoked.
 */

#pragma once

#include "src/ui/base/panels/SettingsSection.h"

#include <functional>

class QButtonGroup;
class QJsonArray;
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
class InvitesSection : public synapsys::ui::SettingsSection {
    Q_OBJECT
public:
    QString intro() const override { return tr("label.inviteSingleUse"); }

    /**
     * @brief Builds the section.
     * @param parent Parent widget.
     */
    explicit InvitesSection(QWidget* parent = nullptr);

    /**
     * @brief The server minted a code for this viewer: marked as the newest once the list comes with it.
     * @param code The code.
     * @param expiresAt When it stops working, ISO 8601.
     */
    void onInviteCreated(const QString& code, const QString& expiresAt);

    /** @brief The codes still waiting, as the server sent them: [{code, createdAt, expiresAt, by}], oldest first. */
    void setInvites(const QJsonArray& invites);

    /** @brief Withdrawing a code was refused; says why and asks for the list again. */
    void onRevokeFailed(const QString& error);

    /** @brief How a member is named, for who made each code. */
    void setMemberNames(std::function<QString(quint64)> nameOf) { memberName_ = std::move(nameOf); }

    /** @brief The viewer's own id: their codes say "By you". */
    void setOwnUserId(quint64 id) { ownId_ = id; }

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

    /** @brief The connection ended: a request on its way gets no answer, so its button is let go again. */
    void onConnectionEnded() override;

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

    /** @brief Ask for the codes still waiting; sent whenever the page is shown to someone who may make them. */
    void requestInviteList();

    /** @brief Withdraw a code nobody has used. */
    void requestInviteRevoke(const QString& code);

protected:
    void showEvent(QShowEvent* event) override;

    /** @brief The list's width: each row's words beside its code, or under it when narrow. */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /**
     * @brief Copies a code and says so on the button for a moment.
     * @param button The button that was clicked.
     * @param code The code.
     */
    void copy(QPushButton* button, const QString& code);

    /**
     * @brief Adds a code under the others.
     * @param code The code.
     * @param expires When it stops working.
     * @param by Who made it: a user id, empty for the server console.
     */
    void addInvite(const QString& code, const QDateTime& expires, const QString& by);

    /** @brief Asks the server to withdraw a code; the list follows from its answer. */
    void revoke(const QString& code);

    /** @brief Puts each row's words beside its code while the list is wide enough, else under it. */
    void fitRows();

    /** @brief Marks the one made here last as the newest, says how many there are, and shows the list or the empty state. */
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

    /** @brief The code this viewer made last, marked as the newest while it waits. */
    QString latest_;

    /** @brief Its Copy button takes the focus when the list next comes, as it did when the code was made. */
    bool focusLatest_ = false;

    std::function<QString(quint64)> memberName_;
    quint64 ownId_ = 0;
};
