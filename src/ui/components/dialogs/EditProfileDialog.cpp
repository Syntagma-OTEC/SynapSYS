#include "EditProfileDialog.h"
#include "ui_editProfileDialog.h"
#include "ImageCropDialog.h"
#include "src/utils/AuthUtils.h"
#include "src/utils/DateTimeFormat.h"

#include <QFileDialog>
#include <QMessageBox>
#include <QBuffer>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QVBoxLayout>

EditProfileDialog::EditProfileDialog(const User& user, SocketManager& socketManager, QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::EditProfileDialog)
    , currentUser(user)
    , socketManager(socketManager) {
    ui->setupUi(this);
    setMinimumSize(800,525);
    resize(800,525);

    profilePicturePath = currentUser.profilePicture();
    profilePicture.load(profilePicturePath);
    updateProfilePicturePreview();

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

    addDisplayTab();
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
    if (!profilePicture.isNull()) {
        QPixmap scaled = profilePicture.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        ui->profilePicLabel->setPixmap(scaled);
    }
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

    socketManager.sendUpdateProfile(
        userId,
        username,
        "", "", "",
        base64Image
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