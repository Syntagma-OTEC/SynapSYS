/**
 * @file ApoptosisStep.h
 * @brief The Apoptosis Code as a step of setting an account up: a generated code, or one of the holder's own.
 * @author SashexSRB
 *
 * The last step of making an account, in the login page's own card; of the
 * owner's first sign-in; and, once, of the next sign-in of an account that
 * has no code yet. Shown once: the code exists nowhere else, so like the
 * recovery details it closes only by Finish, once the box says it was
 * written down or one of the holder's own was chosen instead.
 */

#pragma once

#include <QFrame>

class QCheckBox;
class QFrame;
class QLabel;
class QPushButton;

namespace synapsys::ui { class SecretField; }

/**
 * @class ApoptosisStep
 * @brief One card: what the code does, the code, the advice to choose one's own, the box and Finish.
 */
class ApoptosisStep : public QFrame {
    Q_OBJECT

public:
    /** @brief Where the step is shown, for its heading. */
    enum class Occasion {
        Registration, ///< The last step of making an account: "Step 3 of 3".
        OwnerSetup,   ///< The last step of the owner's first sign-in.
        NextSignIn    ///< An account made before codes existed: "One more step", no count.
    };

    explicit ApoptosisStep(QWidget* parent = nullptr);

    /**
     * @brief Fills the card with a new generated code.
     * @param occasion Where it is shown.
     * @param step Which step this is, from 1; unused for NextSignIn.
     * @param steps How many there are.
     * @param armed Whether the server has its codes armed; when not, the card says so.
     * @param username The account's name, for the rules a chosen code is held to.
     * @param askPassword Whether Finish needs the password typed here, when none is held for it.
     */
    void setUp(Occasion occasion, int step, int steps, bool armed, const QString& username, bool askPassword);

    /** @brief Forgets the code and empties the card, once it is done with. */
    void clearCode();

    /**
     * @brief Holds the card still while the code is being set, or lets it go again.
     * @param busy true while it lasts.
     * @param error What went wrong when it ends badly; empty otherwise.
     */
    void setBusy(bool busy, const QString& error = QString());

    /**
     * @brief As wide as the board draws it where there is room, narrower where there is not.
     * @param available The width there is for it.
     */
    void fitTo(int available);

signals:
    /**
     * @brief Finish was pressed, with the box ticked.
     * @param code The code: the one shown, or the holder's own.
     * @param own Whether it is the holder's own.
     * @param password The password as typed here or in the own-code dialog; empty when not asked for.
     */
    void finished(const QString& code, bool own, const QString& password);

protected:
    void changeEvent(QEvent* event) override;
    bool event(QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void retranslate();

    /** @brief Finish once the box is ticked, and the password typed where it is asked for. */
    void refreshFinish();

    /** @brief Opens the dialog for choosing one's own code. */
    void chooseOwn();

    /** @brief Uses @p code, chosen with @p password, in place of the generated one. */
    void takeOwn(const QString& code, const QString& password);

    /** @brief As tall as its words need at its width (set here: the page measured it before fonts and width were final). */
    void refit();

    Occasion occasion_ = Occasion::Registration;
    int step_ = 3;
    int steps_ = 3;
    bool armed_ = false;
    bool askPassword_ = false;
    bool busy_ = false;
    QString username_;

    QString code_;           ///< The code Finish hands on.
    bool own_ = false;       ///< Whether code_ is the holder's own.
    QString ownPassword_;    ///< The password typed in the own-code dialog.

    QLabel* title_ = nullptr;
    QLabel* subtitle_ = nullptr;
    QLabel* explain_ = nullptr;
    QLabel* codeBox_ = nullptr;
    QLabel* advice_ = nullptr;
    QFrame* adviceNote_ = nullptr;
    QPushButton* useOwn_ = nullptr;
    QPushButton* copy_ = nullptr;
    QFrame* offNote_ = nullptr;
    QLabel* offText_ = nullptr;
    synapsys::ui::SecretField* password_ = nullptr;
    QCheckBox* written_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* finish_ = nullptr;
};
