/**
 * @file UserSettingsPage.h
 * @brief The logged-in account's profile and security, and this device's settings, as a page.
 * @author SashexSRB
 */

#pragma once

#include <QPointer>
#include <QVector>

#include <QLineEdit>
#include <QPixmap>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>

#include "src/network/SocketManager.h"
#include "src/model/User.h"
#include "src/ui/components/elements/MemberCard/MemberCardView.h"
#include "src/ui/pages/SettingsPage.h"
#include <functional>

namespace synapsys::ui { class VoiceSection; class NotificationsSection; class PrivacySection; class SaveBar; class SettingsCard; class SettingsRow; class DevicesCard; }
class ToggleSwitch;

namespace synapsys::session { class ClientSession; }
namespace synapsys::theme { class ThemeManager; }
namespace synapsys::i18n { class TranslationManager; }
class PasswordChecklist;
class QCheckBox;
class QRadioButton;
class QComboBox;
class QGroupBox;
class QBoxLayout;
class QHBoxLayout;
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

    /** @brief Voice and video, for the call engine to be attached to. */
    synapsys::ui::VoiceSection* voice() const { return voice_; }

    /** @brief Security › Devices, for the account's devices to be attached to (17d). */
    synapsys::ui::DevicesCard* devices() const { return devicesCard_; }

    /** @return The key the page is opened under, so it is brought forward rather than opened twice. */
    static QString pageKey() { return QStringLiteral("userSettings"); }

    /**
     * @brief Whether the Recovery card says the backup codes work only on a device already linked (17d-3).
     * @param missing true while the server reports no wraps of the code key for them.
     */
    void setCodeWrapsMissing(bool missing);

    /** @brief Shows "Only accept direct messages from verified contacts" as kept, without saying it changed (17b). */
    void setVerifiedOnly(bool on);

    /** @brief Shows "Requests from other servers" as kept ("linked", "friends" since 17h, or "off"), without saying it changed (17g-2). */
    void setPlexusRequests(const QString& mode);

    /** @brief Turns to the security section, where the password is changed. */
    void showSecurity() { setCurrentSection(securitySection_); }

    /** @brief Turns to Voice and video. */
    void showVoice() { setCurrentSection(voiceSection_); }

    /** @brief Turns to Privacy, where requests from other servers are set (17g-2b, the Requests view's link). */
    void showPrivacy() { setCurrentSection(privacySection_); }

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

    /**
     * @brief Says how replacing the local keys went.
     * @param ok Whether the new key is in place.
     * @param error Why not, as DmIdentityController::localKeysReplaced says.
     */
    void onLocalKeysReplaced(bool ok, const QString& error);

signals:
    /** @brief Privacy › Direct messages › Share my contact (17b). */
    void shareContactRequested();

    /** @brief "Only accept direct messages from verified contacts" was switched (17b). */
    void verifiedOnlyChanged(bool on);

    /** @brief Privacy › Requests from other servers was changed (17g-2): "linked", "friends" (17h, Only friends) or "off". */
    void plexusRequestsChanged(const QString& mode);

    /** @brief Unblock on a row of BLOCKED ADDRESSES (17g-3b): a linked server's person, by store key. */
    void plexusUnblockRequested(const QString& peerKey);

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

    /**
     * @brief The user asked for this device's local keys to be replaced.
     * @param storageSecret The current password's storage secret, which the vault checks.
     */
    void localKeysReplaceRequested(const QString& storageSecret);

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
    /** @brief Asks first when the profile has changes not saved; leaving anyway drops them. */
    bool canClose() override;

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
    /** @brief "Choose…" on Privacy: the holder's own Apoptosis Code, set once the dialog is done. */
    void chooseOwnApoptosisCode();

    void onRegenerateBackupCodesClicked();

    /** @brief Confirms, then asks for a new seed phrase. */
    void onRegenerateRecoveryPhraseClicked();

    /** @brief Confirms, then replaces this device's local keys under the current password. */
    void onReplaceLocalKeysClicked();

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

    /** @brief True once the user asked for the picture to go: the one made of the initial stands for it. */
    bool avatarCleared_ = false;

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
    QPushButton*    removePictureButton_ = nullptr;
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

    /** @brief The password's credentials are being derived; its request is not sent yet. */
    bool passwordDeriving_ = false;

    /** @brief The credential for a confirmed request (new codes, new phrase, deleting the account) is being derived. */
    bool credentialDeriving_ = false;

    /**
     * @brief Derives the credential of @p password on a worker, then calls @p send with it.
     *
     * Asked of the user first, derived after: the window is not held for the Argon2id derivation, and the
     * credential is not kept while a question is on screen. Only one at a time; nothing is sent once the
     * connection is gone.
     */
    void sendWithCredential(const QString& password, std::function<void(const QString&)> send);

    /**
     * @brief Greys out both Save buttons while a save is under way or about to be.
     *
     * The server's answer to an update does not say which request it is
     * for, so only one may be outstanding: a profile answer taken for the
     * password's would show "Saved" for a password that was refused.
     */
    void updateSaveButtons();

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

    /** @brief Builds Profile's and Security's cards from the form's fields, and the save bar. */
    void addFormCards();

    /** @brief Gives the cards their headings again after a language switch. */
    void refreshFormCards();

    /** @brief BLOCKED ADDRESSES under Requests from other servers (17g-3b): linked servers' people blocked, with Unblock. */
    void rebuildPlexusBlocked();

    /** @brief Sets the line under each section's title. */
    void refreshIntros();

    /** @brief Takes what the profile fields hold now as what is saved. */
    void takeProfileBaseline();

    /** @brief Shows the save bar while the profile differs from what is saved. */
    void refreshProfileDirty();

    /** @brief Puts the profile back as it was last saved. */
    void discardProfile();

    /** @brief The profile as last saved, for Discard and for telling whether anything changed. */
    struct ProfileBaseline {
        QString displayName;
        QString username;
        QString status;
        QString bio;
        QPixmap picture;
        QByteArray pictureGif;
        QPixmap banner;
        QByteArray bannerGif;
    };
    ProfileBaseline profileBaseline_;

    /** @brief Profile's and Security's cards, the rows in them, and the heading over the card preview. */
    synapsys::ui::SettingsCard* identityCard_ = nullptr;
    synapsys::ui::SettingsCard* picturesCard_ = nullptr;
    synapsys::ui::SettingsCard* aboutYouCard_ = nullptr;
    synapsys::ui::SettingsCard* passwordCard_ = nullptr;
    synapsys::ui::SettingsCard* recoveryCard_ = nullptr;
    synapsys::ui::SettingsCard* dangerCard_ = nullptr;
    synapsys::ui::SettingsCard* deviceCard_ = nullptr;
    synapsys::ui::DevicesCard* devicesCard_ = nullptr;
    QPushButton* replaceKeysButton_ = nullptr;
    synapsys::ui::SettingsRow* replaceKeysRow_ = nullptr;
    bool replacingKeys_ = false;
    QLabel* avatarThumb_ = nullptr;
    QLabel* bannerThumb_ = nullptr;
    synapsys::ui::SettingsRow* backupRow_ = nullptr;
    /** @brief See setCodeWrapsMissing(). */
    bool codeWrapsMissing_ = false;
    synapsys::ui::SettingsRow* phraseRow_ = nullptr;
    synapsys::ui::SettingsRow* deleteRow_ = nullptr;

    /** @brief The password rules and the button beside them, fitted to the card's width. */
    QWidget* passwordRules_ = nullptr;
    QPointer<QWidget> securityViewport_;
    void fitPasswordRules();


    /** @brief The bar that saves the profile. */
    synapsys::ui::SaveBar* profileBar_ = nullptr;

    /** @brief Direct messages while offline, as a switch on the Privacy page. */
    synapsys::ui::SettingsCard* dmCard_ = nullptr;
    synapsys::ui::SettingsRow* dmRow_ = nullptr;
    synapsys::ui::SettingsRow* shareContactRow_ = nullptr;
    QPushButton* shareContactButton_ = nullptr;
    synapsys::ui::SettingsRow* verifiedOnlyRow_ = nullptr;
    ToggleSwitch* verifiedOnlySwitch_ = nullptr;
    ToggleSwitch* dmSwitch_ = nullptr;

    /** @brief Requests from other servers (17g-2, board PlexusRequest): who on linked servers may write first. */
    synapsys::ui::SettingsCard* plexusCard_ = nullptr;
    QRadioButton* plexusLinked_ = nullptr;
    QRadioButton* plexusFriends_ = nullptr;
    QRadioButton* plexusOff_ = nullptr;
    synapsys::ui::SettingsRow* plexusLinkedRow_ = nullptr;
    synapsys::ui::SettingsRow* plexusFriendsRow_ = nullptr;
    synapsys::ui::SettingsRow* plexusOffRow_ = nullptr;
    QLabel* plexusNote_ = nullptr;
    QWidget* plexusBlocked_ = nullptr;
    QLabel* plexusBlockedHeading_ = nullptr;
    QVBoxLayout* plexusBlockedRows_ = nullptr;

    /** @brief Fills the account-deletion group; the owner is told why it is closed to them. */
    void refreshDeleteAccountGroup();

    /** @brief Owns theme discovery and application. */
    synapsys::theme::ThemeManager* themeManager_;

    /** @brief Owns language discovery and application. */
    synapsys::i18n::TranslationManager* translationManager_;

    QWidget*   displayContent_    = nullptr;
    synapsys::ui::SettingsCard* appearanceGroup_ = nullptr;
    synapsys::ui::SettingsCard* dateTimeGroup_ = nullptr;
    synapsys::ui::SettingsRow* themeLabel_ = nullptr;
    synapsys::ui::SettingsRow* languageLabel_ = nullptr;
    synapsys::ui::SettingsRow* dateLabel_ = nullptr;
    synapsys::ui::SettingsRow* timeLabel_ = nullptr;
    QComboBox* themeBox_          = nullptr;
    QComboBox* languageBox_       = nullptr;
    QComboBox* switcherBox_       = nullptr;   ///< Server column, or the header's menu.
    synapsys::ui::SettingsRow* switcherLabel_ = nullptr;
    QComboBox* dateBox_           = nullptr;
    QComboBox* timeBox_           = nullptr;
    QLabel*    displayPreview_    = nullptr;
    QLabel*    displayNote_       = nullptr;
    QWidget*   chatContent_       = nullptr;
    synapsys::ui::NotificationsSection* notifications_ = nullptr;
    int notificationsSection_ = -1;
    synapsys::ui::VoiceSection* voice_ = nullptr;
    int voiceSection_ = -1;

    synapsys::ui::SettingsCard* wallpaperGroup_ = nullptr;
    QPushButton* wallpaperChoose_ = nullptr;
    QPushButton* wallpaperRemove_ = nullptr;
    synapsys::ui::SettingsRow* opacityLabel_ = nullptr;
    QLabel*    opacityValue_      = nullptr;
    synapsys::ui::SettingsRow* blurLabel_ = nullptr;
    QLabel*    blurValue_         = nullptr;
    QSlider*   opacitySlider_     = nullptr;
    QSlider*   blurSlider_        = nullptr;
    QLabel*    wallpaperNote_     = nullptr;

    /** @brief Enables the wallpaper's sliders only while there is one, and shows their values. */
    void refreshWallpaperControls();

    /** @brief The version, the licence and the components, in the About section. */
    QWidget*   aboutContent_      = nullptr;
    QLabel*    aboutText_         = nullptr;

    /** @brief The card the about text is in, and its button that copies the version. */
    synapsys::ui::SettingsCard* aboutCard_ = nullptr;
    QPushButton* copyVersionButton_ = nullptr;
    QPushButton* sourceButton_ = nullptr;
    QLabel* aboutName_ = nullptr;
    QLabel* aboutTagline_ = nullptr;

    /** @brief The sounds' credit: Cytoxic, their site, and their license. */
    synapsys::ui::SettingsCard* soundsCard_ = nullptr;
    synapsys::ui::SettingsRow* soundsRow_ = nullptr;
    QPushButton* cytoxicButton_ = nullptr;

    /** @brief What the app is built from, one row each, and the button that shows their full texts. */
    synapsys::ui::SettingsCard* thirdPartyCard_ = nullptr;
    QVector<synapsys::ui::SettingsRow*> componentRows_;
    QPushButton* licenseTextsButton_ = nullptr;

    /** @brief Builds the About section. */
    void addAboutSection();

    /** @brief Fills the About text, its links in the theme's link colour. */
    void refreshAboutText();

    synapsys::ui::SettingsCard* previewGroup_ = nullptr;
    ToggleSwitch* previewEnabled_ = nullptr;
    synapsys::ui::SettingsRow* previewRow_ = nullptr;

    /** @brief Refreshes the date and time example line. */
    void refreshDisplayPreview();

    /**
     * @brief Encodes a pixmap as base64 PNG, ready to send.
     * @param pixmap The image to encode.
     * @return The base64 text.
     */
    QString pixmapToBase64(const QPixmap& pixmap) const;
};
