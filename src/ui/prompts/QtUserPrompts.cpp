#include "QtUserPrompts.h"

#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFontDatabase>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace synapsys::ui {

namespace {
    /** @brief Prompts outlast the login: what they say often comes as it ends. */
    OverlayOptions promptOptions() {
        OverlayOptions options;
        options.scope = Scope::App;
        return options;
    }
}

QtUserPrompts::QtUserPrompts(QWidget* parent)
    : parent_(parent) {}

void QtUserPrompts::notice(int icon, const QString& title, const QString& body) {
    if (!parent()) return;
    showNotice(parent(), static_cast<QMessageBox::Icon>(icon), title, body, promptOptions());
}

int QtUserPrompts::ask(QDialog* box, const std::function<void(QObject*)>& wire) {
    if (!parent()) {
        delete box;
        return 0;
    }
    int answer = 0;
    QEventLoop loop;
    // Read here, while the box is still there; it goes with its overlay.
    QObject::connect(box, &QDialog::finished, &loop, [&answer](int result) { answer = result; });
    if (wire) wire(&loop);
    Overlay* overlay = Overlay::open(box, parent(), promptOptions());
    QObject::connect(overlay, &Overlay::closed, &loop, &QEventLoop::quit);
    QObject::connect(overlay, &QObject::destroyed, &loop, &QEventLoop::quit);
    // A question waits for someone; the window says so if it is not in front.
    QApplication::alert(parent()->window());
    loop.exec(QEventLoop::DialogExec);
    return answer;
}

void QtUserPrompts::info(const QString& title, const QString& body) {
    notice(QMessageBox::Information, title, body);
}

void QtUserPrompts::warn(const QString& title, const QString& body) {
    notice(QMessageBox::Warning, title, body);
}

void QtUserPrompts::error(const QString& title, const QString& body) {
    notice(QMessageBox::Critical, title, body);
}

bool QtUserPrompts::confirm(const QString& title, const QString& body) {
    auto* box = new QMessageBox(QMessageBox::Question, title, body, QMessageBox::Yes | QMessageBox::No);
    box->setDefaultButton(QMessageBox::No);
    box->setEscapeButton(QMessageBox::No);
    return ask(box) == QMessageBox::Yes;
}

bool QtUserPrompts::confirmNewServerIdentity(const QString& serverName,
                                             const QString& fingerprint) {
    // The fingerprint comes first and stands alone, in a label of its own that
    // the name never reaches: whatever the server calls itself, it cannot
    // push a fingerprint of its choosing in front of the real one.
    auto* dialog = new QDialog;
    dialog->setObjectName("serverIdentityQuestion");
    dialog->setWindowTitle(QCoreApplication::translate("AppController", "messageBox.newServerIdentity.title"));
    auto* v = new QVBoxLayout(dialog);
    v->setSpacing(10);

    auto* intro = new QLabel(tr("label.newServerFingerprint"), dialog);
    intro->setTextFormat(Qt::PlainText);
    intro->setWordWrap(true);
    v->addWidget(intro);

    auto* print = new QLabel(fingerprint, dialog);
    print->setObjectName("serverFingerprint");
    print->setTextFormat(Qt::PlainText);
    print->setWordWrap(true);
    print->setTextInteractionFlags(Qt::TextSelectableByMouse);
    print->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    v->addWidget(print);

    auto* named = new QLabel(tr("label.newServerNamed").arg(serverName), dialog);
    named->setObjectName("serverClaimedName");
    named->setTextFormat(Qt::PlainText);
    named->setWordWrap(true);
    v->addWidget(named);

    auto* question = new QLabel(tr("label.newServerTrustQuestion"), dialog);
    question->setTextFormat(Qt::PlainText);
    question->setWordWrap(true);
    v->addWidget(question);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Yes | QDialogButtonBox::No, dialog);
    // No is where Enter lands: trusting has to be chosen.
    buttons->button(QDialogButtonBox::No)->setDefault(true);
    buttons->button(QDialogButtonBox::No)->setFocus();
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    v->addWidget(buttons);

    identityQuestion_ = dialog;
    const bool trusted = ask(dialog) == QDialog::Accepted;
    // Answered: nothing is left to withdraw, even while the box is still being deleted.
    identityQuestion_ = nullptr;
    return trusted;
}

void QtUserPrompts::withdrawServerIdentityQuestion() {
    if (identityQuestion_) identityQuestion_->reject();
}

bool QtUserPrompts::askAcceptDmRequest(const QString& peerDisplayName, DmMode mode) {
    auto* box = new QMessageBox;
    box->setWindowTitle(tr("messageBox.dmRequest.title"));
    // Only a client from before history could be switched asks for an
    // ephemeral start; everyone else starts saved and can change it later.
    box->setText(mode == DmMode::Ephemeral ? tr("messageBox.dmRequestEphemeral.body").arg(peerDisplayName)
                                           : tr("messageBox.dmRequest.body").arg(peerDisplayName));

    QPushButton* acceptBtn = box->addButton(tr("label.accept"), QMessageBox::AcceptRole);
    box->addButton(tr("label.reject"), QMessageBox::RejectRole);
    bool accepted = false;
    // The wait is the context, not the box: the box can outlive this call by
    // an event or two, and a click then must not write to a frame long gone.
    ask(box, [box, &accepted, acceptBtn](QObject* context) {
        QObject::connect(box, &QMessageBox::buttonClicked, context, [&accepted, acceptBtn](QAbstractButton* clicked) {
            accepted = clicked == acceptBtn;
        });
    });
    return accepted;
}

} // namespace synapsys::ui
