#include "EditProfileDialog.h"
#include "ui_editProfileDialog.h"
#include "ImageCropDialog.h"
#include "DeleteAccountDialog.h"
#include "src/session/ClientSession.h"
#include "src/utils/AuthUtils.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"
#include "src/utils/DateTimeFormat.h"
#include "src/utils/NotificationPrefs.h"
#include "src/utils/LinkPreviewPrefs.h"
#include "src/theme/Wallpaper.h"
#include "src/theme/ThemeManager.h"
#include "src/i18n/TranslationManager.h"

#include <QFileDialog>
#include <QMessageBox>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QHBoxLayout>
#include <QSlider>
#include <QDebug>
#include <QGroupBox>
#include <QFormLayout>
#include <QLabel>
#include <QVBoxLayout>

EditProfileDialog::EditProfileDialog(const User& user, SocketManager& socketManager,
                                     synapsys::session::ClientSession* session,
                                     synapsys::theme::ThemeManager* themeManager,
                                     synapsys::i18n::TranslationManager* translationManager,
                                     QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::EditProfileDialog)
    , currentUser(user)
    , socketManager(socketManager)
    , session_(session)
    , themeManager_(themeManager)
    , translationManager_(translationManager) {
    ui->setupUi(this);

    // The picture the server holds is base64, not a file; decoded through
    // the one strict decoder, like every picture from the roster.
    if (!currentUser.profilePicture().isEmpty()) {
        const QImage decoded = AvatarCache::decodeUntrusted(QByteArray::fromBase64(currentUser.profilePicture().toLatin1()));
        if (!decoded.isNull()) profilePicture = QPixmap::fromImage(decoded);
    }

    connect(ui->changePicButton, &QPushButton::clicked,
            this, &EditProfileDialog::onChangePictureButtonClicked);

    connect(ui->saveProfileButton, &QPushButton::clicked,
            this, &EditProfileDialog::onSaveProfileButtonClicked);

    connect(ui->savePasswordButton, &QPushButton::clicked,
            this, &EditProfileDialog::onSavePasswordButtonClicked);

    ui->dmMailboxCheckBox->setChecked(currentUser.dmMailboxEnabled());
    connect(ui->dmMailboxCheckBox, &QCheckBox::toggled, this, &EditProfileDialog::onDmMailboxToggled);

    connect(ui->regenerateBackupCodesButton, &QPushButton::clicked,
            this, &EditProfileDialog::onRegenerateBackupCodesClicked);
    connect(ui->regenerateRecoveryPhraseButton, &QPushButton::clicked,
            this, &EditProfileDialog::onRegenerateRecoveryPhraseClicked);
    connect(ui->deleteAccountButton, &QPushButton::clicked,
            this, &EditProfileDialog::onDeleteAccountClicked);
    refreshDeleteAccountGroup();

    addMemberCardRows();
    addDisplayTab();
    seedPreview();
    updateProfilePicturePreview();

    // Sized to what the profile tab needs, so nothing has to scroll to be seen.
    ui->usernameLineEdit->setPlaceholderText(currentUser.username());
    adjustSize();
    setMinimumSize(sizeHint().expandedTo(QSize(900, 620)));
    resize(minimumSize());

    connect(ui->usernameLineEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
        preview_->setUsername(text.trimmed().isEmpty() ? currentUser.username() : text.trimmed());
    });

    // The language is switched from inside this dialog, so it re-reads itself.
    if (translationManager_)
        connect(translationManager_, &synapsys::i18n::TranslationManager::languageChanged, this, [this](const QString&) { retranslate(); });
}

void EditProfileDialog::retranslate() {
    ui->retranslateUi(this);
    changeBannerButton_->setText(tr("label.changeBannerButton"));
    removeBannerButton_->setText(tr("label.removeBannerButton"));
    bioEdit_->setPlaceholderText(tr("placeholder.bio"));
    bioCounter_->setText(tr("label.bioCounter").arg(bioEdit_->toPlainText().size()).arg(User::kBioMaxLength));
    statusLabel_->setText(tr("label.customStatus"));
    statusEdit_->setPlaceholderText(tr("placeholder.customStatus"));
    ui->tabWidget->setTabText(ui->tabWidget->indexOf(displayTab_), tr("label.tabDisplay"));
    ui->tabWidget->setTabText(ui->tabWidget->indexOf(chatTab_), tr("label.tabChat"));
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

void EditProfileDialog::refreshDeleteAccountGroup() {
    // Ownership moves only from the server console, and a server is never
    // left without an owner, so the owner's account is not deleted from here.
    const bool owner = session_ && session_->isOwner();
    ui->deleteAccountButton->setEnabled(!owner);
    ui->labelDeleteAccountInfo->setText(owner ? tr("label.deleteAccountOwnerInfo") : tr("label.deleteAccountInfo"));
}

void EditProfileDialog::seedPreview() {
    MemberCardView::Info info;
    info.userId       = static_cast<quint64>(currentUser.userId());
    info.username     = currentUser.username();
    info.avatarBase64 = currentUser.profilePicture();
    info.bannerHash   = currentUser.bannerHash();
    info.bio          = currentUser.bio();
    info.customStatus = currentUser.customStatus();
    info.roles        = currentUser.roles();
    info.createdAt    = currentUser.createdAt();
    info.online       = true;
    preview_->setActionsEnabled(false);
    preview_->setInfo(info);
}

namespace {
    /** @brief The banner's shape, as the server stores it. */
    constexpr int kBannerWidth  = 600;
    constexpr int kBannerHeight = 240;

}

void EditProfileDialog::addMemberCardRows() {
    // The card itself is the preview, in its own column beside the form,
    // following every edit made there.
    preview_ = new MemberCardView(session_, this);
    ui->previewColumn->addWidget(preview_, 0, Qt::AlignTop);
    ui->previewColumn->addStretch(1);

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

    connect(changeBannerButton_, &QPushButton::clicked, this, &EditProfileDialog::onChangeBannerClicked);
    connect(removeBannerButton_, &QPushButton::clicked, this, [this] {
        banner_ = QPixmap();
        bannerCleared_ = true;
        bannerChanged_ = false;
        updateBannerPreview();
    });

    // The banner already on the server, if the store has it.
    if (!currentUser.bannerHash().isEmpty()) {
        const QString stored = synapsys::utils::AvatarStore::instance().get(currentUser.bannerHash());
        if (!stored.isEmpty()) {
            const QImage decoded = AvatarCache::decodeUntrusted(QByteArray::fromBase64(stored.toLatin1()));
            if (!decoded.isNull()) banner_ = QPixmap::fromImage(decoded);
        }
    }
    removeBannerButton_->setEnabled(!banner_.isNull());

    bioEdit_ = new QPlainTextEdit(this);
    bioEdit_->setPlaceholderText(tr("placeholder.bio"));
    bioEdit_->setFixedHeight(72);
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

void EditProfileDialog::updateBannerPreview() {
    // Removed: the preview drops back to the colour band, not to the old banner.
    if (bannerCleared_) {
        MemberCardView::Info info = preview_->info();
        info.bannerHash.clear();
        preview_->setInfo(info);
    }
    preview_->setBannerOverride(banner_);
    removeBannerButton_->setEnabled(!banner_.isNull());
}

void EditProfileDialog::onChangeBannerClicked() {
    const QString filePath = QFileDialog::getOpenFileName(this, tr("label.selectBannerTitle"), QString(), tr("label.imagesFilter"));
    if (filePath.isEmpty()) return;

    const QPixmap selected(filePath);
    if (selected.isNull()) {
        QMessageBox::warning(this, tr("label.invalidImageTitle"), tr("errorMsg.invalidImage"));
        return;
    }
    ImageCropDialog cropDialog(selected, QSize(kBannerWidth, kBannerHeight), this);
    if (cropDialog.exec() != QDialog::Accepted) return;
    banner_ = cropDialog.croppedPixmap();
    bannerChanged_ = true;
    bannerCleared_ = false;
    updateBannerPreview();
}

void EditProfileDialog::addDisplayTab() {
    displayTab_ = new QWidget(this);
    auto* outer = new QVBoxLayout(displayTab_);
    outer->setSpacing(12);

    // Appearance: the theme and the language, applied as they are picked.
    appearanceGroup_ = new QGroupBox(tr("label.groupAppearance"), displayTab_);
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

    // Wallpaper: an optional picture behind the chat, the panels see-through over it.
    auto& wallpaper = synapsys::theme::Wallpaper::instance();
    wallpaperGroup_ = new QGroupBox(tr("label.groupWallpaper"), displayTab_);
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
            QMessageBox::warning(this, tr("label.invalidImageTitle"), tr("errorMsg.invalidImage"));
        refreshWallpaperControls();
    });
    connect(wallpaperRemove_, &QPushButton::clicked, this, [this] {
        synapsys::theme::Wallpaper::instance().clear();
        refreshWallpaperControls();
    });
    // Live: the chat behind the dialog changes as the slider moves.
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
    dateTimeGroup_ = new QGroupBox(tr("label.groupDateTime"), displayTab_);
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
    displayNote_ = new QLabel(tr("label.displayDeviceOnly"), dateTimeGroup_);
    displayNote_->setObjectName("memberNote");
    displayNote_->setWordWrap(true);
    dateTime->addSpacing(4);
    dateTime->addWidget(displayPreview_);
    dateTime->addWidget(displayNote_);
    outer->addWidget(dateTimeGroup_);


    // Notifications: what reaches the desktop while the window is not in front.
    namespace Prefs = synapsys::utils::NotificationPrefs;
    // Notifications and link previews: their own tab, so neither tab outgrows a small screen.
    chatTab_ = new QWidget(this);
    auto* chat = new QVBoxLayout(chatTab_);
    chat->setSpacing(12);
    notifyGroup_ = new QGroupBox(tr("label.groupNotifications"), chatTab_);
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
    previewGroup_ = new QGroupBox(tr("label.groupLinkPreviews"), chatTab_);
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

    ui->tabWidget->addTab(displayTab_, tr("label.tabDisplay"));
    ui->tabWidget->addTab(chatTab_, tr("label.tabChat"));
}

void EditProfileDialog::refreshWallpaperControls() {
    const auto& wallpaper = synapsys::theme::Wallpaper::instance();
    const bool on = wallpaper.enabled();
    wallpaperRemove_->setEnabled(on);
    for (QWidget* w : std::initializer_list<QWidget*>{ opacityLabel_, opacitySlider_, opacityValue_, blurLabel_, blurSlider_, blurValue_ })
        w->setEnabled(on);
    opacityValue_->setText(tr("label.percentValue").arg(wallpaper.opacity()));
    blurValue_->setText(wallpaper.blur() == 0 ? tr("label.blurOff") : tr("label.pixelValue").arg(wallpaper.blur()));
}

void EditProfileDialog::refreshDisplayPreview() {
    const DateTimeFormat& f = DateTimeFormat::instance();
    const QDateTime now = QDateTime::currentDateTime();
    displayPreview_->setText(tr("label.displayPreview").arg(
        f.daySeparator(now.date().addDays(-3)),
        f.messageTimestamp(now.addDays(-3)),
        f.messageTimestamp(now)));
}

EditProfileDialog::~EditProfileDialog() {
    delete ui;
}

void EditProfileDialog::onChangePictureButtonClicked() {
    QString filePath = QFileDialog::getOpenFileName(
        this,
        tr("label.selectProfilePictureTitle"),
        QString(),
        tr("label.imagesFilter")
    );
    if (filePath.isEmpty()) {
        return;
    }

    QPixmap selected(filePath);
    if (selected.isNull()) {
        QMessageBox::warning(this, tr("label.invalidImageTitle"), tr("errorMsg.invalidImage"));
        return;
    }

    ImageCropDialog cropDialog(selected, this);
    if (cropDialog.exec() != QDialog::Accepted) {
        return; // user cancelled the crop, keep whatever picture was previously set
    }

    profilePicture = cropDialog.croppedPixmap();
    profilePicturePath = filePath; // kept for reference; not used to build the payload anymore
    updateProfilePicturePreview();
}

void EditProfileDialog::updateProfilePicturePreview() {
    if (preview_) preview_->setAvatarOverride(profilePicture);
}

QString EditProfileDialog::pixmapToBase64(const QPixmap& pixmap) const {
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

void EditProfileDialog::onSaveProfileButtonClicked() {
    QString username = ui->usernameLineEdit->text();
    if (username.isEmpty()) {
        username = currentUser.username();
    }

    QString userId = QString::number(currentUser.userId());
    // Send the cropped, in-memory pixmap rather than re-reading the original
    // file, the original on disk is uncropped and may not even be square.
    QString base64Image = pixmapToBase64(profilePicture);

    // The banner goes as the PNG it was cropped to; the server bounds it again.
    QString bannerBase64;
    if (bannerChanged_ && !banner_.isNull()) {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        banner_.save(&buffer, "PNG");
        bannerBase64 = QString::fromLatin1(bytes.toBase64());
    }
    const QString bio = bioEdit_->toPlainText().trimmed();
    const std::optional<QString> bioChange = bio != currentUser.bio() ? std::optional<QString>(bio) : std::nullopt;
    const QString status = statusEdit_->text().simplified();
    const std::optional<QString> statusChange =
        status != currentUser.customStatus() ? std::optional<QString>(status) : std::nullopt;

    socketManager.sendUpdateProfile(
        userId,
        username,
        "", "", "",
        base64Image,
        bioChange,
        bannerBase64,
        bannerCleared_,
        statusChange
    );
}

void EditProfileDialog::onSavePasswordButtonClicked() {
    QString currentHash = QString::fromStdString(processPassword(ui->currentPasswordLineEdit->text().toStdString()));
    QString newHash     = QString::fromStdString(processPassword(ui->newPasswordLineEdit->text().toStdString()));
    QString confirmHash = QString::fromStdString(processPassword(ui->confirmPasswordLineEdit->text().toStdString()));

    if (currentHash.isEmpty() || newHash.isEmpty() || confirmHash.isEmpty()) {
        QMessageBox::warning(this, tr("label.missingInfoTitle"), tr("errorMsg.missingPasswordFields"));
        return;
    }

    if (!validateUser(newHash.toStdString(), confirmHash.toStdString())) {
        QMessageBox::warning(this, tr("label.validationFailedTitle"), tr("errorMsg.passwordMismatch"));
        return;
    }

    QString userId = QString::number(currentUser.userId());

    socketManager.sendUpdateProfile(
        userId,
        "", currentHash, newHash, "", ""
    );

    // The vault is sealed under the domain-separated storage secret, not the
    // transport hash the server sees; the old hash is offered as a fallback
    // for a vault that has not been re-wrapped yet.
    const QString oldSecret = QString::fromStdString(storageSecretFor(trim_copy(ui->currentPasswordLineEdit->text().toStdString())));
    const QString newSecret = QString::fromStdString(storageSecretFor(trim_copy(ui->newPasswordLineEdit->text().toStdString())));
    emit passwordChangeSubmitted(oldSecret, newSecret, currentHash);
}

void EditProfileDialog::onRegenerateBackupCodesClicked() {
    const std::string current = trim_copy(ui->currentPasswordLineEdit->text().toStdString());
    if (current.empty()) {
        QMessageBox::warning(this, tr("label.missingInfoTitle"), tr("errorMsg.currentPasswordRequired"));
        return;
    }

    const auto answer = QMessageBox::question(
        this,
        tr("label.regenerateBackupCodesConfirmTitle"),
        tr("label.regenerateBackupCodesConfirmBody"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No
    );
    if (answer != QMessageBox::Yes) return;

    emit backupCodeRegenerationRequested(QString::fromStdString(hashPassword(current)));
}

void EditProfileDialog::onRegenerateRecoveryPhraseClicked() {
    const std::string current = trim_copy(ui->currentPasswordLineEdit->text().toStdString());
    if (current.empty()) {
        QMessageBox::warning(this, tr("label.missingInfoTitle"), tr("errorMsg.currentPasswordRequired"));
        return;
    }

    const auto answer = QMessageBox::question(
        this,
        tr("label.regenerateRecoveryPhraseConfirmTitle"),
        tr("label.regenerateRecoveryPhraseConfirmBody"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No
    );
    if (answer != QMessageBox::Yes) return;

    emit recoveryProvisionRequested(QString::fromStdString(hashPassword(current)));
}

void EditProfileDialog::onDeleteAccountClicked() {
    DeleteAccountDialog confirm(this);
    if (confirm.exec() != QDialog::Accepted) return;

    const std::string current = trim_copy(confirm.password().toStdString());
    if (current.empty()) return;
    emit accountDeletionRequested(QString::fromStdString(hashPassword(current)),
                                  confirm.removeMessages(), confirm.removeMetadata());
}

void EditProfileDialog::onDmMailboxToggled(bool checked) {
    socketManager.sendDmMailboxPreference(checked);
}