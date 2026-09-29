#include "EditProfileDialog.h"
#include "ui_editProfileDialog.h"
#include "ImageCropDialog.h"
#include "src/utils/AuthUtils.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"
#include "src/utils/DateTimeFormat.h"

#include <QFileDialog>
#include <QMessageBox>
#include <QBuffer>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QVBoxLayout>

EditProfileDialog::EditProfileDialog(const User& user, SocketManager& socketManager,
                                     synapsys::session::ClientSession* session, QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::EditProfileDialog)
    , currentUser(user)
    , socketManager(socketManager)
    , session_(session) {
    ui->setupUi(this);
    setMinimumSize(860,560);
    resize(860,560);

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

    addMemberCardRows();
    addDisplayTab();
    seedPreview();
    updateProfilePicturePreview();

    connect(ui->usernameLineEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
        preview_->setUsername(text.trimmed().isEmpty() ? currentUser.username() : text.trimmed());
    });
}

void EditProfileDialog::seedPreview() {
    MemberCardView::Info info;
    info.userId       = static_cast<quint64>(currentUser.userId());
    info.username     = currentUser.username();
    info.avatarBase64 = currentUser.profilePicture();
    info.bannerHash   = currentUser.bannerHash();
    info.bio          = currentUser.bio();
    info.roles        = currentUser.roles();
    info.createdAt    = currentUser.createdAt();
    info.online       = true;
    preview_->setMessageButtonEnabled(false);
    preview_->setInfo(info);
}

namespace {
    /** @brief The banner's shape, as the server stores it. */
    constexpr int kBannerWidth  = 600;
    constexpr int kBannerHeight = 240;

}

void EditProfileDialog::addMemberCardRows() {
    // The card itself is the preview: it takes the place of the picture
    // label and follows every edit made below it.
    preview_ = new MemberCardView(session_, this);
    ui->profilePicLabel->hide();
    if (QBoxLayout* pictureRow = qobject_cast<QBoxLayout*>(ui->profilePicLabel->parentWidget()->layout()))
        pictureRow->insertWidget(pictureRow->indexOf(ui->profilePicLabel), preview_, 0, Qt::AlignTop);
    else
        ui->formLayoutProfile->insertRow(0, tr("label.previewLabel"), preview_);

    // Inserted ahead of the mailbox row, so the form reads name, picture,
    // banner, bio, then the settings.
    const int row = ui->formLayoutProfile->rowCount() - 1;

    auto* bannerBox = new QWidget(this);
    auto* bannerLayout = new QHBoxLayout(bannerBox);
    bannerLayout->setContentsMargins(0, 0, 0, 0);
    auto* bannerButtons = new QVBoxLayout;
    changeBannerButton_ = new QPushButton(tr("label.changeBannerButton"), bannerBox);
    removeBannerButton_ = new QPushButton(tr("label.removeBannerButton"), bannerBox);
    removeBannerButton_->setProperty("class", "secondary");
    bannerButtons->addWidget(changeBannerButton_);
    bannerButtons->addWidget(removeBannerButton_);
    bannerLayout->addLayout(bannerButtons);
    bannerLayout->addStretch(1);
    ui->formLayoutProfile->insertRow(row, tr("label.bannerLabel"), bannerBox);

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
    updateBannerPreview();

    auto* bioBox = new QWidget(this);
    auto* bioLayout = new QVBoxLayout(bioBox);
    bioLayout->setContentsMargins(0, 0, 0, 0);
    bioLayout->setSpacing(2);
    bioEdit_ = new QPlainTextEdit(bioBox);
    bioEdit_->setPlaceholderText(tr("placeholder.bio"));
    bioEdit_->setFixedHeight(72);
    bioEdit_->setPlainText(currentUser.bio());
    bioCounter_ = new QLabel(bioBox);
    bioCounter_->setObjectName("memberNote");
    bioLayout->addWidget(bioEdit_);
    bioLayout->addWidget(bioCounter_, 0, Qt::AlignRight);
    ui->formLayoutProfile->insertRow(row + 1, tr("label.bioLabel"), bioBox);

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
    auto* tab = new QWidget(this);
    auto* outer = new QVBoxLayout(tab);
    auto* form = new QFormLayout;
    outer->addLayout(form);

    DateTimeFormat& fmt = DateTimeFormat::instance();
    using DS = DateTimeFormat::DateStyle;
    using TS = DateTimeFormat::TimeStyle;

    // Each choice shows today's date in that style, which says more than a pattern.
    const QDate today = QDate::currentDate();
    auto* dateBox = new QComboBox(tab);
    const QVector<QPair<DS, QString>> dates = {
        { DS::DayMonthYearDots,    QStringLiteral("DD.MM.YYYY") },
        { DS::DayMonthYearSlashes, QStringLiteral("DD/MM/YYYY") },
        { DS::MonthDayYearSlashes, QStringLiteral("MM/DD/YYYY") },
        { DS::YearMonthDay,        QStringLiteral("YYYY-MM-DD") },
    };
    for (const auto& [style, pattern] : dates) {
        dateBox->addItem(DateTimeFormat::formatDate(today, style) + QStringLiteral("  (") + pattern + QLatin1Char(')'),
                         static_cast<int>(style));
        if (style == fmt.dateStyle()) dateBox->setCurrentIndex(dateBox->count() - 1);
    }

    auto* timeBox = new QComboBox(tab);
    timeBox->addItem(tr("label.time24h"), static_cast<int>(TS::TwentyFourHour));
    timeBox->addItem(tr("label.time12h"), static_cast<int>(TS::TwelveHour));
    timeBox->setCurrentIndex(fmt.timeStyle() == TS::TwelveHour ? 1 : 0);

    form->addRow(tr("label.dateFormat"), dateBox);
    form->addRow(tr("label.timeFormat"), timeBox);

    auto* preview = new QLabel(tab);
    preview->setObjectName(QStringLiteral("displayPreview"));
    auto* note = new QLabel(tr("label.displayDeviceOnly"), tab);
    note->setWordWrap(true);
    outer->addSpacing(8);
    outer->addWidget(preview);
    outer->addWidget(note);
    outer->addStretch(1);

    auto refreshPreview = [preview] {
        const DateTimeFormat& f = DateTimeFormat::instance();
        const QDateTime now = QDateTime::currentDateTime();
        preview->setText(tr("label.displayPreview").arg(
            f.daySeparator(now.date().addDays(-3)),
            f.messageTimestamp(now.addDays(-3)),
            f.messageTimestamp(now)));
    };
    refreshPreview();

    connect(dateBox, &QComboBox::currentIndexChanged, this, [dateBox, refreshPreview](int) {
        DateTimeFormat::instance().setDateStyle(static_cast<DS>(dateBox->currentData().toInt()));
        refreshPreview();
    });
    connect(timeBox, &QComboBox::currentIndexChanged, this, [timeBox, refreshPreview](int) {
        DateTimeFormat::instance().setTimeStyle(static_cast<TS>(timeBox->currentData().toInt()));
        refreshPreview();
    });

    ui->tabWidget->addTab(tab, tr("label.tabDisplay"));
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

    socketManager.sendUpdateProfile(
        userId,
        username,
        "", "", "",
        base64Image,
        bioChange,
        bannerBase64,
        bannerCleared_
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

void EditProfileDialog::onDmMailboxToggled(bool checked) {
    socketManager.sendDmMailboxPreference(checked);
}