#include "EditProfileDialog.h"
#include "ui_editProfileDialog.h"
#include "../../../utils/ImageUtils.h"
#include "../../../utils/AuthUtils.h"

#include <QDebug>
#include <QFileDialog>
#include <QMessageBox>

EditProfileDialog::EditProfileDialog(User& user, SocketManager& socketManager, QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::EditProfileDialog)
    , currentUser(user)
    , socketManager(socketManager) {
    ui->setupUi(this);
    setMinimumSize(800,525);
    resize(800,525);

    profilePicturePath = currentUser.profilePicture();

    connect(ui->changePicButton, &QPushButton::clicked,
            this, &EditProfileDialog::onChangePictureButtonClicked);

    connect(ui->saveProfileButton, &QPushButton::clicked,
            this, &EditProfileDialog::onSaveProfileButtonClicked);

    connect(ui->savePasswordButton, &QPushButton::clicked,
            this, &EditProfileDialog::onSavePasswordButtonClicked);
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
    if (!filePath.isEmpty()) {
        profilePicture.load(filePath);
        profilePicturePath = filePath;
        updateProfilePicturePreview();
    }
}

void EditProfileDialog::updateProfilePicturePreview() {
    if (!profilePicture.isNull()) {
        QPixmap scaled = profilePicture.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        ui->profilePicLabel->setPixmap(scaled);
    }
}

void EditProfileDialog::onSaveProfileButtonClicked() {
    QString username = ui->usernameLineEdit->text();
    if (username.isEmpty()) {
        username = currentUser.username();
    }

    QString userId = QString::number(currentUser.userId());
    QString base64Image = QString(imageFileToBase64(profilePicturePath));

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
}

