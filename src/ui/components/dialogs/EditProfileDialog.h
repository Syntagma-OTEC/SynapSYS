/**
*  @file EditProfileDialog.h
 * @brief Dialog for editing the current user's profile.
 * @author SashexSRB
 *
 * This class provides a GUI dialog allowing users to update their profile information,
 * including username, profile picture, email, and password. It communicates with
 * the server via SocketManager to send updated information securely.
 */


#pragma once

#include <QLineEdit>
#include <QDialog>
#include <QPixmap>
#include <QLabel>

#include "src/network/SocketManager.h"
#include "src/model/User.h"

using synapsys::model::User;
using synapsys::network::SocketManager;

namespace Ui {
class EditProfileDialog;
}

/**
 * @class EditProfileDialog
 * @brief Handles profile editing for the logged-in user.
 *
 * Provides UI elements for:
 * - Changing the username
 * - Updating the profile picture
 * - Updating the email
 * - Changing the password
 *
 * The dialog validates inputs and uses SocketManager to submit updates to the server.
 */
class EditProfileDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * @brief Constructs the profile editing dialog.
     * @param user Reference to the current User object.
     * @param socketManager Reference to the SocketManager used for sending updates.
     * @param parent Optional parent QWidget.
     */
    explicit EditProfileDialog(const User& user, SocketManager& socketManager, QWidget *parent = nullptr);

    /**
     * @brief Destroys the dialog and cleans up UI resources.
     */
    ~EditProfileDialog();

signals:
    /**
     * @brief Emitted when a password change is submitted to the server.
     *
     * Carries both storage secrets so the local DM vault can be re-wrapped
     * once - and only once - the server accepts the change. The dialog does
     * not do that itself: it has no idea whether the server agreed, and
     * re-wrapping after a rejected change would lock the user out of their own
     * DM material.
     */
    void passwordChangeSubmitted(const QString& oldSecret, const QString& newSecret);

    /**
     * @brief Emitted when the user confirms they want a new set of backup codes.
     *
     * The dialog only asks; it does not know whether the server will agree, and
     * the codes arrive asynchronously.
     */
    void backupCodeRegenerationRequested();
private slots:
    /**
     * @brief Opens a file dialog to select a new profile picture, then opens
     *        ImageCropDialog so the user can pan/zoom/crop it before it
     *        replaces the preview.
     */
    void onChangePictureButtonClicked();

    /**
     * @brief Sends updated username and profile picture to the server.
     */
    void onSaveProfileButtonClicked();

    /**
     * @brief Sends updated password to the server after validating current password and confirmation.
     */
    void onSavePasswordButtonClicked();

    void onDmMailboxToggled(bool checked);

    /**
     * @brief Confirms, then asks the server for a fresh set of backup codes.
     *
     * Confirmation matters here: regenerating invalidates every existing code,
     * including ones the user may have written down and stored somewhere they
     * cannot easily update.
     */
    void onRegenerateBackupCodesClicked();

private:
    /** @brief Auto-generated UI pointer. */
    Ui::EditProfileDialog *ui;

    /** @brief Reference to the current user. */
    const User& currentUser;

    /** @brief Reference to the socket manager for server communication. */
    SocketManager& socketManager;

    /** @brief Input for username. */
    QLineEdit *usernameLineEdit;

    /** @brief Label displaying profile picture. */
    QLabel *profilePicLabel;

    /** @brief Button to change profile picture. */
    QPushButton *changePicButton;

    /** @brief Button to save username/profile picture changes. */
    QPushButton *saveProfileButton;

    /** @brief Input for current password when changing password. */
    QLineEdit *currentPasswordLineEdit;

    /** @brief Input for new password. */
    QLineEdit *newPasswordLineEdit;

    /** @brief Input to confirm new password. */
    QLineEdit *confirmPasswordLineEdit;

    /** @brief Button to save password change.*/
    QPushButton *savePasswordButton;

    /** @brief Loaded, already-cropped profile picture preview/payload. */
    QPixmap profilePicture;

    /** @brief Path to the originally selected profile picture (kept for reference only; the cropped QPixmap is what's actually sent). */
    QString profilePicturePath;

    /**
     * @brief Updates the profile picture preview label with the current selection.
     */
    void updateProfilePicturePreview();

    /**
     * @brief Encodes an in-memory pixmap (e.g. the cropped profile picture)
     *        to base64-encoded PNG data, ready to send over the socket.
     */
    QString pixmapToBase64(const QPixmap& pixmap) const;
};