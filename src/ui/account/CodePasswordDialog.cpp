#include "CodePasswordDialog.h"

#include "src/controllers/session/AuthController.h"
#include "src/crypto/ApoptosisCode.h"
#include "src/crypto/SecretWipe.h"
#include "src/network/SocketManager.h"
#include "src/theme/Typography.h"
#include "src/ui/base/PlainText.h"

#include <QApplication>
#include <QClipboard>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

CodePasswordDialog::CodePasswordDialog(Change change, synapsys::network::SocketManager& socketManager,
                                       synapsys::controller::AuthController& auth, QWidget* parent)
    : PasswordConfirmDialog(QStringLiteral("codePasswordDialog"),
                            change == Change::NewCode ? tr("label.newCodeTitle") : tr("label.removeExtraTitle"),
                            change == Change::NewCode ? tr("label.newCodeIntro") : tr("label.removeExtraIntro"), tr("label.password"),
                            change == Change::NewCode ? tr("button.useThisCode") : tr("button.removeExtra"),
                            change != Change::NewCode, parent),
      change_(change), auth_(auth) {
    // The new code, shown once, with its copy button: it works once the password says so.
    if (change_ == Change::NewCode) {
        code_ = synapsys::utils::newApoptosisCode();
        auto* box = synapsys::ui::plainLabel(new QLabel(code_, this));
        box->setObjectName("stepCodeBox");
        box->setAlignment(Qt::AlignCenter);
        box->setTextInteractionFlags(Qt::TextSelectableByMouse);
        box->setFont(synapsys::theme::monospaceFont(synapsys::theme::Text::Title, QFont::DemiBold));
        box->setMinimumHeight(52);
        parts()->addWidget(box);

        auto* copy = new QPushButton(tr("button.copy"), this);
        copy->setProperty("class", "secondary");
        connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(code_); });
        parts()->addWidget(copy, 0, Qt::AlignLeft);
    }

    // The answer to what this dialog sent, while it is open; a connection that ends meanwhile never answers.
    connect(&socketManager.account(), &synapsys::network::AccountSecurity::apoptosisAnswered, this, [this](bool ok, const QString& error) {
        if (!busy()) return;
        if (ok) finish();
        else refuse(error);
    });
    connect(&socketManager, &synapsys::network::SocketManager::connectionEnded, this, [this] {
        if (busy()) refuse(tr("label.connectionEnded"));
    });
}

CodePasswordDialog::~CodePasswordDialog() {
    // Off the clipboard too, if it is still there.
    QClipboard* clipboard = QApplication::clipboard();
    if (!code_.isEmpty() && clipboard->text() == code_) clipboard->clear();
    synapsys::crypto::wipeShared(code_);
}

void CodePasswordDialog::submit(const QString& password) {
    // A copy of its own: the derivation may still run when this dialog goes and overwrites its code.
    if (change_ == Change::NewCode) auth_.setApoptosisCode(password, QString(code_.constData(), code_.size()), false);
    else auth_.removeApoptosisCode(password);
}
