/**
 * @file UserSettingsPage.h
 * @brief The logged-in account's profile and security, and this device's settings, as a page.
 * @author SashexSRB
 */

#pragma once

#include <QLineEdit>
#include <QPixmap>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>

#include "src/network/SocketManager.h"
#include "src/model/User.h"
#include "src/ui/components/elements/MemberCard/MemberCardView.h"
#include "src/ui/pages/SettingsPage.h"

namespace synapsys::ui { class NotificationsSection; class PrivacySection; }

namespace synapsys::session { class ClientSession; }
namespace synapsys::theme { class ThemeManager; }
namespace synapsys::i18n { class TranslationManager; }
class PasswordChecklist;
class QCheckBox;
class QComboBox;
class QGroupBox;
class QSlider;

using synapsys::model::User;
using synapsys::network::SocketManager;

namespace Ui {
class UserSettingsPage;
}

/**
 * @class UserSettingsPage
 * @brief Edits the profile, the password and recovery, and the display and chat preferences.
 *
 * Four sections: the account's profile and its security, which go to the
 * server, and this device's display and chat settings, which apply as they
 * are picked. Submits through SocketManager and reports what it submitted by
 * signal, since it never learns whether the server agreed. What it asks
 * along the way, a crop, a confirmation, opens over the window.
 */
class QTimer;
class BusyOverlay;

class UserSettingsPage : public synapsys::ui::SettingsPage
{
    Q_OBJECT

public:
    /** @return The Privacy section, to give it names and take its Unblock clicks. */
    synapsys::ui::PrivacySection* privacy() const { return privacy_; }

    /** @brief The Notifications page, for the names its muted list shows. */
    synapsys::ui::NotificationsSection* notifications() const { return notifications_; }

    /** @return The key the page is opened under, so it is brought forward rather than opened twice. */
    static QString pageKey() { return QStringLiteral("userSettings"); }

    /** @brief Turns to the security section, where the password is changed. */
    void showSecurity() { setCurrentSection(securitySection_); }

    /**
     * @brief Builds the page from the account's current profile.
     * @param user The logged-in account, held by reference.
     * @param socketManager The connection updates are sent over.
     * @param session The login, for the owner check and the card preview's roles.
     * @param themeManager Owns theme discovery and application.
     * @param translationManager Owns language discovery and application.
     * @param parent Parent widget.
     */
    explicit UserSettingsPage(const User& user, SocketManager& socketManager,
                              synapsys::session::ClientSession* session,
                              synapsys::theme::ThemeManager* themeManager,
                              synapsys::i18n::TranslationManager* translationManager,
                              QWidget *parent = nullptr);

    /** @brief Releases the generated UI. */
    ~UserSettingsPage();

public slots:
    /** @brief The server took the last save; says so beside the button that made it. */
    void onUpdateSucceeded();

    /** @brief The server refused the last save; its notice says why. */
    void onUpdateFailed();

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
     */
    void passwordChangeSubmitted(const QString& oldSecret, const QString& newSecret);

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

    /** @brief The user asked to disconnect from the server, from the foot of the list. */
    void disconnectRequested();

protected:
    /** @brief Re-reads every string after a language switch, made here or anywhere. */
    void retranslate() override;

    /** @brief Keeps each picture's button and line as tall as they are at the width they have. */
    bool eventFilter(QObject* watched, QEvent* event) override;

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

    /** @brief Asks what to delete and for the password, then asks the server to delete the account. */
    void onDeleteAccountClicked();

private:
    /** @brief Holds each picture's field as tall as its button and wrapped line need at its width. */
    void holdPictureFields();

    /** @brief Auto-generated UI pointer. */
    Ui::UserSettingsPage *ui;

    /**
     * @brief What the Designer form was built on.
     *
     * Its two sections are taken into the page; it stays, empty and hidden,
     * because retranslateUi() names it.
     */
    QWidget* form_ = nullptr;

    /** @brief Reference to the current user. */
    const User& currentUser;

    /** @brief Reference to the socket manager for server communication. */
    SocketManager& socketManager;

    /** @brief The cropped avatar, which is both the preview and what is sent. */
    QPixmap profilePicture;

    /** @brief The banner as chosen here; null when none or removed. */
    QPixmap banner_;

    /** @brief True once the user asked for the banner to go. */
    bool bannerCleared_ = false;

    /** @brief True once a banner was picked here, so it is sent. */
    bool bannerChanged_ = false;

    /** @brief The animation each picture is, when it is one; profilePicture and banner_ hold its first frame. */
    QByteArray avatarGif_;
    QByteArray bannerGif_;

    /** @brief Whether a new avatar was chosen since the last save; only then is one sent. */
    bool avatarChanged_ = false;

    /** @brief A banner too large to go with the rest, sent once the rest is saved. */
    QString bannerLater_;

    /** @brief Covers the page while an animated picture is made. */
    BusyOverlay* preparing_ = nullptr;

    /**
     * @brief Asks for a picture, its crop, and for an animation, makes every frame.
     * @param banner The banner rather than the avatar.
     */
    void choosePicture(bool banner);

    /** @brief Puts a chosen picture in place, to be sent with the next save. */
    void setPicture(bool banner, const QPixmap& still, const QByteArray& gif);

    /** @brief The login, for the card preview's role list. */
    synapsys::session::ClientSession* session_;

    /** @brief A live card showing the profile as it is being edited. */
    MemberCardView* preview_ = nullptr;
    QPushButton*    changeBannerButton_ = nullptr;
    QPushButton*    removeBannerButton_ = nullptr;
    QPlainTextEdit* bioEdit_ = nullptr;
    QLabel*         bioCounter_ = nullptr;
    /** @brief The new password's rules, ticked off as it is typed. */
    PasswordChecklist* passwordChecklist_ = nullptr;

    QLabel*         statusLabel_ = nullptr;
    QLineEdit*      statusEdit_ = nullptr;

    /** @brief The name shown instead of the username, and what it is for. */
    QLabel*         displayNameLabel_ = nullptr;
    QLineEdit*      displayNameEdit_ = nullptr;
    QLabel*         displayNameNote_ = nullptr;

    /** @brief The headings and sections of the list, by number. */
    int userHeading_       = -1;
    int appHeading_        = -1;
    int profileSection_    = -1;
    int securitySection_   = -1;
    int privacySection_    = -1;

    /** @brief Privacy: the blocked list and how blocked messages show. */
    synapsys::ui::PrivacySection* privacy_ = nullptr;
    int displaySection_    = -1;
    int chatSection_       = -1;
    int aboutSection_      = -1;

    /** @brief Disconnects, at the foot of the list. */
    QPushButton* disconnectButton_ = nullptr;

    /** @brief Which button's save the server is yet to answer. */
    enum class PendingSave { None, Profile, Password };
    PendingSave pendingSave_ = PendingSave::None;

    /** @brief "Saved", beside the profile and the password buttons. */
    QLabel* profileSaved_  = nullptr;
    QLabel* passwordSaved_ = nullptr;

    /** @brief Hides whichever of those is showing, a few seconds on. */
    QTimer* savedTimer_ = nullptr;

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
     * @brief Builds the Display and Chat sections, applied as they are picked.
     *
     * Preferences of this device, not of the account, so they take effect at
     * once and need no save button or server round trip.
     */
    void addDeviceSections();

    /** @brief Fills the account-deletion group; the owner is told why it is closed to them. */
    void refreshDeleteAccountGroup();

    /** @brief Owns theme discovery and application. */
    synapsys::theme::ThemeManager* themeManager_;

    /** @brief Owns language discovery and application. */
    synapsys::i18n::TranslationManager* translationManager_;

    QWidget*   displayContent_    = nullptr;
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
    QWidget*   chatContent_       = nullptr;
    synapsys::ui::NotificationsSection* notifications_ = nullptr;
    int notificationsSection_ = -1;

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

    /** @brief The version, the licence and the components, in the About section. */
    QWidget*   aboutContent_      = nullptr;
    QLabel*    aboutText_         = nullptr;

    /** @brief Builds the About section. */
    void addAboutSection();

    /** @brief Fills the About text, its links in the theme's link colour. */
    void refreshAboutText();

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
