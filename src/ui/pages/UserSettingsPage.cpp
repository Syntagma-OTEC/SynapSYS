#include "UserSettingsPage.h"

#include <QButtonGroup>
#include <QRadioButton>
#include "src/controllers/dm/PlexusUi.h"
#include "src/network/BlockedUsers.h"
#include "src/network/PlexusPeersStore.h"
#include "src/ui/Avatars.h"
#include "src/ui/PlainText.h"
#include "src/ui/pages/NotificationsSection.h"
#include "src/ui/pages/VoiceSection.h"
#include "src/ui/pages/PrivacySection.h"
#include "DisplayOptions.h"
#include "SettingsCard.h"
#include "DevicesCard.h"
#include "src/ui/Icons.h"
#include "src/network/SecureProtocol.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"
#include "ui_userSettingsPage.h"
#include "src/ui/components/elements/PasswordChecklist/PasswordChecklist.h"
#include "src/ui/pages/login/LoginFields.h"
#include "src/ui/components/dialogs/ImageCropDialog.h"
#include "src/ui/components/dialogs/CodePasswordDialog.h"
#include "src/ui/components/dialogs/DeleteAccountDialog.h"
#include "src/ui/components/dialogs/OwnCodeDialog.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/session/ClientSession.h"
#include "src/utils/AnimatedPicture.h"
#include "src/utils/AuthUtils.h"
#include "src/ui/components/elements/BusyOverlay/BusyOverlay.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"
#include "src/utils/PictureMovie.h"
#include "src/utils/DateTimeFormat.h"
#include "src/utils/LinkPreviewPrefs.h"
#include "src/theme/Wallpaper.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeManager.h"
#include "src/theme/ThemeColors.h"
#include "src/i18n/TranslationManager.h"
#include "src/ui/pages/LicenseTexts.h"

#include <QApplication>
#include <functional>
#include <memory>
#include <QClipboard>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QDesktopServices>
#include <QUrl>
#include <QFile>
#include <QGuiApplication>
#include <QSysInfo>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QLocale>
#include <QtConcurrent>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QHBoxLayout>
#include <QSlider>
#include <QTimer>
#include <QDebug>
#include <QGroupBox>
#include <QFormLayout>
#include <QLabel>
#include <QVBoxLayout>

using synapsys::ui::Overlay;
using synapsys::ui::askToConfirm;
using synapsys::ui::showNotice;

namespace {

}

namespace {
    /** @brief How wide a choice or slider at a settings row's right end is. */
    constexpr int kSettingsFieldWidth = 200;
    constexpr int kSliderLeast = 110;

    /** @brief Under this card width the password rules go in one column, under the fields' names too. */
    constexpr int kRulesTwoColumns = 680;

    constexpr int kCardGap = 12;
    constexpr int kCardPreviewWidth = 300;

    /** @brief The app's mark on About, and where its source is. */
    constexpr int kAppMarkSize = 44;
    constexpr char kSourceUrl[] = "https://git.syntagma.site/sashex/SynapSYS-Client";
    constexpr char kCytoxicUrl[] = "https://cytoxic.nl/";

    /** @brief The pictures' thumbnails on Profile: the avatar round, the banner a short band. */
    constexpr int kThumbHeight = 36;
    constexpr int kBannerThumbWidth = 96;
    constexpr qreal kBannerThumbRadius = 6;

    /**
     * @brief A picture cut to fill a thumbnail, its corners rounded; empty for none.
     * @param picture The picture.
     * @param size The thumbnail's size.
     * @param radius Its corners' radius.
     */
    QPixmap thumbnail(const QPixmap& picture, QSize size, qreal radius) {
        if (picture.isNull()) return QPixmap();

        const qreal ratio = qApp->devicePixelRatio();
        QPixmap out(size * ratio);
        out.setDevicePixelRatio(ratio);
        out.fill(Qt::transparent);

        // Filled edge to edge, the middle kept, as the card shows it.
        const QPixmap scaled = picture.scaled(size * ratio, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        QPainter painter(&out);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(QPointF(0, 0), QSizeF(size)), radius, radius);
        painter.setClipPath(clip);
        const QPointF from((scaled.width() / ratio - size.width()) / 2, (scaled.height() / ratio - size.height()) / 2);
        painter.drawPixmap(QPointF(-from.x(), -from.y()), scaled);
        return out;
    }

    /** @brief Between Profile's fields beside the card preview. */
    constexpr int kFieldGap = 14;

    /** @brief How wide a card's field names are: the column the password rules line up with. */
    constexpr int kFieldNameWidth = 160;

}

UserSettingsPage::UserSettingsPage(const User& user, SocketManager& socketManager,
                                   synapsys::session::ClientSession* session,
                                   synapsys::theme::ThemeManager* themeManager,
                                   synapsys::i18n::TranslationManager* translationManager,
                                   QWidget *parent)
    : SettingsPage(pageKey(), synapsys::ui::Scope::Session, parent)
    , ui(new Ui::UserSettingsPage)
    , form_(new QWidget(this))
    , currentUser(user)
    , socketManager(socketManager)
    , session_(session)
    , themeManager_(themeManager)
    , translationManager_(translationManager) {
    // The form holds the profile and security sections; they move into the
    // page's list below, and the form stays behind, empty.
    ui->setupUi(form_);
    form_->hide();

    // The picture the server holds is base64, not a file; decoded through
    // the one strict decoder, like every picture from the roster.
    if (!currentUser.profilePicture().isEmpty()) {
        const QByteArray bytes = QByteArray::fromBase64(currentUser.profilePicture().toLatin1());
        const QImage decoded = AvatarCache::decodeUntrusted(bytes);
        if (!decoded.isNull()) profilePicture = QPixmap::fromImage(decoded);
        // Played in the preview as it is everywhere else.
        if (!decoded.isNull() && PictureMovie::playable(bytes)) avatarGif_ = bytes;
    }

    preparing_ = new BusyOverlay(this);

    // The form gives a field whose line wraps the height it has at another width: held to its own,
    // the button and the line under it are not drawn over each other.
    ui->pictureField->installEventFilter(this);
    ui->bannerField->installEventFilter(this);

    connect(ui->changePicButton, &QPushButton::clicked,
            this, &UserSettingsPage::onChangePictureButtonClicked);

    connect(ui->saveProfileButton, &QPushButton::clicked,
            this, &UserSettingsPage::onSaveProfileButtonClicked);

    connect(ui->savePasswordButton, &QPushButton::clicked,
            this, &UserSettingsPage::onSavePasswordButtonClicked);

    // A save whose connection ended gets no answer: not left waiting for one.
    connect(&socketManager, &SocketManager::connectionEnded, this, [this] {
        pendingSave_ = PendingSave::None;
        bannerLater_.clear();
        updateSaveButtons();
    });

    // Said where it was asked, beside the button: a dialog for every save
    // is one more thing to dismiss.
    auto savedNote = [this](QHBoxLayout* row) {
        auto* note = new QLabel(this);
        note->setObjectName("memberNote");
        note->hide();
        row->insertWidget(1, note);
        return note;
    };
    profileSaved_  = savedNote(ui->passwordActions);
    passwordSaved_ = savedNote(ui->passwordActions);

    savedTimer_ = new QTimer(this);
    savedTimer_->setSingleShot(true);
    savedTimer_->setInterval(4000);
    connect(savedTimer_, &QTimer::timeout, this, [this] {
        profileSaved_->hide();
        passwordSaved_->hide();
    });

    ui->dmMailboxCheckBox->setChecked(currentUser.dmMailboxEnabled());
    connect(ui->dmMailboxCheckBox, &QCheckBox::toggled, this, &UserSettingsPage::onDmMailboxToggled);

    connect(ui->regenerateBackupCodesButton, &QPushButton::clicked,
            this, &UserSettingsPage::onRegenerateBackupCodesClicked);
    connect(ui->regenerateRecoveryPhraseButton, &QPushButton::clicked,
            this, &UserSettingsPage::onRegenerateRecoveryPhraseClicked);
    connect(ui->deleteAccountButton, &QPushButton::clicked,
            this, &UserSettingsPage::onDeleteAccountClicked);
    refreshDeleteAccountGroup();

    addMemberCardRows();

    // What a new password has to be, under the fields it is typed in.
    synapsys::ui::login::addRevealToggle(ui->newPasswordLineEdit);
    passwordChecklist_ = new PasswordChecklist(ui->newPasswordLineEdit, ui->confirmPasswordLineEdit, this);
    passwordChecklist_->setUsername(currentUser.username());
    ui->formLayoutSecurity->insertRow(3, QString(), passwordChecklist_);

    // Every field exists now: the cards are built from them.
    addFormCards();
    addDeviceSections();
    addAboutSection();
    seedPreview();
    updateProfilePicturePreview();

    // What belongs to the account, then what belongs to this device.
    userHeading_     = addHeading(tr("label.navUserSettings"));
    profileSection_  = addSection(ui->profileSection, tr("label.tabProfile"), QStringLiteral("user"));
    securitySection_ = addSection(ui->securitySection, tr("label.tabSecurity"), QStringLiteral("lock"));
    privacy_         = new synapsys::ui::PrivacySection(this);
    privacySection_  = addSection(privacy_, tr("label.tabPrivacy"), QStringLiteral("shield"));
    appHeading_      = addHeading(tr("label.navAppSettings"));
    displaySection_  = addSection(displayContent_, tr("label.tabDisplay"), QStringLiteral("image"));
    chatSection_     = addSection(chatContent_, tr("label.tabChat"), QStringLiteral("dm"));
    notifications_   = new synapsys::ui::NotificationsSection(this);
    notificationsSection_ = addSection(notifications_, tr("label.tabNotifications"), QStringLiteral("bell"));
    voice_           = new synapsys::ui::VoiceSection(this);
    voiceSection_    = addSection(voice_, tr("label.tabVoice"), QStringLiteral("mic"));
    aboutSection_    = addSection(aboutContent_, tr("label.tabAbout"), QStringLiteral("info"));

    // The password rules follow the width Security's scroll area has.
    for (QObject* up = ui->securitySection->parent(); up; up = up->parent()) {
        if (auto* area = qobject_cast<QScrollArea*>(up)) {
            securityViewport_ = area->viewport();
            securityViewport_->installEventFilter(this);
            break;
        }
    }
    fitPasswordRules();

    // Whether direct messages wait for you while you are away belongs with who can reach you; then who on
    // other servers may (17g-2), under it.
    privacy_->insertCard(plexusCard_);
    privacy_->insertCard(dmCard_);

    // The account's Apoptosis Code, as the server last said, and the ways to change it.
    privacy_->setApoptosis(socketManager.apoptosisState(), socketManager.apoptosisArmed());
    connect(&socketManager, &SocketManager::apoptosisStateChanged, this, [this](const QJsonObject& state) {
        privacy_->setApoptosis(state, this->socketManager.apoptosisArmed());
    });
    connect(privacy_, &synapsys::ui::PrivacySection::ownCodeRequested, this, &UserSettingsPage::chooseOwnApoptosisCode);
    connect(privacy_, &synapsys::ui::PrivacySection::newCodeRequested, this, [this] {
        CodePasswordDialog dialog(CodePasswordDialog::Change::NewCode, this->socketManager, this);
        if (dialog.exec() == QDialog::Accepted)
            showNotice(this, QMessageBox::Information, tr("label.apoptosisSetTitle"), tr("label.apoptosisSetBody"));
    });
    connect(privacy_, &synapsys::ui::PrivacySection::removeExtraRequested, this, [this] {
        CodePasswordDialog dialog(CodePasswordDialog::Change::RemoveExtra, this->socketManager, this);
        dialog.exec();
    });
    refreshIntros();


    addSeparator();
    disconnectButton_ = addAction(tr("button.navDisconnect"), true);
    disconnectButton_->setIcon(synapsys::ui::tintedIcon(u"logout", QStringLiteral("danger")));
    connect(disconnectButton_, &QPushButton::clicked, this, &UserSettingsPage::disconnectRequested);

    ui->usernameLineEdit->setPlaceholderText(currentUser.username());

    connect(ui->usernameLineEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
        preview_->setUsername(text.trimmed().isEmpty() ? currentUser.username() : text.trimmed());
    });
    // The cards' headings and rows are worded in one place, the same as after a language switch.
    retranslate();
}

void UserSettingsPage::fitPasswordRules() {
    // Wide, the rules sit under the fields in two columns; narrow, in one, from the card's edge.
    // Judged by the room the section is given, which the rules' own width cannot hold open.
    const bool wide = securityViewport_ && securityViewport_->width() >= kRulesTwoColumns;
    passwordChecklist_->setColumns(wide ? 2 : 1);
    passwordRules_->layout()->setContentsMargins(wide ? 16 + kFieldNameWidth + 16 : 16, 10, 16, 14);
}

bool UserSettingsPage::eventFilter(QObject* watched, QEvent* event) {
    if (watched == securityViewport_ && event->type() == QEvent::Resize) fitPasswordRules();
    if ((watched == ui->pictureField || watched == ui->bannerField) && event->type() == QEvent::Resize) holdPictureFields();
    return SettingsPage::eventFilter(watched, event);
}

void UserSettingsPage::holdPictureFields() {
    for (QWidget* field : { ui->pictureField, ui->bannerField }) {
        const int height = field->heightForWidth(field->width());
        if (height > 0) field->setMinimumHeight(height);
    }
}

void UserSettingsPage::retranslate() {
    ui->retranslateUi(form_);
    refreshFormCards();
    refreshIntros();
    profileBar_->retranslate();
    retranslateSearch();

    changeBannerButton_->setText(tr("label.changeBannerButton"));
    removeBannerButton_->setText(tr("label.removeBannerButton"));
    removePictureButton_->setText(tr("label.removePictureButton"));
    bioEdit_->setPlaceholderText(tr("placeholder.bio"));
    bioCounter_->setText(tr("label.bioCounter").arg(bioEdit_->toPlainText().size()).arg(User::kBioMaxLength));
    statusLabel_->setText(tr("label.customStatus"));
    statusEdit_->setPlaceholderText(tr("placeholder.customStatus"));
    displayNameLabel_->setText(tr("label.displayName"));
    displayNameNote_->setText(tr("label.displayNameNote"));
    holdPictureFields();

    setHeadingText(userHeading_, tr("label.navUserSettings"));
    setHeadingText(appHeading_, tr("label.navAppSettings"));
    setSectionTitle(profileSection_, tr("label.tabProfile"));
    setSectionTitle(securitySection_, tr("label.tabSecurity"));
    setSectionTitle(privacySection_, tr("label.tabPrivacy"));
    privacy_->retranslate();
    setSectionTitle(displaySection_, tr("label.tabDisplay"));
    setSectionTitle(chatSection_, tr("label.tabChat"));
    setSectionTitle(notificationsSection_, tr("label.tabNotifications"));
    setSectionTitle(voiceSection_, tr("label.tabVoice"));
    setSectionTitle(aboutSection_, tr("label.tabAbout"));

    refreshAboutText();
    disconnectButton_->setText(tr("button.navDisconnect"));

    appearanceGroup_->setTitle(tr("label.groupAppearance"));
    dateTimeGroup_->setTitle(tr("label.groupDateTime"), tr("label.groupDateTimeHint"));
    themeLabel_->setText(tr("label.themeLabel"));
    switcherLabel_->setText(tr("label.serverSwitcher"), tr("label.serverSwitcherHint"));
    switcherBox_->setItemText(0, tr("option.serverColumn"));
    switcherBox_->setItemText(1, tr("option.headerMenu"));
    languageLabel_->setText(tr("label.languageLabel"), tr("label.languageHint"));

    wallpaperGroup_->setTitle(tr("label.groupWallpaper"));
    wallpaperChoose_->setText(tr("label.chooseWallpaperButton"));
    wallpaperRemove_->setText(tr("label.removeWallpaperButton"));
    opacityLabel_->setText(tr("label.panelOpacity"));
    blurLabel_->setText(tr("label.wallpaperBlur"));
    wallpaperNote_->setText(tr("label.wallpaperNote"));
    refreshWallpaperControls();

    dateLabel_->setText(tr("label.dateFormat"));
    timeLabel_->setText(tr("label.timeFormat"));
    timeBox_->setItemText(0, tr("label.time24h"));
    timeBox_->setItemText(1, tr("label.time12h"));
    displayNote_->setText(tr("label.displayDeviceOnly"));

    notifications_->retranslate();

    previewGroup_->setTitle(tr("label.groupLinkPreviews"));
    previewRow_->setText(tr("label.linkPreviewsEnabled"), tr("label.linkPreviewsNote"));


    refreshDisplayPreview();
    refreshDeleteAccountGroup();
    ui->usernameLineEdit->setPlaceholderText(currentUser.username());
}

void UserSettingsPage::refreshDeleteAccountGroup() {
    // Ownership moves only from the server console, and a server is never
    // left without an owner, so the owner's account is not deleted from here.
    const bool owner = session_ && session_->isOwner();
    ui->deleteAccountButton->setEnabled(!owner);
    ui->labelDeleteAccountInfo->setText(owner ? tr("label.deleteAccountOwnerInfo") : tr("label.deleteAccountInfo"));
    if (deleteRow_) deleteRow_->setText(tr("label.deleteAccountRow"), ui->labelDeleteAccountInfo->text());
}

void UserSettingsPage::seedPreview() {
    MemberCardView::Info info;
    info.userId       = static_cast<quint64>(currentUser.userId());
    info.username     = currentUser.username();
    info.displayName  = currentUser.displayName();
    info.avatarBase64 = currentUser.profilePicture();
    info.bannerHash   = currentUser.bannerHash();
    info.bio          = currentUser.bio();
    info.customStatus = currentUser.customStatus();
    info.roles        = currentUser.roles();
    info.createdAt    = currentUser.createdAt();
    info.mark         = PresenceAvatar::Mark::Online;

    preview_->setActionsEnabled(false);
    preview_->setInfo(info);
}

namespace {
    /** @brief The banner's shape, as the server stores it. */
    constexpr int kBannerWidth  = 600;
    constexpr int kBannerHeight = 240;

}

void UserSettingsPage::addMemberCardRows() {
    // The card itself is the preview, in its own column beside the form,
    // following every edit made there.
    preview_ = new MemberCardView(session_, this);
    ui->previewColumn->addWidget(preview_, 0, Qt::AlignTop);
    ui->previewColumn->addStretch(1);

    // The name shown instead of the username, above it: the first thing anyone sees.
    displayNameLabel_ = new QLabel(tr("label.displayName"), this);
    displayNameEdit_ = new QLineEdit(this);
    displayNameEdit_->setPlaceholderText(currentUser.username());
    displayNameEdit_->setMaxLength(User::kDisplayNameMaxLength);
    displayNameEdit_->setClearButtonEnabled(true);
    displayNameEdit_->setText(currentUser.displayName());

    displayNameNote_ = new QLabel(tr("label.displayNameNote"), this);
    displayNameNote_->setObjectName("memberNote");
    displayNameNote_->setWordWrap(true);

    auto* displayNameField = new QWidget(this);
    displayNameField->setObjectName("displayNameField");
    auto* displayNameColumn = new QVBoxLayout(displayNameField);
    displayNameColumn->setContentsMargins(0, 0, 0, 0);
    displayNameColumn->setSpacing(4);
    displayNameColumn->addWidget(displayNameEdit_);
    displayNameColumn->addWidget(displayNameNote_);
    ui->formIdentity->insertRow(0, displayNameLabel_, displayNameField);

    connect(displayNameEdit_, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (preview_) preview_->setDisplayName(text.simplified());
    });

    // The one line shown under the name everywhere a member is listed.
    statusLabel_ = new QLabel(tr("label.customStatus"), this);
    statusEdit_ = new QLineEdit(this);
    statusEdit_->setPlaceholderText(tr("placeholder.customStatus"));
    statusEdit_->setMaxLength(User::kStatusMaxLength);
    statusEdit_->setClearButtonEnabled(true);
    statusEdit_->setText(currentUser.customStatus());
    ui->formIdentity->addRow(statusLabel_, statusEdit_);
    connect(statusEdit_, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (preview_) preview_->setCustomStatus(text.simplified());
    });

    changeBannerButton_ = new QPushButton(tr("label.changeBannerButton"), this);
    removeBannerButton_ = new QPushButton(tr("label.removeBannerButton"), this);
    changeBannerButton_->setProperty("class", "secondary");
    removeBannerButton_->setProperty("class", "destructive");
    ui->changePicButton->setProperty("class", "secondary");
    ui->bannerButtonsLayout->addWidget(changeBannerButton_);
    ui->bannerButtonsLayout->addWidget(removeBannerButton_);
    ui->bannerButtonsLayout->addStretch(1);

    // The picture goes as the banner does: the one made of the initial stands for it, here and everywhere.
    removePictureButton_ = new QPushButton(tr("label.removePictureButton"), this);
    removePictureButton_->setProperty("class", "destructive");
    connect(removePictureButton_, &QPushButton::clicked, this, [this] {
        profilePicture = QPixmap();
        avatarGif_.clear();
        avatarCleared_ = true;
        avatarChanged_ = false;
        updateProfilePicturePreview();
        refreshProfileDirty();
    });

    connect(changeBannerButton_, &QPushButton::clicked, this, &UserSettingsPage::onChangeBannerClicked);
    connect(removeBannerButton_, &QPushButton::clicked, this, [this] {
        banner_ = QPixmap();
        bannerGif_.clear();
        bannerCleared_ = true;
        bannerChanged_ = false;
        updateBannerPreview();
        refreshProfileDirty();
    });

    // The banner already on the server, if the store has it.
    if (!currentUser.bannerHash().isEmpty()) {
        const QString stored = synapsys::utils::AvatarStore::instance().get(currentUser.bannerHash());
        if (!stored.isEmpty()) {
            const QByteArray bytes = QByteArray::fromBase64(stored.toLatin1());
            const QImage decoded = AvatarCache::decodeUntrusted(bytes);
            if (!decoded.isNull()) banner_ = QPixmap::fromImage(decoded);
            if (!decoded.isNull() && PictureMovie::playable(bytes)) bannerGif_ = bytes;
        }
    }
    removeBannerButton_->setEnabled(!banner_.isNull());

    bioEdit_ = new QPlainTextEdit(this);
    bioEdit_->setPlaceholderText(tr("placeholder.bio"));
    bioEdit_->setFixedHeight(72);

    // Fixed, not the text edit's own Expanding: an edit that may not grow
    // would otherwise still claim the page's spare height for its box, and
    // hand it to the counter underneath.
    bioEdit_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    bioEdit_->setPlainText(currentUser.bio());

    bioCounter_ = new QLabel(this);
    bioCounter_->setObjectName("memberNote");

    ui->bioLayout->addWidget(bioEdit_);
    ui->bioLayout->addWidget(bioCounter_, 0, Qt::AlignRight);

    auto refreshCounter = [this] {
        // Cut at the limit rather than refused later: the counter says why.
        QString text = bioEdit_->toPlainText();
        if (text.size() > User::kBioMaxLength) {
            text.truncate(User::kBioMaxLength);
            const QSignalBlocker hold(bioEdit_);
            bioEdit_->setPlainText(text);
            QTextCursor cursor = bioEdit_->textCursor();
            cursor.movePosition(QTextCursor::End);
            bioEdit_->setTextCursor(cursor);
        }
        bioCounter_->setText(tr("label.bioCounter").arg(text.size()).arg(User::kBioMaxLength));
        if (preview_) preview_->setBio(text.trimmed());
    };
    connect(bioEdit_, &QPlainTextEdit::textChanged, this, refreshCounter);
    refreshCounter();
}

void UserSettingsPage::updateBannerPreview() {
    // Removed: the preview drops back to the colour band, not to the old banner.
    if (bannerCleared_) {
        MemberCardView::Info info = preview_->info();
        info.bannerHash.clear();
        preview_->setInfo(info);
    }

    preview_->setBannerOverride(banner_, bannerGif_);
    removeBannerButton_->setEnabled(!banner_.isNull());
    if (bannerThumb_) bannerThumb_->setPixmap(thumbnail(banner_, bannerThumb_->size(), kBannerThumbRadius));
}

void UserSettingsPage::onChangeBannerClicked() {
    choosePicture(true);
}

void UserSettingsPage::choosePicture(bool banner) {
    namespace AP = synapsys::utils::AnimatedPicture;
    const QString filePath = QFileDialog::getOpenFileName(
        this, banner ? tr("label.selectBannerTitle") : tr("label.selectProfilePictureTitle"), QString(), tr("label.imagesFilter"));
    if (filePath.isEmpty()) return;

    // Held to the size the Pictures section names before anything reads it.
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        showNotice(this, QMessageBox::Warning, tr("label.invalidImageTitle"), tr("errorMsg.invalidImage"));
        return;
    }

    if (file.size() > AP::kMaxSourceBytes) {
        showNotice(this, QMessageBox::Warning, tr("label.pictureTooLargeTitle"), tr("errorMsg.pictureFileTooLarge"));
        return;
    }

    const QByteArray bytes = file.readAll();
    QPixmap selected;
    if (!selected.loadFromData(bytes)) {
        showNotice(this, QMessageBox::Warning, tr("label.invalidImageTitle"), tr("errorMsg.invalidImage"));
        return;
    }

    const bool animated = AP::isAnimation(bytes);

    // Cropped on the first frame; an animation then has every frame cropped the same.
    auto* crop = banner ? new ImageCropDialog(selected, QSize(kBannerWidth, kBannerHeight)) : new ImageCropDialog(selected);
    connect(crop, &QDialog::accepted, this, [this, crop, bytes, animated, banner] {
        const QPixmap still = crop->croppedPixmap();
        if (!animated) {
            setPicture(banner, still, QByteArray());
            return;
        }

        const QRectF area = crop->sourceRect();
        const QSize size = banner ? QSize(kBannerWidth, kBannerHeight) : QSize(256, 256);
        const qint64 limit = banner ? AP::kMaxBannerBytes : AP::kMaxAvatarBytes;

        preparing_->start(tr("label.preparingPicture"), 150);
        auto* watcher = new QFutureWatcher<AP::Result>(this);
        connect(watcher, &QFutureWatcher<AP::Result>::finished, this, [this, watcher, still, banner, limit] {
            const AP::Result made = watcher->result();
            watcher->deleteLater();
            preparing_->stop();

            const auto megabytes = [](qint64 b) { return QLocale().toString(b / (1024.0 * 1024.0), 'f', 1); };
            switch (made.error) {
                case AP::Error::None:
                    setPicture(banner, still, made.gif);
                    break;
                case AP::Error::TooLarge:
                    showNotice(this, QMessageBox::Warning, tr("label.pictureTooLargeTitle"),
                               tr("errorMsg.animatedTooLarge").arg(megabytes(made.bytes), megabytes(limit)));
                    break;
                case AP::Error::TooManyFrames:
                    showNotice(this, QMessageBox::Warning, tr("label.pictureTooLargeTitle"), tr("errorMsg.animatedTooLong"));
                    break;
                case AP::Error::Unreadable:
                    showNotice(this, QMessageBox::Warning, tr("label.invalidImageTitle"), tr("errorMsg.invalidImage"));
                    break;
            }
        });
        watcher->setFuture(QtConcurrent::run([bytes, area, size, limit] { return AP::make(bytes, area, size, limit); }));
    });
    Overlay::open(crop, this);
}

void UserSettingsPage::setPicture(bool banner, const QPixmap& still, const QByteArray& gif) {
    if (banner) {
        banner_ = still;
        bannerGif_ = gif;
        bannerChanged_ = true;
        bannerCleared_ = false;
        updateBannerPreview();
    } else {
        profilePicture = still;
        avatarGif_ = gif;
        avatarChanged_ = true;
        avatarCleared_ = false;
        updateProfilePicturePreview();
    }

    refreshProfileDirty();
}

void UserSettingsPage::addDeviceSections() {
    using synapsys::ui::SettingsCard;

    auto* display = new synapsys::ui::SettingsColumn(this);
    displayContent_ = display;

    // Appearance: the theme and the language, applied as they are picked.
    appearanceGroup_ = new SettingsCard(display);
    themeBox_ = new QComboBox(appearanceGroup_);
    themeBox_->setMinimumWidth(kSettingsFieldWidth);
    if (themeManager_) {
        // Theme names (built-in and user-defined alike) are shown as-is;
        // themes aren't translated.
        for (const synapsys::theme::ThemeInfo& theme : themeManager_->availableThemes()) {
            themeBox_->addItem(theme.displayName, theme.id);
            if (theme.id == themeManager_->currentThemeId()) themeBox_->setCurrentIndex(themeBox_->count() - 1);
        }
        connect(themeBox_, &QComboBox::currentIndexChanged, this, [this](int) {
            const QString id = themeBox_->currentData().toString();
            if (!id.isEmpty() && id != themeManager_->currentThemeId() && !themeManager_->applyTheme(id))
                qWarning() << "Failed to apply theme:" << id;
        });
    }

    languageBox_ = new QComboBox(appearanceGroup_);
    languageBox_->setMinimumWidth(kSettingsFieldWidth);
    if (translationManager_) {
        // Language names are shown in their own language ("Deutsch", not
        // "German") and aren't translated.
        for (const synapsys::i18n::LanguageInfo& lang : translationManager_->availableLanguages()) {
            languageBox_->addItem(lang.displayName, lang.code);
            if (lang.code == translationManager_->currentLanguage()) languageBox_->setCurrentIndex(languageBox_->count() - 1);
        }
        connect(languageBox_, &QComboBox::currentIndexChanged, this, [this](int) {
            const QString code = languageBox_->currentData().toString();
            if (!code.isEmpty() && code != translationManager_->currentLanguage() && !translationManager_->setLanguage(code))
                qWarning() << "Failed to apply language:" << code;
        });
    }

    // Where the saved servers are switched between, next to the theme: it changes how the window looks.
    using synapsys::theme::DisplayPrefs;
    switcherBox_ = new QComboBox(appearanceGroup_);
    switcherBox_->setMinimumWidth(kSettingsFieldWidth);
    switcherBox_->addItem(QString(), int(DisplayPrefs::ServerSwitcher::Column));
    switcherBox_->addItem(QString(), int(DisplayPrefs::ServerSwitcher::Header));
    switcherBox_->setCurrentIndex(DisplayPrefs::instance().serverSwitcher() == DisplayPrefs::ServerSwitcher::Column ? 0 : 1);
    connect(switcherBox_, &QComboBox::currentIndexChanged, this, [this](int) {
        DisplayPrefs::instance().setServerSwitcher(DisplayPrefs::ServerSwitcher(switcherBox_->currentData().toInt()));
    });

    themeLabel_ = appearanceGroup_->addRow(themeBox_);
    switcherLabel_ = appearanceGroup_->addRow(switcherBox_);
    languageLabel_ = appearanceGroup_->addRow(languageBox_);
    display->addCard(appearanceGroup_);

    // Scale, messages and motion, each kept as it is changed.
    display->addCard(new synapsys::ui::DisplayOptions(display));

    // Wallpaper: an optional picture behind the chat, the panels see-through over it.
    auto& wallpaper = synapsys::theme::Wallpaper::instance();
    wallpaperGroup_ = new SettingsCard(display);
    wallpaperChoose_ = new QPushButton(wallpaperGroup_);
    wallpaperChoose_->setProperty("class", "secondary");
    wallpaperRemove_ = new QPushButton(wallpaperGroup_);
    wallpaperRemove_->setProperty("class", "destructive");
    wallpaperGroup_->addHeaderWidget(wallpaperChoose_);
    wallpaperGroup_->addHeaderWidget(wallpaperRemove_);

    opacitySlider_ = new QSlider(Qt::Horizontal, wallpaperGroup_);
    opacitySlider_->setRange(synapsys::theme::Wallpaper::kMinOpacity, 100);
    opacitySlider_->setValue(wallpaper.opacity());
    blurSlider_ = new QSlider(Qt::Horizontal, wallpaperGroup_);
    blurSlider_->setRange(0, synapsys::theme::Wallpaper::kMaxBlur);
    blurSlider_->setValue(wallpaper.blur());
    opacityValue_ = new QLabel(wallpaperGroup_);
    blurValue_ = new QLabel(wallpaperGroup_);
    for (QLabel* v : { opacityValue_, blurValue_ }) {
        v->setMinimumWidth(QFontMetrics(v->font()).horizontalAdvance(QStringLiteral("100 %")) + 4);
        v->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }

    // A slider with its value after it, as one control at the row's right end.
    auto sliderControl = [this](QSlider* slider, QLabel* value) {
        auto* control = new QWidget(wallpaperGroup_);
        auto* row = new QHBoxLayout(control);
        row->setContentsMargins(0, 0, 0, 0);
        slider->setMinimumWidth(kSliderLeast);
        slider->setMaximumWidth(kSettingsFieldWidth);
        row->addWidget(slider);
        row->addWidget(value);
        return control;
    };
    opacityLabel_ = wallpaperGroup_->addRow(sliderControl(opacitySlider_, opacityValue_));
    blurLabel_ = wallpaperGroup_->addRow(sliderControl(blurSlider_, blurValue_));
    wallpaperNote_ = wallpaperGroup_->addNote(QString());
    display->addCard(wallpaperGroup_);

    connect(wallpaperChoose_, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("label.selectWallpaperTitle"), QString(), tr("label.imagesFilter"));
        if (path.isEmpty()) return;
        if (!synapsys::theme::Wallpaper::instance().setImage(path))
            showNotice(this, QMessageBox::Warning, tr("label.invalidImageTitle"), tr("errorMsg.invalidImage"));
        refreshWallpaperControls();
    });
    connect(wallpaperRemove_, &QPushButton::clicked, this, [this] {
        synapsys::theme::Wallpaper::instance().clear();
        refreshWallpaperControls();
    });

    // Live: the chat changes as the slider moves, and shows it once the page is closed.
    connect(opacitySlider_, &QSlider::valueChanged, this, [this](int v) {
        synapsys::theme::Wallpaper::instance().setOpacity(v);
        refreshWallpaperControls();
    });
    connect(blurSlider_, &QSlider::valueChanged, this, [this](int v) {
        synapsys::theme::Wallpaper::instance().setBlur(v);
        refreshWallpaperControls();
    });
    refreshWallpaperControls();

    // Chat: link previews, and how dates and times are written.
    auto* chat = new synapsys::ui::SettingsColumn(this);
    chatContent_ = chat;

    // Link previews: fetched by this device for the links it sends, never by readers.
    namespace PreviewPrefs = synapsys::utils::LinkPreviewPrefs;
    previewGroup_ = new SettingsCard(chatContent_);
    previewEnabled_ = new ToggleSwitch(previewGroup_);
    previewEnabled_->setChecked(PreviewPrefs::enabled());
    previewRow_ = previewGroup_->addRow(previewEnabled_);
    connect(previewEnabled_, &QAbstractButton::toggled, this, [](bool on) { PreviewPrefs::setEnabled(on); });
    chat->addCard(previewGroup_);

    // Date and time: each choice shows today in that style, which says more than a pattern.
    dateTimeGroup_ = new SettingsCard(chatContent_);
    DateTimeFormat& fmt = DateTimeFormat::instance();
    using DS = DateTimeFormat::DateStyle;
    using TS = DateTimeFormat::TimeStyle;
    const QDate today = QDate::currentDate();

    dateBox_ = new QComboBox(dateTimeGroup_);
    dateBox_->setMinimumWidth(kSettingsFieldWidth);
    const QVector<QPair<DS, QString>> dates = {
        { DS::DayMonthYearDots,    QStringLiteral("DD.MM.YYYY") },
        { DS::DayMonthYearSlashes, QStringLiteral("DD/MM/YYYY") },
        { DS::MonthDayYearSlashes, QStringLiteral("MM/DD/YYYY") },
        { DS::YearMonthDay,        QStringLiteral("YYYY-MM-DD") },
    };
    for (const auto& [style, pattern] : dates) {
        dateBox_->addItem(DateTimeFormat::formatDate(today, style) + QStringLiteral("  (") + pattern + QLatin1Char(')'),
                          static_cast<int>(style));
        if (style == fmt.dateStyle()) dateBox_->setCurrentIndex(dateBox_->count() - 1);
    }

    timeBox_ = new QComboBox(dateTimeGroup_);
    timeBox_->setMinimumWidth(kSettingsFieldWidth);
    timeBox_->addItem(tr("label.time24h"), static_cast<int>(TS::TwentyFourHour));
    timeBox_->addItem(tr("label.time12h"), static_cast<int>(TS::TwelveHour));
    timeBox_->setCurrentIndex(fmt.timeStyle() == TS::TwelveHour ? 1 : 0);

    dateLabel_ = dateTimeGroup_->addRow(dateBox_);
    timeLabel_ = dateTimeGroup_->addRow(timeBox_);

    displayPreview_ = new QLabel(dateTimeGroup_);
    displayPreview_->setObjectName(QStringLiteral("displayPreview"));
    displayPreview_->setWordWrap(true);
    displayPreview_->setContentsMargins(16, 10, 16, 0);
    dateTimeGroup_->addBlock(displayPreview_);
    displayNote_ = dateTimeGroup_->addNote(QString());
    chat->addCard(dateTimeGroup_);

    refreshDisplayPreview();
    connect(dateBox_, &QComboBox::currentIndexChanged, this, [this](int) {
        DateTimeFormat::instance().setDateStyle(static_cast<DateTimeFormat::DateStyle>(dateBox_->currentData().toInt()));
        refreshDisplayPreview();
    });
    connect(timeBox_, &QComboBox::currentIndexChanged, this, [this](int) {
        DateTimeFormat::instance().setTimeStyle(static_cast<DateTimeFormat::TimeStyle>(timeBox_->currentData().toInt()));
        refreshDisplayPreview();
    });
}

void UserSettingsPage::addAboutSection() {
    using synapsys::ui::SettingsCard;

    auto* about = new synapsys::ui::SettingsColumn(this);
    aboutContent_ = about;

    // The app: its mark, name and version, the license, and where its source is.
    aboutCard_ = new SettingsCard(aboutContent_);
    auto* app = new QVBoxLayout;
    app->setSpacing(10);

    auto* head = new QHBoxLayout;
    head->setSpacing(12);
    auto* mark = new QLabel(aboutCard_);
    mark->setPixmap(QIcon(QStringLiteral(":/style/assets/icon.png")).pixmap(kAppMarkSize, kAppMarkSize));
    mark->setFixedSize(kAppMarkSize, kAppMarkSize);
    auto* names = new QVBoxLayout;
    names->setSpacing(0);
    aboutName_ = new QLabel(aboutCard_);
    aboutName_->setObjectName("aboutName");
    aboutTagline_ = new QLabel(aboutCard_);
    aboutTagline_->setObjectName("settingsRowHint");
    names->addWidget(aboutName_);
    names->addWidget(aboutTagline_);
    head->addWidget(mark);
    head->addLayout(names, 1);
    app->addLayout(head);

    aboutText_ = new QLabel(aboutCard_);
    aboutText_->setObjectName("settingsRowHint");
    aboutText_->setTextFormat(Qt::RichText);
    aboutText_->setWordWrap(true);
    aboutText_->setOpenExternalLinks(true);
    aboutText_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    app->addWidget(aboutText_);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    sourceButton_ = new QPushButton(aboutCard_);
    sourceButton_->setProperty("class", "secondary");
    copyVersionButton_ = new QPushButton(aboutCard_);
    copyVersionButton_->setProperty("class", "secondary");
    buttons->addWidget(sourceButton_);
    buttons->addWidget(copyVersionButton_);
    buttons->addStretch(1);
    app->addLayout(buttons);
    aboutCard_->addBlock(app, false)->layout()->setContentsMargins(16, 16, 16, 16);
    aboutCard_->addWrappingRow(buttons);
    about->addCard(aboutCard_);

    connect(sourceButton_, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kSourceUrl))); });
    connect(copyVersionButton_, &QPushButton::clicked, this, [] {
        QGuiApplication::clipboard()->setText(QStringLiteral("SynapSYS Client %1 · protocol %2 · Qt %3 · %4")
            .arg(QStringLiteral(SYNAPSYS_VERSION)).arg(int(synapsys::network::kProtocolVersion))
            .arg(QString::fromLatin1(qVersion()), QSysInfo::prettyProductName()));
    });

    // The sounds, by Cytoxic, under their own license.
    soundsCard_ = new SettingsCard(aboutContent_);
    cytoxicButton_ = new QPushButton(QStringLiteral("cytoxic.nl"), soundsCard_);
    cytoxicButton_->setProperty("class", "secondary");
    cytoxicButton_->setCursor(Qt::PointingHandCursor);
    soundsRow_ = soundsCard_->addRow(cytoxicButton_);
    about->addCard(soundsCard_);
    connect(cytoxicButton_, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kCytoxicUrl))); });

    // What it is built from, one row each, and their full texts.
    thirdPartyCard_ = new SettingsCard(aboutContent_);
    licenseTextsButton_ = new QPushButton(thirdPartyCard_);
    licenseTextsButton_->setProperty("class", "secondary");
    licenseTextsButton_->setCursor(Qt::PointingHandCursor);
    thirdPartyCard_->addHeaderWidget(licenseTextsButton_);
    for (int i = 0; i < synapsys::ui::licenses::thirdParty().size(); ++i) componentRows_.append(thirdPartyCard_->addRow(nullptr));
    about->addCard(thirdPartyCard_);
    connect(licenseTextsButton_, &QPushButton::clicked, this, [this] {
        synapsys::ui::Overlay::open(new synapsys::ui::LicenseTextsDialog, window());
    });

    refreshAboutText();
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed,
            this, &UserSettingsPage::refreshAboutText);
}

void UserSettingsPage::refreshAboutText() {
    // A label draws links in the palette's blue, which no theme sets; the
    // colour goes into the text instead.
    const QString link = synapsys::theme::ThemeColors::instance().color("link").name();
    QString text = tr("label.aboutLicense");
    text.replace(QStringLiteral("<a "), QStringLiteral("<a style=\"color:%1\" ").arg(link));
    aboutText_->setText(text);

    aboutName_->setText(tr("label.aboutName").arg(QStringLiteral(SYNAPSYS_VERSION)));
    aboutTagline_->setText(tr("label.aboutTagline").arg(int(synapsys::network::kProtocolVersion)));
    sourceButton_->setText(tr("button.sourceCode"));
    copyVersionButton_->setText(tr("button.copyVersionInfo"));

    soundsCard_->setTitle(tr("label.groupSoundCredits"));
    soundsRow_->setText(tr("label.soundsByCytoxic"), tr("label.soundsCreditHint"));

    thirdPartyCard_->setTitle(tr("label.groupThirdParty"), tr("label.groupThirdPartyHint"));
    licenseTextsButton_->setText(tr("button.showLicenseTexts"));
    const QVector<synapsys::ui::licenses::Component> components = synapsys::ui::licenses::thirdParty();
    for (int i = 0; i < componentRows_.size(); ++i) componentRows_.at(i)->setText(components.at(i).name, components.at(i).license);
}

void UserSettingsPage::refreshWallpaperControls() {
    const auto& wallpaper = synapsys::theme::Wallpaper::instance();
    const bool on = wallpaper.enabled();
    wallpaperRemove_->setEnabled(on);
    for (QWidget* w : std::initializer_list<QWidget*>{ opacityLabel_, opacitySlider_, opacityValue_, blurLabel_, blurSlider_, blurValue_ })
        w->setEnabled(on);
    opacityValue_->setText(tr("label.percentValue").arg(wallpaper.opacity()));
    blurValue_->setText(wallpaper.blur() == 0 ? tr("label.blurOff") : tr("label.pixelValue").arg(wallpaper.blur()));
}

void UserSettingsPage::refreshDisplayPreview() {
    const DateTimeFormat& f = DateTimeFormat::instance();
    const QDateTime now = QDateTime::currentDateTime();
    displayPreview_->setText(tr("label.displayPreview").arg(
        f.daySeparator(now.date().addDays(-3)),
        f.messageTimestamp(now.addDays(-3)),
        f.messageTimestamp(now)));
}

UserSettingsPage::~UserSettingsPage() {
    delete ui;
}

void UserSettingsPage::onUpdateSucceeded() {
    const PendingSave saved = pendingSave_;
    pendingSave_ = PendingSave::None;
    updateSaveButtons();
    if (saved == PendingSave::None) return;

    if (saved == PendingSave::Profile) {
        // The rest is in; the banner held back follows on its own.
        if (!bannerLater_.isEmpty()) {
            const QString banner = bannerLater_;
            bannerLater_.clear();
            pendingSave_ = PendingSave::Profile;
            updateSaveButtons();
            socketManager.sendUpdateProfile(QString::number(currentUser.userId()), QString(), QString(), QString(),
                                            QString(), QString(), std::nullopt, banner, false, std::nullopt);
            return;
        }

        avatarChanged_ = false;
        avatarCleared_ = false;
        bannerChanged_ = false;
        bannerCleared_ = false;
        takeProfileBaseline();
    }

    QLabel* note = saved == PendingSave::Profile ? profileSaved_ : passwordSaved_;
    (saved == PendingSave::Profile ? passwordSaved_ : profileSaved_)->hide();
    note->setText(tr("label.savedNote"));
    note->show();
    savedTimer_->start();

    // Changed, so not left in the fields; setText rather than clear(), so
    // undo has nothing to bring back either.
    if (saved == PendingSave::Password) {
        ui->currentPasswordLineEdit->setText(QString());
        ui->newPasswordLineEdit->setText(QString());
        ui->confirmPasswordLineEdit->setText(QString());
    }
}

void UserSettingsPage::onUpdateFailed() {
    pendingSave_ = PendingSave::None;
    bannerLater_.clear();
    updateSaveButtons();
}

void UserSettingsPage::updateSaveButtons() {
    const bool free = pendingSave_ == PendingSave::None && !passwordDeriving_;
    // One change of the local key at a time: a password change makes one too.
    ui->savePasswordButton->setEnabled(free && !replacingKeys_);
    if (replaceKeysButton_) replaceKeysButton_->setEnabled(!replacingKeys_ && pendingSave_ != PendingSave::Password && !passwordDeriving_);
    ui->saveProfileButton->setEnabled(free);
    if (profileBar_) profileBar_->setSaveEnabled(free);
}

void UserSettingsPage::onChangePictureButtonClicked() {
    // Cancelled, the picture stays whatever it was.
    choosePicture(false);
}

void UserSettingsPage::updateProfilePicturePreview() {
    // Removed: the card drops back to the one made of the initial, not to the old picture.
    if (preview_ && avatarCleared_) {
        MemberCardView::Info info = preview_->info();
        info.avatarBase64.clear();
        preview_->setInfo(info);
    }

    if (preview_) preview_->setAvatarOverride(profilePicture, avatarGif_);
    if (avatarThumb_)
        avatarThumb_->setPixmap(profilePicture.isNull()
            ? synapsys::ui::avatar::initials(currentUser.username(), kThumbHeight, avatarThumb_->devicePixelRatioF())
            : thumbnail(profilePicture, avatarThumb_->size(), kThumbHeight / 2.0));
    if (removePictureButton_) removePictureButton_->setEnabled(!profilePicture.isNull());
}

QString UserSettingsPage::pixmapToBase64(const QPixmap& pixmap) const {
    if (pixmap.isNull()) {
        return QString();
    }

    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);

    // Capped: this image used to be copied verbatim into every roster broadcast,
    // so an un-resized photo cost every client a megabyte per presence change.
    static constexpr int kMaxAvatarPx = 256;
    const QPixmap scaled =
        (pixmap.width() > kMaxAvatarPx || pixmap.height() > kMaxAvatarPx)
            ? pixmap.scaled(kMaxAvatarPx, kMaxAvatarPx,
                            Qt::KeepAspectRatio, Qt::SmoothTransformation)
            : pixmap;

    scaled.save(&buffer, "PNG");
    return QString::fromLatin1(bytes.toBase64());
}

void UserSettingsPage::onSaveProfileButtonClicked() {
    // One save at a time; see updateSaveButtons().
    if (pendingSave_ != PendingSave::None || passwordDeriving_ || !socketManager.isConnected()) return;

    QString username = ui->usernameLineEdit->text();
    if (username.isEmpty()) {
        username = currentUser.username();
    }

    QString userId = QString::number(currentUser.userId());
    // Only a picture chosen since the last save: sending the one held again
    // would make an animated avatar its first frame. A still one goes as
    // the cropped, in-memory pixmap, not the uncropped file on disk.
    QString base64Image;
    if (avatarChanged_)
        base64Image = avatarGif_.isEmpty() ? pixmapToBase64(profilePicture) : QString::fromLatin1(avatarGif_.toBase64());

    // The banner goes as the PNG it was cropped to, or the GIF made of it;
    // the server bounds it again.
    QString bannerBase64;
    if (bannerChanged_ && !banner_.isNull()) {
        if (!bannerGif_.isEmpty()) {
            bannerBase64 = QString::fromLatin1(bannerGif_.toBase64());
        } else {
            QByteArray bytes;
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::WriteOnly);
            banner_.save(&buffer, "PNG");
            bannerBase64 = QString::fromLatin1(bytes.toBase64());
        }
    }

    // A request carries so much: an animated avatar and banner together go
    // as two, the banner once the rest is saved.
    static constexpr qsizetype kOneRequest = 3 * 1024 * 1024;
    bannerLater_.clear();
    if (base64Image.size() + bannerBase64.size() > kOneRequest) {
        bannerLater_ = bannerBase64;
        bannerBase64.clear();
    }

    const QString bio = bioEdit_->toPlainText().trimmed();
    const std::optional<QString> bioChange = bio != currentUser.bio() ? std::optional<QString>(bio) : std::nullopt;
    const QString status = statusEdit_->text().simplified();
    const std::optional<QString> statusChange =
        status != currentUser.customStatus() ? std::optional<QString>(status) : std::nullopt;
    const QString displayName = displayNameEdit_->text().simplified();
    const std::optional<QString> displayNameChange =
        displayName != currentUser.displayName() ? std::optional<QString>(displayName) : std::nullopt;

    pendingSave_ = PendingSave::Profile;
    updateSaveButtons();
    socketManager.sendUpdateProfile(
        userId,
        username,
        "", "", "",
        base64Image,
        bioChange,
        bannerBase64,
        bannerCleared_,
        statusChange,
        displayNameChange,
        avatarCleared_
    );
}

void UserSettingsPage::onSavePasswordButtonClicked() {
    if (pendingSave_ != PendingSave::None || passwordDeriving_ || replacingKeys_) return;

    // Exactly as typed, as the login takes it: a password is not trimmed
    // in one place and not in another.
    const QString current = ui->currentPasswordLineEdit->text();
    const QString next    = ui->newPasswordLineEdit->text();
    const QString confirm = ui->confirmPasswordLineEdit->text();

    if (current.trimmed().isEmpty() || next.trimmed().isEmpty() || confirm.isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("label.missingInfoTitle"), tr("errorMsg.missingPasswordFields"));
        return;
    }

    if (next != confirm) {
        showNotice(this, QMessageBox::Warning, tr("label.validationFailedTitle"), tr("errorMsg.passwordMismatch"));
        return;
    }

    if (!passwordChecklist_->satisfied()) {
        showNotice(this, QMessageBox::Warning, tr("label.passwordWeakTitle"), tr("errorMsg.passwordWeak"));
        return;
    }

    // The vault is sealed under the domain-separated storage secret, not the
    // credential the server sees, which is derived on a worker (Argon2id).
    const QString oldSecret = storageSecretFor(current);
    const QString newSecret = storageSecretFor(next);
    passwordDeriving_ = true;
    updateSaveButtons();

    socketManager.credentialsFor({ current, next }, this, [this, oldSecret, newSecret](const QStringList& hashes) {
        passwordDeriving_ = false;
        updateSaveButtons();
        if (hashes.size() != 2 || hashes.at(0).isEmpty() || hashes.at(1).isEmpty()) {
            showNotice(this, QMessageBox::Warning, tr("label.validationFailedTitle"), tr("errorMsg.credentialUnavailable"));
            return;
        }

        // Not sent on a connection that is gone: nothing would answer.
        if (!socketManager.isConnected()) return;

        pendingSave_ = PendingSave::Password;
        updateSaveButtons();
        socketManager.sendUpdateProfile(QString::number(currentUser.userId()), "", hashes.at(0), hashes.at(1), "", "");
        emit passwordChangeSubmitted(oldSecret, newSecret);
    });
}

void UserSettingsPage::chooseOwnApoptosisCode() {
    OwnCodeDialog dialog(currentUser.username(), this);
    if (dialog.exec() != QDialog::Accepted) return;

    // Answered once: the notice says how it went.
    auto answered = std::make_shared<QMetaObject::Connection>();
    *answered = connect(&socketManager, &SocketManager::apoptosisAnswered, this, [this, answered](bool ok, const QString& error) {
        disconnect(*answered);
        if (ok) showNotice(this, QMessageBox::Information, tr("label.apoptosisSetTitle"), tr("label.apoptosisSetBody"));
        else showNotice(this, QMessageBox::Warning, tr("label.apoptosisFailedTitle"), error);
    });
    socketManager.sendApoptosisSet(dialog.password(), dialog.code(), true);
}

void UserSettingsPage::onRegenerateBackupCodesClicked() {
    const QString current = ui->currentPasswordLineEdit->text();
    if (current.trimmed().isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("label.missingInfoTitle"), tr("errorMsg.currentPasswordRequired"));
        return;
    }

    // Asked first; the credential is derived once it is confirmed.
    askToConfirm(this, tr("label.regenerateBackupCodesConfirmTitle"), tr("label.regenerateBackupCodesConfirmBody"), [this, current] {
        sendWithCredential(current, [this](const QString& hash) { emit backupCodeRegenerationRequested(hash); });
    });
}

void UserSettingsPage::onRegenerateRecoveryPhraseClicked() {
    const QString current = ui->currentPasswordLineEdit->text();
    if (current.trimmed().isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("label.missingInfoTitle"), tr("errorMsg.currentPasswordRequired"));
        return;
    }

    askToConfirm(this, tr("label.regenerateRecoveryPhraseConfirmTitle"), tr("label.regenerateRecoveryPhraseConfirmBody"), [this, current] {
        sendWithCredential(current, [this](const QString& hash) { emit recoveryProvisionRequested(hash); });
    });
}

void UserSettingsPage::onReplaceLocalKeysClicked() {
    if (replacingKeys_ || pendingSave_ == PendingSave::Password || passwordDeriving_) return;

    const QString current = ui->currentPasswordLineEdit->text();
    if (current.trimmed().isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("label.missingInfoTitle"), tr("errorMsg.currentPasswordRequired"));
        return;
    }

    // Asked first; the new key is made under the password once it is confirmed, and the vault checks it.
    askToConfirm(this, tr("label.replaceLocalKeysConfirmTitle"), tr("label.replaceLocalKeysConfirmBody"), [this, current] {
        if (replacingKeys_ || pendingSave_ == PendingSave::Password || passwordDeriving_) return;
        replacingKeys_ = true;
        updateSaveButtons();
        emit localKeysReplaceRequested(storageSecretFor(current));
    });
}

void UserSettingsPage::onLocalKeysReplaced(bool ok, const QString& error) {
    if (!replacingKeys_) return;
    replacingKeys_ = false;
    updateSaveButtons();

    if (ok) {
        ui->currentPasswordLineEdit->clear();
        showNotice(this, QMessageBox::Information, tr("label.replaceLocalKeysDoneTitle"), tr("label.replaceLocalKeysDoneBody"));
        return;
    }

    const QString why = error == QLatin1String("WRONG_PASSWORD") ? tr("errorMsg.replaceLocalKeysWrongPassword")
                      : error == QLatin1String("BUSY")           ? tr("errorMsg.replaceLocalKeysBusy")
                      : error == QLatin1String("PENDING")        ? tr("errorMsg.replaceLocalKeysPending")
                                                                 : tr("errorMsg.replaceLocalKeysFailed");
    showNotice(this, QMessageBox::Warning, tr("label.replaceLocalKeysFailedTitle"), why);
}

void UserSettingsPage::onDeleteAccountClicked() {
    auto* confirm = new DeleteAccountDialog;
    connect(confirm, &QDialog::accepted, this, [this, confirm] {
        const QString current = confirm->password();
        if (current.trimmed().isEmpty()) return;

        // Taken now: the dialog is gone by the time the credential is.
        const bool messages = confirm->removeMessages();
        const bool metadata = confirm->removeMetadata();
        sendWithCredential(current, [this, messages, metadata](const QString& hash) {
            emit accountDeletionRequested(hash, messages, metadata);
        });
    });
    Overlay::open(confirm, this);
}

void UserSettingsPage::sendWithCredential(const QString& password, std::function<void(const QString&)> send) {
    if (credentialDeriving_) return;
    credentialDeriving_ = true;

    socketManager.credentialsFor({ password }, this, [this, send = std::move(send)](const QStringList& hashes) {
        credentialDeriving_ = false;
        if (hashes.size() != 1 || hashes.at(0).isEmpty()) {
            showNotice(this, QMessageBox::Warning, tr("label.validationFailedTitle"), tr("errorMsg.credentialUnavailable"));
            return;
        }

        // Not sent on a connection that is gone: nothing would answer.
        if (!socketManager.isConnected()) return;

        send(hashes.at(0));
    });
}

void UserSettingsPage::addFormCards() {
    using synapsys::ui::SettingsCard;

    // The form's groups give way to cards built from the same fields, so everything wired to them still works.
    for (QGroupBox* box : { ui->groupIdentity, ui->groupPictures, ui->groupAbout,
                            ui->groupPassword, ui->groupRecovery, ui->groupDeleteAccount })
        box->hide();
    ui->saveProfileButton->hide();
    ui->pictureSpec->hide();

    // Identity: each field with its name in a column on the left and a line on what it is under it.
    // Identity: the card as others see it, and beside it the fields that change it.
    identityCard_ = new SettingsCard(ui->profileSection);
    displayNameNote_->hide();
    auto* fields = new QVBoxLayout;
    fields->setSpacing(kFieldGap);
    for (const auto& [name, field] : { std::pair<QLabel*, QLineEdit*>{ displayNameLabel_, displayNameEdit_ },
                                       { ui->labelUsername, ui->usernameLineEdit },
                                       { statusLabel_, statusEdit_ } }) {
        name->setObjectName("settingsFieldName");
        name->setBuddy(field);
        auto* one = new QVBoxLayout;
        one->setSpacing(6);
        one->addWidget(name);
        one->addWidget(field);
        fields->addLayout(one);
    }
    fields->addStretch(1);

    auto* identity = new QHBoxLayout;
    identity->setSpacing(20);
    identity->addWidget(preview_, 0, Qt::AlignTop);
    identity->addLayout(fields, 1);
    identityCard_->addBlock(identity)->layout()->setContentsMargins(16, 12, 16, 16);
    identityCard_->addWrappingRow(identity);

    // Pictures: each as it is now, what it is for, then the buttons that change it.
    picturesCard_ = new SettingsCard(ui->profileSection);
    auto pictureLine = [this](QLabel*& thumb, QSize size, std::initializer_list<QPushButton*> buttons) {
        auto* line = new QWidget(picturesCard_);
        auto* row = new QHBoxLayout(line);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(8);
        thumb = new QLabel(line);
        thumb->setObjectName("settingsThumb");
        thumb->setFixedSize(size);
        row->addWidget(thumb);
        row->addStretch(1);
        for (QPushButton* button : buttons) {
            synapsys::ui::fitButton(button);
            row->addWidget(button);
        }
        return line;
    };
    picturesCard_->addField(ui->labelProfilePic,
                            pictureLine(avatarThumb_, QSize(kThumbHeight, kThumbHeight), { ui->changePicButton, removePictureButton_ }));
    picturesCard_->addField(ui->labelBanner,
                            pictureLine(bannerThumb_, QSize(kBannerThumbWidth, kThumbHeight),
                                        { changeBannerButton_, removeBannerButton_ }));

    // About you: the text and its counter.
    aboutYouCard_ = new SettingsCard(ui->profileSection);
    auto* bio = new QVBoxLayout;
    bio->setSpacing(4);
    bio->addWidget(bioEdit_);
    bio->addWidget(bioCounter_, 0, Qt::AlignRight);
    aboutYouCard_->addBlock(bio)->layout()->setContentsMargins(16, 4, 16, 14);

    updateProfilePicturePreview();
    updateBannerPreview();

    // Saving the profile: one bar under the cards, shown while something differs from what is saved.
    profileBar_ = new synapsys::ui::SaveBar(ui->profileSection);
    int at = 0;
    for (QWidget* part : std::initializer_list<QWidget*>{ identityCard_, picturesCard_, aboutYouCard_, profileBar_ })
        ui->profileForm->insertWidget(at++, part);
    ui->profileForm->setSpacing(kCardGap);
    connect(profileBar_, &synapsys::ui::SaveBar::saveRequested, this, &UserSettingsPage::onSaveProfileButtonClicked);
    connect(profileBar_, &synapsys::ui::SaveBar::discardRequested, this, &UserSettingsPage::discardProfile);
    for (QLineEdit* field : { displayNameEdit_, statusEdit_, ui->usernameLineEdit })
        connect(field, &QLineEdit::textChanged, this, &UserSettingsPage::refreshProfileDirty);
    connect(bioEdit_, &QPlainTextEdit::textChanged, this, &UserSettingsPage::refreshProfileDirty);
    takeProfileBaseline();

    preview_->setFixedWidth(kCardPreviewWidth);

    // Password: the three fields, then the rules in two columns with the button under them.
    ui->securityLayout->setContentsMargins(0, 0, 0, 0);
    ui->profileForm->setContentsMargins(0, 0, 0, 0);
    passwordCard_ = new SettingsCard(ui->securitySection);
    passwordCard_->addField(ui->labelCurrentPassword, ui->currentPasswordLineEdit);
    passwordCard_->addField(ui->labelNewPassword, ui->newPasswordLineEdit);
    passwordCard_->addField(ui->labelConfirmPassword, ui->confirmPasswordLineEdit);
    // The rules across the card's width, the button under them on the right.
    auto* rules = new QBoxLayout(QBoxLayout::TopToBottom);
    rules->setSpacing(10);
    rules->addWidget(passwordChecklist_, 1);
    rules->addWidget(passwordSaved_, 0, Qt::AlignBottom | Qt::AlignRight);
    rules->addWidget(ui->savePasswordButton, 0, Qt::AlignBottom | Qt::AlignRight);
    passwordRules_ = passwordCard_->addBlock(rules);
    passwordChecklist_->setWrapping(true);

    // Recovery: the two ways back in, each with what it does.
    recoveryCard_ = new SettingsCard(ui->securitySection);
    ui->labelBackupCodesInfo->hide();
    ui->labelRecoveryPhraseInfo->hide();
    backupRow_ = recoveryCard_->addRow(ui->regenerateBackupCodesButton);
    phraseRow_ = recoveryCard_->addRow(ui->regenerateRecoveryPhraseButton);
    ui->regenerateBackupCodesButton->setProperty("class", "secondary");
    ui->regenerateRecoveryPhraseButton->setProperty("class", "secondary");

    // Devices: the account's devices, between the ways back in and this device's own keys.
    devicesCard_ = new synapsys::ui::DevicesCard(ui->securitySection);

    // This device: the key everything kept here is sealed under.
    deviceCard_ = new SettingsCard(ui->securitySection);
    replaceKeysButton_ = new QPushButton(ui->securitySection);
    replaceKeysButton_->setProperty("class", "secondary");
    replaceKeysRow_ = deviceCard_->addRow(replaceKeysButton_);
    connect(replaceKeysButton_, &QPushButton::clicked, this, &UserSettingsPage::onReplaceLocalKeysClicked);

    // The Danger zone, at the very bottom.
    dangerCard_ = new SettingsCard(ui->securitySection);
    dangerCard_->setDanger(true);
    ui->labelDeleteAccountInfo->hide();
    deleteRow_ = dangerCard_->addRow(ui->deleteAccountButton);

    at = 0;
    ui->securityLayout->setSpacing(kCardGap);
    for (QWidget* part : std::initializer_list<QWidget*>{ passwordCard_, recoveryCard_, devicesCard_, deviceCard_, dangerCard_ })
        ui->securityLayout->insertWidget(at++, part);
    for (QPushButton* button : { ui->savePasswordButton, ui->regenerateBackupCodesButton,
                                 ui->regenerateRecoveryPhraseButton, replaceKeysButton_, ui->deleteAccountButton })
        button->setMinimumSize(0, 0);

    // Direct messages while offline: a switch on the Privacy page, standing in for the form's checkbox.
    // Before it, first contact (17b, board VerifiedOnly): one's contact link, and who may reach one.
    dmCard_ = new SettingsCard(this);
    shareContactButton_ = synapsys::ui::settingsButton("secondary", dmCard_);
    shareContactRow_ = dmCard_->addRow(shareContactButton_);
    connect(shareContactButton_, &QPushButton::clicked, this, &UserSettingsPage::shareContactRequested);
    verifiedOnlySwitch_ = new ToggleSwitch(dmCard_);
    verifiedOnlyRow_ = dmCard_->addRow(verifiedOnlySwitch_);
    connect(verifiedOnlySwitch_, &QAbstractButton::toggled, this, &UserSettingsPage::verifiedOnlyChanged);
    dmSwitch_ = new ToggleSwitch(dmCard_);
    dmSwitch_->setChecked(ui->dmMailboxCheckBox->isChecked());
    dmRow_ = dmCard_->addRow(dmSwitch_);
    ui->dmMailboxCheckBox->hide();
    connect(dmSwitch_, &QAbstractButton::toggled, ui->dmMailboxCheckBox, &QCheckBox::setChecked);
    connect(ui->dmMailboxCheckBox, &QCheckBox::toggled, dmSwitch_, &QAbstractButton::setChecked);

    // Requests from other servers (17g-2, board PlexusRequest): linked by default; "Only friends" since 17h (applied by
    // the client: friend requests and friends come through, nothing else does).
    plexusCard_ = new SettingsCard(this);
    plexusLinked_ = new QRadioButton(plexusCard_);
    plexusFriends_ = new QRadioButton(plexusCard_);
    plexusOff_ = new QRadioButton(plexusCard_);
    plexusLinked_->setChecked(true);
    plexusLinkedRow_ = plexusCard_->addRow(plexusLinked_);
    plexusFriendsRow_ = plexusCard_->addRow(plexusFriends_);
    plexusOffRow_ = plexusCard_->addRow(plexusOff_);

    // BLOCKED ADDRESSES (17g-3b, board PlexusRequest): linked servers' people this account blocked, each with Unblock.
    plexusBlocked_ = new QWidget(plexusCard_);
    plexusBlocked_->setObjectName(QStringLiteral("plexusBlocked"));
    auto* blockedColumn = new QVBoxLayout(plexusBlocked_);
    // In line with the rows' words over it; Unblock's own padding brings its word to their controls' edge.
    blockedColumn->setContentsMargins(16, 10, 6, 10);
    blockedColumn->setSpacing(4);
    plexusBlockedHeading_ = synapsys::ui::plainLabel(new QLabel(plexusBlocked_));
    plexusBlockedHeading_->setObjectName(QStringLiteral("plexusBlockedHeading"));
    blockedColumn->addWidget(plexusBlockedHeading_);
    plexusBlockedRows_ = new QVBoxLayout;
    plexusBlockedRows_->setContentsMargins(0, 0, 0, 0);
    plexusBlockedRows_->setSpacing(0);
    blockedColumn->addLayout(plexusBlockedRows_);
    plexusCard_->addBlock(plexusBlocked_);
    plexusNote_ = plexusCard_->addNote(QString());
    connect(&synapsys::network::BlockedUsers::instance(), &synapsys::network::BlockedUsers::changed, this,
            &UserSettingsPage::rebuildPlexusBlocked);
    connect(&synapsys::network::PlexusPeersStore::instance(), &synapsys::network::PlexusPeersStore::namesChanged, this,
            &UserSettingsPage::rebuildPlexusBlocked);
    connect(&synapsys::network::PlexusPeersStore::instance(), &synapsys::network::PlexusPeersStore::serversChanged, this,
            &UserSettingsPage::rebuildPlexusBlocked);

    // Each row is its own parent: one exclusive group makes the three one choice.
    auto* plexusModes = new QButtonGroup(plexusCard_);
    plexusModes->setExclusive(true);
    for (QRadioButton* choice : { plexusLinked_, plexusFriends_, plexusOff_ }) plexusModes->addButton(choice);
    for (QRadioButton* choice : { plexusLinked_, plexusFriends_, plexusOff_ }) {
        connect(choice, &QAbstractButton::toggled, this, [this, choice](bool on) {
            if (!on) return;
            emit plexusRequestsChanged(choice == plexusOff_ ? QStringLiteral("off")
                                       : choice == plexusFriends_ ? QStringLiteral("friends") : QStringLiteral("linked"));
        });
    }

    refreshFormCards();
}

void UserSettingsPage::rebuildPlexusBlocked() {
    if (!plexusBlockedRows_) return;
    while (QLayoutItem* item = plexusBlockedRows_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    // Newest first; name@alias as their server told it (cleaned when it was taken), "#id@alias" before that.
    const auto& blocks = synapsys::network::BlockedUsers::instance();
    const auto& peers = synapsys::network::PlexusPeersStore::instance();
    const QList<synapsys::controller::plexusui::BlockedAddress> rows = synapsys::controller::plexusui::blockedAddresses(
        blocks.ids(), [&peers](const QString& key) { return peers.shownName(key); },
        [&blocks](const QString& key) { return blocks.blockedAt(key); });
    plexusBlockedHeading_->setText(tr("label.plexusBlockedAddresses").arg(rows.size()).toUpper());

    if (rows.isEmpty()) {
        auto* none = synapsys::ui::plainLabel(new QLabel(tr("label.plexusBlockedNone"), plexusBlocked_));
        none->setObjectName(QStringLiteral("plexusBlockedNone"));
        plexusBlockedRows_->addWidget(none);
        return;
    }
    for (const auto& row : rows) {
        auto* line = new QWidget(plexusBlocked_);
        line->setObjectName(QStringLiteral("plexusBlockedRow"));
        auto* h = new QHBoxLayout(line);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);
        auto* name = synapsys::ui::plainLabel(new QLabel(row.shown, line));
        name->setObjectName(QStringLiteral("plexusBlockedName"));
        name->setMinimumWidth(0);
        name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        name->setToolTip(synapsys::ui::plainToolTip(row.shown));
        auto* unblock = new QPushButton(tr("button.unblock"), line);
        unblock->setObjectName(QStringLiteral("plexusUnblock"));
        unblock->setCursor(Qt::PointingHandCursor);
        const QString key = row.key;
        connect(unblock, &QPushButton::clicked, this, [this, key] { emit plexusUnblockRequested(key); });
        h->addWidget(name, 1);
        h->addWidget(unblock);
        plexusBlockedRows_->addWidget(line);
    }
}

void UserSettingsPage::setPlexusRequests(const QString& mode) {
    const QSignalBlocker quietLinked(plexusLinked_);
    const QSignalBlocker quietFriends(plexusFriends_);
    const QSignalBlocker quietOff(plexusOff_);
    (mode == QLatin1String("off") ? plexusOff_ : mode == QLatin1String("friends") ? plexusFriends_ : plexusLinked_)->setChecked(true);
}

void UserSettingsPage::setVerifiedOnly(bool on) {
    const QSignalBlocker quiet(verifiedOnlySwitch_);
    verifiedOnlySwitch_->setChecked(on);
}

void UserSettingsPage::setCodeWrapsMissing(bool missing) {
    if (codeWrapsMissing_ == missing) return;
    codeWrapsMissing_ = missing;
    refreshFormCards();
}

void UserSettingsPage::refreshFormCards() {
    identityCard_->setTitle(tr("label.groupIdentity"));
    picturesCard_->setTitle(tr("label.groupPictures"), ui->pictureSpec->text());
    aboutYouCard_->setTitle(tr("label.groupAbout"));

    passwordCard_->setTitle(tr("label.groupPassword"));
    recoveryCard_->setTitle(tr("label.groupRecovery"), tr("label.groupRecoveryHint"));
    // Codes from before recovery on any device: one more line, in the hint's style, until new ones are made.
    backupRow_->setText(tr("label.backupCodesRow"),
                        codeWrapsMissing_ ? ui->labelBackupCodesInfo->text() + QLatin1Char('\n') + tr("label.backupCodesNoWraps")
                                          : ui->labelBackupCodesInfo->text());
    phraseRow_->setText(tr("label.recoveryPhraseRow"), ui->labelRecoveryPhraseInfo->text());
    devicesCard_->retranslate();
    deviceCard_->setTitle(tr("label.groupThisDevice"));
    replaceKeysRow_->setText(tr("label.localKeysRow"), tr("label.localKeysInfo"));
    replaceKeysButton_->setText(tr("label.replaceLocalKeysButton"));
    dangerCard_->setTitle(tr("label.groupDangerZone"));
    deleteRow_->setText(tr("label.deleteAccountRow"), ui->labelDeleteAccountInfo->text());

    dmCard_->setTitle(tr("label.groupDirectMessages"));
    shareContactRow_->setText(tr("label.shareContactRow"), tr("label.shareContactRowHint"));
    shareContactButton_->setText(tr("button.shareContact"));
    synapsys::ui::fitButton(shareContactButton_);
    verifiedOnlyRow_->setText(tr("label.verifiedOnlyRow"), tr("label.verifiedOnlyRowHint"));
    verifiedOnlySwitch_->setAccessibleName(tr("label.verifiedOnlyRow"));
    dmRow_->setText(ui->dmMailboxCheckBox->text(), tr("label.dmMailboxHint"));

    plexusCard_->setTitle(tr("label.groupPlexusRequests"));
    plexusLinkedRow_->setText(tr("label.plexusRequestsLinked"), tr("label.plexusRequestsLinkedHint"));
    plexusFriendsRow_->setText(tr("label.plexusRequestsFriends"), tr("label.plexusRequestsFriendsHint"));
    plexusOffRow_->setText(tr("label.plexusRequestsOff"), tr("label.plexusRequestsOffHint"));
    plexusNote_->setText(tr("label.plexusRequestsNote"));
    rebuildPlexusBlocked();
    plexusLinked_->setAccessibleName(tr("label.plexusRequestsLinked"));
    plexusFriends_->setAccessibleName(tr("label.plexusRequestsFriends"));
    plexusOff_->setAccessibleName(tr("label.plexusRequestsOff"));
}

void UserSettingsPage::refreshIntros() {
    setSectionIntro(profileSection_, tr("label.introProfile"));
    setSectionIntro(securitySection_, tr("label.introSecurity"));
    setSectionIntro(privacySection_, tr("label.introPrivacy"));
    setSectionIntro(displaySection_, tr("label.introDisplay"));
    setSectionIntro(chatSection_, tr("label.introChat"));
    setSectionIntro(notificationsSection_, tr("label.introNotifications"));
    setSectionIntro(aboutSection_, tr("label.introAbout"));
}

void UserSettingsPage::takeProfileBaseline() {
    profileBaseline_.displayName = displayNameEdit_->text();
    profileBaseline_.username = ui->usernameLineEdit->text();
    profileBaseline_.status = statusEdit_->text();
    profileBaseline_.bio = bioEdit_->toPlainText();
    profileBaseline_.picture = profilePicture;
    profileBaseline_.pictureGif = avatarGif_;
    profileBaseline_.banner = banner_;
    profileBaseline_.bannerGif = bannerGif_;
    refreshProfileDirty();
}

void UserSettingsPage::refreshProfileDirty() {
    if (!profileBar_) return;

    const bool dirty = avatarChanged_ || avatarCleared_ || bannerChanged_ || bannerCleared_
        || displayNameEdit_->text() != profileBaseline_.displayName
        || ui->usernameLineEdit->text() != profileBaseline_.username
        || statusEdit_->text() != profileBaseline_.status
        || bioEdit_->toPlainText() != profileBaseline_.bio;
    profileBar_->setDirty(dirty);
}

bool UserSettingsPage::canClose() {
    if (!profileBar_ || !profileBar_->isDirty()) return true;

    // The same question the server settings ask; leaving drops the changes, so the next close goes through.
    synapsys::ui::askToConfirm(this, QCoreApplication::translate("ServerSettingsPage", "messageBox.unsavedChanges.title"),
                               QCoreApplication::translate("ServerSettingsPage", "messageBox.unsavedChanges.body"), [this] {
        discardProfile();
        requestClose();
    });
    return false;
}

void UserSettingsPage::discardProfile() {
    // Everything back as it was last saved, the card beside it too.
    displayNameEdit_->setText(profileBaseline_.displayName);
    ui->usernameLineEdit->setText(profileBaseline_.username);
    statusEdit_->setText(profileBaseline_.status);
    bioEdit_->setPlainText(profileBaseline_.bio);

    profilePicture = profileBaseline_.picture;
    avatarGif_ = profileBaseline_.pictureGif;
    banner_ = profileBaseline_.banner;
    bannerGif_ = profileBaseline_.bannerGif;
    avatarChanged_ = false;
    avatarCleared_ = false;
    bannerChanged_ = false;
    bannerCleared_ = false;

    updateProfilePicturePreview();
    updateBannerPreview();
    refreshProfileDirty();
}

void UserSettingsPage::onDmMailboxToggled(bool checked) {
    socketManager.sendDmMailboxPreference(checked);
}