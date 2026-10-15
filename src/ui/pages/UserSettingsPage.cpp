#include "UserSettingsPage.h"
#include "src/ui/pages/PrivacySection.h"
#include "DisplayOptions.h"
#include "ui_userSettingsPage.h"
#include "src/ui/components/elements/PasswordChecklist/PasswordChecklist.h"
#include "src/ui/pages/login/LoginFields.h"
#include "src/ui/components/dialogs/ImageCropDialog.h"
#include "src/ui/components/dialogs/DeleteAccountDialog.h"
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
#include "src/utils/NotificationPrefs.h"
#include "src/utils/LinkPreviewPrefs.h"
#include "src/theme/Wallpaper.h"
#include "src/theme/ThemeManager.h"
#include "src/theme/ThemeColors.h"
#include "src/i18n/TranslationManager.h"

#include <QFile>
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
    /** @brief The section's width from which the profile's preview sits beside its form. */
    constexpr int kProfileSideBySide = 620;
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

    // Said where it was asked, beside the button: a dialog for every save
    // is one more thing to dismiss.
    auto savedNote = [this](QHBoxLayout* row) {
        auto* note = new QLabel(this);
        note->setObjectName("memberNote");
        note->hide();
        row->insertWidget(1, note);
        return note;
    };
    profileSaved_  = savedNote(ui->profileActions);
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
    addDeviceSections();
    addAboutSection();
    seedPreview();
    updateProfilePicturePreview();

    // What belongs to the account, then what belongs to this device.
    userHeading_     = addHeading(tr("label.navUserSettings"));
    profileSection_  = addSection(ui->profileSection, tr("label.tabProfile"));
    securitySection_ = addSection(ui->securitySection, tr("label.tabSecurity"));
    privacy_         = new synapsys::ui::PrivacySection(this);
    privacySection_  = addSection(privacy_, tr("label.tabPrivacy"));
    appHeading_      = addHeading(tr("label.navAppSettings"));
    displaySection_  = addSection(displayContent_, tr("label.tabDisplay"));
    chatSection_     = addSection(chatContent_, tr("label.tabChat"));
    aboutSection_    = addSection(aboutContent_, tr("label.tabAbout"));

    // The preview above the form once the window is too narrow for both side by side.
    stackWhenNarrow(ui->profileColumns, kProfileSideBySide);

    addSeparator();
    disconnectButton_ = addAction(tr("button.navDisconnect"));
    connect(disconnectButton_, &QPushButton::clicked, this, &UserSettingsPage::disconnectRequested);

    ui->usernameLineEdit->setPlaceholderText(currentUser.username());

    connect(ui->usernameLineEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
        preview_->setUsername(text.trimmed().isEmpty() ? currentUser.username() : text.trimmed());
    });
}

bool UserSettingsPage::eventFilter(QObject* watched, QEvent* event) {
    if ((watched == ui->pictureField || watched == ui->bannerField) && event->type() == QEvent::Resize) holdPictureFields();
    return SettingsPage::eventFilter(watched, event);
}

void UserSettingsPage::holdPictureFields() {
    for (QWidget* field : { ui->pictureField, ui->bannerField }) field->setMinimumHeight(field->heightForWidth(field->width()));
}

void UserSettingsPage::retranslate() {
    ui->retranslateUi(form_);

    changeBannerButton_->setText(tr("label.changeBannerButton"));
    removeBannerButton_->setText(tr("label.removeBannerButton"));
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
    setSectionTitle(aboutSection_, tr("label.tabAbout"));

    refreshAboutText();
    disconnectButton_->setText(tr("button.navDisconnect"));

    appearanceGroup_->setTitle(tr("label.groupAppearance"));
    dateTimeGroup_->setTitle(tr("label.groupDateTime"));
    themeLabel_->setText(tr("label.themeLabel"));
    languageLabel_->setText(tr("label.languageLabel"));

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

    notifyGroup_->setTitle(tr("label.groupNotifications"));
    notifyEnabled_->setText(tr("label.notifyEnabled"));
    notifyEveryone_->setText(tr("label.notifyEveryone"));
    notifyDms_->setText(tr("label.notifyDirectMessages"));
    notifyText_->setText(tr("label.notifyShowText"));
    notifyNote_->setText(tr("label.notifyNote"));

    previewGroup_->setTitle(tr("label.groupLinkPreviews"));
    previewEnabled_->setText(tr("label.linkPreviewsEnabled"));
    previewNote_->setText(tr("label.linkPreviewsNote"));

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
    removeBannerButton_->setProperty("class", "secondary");
    ui->bannerButtonsLayout->addWidget(changeBannerButton_);
    ui->bannerButtonsLayout->addWidget(removeBannerButton_);
    ui->bannerButtonsLayout->addStretch(1);

    connect(changeBannerButton_, &QPushButton::clicked, this, &UserSettingsPage::onChangeBannerClicked);
    connect(removeBannerButton_, &QPushButton::clicked, this, [this] {
        banner_ = QPixmap();
        bannerGif_.clear();
        bannerCleared_ = true;
        bannerChanged_ = false;
        updateBannerPreview();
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
        updateProfilePicturePreview();
    }
}

void UserSettingsPage::addDeviceSections() {
    displayContent_ = new QWidget(this);
    auto* outer = new QVBoxLayout(displayContent_);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(12);

    // Appearance: the theme and the language, applied as they are picked.
    appearanceGroup_ = new QGroupBox(tr("label.groupAppearance"), displayContent_);
    auto* appearance = new QFormLayout(appearanceGroup_);
    themeBox_ = new QComboBox(appearanceGroup_);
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

    themeLabel_ = new QLabel(tr("label.themeLabel"), appearanceGroup_);
    languageLabel_ = new QLabel(tr("label.languageLabel"), appearanceGroup_);

    appearance->addRow(themeLabel_, themeBox_);
    appearance->addRow(languageLabel_, languageBox_);
    outer->addWidget(appearanceGroup_);

    // Scale, messages and motion, each kept as it is changed.
    outer->addWidget(new synapsys::ui::DisplayOptions(displayContent_));

    // Wallpaper: an optional picture behind the chat, the panels see-through over it.
    auto& wallpaper = synapsys::theme::Wallpaper::instance();
    wallpaperGroup_ = new QGroupBox(tr("label.groupWallpaper"), displayContent_);
    auto* wall = new QVBoxLayout(wallpaperGroup_);

    auto* wallButtons = new QHBoxLayout;
    wallpaperChoose_ = new QPushButton(tr("label.chooseWallpaperButton"), wallpaperGroup_);
    wallpaperRemove_ = new QPushButton(tr("label.removeWallpaperButton"), wallpaperGroup_);
    wallpaperRemove_->setProperty("class", "secondary");
    wallButtons->addWidget(wallpaperChoose_);
    wallButtons->addWidget(wallpaperRemove_);
    wallButtons->addStretch(1);
    wall->addLayout(wallButtons);

    auto* wallForm = new QFormLayout;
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

    auto* opacityRow = new QHBoxLayout;
    opacityRow->addWidget(opacitySlider_, 1);
    opacityRow->addWidget(opacityValue_);
    auto* blurRow = new QHBoxLayout;
    blurRow->addWidget(blurSlider_, 1);
    blurRow->addWidget(blurValue_);

    opacityLabel_ = new QLabel(tr("label.panelOpacity"), wallpaperGroup_);
    blurLabel_ = new QLabel(tr("label.wallpaperBlur"), wallpaperGroup_);
    wallForm->addRow(opacityLabel_, opacityRow);
    wallForm->addRow(blurLabel_, blurRow);
    wall->addLayout(wallForm);

    wallpaperNote_ = new QLabel(tr("label.wallpaperNote"), wallpaperGroup_);
    wallpaperNote_->setObjectName("memberNote");
    wallpaperNote_->setWordWrap(true);
    wall->addWidget(wallpaperNote_);
    outer->addWidget(wallpaperGroup_);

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

    // Date and time: each choice shows today in that style, which says more than a pattern.
    dateTimeGroup_ = new QGroupBox(tr("label.groupDateTime"), displayContent_);
    auto* dateTime = new QVBoxLayout(dateTimeGroup_);
    auto* form = new QFormLayout;
    dateTime->addLayout(form);

    DateTimeFormat& fmt = DateTimeFormat::instance();
    using DS = DateTimeFormat::DateStyle;
    using TS = DateTimeFormat::TimeStyle;

    const QDate today = QDate::currentDate();
    dateBox_ = new QComboBox(dateTimeGroup_);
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
    timeBox_->addItem(tr("label.time24h"), static_cast<int>(TS::TwentyFourHour));
    timeBox_->addItem(tr("label.time12h"), static_cast<int>(TS::TwelveHour));
    timeBox_->setCurrentIndex(fmt.timeStyle() == TS::TwelveHour ? 1 : 0);

    dateLabel_ = new QLabel(tr("label.dateFormat"), dateTimeGroup_);
    timeLabel_ = new QLabel(tr("label.timeFormat"), dateTimeGroup_);
    form->addRow(dateLabel_, dateBox_);
    form->addRow(timeLabel_, timeBox_);

    displayPreview_ = new QLabel(dateTimeGroup_);
    displayPreview_->setObjectName(QStringLiteral("displayPreview"));
    displayPreview_->setWordWrap(true);
    displayNote_ = new QLabel(tr("label.displayDeviceOnly"), dateTimeGroup_);
    displayNote_->setObjectName("memberNote");
    displayNote_->setWordWrap(true);
    dateTime->addSpacing(4);
    dateTime->addWidget(displayPreview_);
    dateTime->addWidget(displayNote_);
    outer->addWidget(dateTimeGroup_);

    // Notifications: what reaches the desktop while the window is not in front.
    namespace Prefs = synapsys::utils::NotificationPrefs;

    // Notifications and link previews: their own section, so neither outgrows a small screen.
    chatContent_ = new QWidget(this);
    auto* chat = new QVBoxLayout(chatContent_);
    chat->setContentsMargins(0, 0, 0, 0);
    chat->setSpacing(12);

    notifyGroup_ = new QGroupBox(tr("label.groupNotifications"), chatContent_);
    auto* notify = new QVBoxLayout(notifyGroup_);

    notifyEnabled_  = new QCheckBox(tr("label.notifyEnabled"), notifyGroup_);
    notifyEveryone_ = new QCheckBox(tr("label.notifyEveryone"), notifyGroup_);
    notifyDms_      = new QCheckBox(tr("label.notifyDirectMessages"), notifyGroup_);
    notifyText_     = new QCheckBox(tr("label.notifyShowText"), notifyGroup_);
    notifyNote_     = new QLabel(tr("label.notifyNote"), notifyGroup_);
    notifyNote_->setObjectName("memberNote");
    notifyNote_->setWordWrap(true);

    notifyEnabled_->setChecked(Prefs::enabled());
    notifyEveryone_->setChecked(Prefs::everyone());
    notifyDms_->setChecked(Prefs::directMessages());
    notifyText_->setChecked(Prefs::showText());

    notify->addWidget(notifyEnabled_);
    for (QCheckBox* sub : { notifyEveryone_, notifyDms_, notifyText_ }) {
        // Indented under the main switch, and only usable while it is on.
        auto* row = new QHBoxLayout;
        row->setContentsMargins(24, 0, 0, 0);
        row->addWidget(sub);
        notify->addLayout(row);
        sub->setEnabled(notifyEnabled_->isChecked());
        connect(notifyEnabled_, &QCheckBox::toggled, sub, &QWidget::setEnabled);
    }

    notify->addWidget(notifyNote_);

    connect(notifyEnabled_,  &QCheckBox::toggled, this, [](bool on) { Prefs::setEnabled(on); });
    connect(notifyEveryone_, &QCheckBox::toggled, this, [](bool on) { Prefs::setEveryone(on); });
    connect(notifyDms_,      &QCheckBox::toggled, this, [](bool on) { Prefs::setDirectMessages(on); });
    connect(notifyText_,     &QCheckBox::toggled, this, [](bool on) { Prefs::setShowText(on); });
    chat->addWidget(notifyGroup_);

    // Link previews: fetched by this device for the links it sends, never by readers.
    namespace PreviewPrefs = synapsys::utils::LinkPreviewPrefs;
    previewGroup_ = new QGroupBox(tr("label.groupLinkPreviews"), chatContent_);
    auto* previews = new QVBoxLayout(previewGroup_);

    previewEnabled_ = new QCheckBox(tr("label.linkPreviewsEnabled"), previewGroup_);
    previewEnabled_->setChecked(PreviewPrefs::enabled());
    previewNote_ = new QLabel(tr("label.linkPreviewsNote"), previewGroup_);
    previewNote_->setObjectName("memberNote");
    previewNote_->setWordWrap(true);

    previews->addWidget(previewEnabled_);
    previews->addWidget(previewNote_);
    connect(previewEnabled_, &QCheckBox::toggled, this, [](bool on) { PreviewPrefs::setEnabled(on); });
    chat->addWidget(previewGroup_);
    chat->addStretch(1);

    outer->addStretch(1);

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
    aboutContent_ = new QWidget(this);
    auto* about = new QVBoxLayout(aboutContent_);
    about->setContentsMargins(0, 0, 0, 0);

    aboutText_ = new QLabel(aboutContent_);
    aboutText_->setTextFormat(Qt::RichText);
    aboutText_->setWordWrap(true);
    aboutText_->setOpenExternalLinks(true);
    aboutText_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    about->addWidget(aboutText_);
    about->addStretch(1);
    refreshAboutText();
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed,
            this, &UserSettingsPage::refreshAboutText);
}

void UserSettingsPage::refreshAboutText() {
    // A label draws links in the palette's blue, which no theme sets; the
    // colour goes into the text instead.
    const QString link = synapsys::theme::ThemeColors::instance().color("link").name();
    QString text = tr("label.aboutBody").arg(QStringLiteral(SYNAPSYS_VERSION));
    text.replace(QStringLiteral("<a "), QStringLiteral("<a style=\"color:%1\" ").arg(link));
    aboutText_->setText(text);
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
    if (saved == PendingSave::None) return;

    if (saved == PendingSave::Profile) {
        // The rest is in; the banner held back follows on its own.
        if (!bannerLater_.isEmpty()) {
            const QString banner = bannerLater_;
            bannerLater_.clear();
            pendingSave_ = PendingSave::Profile;
            socketManager.sendUpdateProfile(QString::number(currentUser.userId()), QString(), QString(), QString(),
                                            QString(), QString(), std::nullopt, banner, false, std::nullopt);
            return;
        }

        avatarChanged_ = false;
        bannerChanged_ = false;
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
}

void UserSettingsPage::onChangePictureButtonClicked() {
    // Cancelled, the picture stays whatever it was.
    choosePicture(false);
}

void UserSettingsPage::updateProfilePicturePreview() {
    if (preview_) preview_->setAvatarOverride(profilePicture, avatarGif_);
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
    socketManager.sendUpdateProfile(
        userId,
        username,
        "", "", "",
        base64Image,
        bioChange,
        bannerBase64,
        bannerCleared_,
        statusChange,
        displayNameChange
    );
}

void UserSettingsPage::onSavePasswordButtonClicked() {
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
    ui->savePasswordButton->setEnabled(false);

    socketManager.credentialsFor({ current, next }, this, [this, oldSecret, newSecret](const QStringList& hashes) {
        ui->savePasswordButton->setEnabled(true);
        if (hashes.size() != 2 || hashes.at(0).isEmpty() || hashes.at(1).isEmpty()) {
            showNotice(this, QMessageBox::Warning, tr("label.validationFailedTitle"), tr("errorMsg.credentialUnavailable"));
            return;
        }

        pendingSave_ = PendingSave::Password;
        socketManager.sendUpdateProfile(QString::number(currentUser.userId()), "", hashes.at(0), hashes.at(1), "", "");
        emit passwordChangeSubmitted(oldSecret, newSecret);
    });
}

void UserSettingsPage::onRegenerateBackupCodesClicked() {
    const QString current = ui->currentPasswordLineEdit->text();
    if (current.trimmed().isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("label.missingInfoTitle"), tr("errorMsg.currentPasswordRequired"));
        return;
    }

    const QString hash = socketManager.credentialFor(current);
    if (hash.isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("label.validationFailedTitle"), tr("errorMsg.credentialUnavailable"));
        return;
    }

    askToConfirm(this, tr("label.regenerateBackupCodesConfirmTitle"), tr("label.regenerateBackupCodesConfirmBody"),
                 [this, hash] { emit backupCodeRegenerationRequested(hash); });
}

void UserSettingsPage::onRegenerateRecoveryPhraseClicked() {
    const QString current = ui->currentPasswordLineEdit->text();
    if (current.trimmed().isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("label.missingInfoTitle"), tr("errorMsg.currentPasswordRequired"));
        return;
    }

    const QString hash = socketManager.credentialFor(current);
    if (hash.isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("label.validationFailedTitle"), tr("errorMsg.credentialUnavailable"));
        return;
    }

    askToConfirm(this, tr("label.regenerateRecoveryPhraseConfirmTitle"), tr("label.regenerateRecoveryPhraseConfirmBody"),
                 [this, hash] { emit recoveryProvisionRequested(hash); });
}

void UserSettingsPage::onDeleteAccountClicked() {
    auto* confirm = new DeleteAccountDialog;
    connect(confirm, &QDialog::accepted, this, [this, confirm] {
        const QString current = confirm->password();
        if (current.trimmed().isEmpty()) return;

        const QString hash = socketManager.credentialFor(current);
        if (hash.isEmpty()) {
            showNotice(this, QMessageBox::Warning, tr("label.validationFailedTitle"), tr("errorMsg.credentialUnavailable"));
            return;
        }
        emit accountDeletionRequested(hash, confirm->removeMessages(), confirm->removeMetadata());
    });
    Overlay::open(confirm, this);
}

void UserSettingsPage::onDmMailboxToggled(bool checked) {
    socketManager.sendDmMailboxPreference(checked);
}