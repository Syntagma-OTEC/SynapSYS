/**
 * @file LoginPage.h
 * @brief The main window's page before a login: the servers, and signing in to one.
 * @author SashexSRB
 *
 * The saved servers down the left; on the right, on a card, signing in to
 * the one chosen, or in its place creating an account there or recovering
 * one. The page lays that out and switches between the three; what any of it
 * does is the controllers', which reach the sign-in widgets through form()
 * and the other two through their forms' signals.
 *
 * In a narrow window the servers fold away behind a button at the top left
 * and open over the page from there, and a password's rules go under the
 * form instead of beside it; in a short one the cards scroll.
 */

#pragma once

#include <QWidget>

class RecoveryForm;
class QBoxLayout;
class QFrame;
class QLabel;
class QScrollArea;
class QToolButton;
class ApoptosisStep;
class RecoveryStep;
class RegisterForm;

namespace synapsys::ui { class PageShade; }

namespace Ui {
class LoginPage;
}

/**
 * @class LoginPage
 * @brief Signing in, creating an account and recovering one, as one page of the main window.
 */
class LoginPage : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Builds the page, signing in shown.
     * @param parent Parent widget.
     */
    explicit LoginPage(QWidget* parent = nullptr);

    /** @brief Releases the generated form. */
    ~LoginPage() override;

    /** @return The Designer form, whose widgets the controllers work with. */
    Ui::LoginPage* form() const { return ui_; }

    /** @return The form for creating an account. */
    RegisterForm* registerForm() const { return register_; }

    /** @return The form for recovering an account. */
    RecoveryForm* recoveryForm() const { return recovery_; }

    /**
     * @brief Says which server the card is for, in each of its forms.
     * @param serverName Its name; empty when none is chosen.
     */
    void setServerName(const QString& serverName);

    /**
     * @brief Says what the chosen server said of its Apoptosis Codes, over the register form.
     * @param state 1 armed, 0 off, -1 not known: no notice.
     */
    void setCodesState(int state);

    /**
     * @brief Shows the new account's recovery details as the next step, in place of the forms.
     *
     * Nothing else on the page can be used until Next: not the servers, not
     * the other forms. The page goes back to signing in afterwards.
     *
     * @param username The new account's name, filled in for signing in afterwards.
     */
    void showRecoveryStep(const QString& username, const QString& accountId,
                          const QStringList& backupCodes, const QStringList& mnemonic);

    /** @brief Whether the recovery step or the code step is up, holding the page until they are done. */
    bool recoveryStepShown() const { return stepShown_; }

    /**
     * @brief Holds the servers still while something is under way: a login, a new account.
     * @param busy true while it lasts.
     */
    void setBusy(bool busy);

    /** @brief Where the cards are, for a wait drawn over them and not over the servers. */
    QWidget* stage() const;

signals:
    /** @brief "What this means" on the register notice: About this server, for the chosen one. */
    void aboutServerRequested();

    /** @brief The recovery step was finished with Next. */
    void recoveryStepFinished();

    /**
     * @brief The code step was finished, after the recovery step: the new account's Apoptosis Code.
     * @param code The code, generated or the holder's own; for its first sign-in.
     * @param own Whether it is the holder's own.
     */
    void apoptosisStepFinished(const QString& code, bool own);

public slots:
    /**
     * @brief Shows signing in.
     * @param username Put in the username field, as after creating an account; empty to leave it.
     */
    void showSignIn(const QString& username = QString());

    /** @brief Shows creating an account. */
    void showRegister();

    /** @brief Shows recovering an account. */
    void showRecovery();

protected:
    /** @brief Paints the background, with a glow in the theme's accent behind the card. */
    void paintEvent(QPaintEvent* event) override;

    /** @brief Re-reads the form's text after a language switch. */
    void changeEvent(QEvent* event) override;

    /** @brief Folds the servers away, or brings them back, and stacks the cards, for the width there is. */
    void resizeEvent(QResizeEvent* event) override;

    /** @brief Esc closes the servers while they are open over the page. */
    void keyPressEvent(QKeyEvent* event) override;

private:
    /**
     * @brief Shows one of the card's views, the card sized to it.
     * @param view Signing in, or one of the two forms.
     */
    void showView(QWidget* view);

    /** @brief Sets the text the form does not hold itself. */
    void retranslate();

    /** @brief Draws the application's icon over the heading. */
    void refreshLogo();

    /** @brief Folds the servers away under a width, and puts the rules under the form under another. */
    void fitToWidth();

    /** @brief Opens the folded servers over the page, or closes them. */
    void openServers(bool open);

    /** @brief The servers can be changed, unless a step or a wait is holding the page. */
    void refreshServersEnabled();

    /** @brief The notice over the register form, for the state last said. */
    void refreshCodesNote();

    Ui::LoginPage* ui_;
    RegisterForm* register_ = nullptr;
    RecoveryForm* recovery_ = nullptr;

    /** @brief The card beside the form while a password is chosen: its rules, and why the app holds them. */
    QFrame* sideCard_ = nullptr;
    QLabel* rulesHeading_ = nullptr;
    QLabel* whyHeading_ = nullptr;
    QLabel* whyText_ = nullptr;
    QString serverName_;

    /** @brief The cards in a scroll area for a short window, side by side or one under the other. */
    QScrollArea* stageScroll_ = nullptr;
    QBoxLayout* cardsRow_ = nullptr;

    /** @brief The servers folded away: the button that opens them, and the shade behind them while open. */
    QToolButton* serversButton_ = nullptr;
    synapsys::ui::PageShade* shade_ = nullptr;
    bool serversFolded_ = false;
    bool serversOpen_ = false;

    /** @brief The notice, the cards and the step, one under the other in the stage. */
    QWidget* column_ = nullptr;
    QWidget* cards_ = nullptr;
    QFrame* codesNote_ = nullptr;
    QLabel* codesIcon_ = nullptr;
    QLabel* codesText_ = nullptr;
    QLabel* codesLink_ = nullptr;
    int codesState_ = -1;

    RecoveryStep* step_ = nullptr;
    ApoptosisStep* codeStep_ = nullptr;
    bool stepShown_ = false;
    bool busy_ = false;
    QString stepUsername_;
};
