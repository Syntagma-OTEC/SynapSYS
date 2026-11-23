/**
 * @file DeleteAccountDialog.h
 * @brief Asks, once and plainly, whether to delete the account, and what with it.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;

/**
 * @class DeleteAccountDialog
 * @brief Confirms deleting the account, with what goes with it and the password.
 *
 * The account and everything the server's users database holds about it
 * always go. Two choices are left to the holder: whether their channel
 * messages go too, and whether the server may keep what links the account
 * to anything. What the second one means depends on the first, and the note
 * under it says which.
 */
class DeleteAccountDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Builds the dialog.
     * @param parent Parent widget.
     */
    explicit DeleteAccountDialog(QWidget* parent = nullptr);

    /** @return The password as typed, to be hashed by the caller. */
    QString password() const;

    /** @return Whether the account's channel messages go with it. */
    bool removeMessages() const;

    /** @return Whether nothing may be kept that names the account. */
    bool removeMetadata() const;

private:
    /** @brief Rewrites the metadata note for the current choices. */
    void refreshNotes();

    QCheckBox*   messages_     = nullptr;
    QCheckBox*   metadata_     = nullptr;
    QLabel*      metadataNote_ = nullptr;
    QLineEdit*   password_     = nullptr;
    QPushButton* delete_       = nullptr;
};
