/**
 * @file RecoveryStep.h
 * @brief The recovery details as a step of setting an account up: the account ID, the backup codes and the phrase.
 * @author SashexSRB
 *
 * Shown once, after the account is made, in the login page's own card on its
 * glow, and for the owner's first sign-in the same way. It cannot be left by
 * Esc or a click elsewhere: Next opens only once the box says everything is
 * saved, because the codes and the phrase exist nowhere else.
 */

#pragma once

#include <QFrame>
#include <QStringList>

class QBoxLayout;
class QCheckBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

/**
 * @class RecoveryStep
 * @brief One card: what recovers the account, Save as .txt, the box and Next.
 */
class RecoveryStep : public QFrame {
    Q_OBJECT

public:
    explicit RecoveryStep(QWidget* parent = nullptr);

    /**
     * @brief Fills the card for one account.
     * @param accountId The account's ID.
     * @param backupCodes The eight backup codes.
     * @param mnemonic The recovery phrase's words.
     * @param step Which step this is, from 1.
     * @param steps How many there are.
     * @param ownerSetup Whether it is the owner's setup rather than a new account.
     */
    void setDetails(const QString& accountId, const QStringList& backupCodes, const QStringList& mnemonic,
                    int step, int steps, bool ownerSetup);

    /** @brief Forgets the details and empties the card, once it is done with. */
    void clearDetails();

    /**
     * @brief As wide as the board draws it where there is room, narrower where there is not.
     * @param available The width there is for it.
     */
    void fitTo(int available);

signals:
    /** @brief Next was pressed, with the box ticked. */
    void finished();

protected:
    void changeEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool event(QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void retranslate();

    /** @brief As tall as its contents need at its width; see ApoptosisStep::refit(). */
    void refit();

    /** @brief A card of codes or words in two numbered columns, filled into @p grid. */
    static void fillGrid(QGridLayout* grid, const QStringList& values, QWidget* parent);

    QString accountId_;
    QStringList backupCodes_;
    QStringList mnemonic_;
    int step_ = 1;
    int steps_ = 1;
    bool ownerSetup_ = false;

    QLabel* title_ = nullptr;
    QLabel* subtitle_ = nullptr;
    QLabel* warning_ = nullptr;
    QLabel* idHeading_ = nullptr;
    QLabel* id_ = nullptr;
    QPushButton* copyId_ = nullptr;
    QLabel* codesHeading_ = nullptr;
    QLabel* codesInfo_ = nullptr;
    QLabel* phraseHeading_ = nullptr;
    QLabel* phraseInfo_ = nullptr;
    QGridLayout* codesGrid_ = nullptr;
    QGridLayout* phraseGrid_ = nullptr;
    QBoxLayout* cardsRow_ = nullptr;
    QBoxLayout* idRow_ = nullptr;
    QPushButton* save_ = nullptr;
    QCheckBox* saved_ = nullptr;
    QPushButton* next_ = nullptr;
};
