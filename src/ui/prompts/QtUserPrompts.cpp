#include "QtUserPrompts.h"
#include "src/ui/base/PlainText.h"

#include "src/ui/base/Icons.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/shell/OverlayMessages.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QEventLoop>
#include <QFontDatabase>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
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

bool QtUserPrompts::confirmChoice(const QString& title, const QString& body, const QString& accept, const QString& reject) {
    auto* box = new QMessageBox(QMessageBox::Question, title, body, QMessageBox::NoButton);
    QPushButton* go = box->addButton(synapsys::ui::literalMnemonic(accept), QMessageBox::AcceptRole);
    QPushButton* stay = box->addButton(synapsys::ui::literalMnemonic(reject), QMessageBox::RejectRole);
    box->setDefaultButton(stay);
    box->setEscapeButton(stay);

    // Read as it is clicked: the box goes with its overlay before ask() returns.
    bool chosen = false;
    QObject::connect(box, &QMessageBox::buttonClicked, box, [&chosen, go](QAbstractButton* button) { chosen = button == go; });
    ask(box);
    return chosen;
}

bool QtUserPrompts::confirmDanger(const QString& title, const QString& body, const QString& accept, const QString& reject) {
    // The safe answer neutral and the default; the yes in the danger style, as the app's other undoing buttons are.
    auto* box = new QMessageBox(QMessageBox::Question, title, body, QMessageBox::NoButton);
    box->setTextFormat(Qt::PlainText);
    QPushButton* stay = box->addButton(synapsys::ui::literalMnemonic(reject), QMessageBox::RejectRole);
    QPushButton* go = box->addButton(synapsys::ui::literalMnemonic(accept), QMessageBox::AcceptRole);
    stay->setProperty("class", "secondary");
    go->setProperty("class", "destructive");
    box->setDefaultButton(stay);
    box->setEscapeButton(stay);

    bool chosen = false;
    QObject::connect(box, &QMessageBox::buttonClicked, box, [&chosen, go](QAbstractButton* button) { chosen = button == go; });
    ask(box);
    return chosen;
}

bool QtUserPrompts::confirmNewServerIdentity(const QString& serverName,
                                             const QString& fingerprint) {
    // The fingerprint comes first and stands alone, in a box of its own that
    // the name never reaches: whatever the server calls itself, it cannot
    // push a fingerprint of its choosing in front of the real one.
    auto* dialog = new QDialog;
    dialog->setObjectName("serverIdentityQuestion");
    dialog->setWindowTitle(QCoreApplication::translate("AppController", "messageBox.newServerIdentity.title"));
    dialog->setMinimumWidth(480);
    auto* v = new QVBoxLayout(dialog);
    v->setContentsMargins(10, 4, 10, 6);
    v->setSpacing(12);

    auto* intro = new QLabel(tr("label.newServerFingerprint"), dialog);
    intro->setTextFormat(Qt::PlainText);
    intro->setWordWrap(true);
    v->addWidget(intro);

    // In groups, eight to a line, so it can be read against the administrator's copy;
    // Copy takes it as it is, in one line.
    auto* box = new QFrame(dialog);
    box->setObjectName("stepIdBox");
    auto* boxLine = new QHBoxLayout(box);
    boxLine->setContentsMargins(14, 10, 10, 10);
    boxLine->setSpacing(12);
    const QStringList groups = fingerprint.split(QLatin1Char(':'));
    QStringList lines;
    for (qsizetype at = 0; at < groups.size(); at += 8) lines << groups.mid(at, 8).join(QLatin1Char(':'));
    auto* print = new QLabel(lines.join(QStringLiteral(":\n")), box);
    print->setObjectName("serverFingerprint");
    print->setTextFormat(Qt::PlainText);
    print->setTextInteractionFlags(Qt::TextSelectableByMouse);
    print->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    print->setAccessibleName(tr("label.fingerprint"));
    print->setAccessibleDescription(fingerprint);
    boxLine->addWidget(print, 1);
    auto* copy = new QPushButton(tr("button.copyFingerprint"), box);
    copy->setProperty("class", "secondary");
    copy->setCursor(Qt::PointingHandCursor);
    QObject::connect(copy, &QPushButton::clicked, copy, [copy, fingerprint] {
        QGuiApplication::clipboard()->setText(fingerprint);
        copy->setText(tr("button.copiedFingerprint"));
    });
    boxLine->addWidget(copy, 0, Qt::AlignVCenter);
    v->addWidget(box);

    // What it calls itself, and why that proves nothing: a warning.
    auto* warning = new QFrame(dialog);
    warning->setObjectName("stepWarning");
    auto* warningLine = new QHBoxLayout(warning);
    warningLine->setContentsMargins(12, 10, 12, 10);
    warningLine->setSpacing(10);
    auto* shield = new QLabel(warning);
    shield->setTextFormat(Qt::PlainText);  // Every label here is plain, the picture's too.
    shield->setPixmap(themedIcon(u"shield-alert").pixmap(18, 18));
    warningLine->addWidget(shield, 0, Qt::AlignTop);
    auto* named = new QLabel(tr("label.newServerNamed").arg(serverName), warning);
    named->setObjectName("serverClaimedName");
    named->setTextFormat(Qt::PlainText);
    named->setWordWrap(true);
    warningLine->addWidget(named, 1);
    v->addWidget(warning);

    auto* question = new QLabel(tr("label.newServerTrustQuestion"), dialog);
    question->setTextFormat(Qt::PlainText);
    question->setWordWrap(true);
    v->addWidget(question);

    // Not trusting is where Enter lands: trusting has to be chosen.
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    auto* no = new QPushButton(tr("button.dontTrustServer"), dialog);
    no->setObjectName("serverTrustNo");
    no->setProperty("class", "secondary");
    no->setDefault(true);
    auto* yes = new QPushButton(tr("button.trustServer"), dialog);
    yes->setObjectName("serverTrustYes");
    yes->setProperty("class", "primary");
    yes->setAutoDefault(false);
    QObject::connect(no, &QPushButton::clicked, dialog, &QDialog::reject);
    QObject::connect(yes, &QPushButton::clicked, dialog, &QDialog::accept);
    buttons->addWidget(no);
    buttons->addWidget(yes);
    v->addLayout(buttons);
    no->setFocus();

    identityQuestion_ = dialog;
    const bool trusted = ask(dialog) == QDialog::Accepted;
    // Answered: nothing is left to withdraw, even while the box is still being deleted.
    identityQuestion_ = nullptr;
    return trusted;
}

void QtUserPrompts::withdrawServerIdentityQuestion() {
    if (identityQuestion_) identityQuestion_->reject();
}

bool QtUserPrompts::askAcceptDmRequest(const QString& peerDisplayName) {
    auto* box = new QMessageBox;
    box->setWindowTitle(tr("messageBox.dmRequest.title"));
    box->setText(tr("messageBox.dmRequest.body").arg(peerDisplayName));

    QPushButton* acceptBtn = box->addButton(tr("label.accept"), QMessageBox::AcceptRole);
    box->addButton(tr("label.reject"), QMessageBox::RejectRole);

    bool accepted = false;
    dmRequestQuestions_.insert(peerDisplayName, box);

    // The wait is the context, not the box: the box can outlive this call by
    // an event or two, and a click then must not write to a frame long gone.
    ask(box, [box, &accepted, acceptBtn](QObject* context) {
        QObject::connect(box, &QMessageBox::buttonClicked, context, [&accepted, acceptBtn](QAbstractButton* clicked) {
            accepted = clicked == acceptBtn;
        });
    });

    // Another question about the same person may have taken the name meanwhile; that one stays.
    const auto held = dmRequestQuestions_.constFind(peerDisplayName);
    if (held != dmRequestQuestions_.constEnd() && (held->isNull() || held->data() == box)) dmRequestQuestions_.remove(peerDisplayName);
    return accepted;
}

void QtUserPrompts::withdrawDmRequestQuestion(const QString& peerDisplayName) {
    if (QPointer<QDialog> box = dmRequestQuestions_.value(peerDisplayName)) box->reject();
}

} // namespace synapsys::ui
