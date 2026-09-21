/**
* @file BackupCodesDialog.h
 * @brief Shown once after backup codes are regenerated.
 *
 * The regeneration counterpart to RegistrationSuccessDialog. Separate rather
 * than a reused instance of it because there is no account ID and no seed
 * phrase to show here - only the codes - and a dialog with two empty tabs
 * reads like a bug.
 */
#pragma once

#include <QDialog>
#include <QStringList>

class BackupCodesDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Constructs the dialog.
     * @param backupCodes The new plaintext codes. The server stores only
     *        Argon2 hashes, so this is the one and only time they can be read.
     * @param parent Optional parent widget.
     */
    explicit BackupCodesDialog(const QStringList& backupCodes, QWidget* parent = nullptr);

private slots:
    void saveToFile();

private:
    QStringList backupCodes_;
};
