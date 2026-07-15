/**
* @file RegistrationSuccessDialog.h
 * @brief Shown once after successful registration — displays account ID and backup codes.
 */
#pragma once

#include <QDialog>
#include <QStringList>

class QLabel;
class QPushButton;
class QTextEdit;

class RegistrationSuccessDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Constructs the dialog.
     * @param accountId  The generated account ID to display.
     * @param backupCodes  The 8 plaintext backup codes — shown once, never retrievable again.
     * @param mnemonic 10 word list for nuclear recovery option
     * @param parent Optional parent widget.
     */
    explicit RegistrationSuccessDialog(
        const QString& accountId,
        const QStringList& backupCodes,
        const QStringList& mnemonic,
        QWidget* parent = nullptr
    );

private slots:
    void saveToFile();

private:
    QString     accountId_;
    QStringList backupCodes_;
    QStringList mnemonic_;
};