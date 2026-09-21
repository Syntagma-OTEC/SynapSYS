#include "EditProfileDialog.h"
#include "ui_editProfileDialog.h"
#include "ImageCropDialog.h"
#include "src/utils/AuthUtils.h"

#include <QFileDialog>
#include <QMessageBox>
#include <QBuffer>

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
        return; // user cancelled the crop — keep whatever picture was previously set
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
    // Cap the stored size. This image is copied verbatim into every roster
    // broadcast, so an un-resized photo here costs every connected client a
    // megabyte on every presence change - which is how a profile update ended
    // up taking twenty seconds to show up.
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
    // file — the original on disk is uncropped and may not even be square.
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

    emit passwordChangeSubmitted(currentHash, newHash);
}

void EditProfileDialog::onRegenerateBackupCodesClicked() {
    const auto answer = QMessageBox::question(
        this,
        tr("label.regenerateBackupCodesConfirmTitle"),
        tr("label.regenerateBackupCodesConfirmBody"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No
    );
    if (answer != QMessageBox::Yes) return;

    emit backupCodeRegenerationRequested();
}

void EditProfileDialog::onDmMailboxToggled(bool checked) {
    socketManager.sendDmMailboxPreference(checked);
}