/**
 * @file BackupCodesDialog.h
 * @brief Shown once after backup codes are regenerated.
 * @author SashexSRB
 *
 * The regeneration counterpart to RegistrationSuccessDialog, kept separate
 * because there is no account id and no seed phrase to show here.
 */
#pragma once

#include <QDialog>
#include <QStringList>

/**
 * @class BackupCodesDialog
 * @brief Displays a fresh set of backup codes and offers to save them.
 */
class BackupCodesDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Builds the dialog around a set of codes.
     * @param backupCodes The new plaintext codes. The server stores only
     *        Argon2 hashes, so this is the one time they can be read.
     * @param parent Parent widget.
     */
    explicit BackupCodesDialog(const QStringList& backupCodes, QWidget* parent = nullptr);

private slots:
    /** @brief Asks for a path and writes the codes to it. */
    void saveToFile();

private:
    /** @brief The codes being shown. */
    QStringList backupCodes_;
};
