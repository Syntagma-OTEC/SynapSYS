#include "BackupCodesDialog.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTextEdit>
#include <QTextStream>
#include <QVBoxLayout>

BackupCodesDialog::BackupCodesDialog(const QStringList& backupCodes, QWidget* parent)
    : QDialog(parent), backupCodes_(backupCodes)
{
    setWindowTitle(tr("label.newBackupCodesTitle"));
    setMinimumWidth(520);
    setMinimumHeight(420);
    setModal(true);

    QVBoxLayout* layout = new QVBoxLayout(this);

    QLabel* warning = new QLabel(tr("label.newBackupCodesWarning"), this);
    warning->setWordWrap(true);
    warning->setStyleSheet("color: red;");
    layout->addWidget(warning);

    layout->addSpacing(6);

    QLabel* info = new QLabel(tr("label.newBackupCodesInfo"), this);
    info->setWordWrap(true);
    layout->addWidget(info);

    QTextEdit* codesDisplay = new QTextEdit(this);
    codesDisplay->setReadOnly(true);
    codesDisplay->setFont(QFont("monospace", 11));
    codesDisplay->setText(backupCodes.join("\n"));
    layout->addWidget(codesDisplay, 1);

    layout->addSpacing(8);

    QHBoxLayout* btnLayout = new QHBoxLayout();
    QPushButton* saveBtn  = new QPushButton(tr("label.saveAsTxtButton"), this);
    QPushButton* closeBtn = new QPushButton(tr("label.closeButton"), this);
    btnLayout->addWidget(saveBtn);
    btnLayout->addWidget(closeBtn);
    layout->addLayout(btnLayout);

    connect(saveBtn,  &QPushButton::clicked, this, &BackupCodesDialog::saveToFile);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
}

void BackupCodesDialog::saveToFile() {
    QString path = QFileDialog::getSaveFileName(
        this,
        tr("label.saveCredentialsDialogTitle"),
        QDir::homePath() + "/synapsys_backup_codes.txt",
        tr("label.textFilesFilter")
    );
    if (path.isEmpty()) return;

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, tr("label.errorTitle"), tr("errorMsg.fileWriteFailed"));
        return;
    }

    QTextStream out(&file);
    out << tr("fileExport.header") << "\n";
    out << tr("fileExport.generated") << " " << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
    out << "========================================\n\n";
    out << tr("fileExport.backupCodesLabel") << "\n";
    for (const QString& code : backupCodes_)
        out << code << "\n";
    out << "\n========================================\n";
    out << tr("fileExport.securityWarning1") << "\n";
    out << tr("fileExport.securityWarning2") << "\n";
    file.close();

    QMessageBox::information(this, tr("label.savedTitle"), tr("label.savedBody"));
}
