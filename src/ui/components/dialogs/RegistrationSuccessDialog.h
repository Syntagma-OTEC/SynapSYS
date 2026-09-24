/**
 * @file RegistrationSuccessDialog.h
 * @brief Shown once after registration: account id, backup codes and seed phrase.
 * @author SashexSRB
 */
#pragma once

#include <QDialog>
#include <QStringList>

class QLabel;
class QPushButton;
class QTextEdit;

/**
 * @class RegistrationSuccessDialog
 * @brief Displays everything a new account gets exactly once.
 */
class RegistrationSuccessDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Builds the dialog around a new account's secrets.
     * @param accountId The generated account id.
     * @param backupCodes The plaintext backup codes, which recover the account
     *        and keep its DM history.
     * @param mnemonic The seed phrase, which recovers the account and destroys
     *        its local DM material.
     * @param parent Parent widget.
     */
    explicit RegistrationSuccessDialog(
        const QString& accountId,
        const QStringList& backupCodes,
        const QStringList& mnemonic,
        QWidget* parent = nullptr
    );

private slots:
    /** @brief Asks for a path and writes all three secrets to it. */
    void saveToFile();

private:
    /** @brief The account id being shown. */
    QString     accountId_;

    /** @brief The backup codes being shown. */
    QStringList backupCodes_;

    /** @brief The seed phrase being shown. */
    QStringList mnemonic_;
};