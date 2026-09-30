/**
 * @file EditProfileDialog.h
 * @brief Dialog for editing the logged-in account's profile.
 * @author SashexSRB
 */

#pragma once

#include <QLineEdit>
#include <QDialog>
#include <QPixmap>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>

#include "src/network/SocketManager.h"
#include "src/model/User.h"
#include "src/ui/components/elements/MemberCard/MemberCardView.h"

namespace synapsys::session { class ClientSession; }
namespace synapsys::theme { class ThemeManager; }
namespace synapsys::i18n { class TranslationManager; }
class QCheckBox;
class QComboBox;
class QGroupBox;
class QSlider;

using synapsys::model::User;
using synapsys::network::SocketManager;

namespace Ui {
class EditProfileDialog;
}

/**
 * @class EditProfileDialog
 * @brief Edits the username, avatar, password and mailbox preference.
 *
 * Submits through SocketManager and reports what it submitted by signal, since
 * it never learns whether the server agreed.
 */
class EditProfileDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * @brief Builds the dialog from the account's current profile.
     * @param user The logged-in account, held by reference.
     * @param socketManager The connection updates are sent over.
     * @param parent Parent widget.
     */
    explicit EditProfileDialog(const User& user, SocketManager& socketManager,
                               synapsys::session::ClientSession* session,
                               synapsys::theme::ThemeManager* themeManager,
                               synapsys::i18n::TranslationManager* translationManager,
                               QWidget *parent = nullptr);

    /** @brief Releases the generated UI. */
    ~EditProfileDialog();

signals:
    /**
     * @brief A password change was submitted to the server.
     *
     * Carries both secrets so the vault can be re-wrapped once the server
     * accepts, and not before: re-wrapping a rejected change would lock the
     * user out of their own DM material.
     *
     * @param oldSecret The storage secret currently on the vault.
     * @param newSecret The storage secret to wrap under if it is accepted.
     * @param legacyOldSecret The pre-domain secret, in case the vault still uses it.
     */
    void passwordChangeSubmitted(const QString& oldSecret, const QString& newSecret, const QString& legacyOldSecret);

    /** @brief The user confirmed they want a fresh set of backup codes. */
    void backupCodeRegenerationRequested(const QString& currentHash);

    /**
     * @brief The user asked for a new seed phrase, with the current password to prove it is them.
     * @param currentHash The SHA-256 of the current password.
     */
    void recoveryProvisionRequested(const QString& currentHash);

    /**
     * @brief The user confirmed deleting their account.
     * @param currentHash The transport hash of the current password.
     * @param removeMessages Whether their channel messages go too.
     * @param removeMetadata Whether nothing may be kept that names them.
     */
    void accountDeletionRequested(const QString& currentHash, bool removeMessages, bool removeMetadata);
private slots:
    /**
     * @brief Picks an image file, then crops it into the preview.
     */
    void onChangePictureButtonClicked();

    /** @brief Sends the new username and avatar to the server. */
    void onSaveProfileButtonClicked();

    /** @brief Validates the password fields, then sends the change. */
    void onSavePasswordButtonClicked();

    /**
     * @brief Sends the new offline-message preference.
     * @param checked true to have the server hold messages while offline.
     */
    void onDmMailboxToggled(bool checked);

    /**
     * @brief Confirms, then asks the server for a fresh set of backup codes.
     *
     * Confirmation matters: regenerating invalidates every existing code,
     * including ones already written down.
     */
    void onRegenerateBackupCodesClicked();

    /** @brief Confirms, then asks for a new seed phrase. */
    void onRegenerateRecoveryPhraseClicked();

    void onDeleteAccountClicked();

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

    /** @brief The cropped avatar, which is both the preview and what is sent. */
    QPixmap profilePicture;

    /** @brief Path the avatar was chosen from, kept for reference only. */
    QString profilePicturePath;

    /** @brief The banner as chosen here; null when none or removed. */
    QPixmap banner_;

    /** @brief True once the user asked for the banner to go. */
    bool bannerCleared_ = false;

    /** @brief True once a banner was picked here, so it is sent. */
    bool bannerChanged_ = false;

    /** @brief The login, for the card preview's role list. */
    synapsys::session::ClientSession* session_;

    /** @brief A live card showing the profile as it is being edited. */
    MemberCardView* preview_ = nullptr;
    QPushButton*    changeBannerButton_ = nullptr;
    QPushButton*    removeBannerButton_ = nullptr;
    QPlainTextEdit* bioEdit_ = nullptr;
    QLabel*         bioCounter_ = nullptr;
    QLabel*         statusLabel_ = nullptr;
    QLineEdit*      statusEdit_ = nullptr;

    /** @brief Adds the status, banner and bio rows to the profile form. */
    void addMemberCardRows();

    /** @brief Pushes the banner as chosen here into the preview. */
    void updateBannerPreview();

    /** @brief Fills the preview from the account, before any edit. */
    void seedPreview();

    /** @brief Picks an image file and crops it to the banner's shape. */
    void onChangeBannerClicked();

    /** @brief Redraws the preview label from @ref profilePicture. */
    void updateProfilePicturePreview();

    /**
     * @brief Adds the Display tab: date and time formats, applied as they are picked.
     *
     * A preference of this device, not of the account, so it takes effect at
     * once and needs no save button or server round trip.
     */
    void addDisplayTab();

    /** @brief Re-reads every string after a language switch made in the dialog. */
    void retranslate();

    /** @brief Fills the account-deletion group; the owner is told why it is closed to them. */
    void refreshDeleteAccountGroup();

    /** @brief Owns theme discovery and application. */
    synapsys::theme::ThemeManager* themeManager_;

    /** @brief Owns language discovery and application. */
    synapsys::i18n::TranslationManager* translationManager_;

    QWidget*   displayTab_        = nullptr;
    QGroupBox* appearanceGroup_   = nullptr;
    QGroupBox* dateTimeGroup_     = nullptr;
    QLabel*    themeLabel_        = nullptr;
    QLabel*    languageLabel_     = nullptr;
    QLabel*    dateLabel_         = nullptr;
    QLabel*    timeLabel_         = nullptr;
    QComboBox* themeBox_          = nullptr;
    QComboBox* languageBox_       = nullptr;
    QComboBox* dateBox_           = nullptr;
    QComboBox* timeBox_           = nullptr;
    QLabel*    displayPreview_    = nullptr;
    QLabel*    displayNote_       = nullptr;
    QWidget*   chatTab_           = nullptr;
    QGroupBox* notifyGroup_       = nullptr;
    QCheckBox* notifyEnabled_     = nullptr;
    QCheckBox* notifyEveryone_    = nullptr;
    QCheckBox* notifyDms_         = nullptr;
    QCheckBox* notifyText_        = nullptr;
    QLabel*    notifyNote_        = nullptr;

    QGroupBox* wallpaperGroup_    = nullptr;
    QPushButton* wallpaperChoose_ = nullptr;
    QPushButton* wallpaperRemove_ = nullptr;
    QLabel*    opacityLabel_      = nullptr;
    QLabel*    opacityValue_      = nullptr;
    QLabel*    blurLabel_         = nullptr;
    QLabel*    blurValue_         = nullptr;
    QSlider*   opacitySlider_     = nullptr;
    QSlider*   blurSlider_        = nullptr;
    QLabel*    wallpaperNote_     = nullptr;

    /** @brief Enables the wallpaper's sliders only while there is one, and shows their values. */
    void refreshWallpaperControls();

    QGroupBox* previewGroup_      = nullptr;
    QCheckBox* previewEnabled_    = nullptr;
    QLabel*    previewNote_       = nullptr;

    /** @brief Refreshes the date and time example line. */
    void refreshDisplayPreview();

    /**
     * @brief Encodes a pixmap as base64 PNG, ready to send.
     * @param pixmap The image to encode.
     * @return The base64 text.
     */
    QString pixmapToBase64(const QPixmap& pixmap) const;
};