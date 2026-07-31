#include "src/ui/components/dialogs/RecoveryDialog.h"
#include "src/utils/AuthUtils.h"
#include "src/utils/Bip39.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QMessageBox>
#include <QLabel>
#include <QRegularExpression>

using namespace synapsys::crypto;

RecoveryDialog::RecoveryDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("label.dialogTitle"));
    setMinimumWidth(460);
    setMinimumHeight(420);
    setModal(true);

    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    QLabel* info = new QLabel(
        tr("label.infoText"),
        this
    );
    info->setWordWrap(true);
    mainLayout->addWidget(info);
    mainLayout->addSpacing(6);

    tabs = new QTabWidget(this);

    // -------------------------------------------------------------------------
    // Tab 1 — Backup code
    // -------------------------------------------------------------------------
    QWidget* bcTab = new QWidget();
    QFormLayout* bcForm = new QFormLayout(bcTab);

    bcAccountIdInput       = new QLineEdit(bcTab);
    bcCodeInput            = new QLineEdit(bcTab);
    bcNewPasswordInput     = new QLineEdit(bcTab);
    bcConfirmPasswordInput = new QLineEdit(bcTab);

    bcAccountIdInput->setPlaceholderText(tr("placeholder.accountId"));
    bcCodeInput->setPlaceholderText(tr("placeholder.backupCode"));
    bcNewPasswordInput->setEchoMode(QLineEdit::Password);
    bcConfirmPasswordInput->setEchoMode(QLineEdit::Password);

    bcForm->addRow(tr("label.accountIdInput"),       bcAccountIdInput);
    bcForm->addRow(tr("label.backupCodeInput"),       bcCodeInput);
    bcForm->addRow(tr("label.newPasswordInput"),      bcNewPasswordInput);
    bcForm->addRow(tr("label.confirmPasswordInput"),  bcConfirmPasswordInput);

    tabs->addTab(bcTab, tr("label.tabBackupCode"));

    // -------------------------------------------------------------------------
    // Tab 2 — Seed phrase
    // -------------------------------------------------------------------------
    QWidget* spTab = new QWidget();
    QFormLayout* spForm = new QFormLayout(spTab);

    spAccountIdInput       = new QLineEdit(spTab);
    spUsernameInput        = new QLineEdit(spTab);
    spPhraseInput          = new QTextEdit(spTab);
    spNewPasswordInput     = new QLineEdit(spTab);
    spConfirmPasswordInput = new QLineEdit(spTab);

    spAccountIdInput->setPlaceholderText(tr("placeholder.accountId"));
    spUsernameInput->setPlaceholderText(tr("placeholder.username"));
    spPhraseInput->setPlaceholderText(
        tr("placeholder.seedPhrase")
    );
    spPhraseInput->setMaximumHeight(80);
    spNewPasswordInput->setEchoMode(QLineEdit::Password);
    spConfirmPasswordInput->setEchoMode(QLineEdit::Password);

    spForm->addRow(tr("label.accountIdInput"),       spAccountIdInput);
    spForm->addRow(tr("label.usernameInput"),         spUsernameInput);
    spForm->addRow(tr("label.seedPhraseInput"),       spPhraseInput);
    spForm->addRow(tr("label.newPasswordInput"),      spNewPasswordInput);
    spForm->addRow(tr("label.confirmPasswordInput"),  spConfirmPasswordInput);

    tabs->addTab(spTab, tr("label.tabSeedPhrase"));

    mainLayout->addWidget(tabs);
    mainLayout->addSpacing(8);

    // Buttons
    QHBoxLayout* btnLayout = new QHBoxLayout();
    confirmButton = new QPushButton(tr("label.recoverButton"), this);
    cancelButton  = new QPushButton(tr("label.cancelButton"), this);
    btnLayout->addWidget(confirmButton);
    btnLayout->addWidget(cancelButton);
    mainLayout->addLayout(btnLayout);

    connect(confirmButton, &QPushButton::clicked, this, &RecoveryDialog::onConfirmClicked);
    connect(cancelButton,  &QPushButton::clicked, this, &QDialog::reject);
}

void RecoveryDialog::onConfirmClicked() {
    if (tabs->currentIndex() == 0) {
        // Backup code flow
        QString accId   = bcAccountIdInput->text().trimmed().toUpper();
        QString code    = bcCodeInput->text().trimmed().toUpper();
        QString newPwd  = bcNewPasswordInput->text();
        QString confPwd = bcConfirmPasswordInput->text();

        if (accId.isEmpty() || code.isEmpty() || newPwd.isEmpty() || confPwd.isEmpty()) {
            QMessageBox::warning(this, tr("label.missingFieldsTitle"), tr("errorMsg.missingFields"));
            return;
        }
        if (newPwd != confPwd) {
            QMessageBox::warning(this, tr("label.passwordMismatchTitle"), tr("errorMsg.passwordMismatch"));
            return;
        }

        QString newHash = QString::fromStdString(hashPassword(newPwd.toStdString()));
        emit backupCodeRecoveryRequested(accId, code, newHash);
        accept();

    } else {
        // Seed phrase flow
        QString accId    = spAccountIdInput->text().trimmed().toUpper();
        QString username = spUsernameInput->text().trimmed();
        QString phraseRaw = spPhraseInput->toPlainText().trimmed().toLower();
        QString newPwd   = spNewPasswordInput->text();
        QString confPwd  = spConfirmPasswordInput->text();

        if (accId.isEmpty() || username.isEmpty() || phraseRaw.isEmpty() ||
            newPwd.isEmpty() || confPwd.isEmpty()) {
            QMessageBox::warning(this, tr("label.missingFieldsTitle"), tr("errorMsg.missingFields"));
            return;
        }
        if (newPwd != confPwd) {
            QMessageBox::warning(this, tr("label.passwordMismatchTitle"), tr("errorMsg.passwordMismatch"));
            return;
        }

        QStringList words = phraseRaw.split(QRegularExpression("\\s+"),
                                             Qt::SkipEmptyParts);
        if (!validateMnemonic(words)) {
            QMessageBox::warning(this, tr("label.invalidPhraseTitle"),
                tr("errorMsg.invalidPhrase"));
            return;
        }

        QString newHash = QString::fromStdString(hashPassword(newPwd.toStdString()));
        emit seedPhraseRecoveryRequested(accId, username, words, newHash);
        accept();
    }
}

// Accessors
QString     RecoveryDialog::accountId()   const { return tabs->currentIndex() == 0 ? bcAccountIdInput->text().trimmed().toUpper() : spAccountIdInput->text().trimmed().toUpper(); }
QString     RecoveryDialog::newPassword() const { return tabs->currentIndex() == 0 ? bcNewPasswordInput->text() : spNewPasswordInput->text(); }
QString     RecoveryDialog::backupCode()  const { return bcCodeInput->text().trimmed().toUpper(); }
QString     RecoveryDialog::username()    const { return spUsernameInput->text().trimmed(); }
QStringList RecoveryDialog::phrase()      const {
    return spPhraseInput->toPlainText().trimmed().toLower()
        .split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
}
int RecoveryDialog::activeTab() const { return tabs->currentIndex(); }