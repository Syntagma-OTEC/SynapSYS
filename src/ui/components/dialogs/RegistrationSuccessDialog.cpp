#include "src/ui/components/dialogs/RegistrationSuccessDialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QTextEdit>
#include <QPushButton>
#include <QFileDialog>
#include <QFile>
#include <QTextStream>
#include <QMessageBox>
#include <QDateTime>
#include <QTabWidget>
#include <QFont>
#include <QDir>

RegistrationSuccessDialog::RegistrationSuccessDialog(
    const QString& accountId,
    const QStringList& backupCodes,
    const QStringList& mnemonic,
    QWidget* parent
) : QDialog(parent), accountId_(accountId), backupCodes_(backupCodes), mnemonic_(mnemonic)
{
    setWindowTitle(tr("label.dialogTitle"));
    setMinimumWidth(600);
    setMinimumHeight(500);
    setModal(true);

    QVBoxLayout* layout = new QVBoxLayout(this);

    // Warning banner
    QLabel* warning = new QLabel(
        tr("label.warningBanner"),
        this
    );
    warning->setWordWrap(true);
    warning->setStyleSheet("color: red;");
    layout->addWidget(warning);

    layout->addSpacing(6);

    // Account ID
    QLabel* idLabel = new QLabel(tr("label.accountIdHeader"), this);
    layout->addWidget(idLabel);

    QLabel* idDisplay = new QLabel(accountId, this);
    idDisplay->setTextInteractionFlags(Qt::TextSelectableByMouse);
    idDisplay->setStyleSheet("font-family: monospace; font-size: 13px; font-weight: bold; padding: 4px;");
    layout->addWidget(idDisplay);

    layout->addSpacing(8);

    // Tab widget for backup codes and seed phrase
    QTabWidget* tabs = new QTabWidget(this);

    // --- Tab 1: Backup codes ---
    QWidget* codesTab = new QWidget();
    QVBoxLayout* codesLayout = new QVBoxLayout(codesTab);

    QLabel* codesInfo = new QLabel(
        tr("label.backupCodesInfo"),
        codesTab
    );
    codesInfo->setWordWrap(true);
    codesLayout->addWidget(codesInfo);

    QTextEdit* codesDisplay = new QTextEdit(codesTab);
    codesDisplay->setReadOnly(true);
    codesDisplay->setFont(QFont("monospace", 11));
    codesDisplay->setText(backupCodes.join("\n"));
    codesLayout->addWidget(codesDisplay);
    tabs->addTab(codesTab, tr("label.tabBackupCodes"));

    // --- Tab 2: Seed phrase ---
    QWidget* seedTab = new QWidget();
    QVBoxLayout* seedLayout = new QVBoxLayout(seedTab);

    QLabel* seedInfo = new QLabel(
        tr("label.seedPhraseInfo"),
        seedTab
    );
    seedInfo->setWordWrap(true);
    seedLayout->addWidget(seedInfo);

    QTextEdit* seedDisplay = new QTextEdit(seedTab);
    seedDisplay->setReadOnly(true);
    seedDisplay->setFont(QFont("monospace", 13));
    seedDisplay->setText(mnemonic.join("  "));
    seedDisplay->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    seedLayout->addWidget(seedDisplay, 1);

    tabs->addTab(seedTab, tr("label.tabSeedPhrase"));

    layout->addWidget(tabs);
    layout->addSpacing(8);

    // Buttons
    QHBoxLayout* btnLayout = new QHBoxLayout();
    QPushButton* saveBtn  = new QPushButton(tr("label.saveAsTxtButton"), this);
    QPushButton* closeBtn = new QPushButton(tr("label.closeButton"), this);
    btnLayout->addWidget(saveBtn);
    btnLayout->addWidget(closeBtn);
    layout->addLayout(btnLayout);

    connect(saveBtn,  &QPushButton::clicked, this, &RegistrationSuccessDialog::saveToFile);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
}

void RegistrationSuccessDialog::saveToFile() {
    QString path = QFileDialog::getSaveFileName(
        this,
        tr("label.saveCredentialsDialogTitle"),
        QDir::homePath() + "/synapsys_credentials.txt",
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
    out << tr("fileExport.accountIdLabel") << "\n" << accountId_ << "\n\n";
    out << tr("fileExport.backupCodesLabel") << "\n";
    for (const QString& code : backupCodes_)
        out << code << "\n";
    out << "\n" << tr("fileExport.seedPhraseLabel") << "\n";
    out << mnemonic_.join(" ") << "\n";
    out << "\n========================================\n";
    out << tr("fileExport.securityWarning1") << "\n";
    out << tr("fileExport.securityWarning2") << "\n";
    file.close();

    QMessageBox::information(this, tr("label.savedTitle"), tr("label.savedBody"));
}