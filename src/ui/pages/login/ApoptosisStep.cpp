#include "ApoptosisStep.h"
#include "src/theme/Typography.h"

#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/crypto/SecretWipe.h"
#include "src/ui/account/OwnCodeDialog.h"
#include "src/crypto/ApoptosisCode.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLayout>
#include <QShowEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    /** @brief The card's widest, as the board draws it. */
    constexpr int kMaxWidth = 560;

    /** @brief The narrowest it gets: the code on one line. */
    constexpr int kMinWidth = 340;

    /** @brief A note with an icon beside its words: the amber advice, or the gray one about the server. */
    QFrame* noteBox(const char* name, const QString& icon, const QString& tone, QLabel*& text, QWidget* parent) {
        auto* box = new QFrame(parent);
        box->setObjectName(QString::fromLatin1(name));
        auto* row = new QHBoxLayout(box);
        row->setContentsMargins(12, 10, 12, 10);
        row->setSpacing(10);
        auto* mark = new QLabel(box);
        mark->setPixmap(synapsys::ui::tintedIcon(icon, tone).pixmap(16, 16));
        text = new QLabel(box);
        text->setObjectName(QStringLiteral("%1Text").arg(QString::fromLatin1(name)));
        text->setWordWrap(true);
        row->addWidget(mark, 0, Qt::AlignTop);
        row->addWidget(text, 1);
        return box;
    }
}

ApoptosisStep::ApoptosisStep(QWidget* parent) : QFrame(parent) {
    setObjectName("loginStepCard");
    // Its heading a size up from the recovery details', as the board draws it.
    setProperty("reveal", true);
    setMaximumWidth(kMaxWidth);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(36, 28, 36, 28);
    v->setSpacing(16);

    title_ = new QLabel(this);
    title_->setObjectName("loginStepTitle");
    title_->setAlignment(Qt::AlignHCenter);
    title_->setWordWrap(true);
    subtitle_ = new QLabel(this);
    subtitle_->setObjectName("loginStepSubtitle");
    subtitle_->setAlignment(Qt::AlignHCenter);
    auto* heads = new QVBoxLayout;
    heads->setSpacing(6);
    heads->addWidget(title_);
    heads->addWidget(subtitle_);
    v->addLayout(heads);

    explain_ = new QLabel(this);
    explain_->setObjectName("stepExplain");
    explain_->setWordWrap(true);
    v->addWidget(explain_);

    // Made on this device: shown as text, letter for letter.
    codeBox_ = synapsys::ui::plainLabel(new QLabel(this));
    codeBox_->setObjectName("stepCodeBox");
    codeBox_->setAlignment(Qt::AlignCenter);
    codeBox_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono = synapsys::theme::textFont(synapsys::theme::Text::Title, mono);
    mono.setLetterSpacing(QFont::PercentageSpacing, 106);
    codeBox_->setFont(mono);
    codeBox_->setMinimumHeight(52);
    v->addWidget(codeBox_);

    adviceNote_ = noteBox("stepWarning", QStringLiteral("warning"), QStringLiteral("warning-icon"), advice_, this);
    advice_->setTextFormat(Qt::RichText);
    v->addWidget(adviceNote_);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    useOwn_ = new QPushButton(this);
    copy_ = new QPushButton(this);
    copy_->setProperty("class", "secondary");
    buttons->addWidget(useOwn_);
    buttons->addWidget(copy_);
    buttons->addStretch(1);
    v->addLayout(buttons);

    offNote_ = noteBox("stepInfo", QStringLiteral("shield"), QStringLiteral("text-muted"), offText_, this);
    v->addWidget(offNote_);

    // Only when nothing is held to set the code with: a remembered sign-in typed no password.
    passwordLabel_ = new QLabel(this);
    passwordLabel_->setObjectName("stepBoxHeading");
    password_ = new QLineEdit(this);
    password_->setEchoMode(QLineEdit::Password);
    password_->setMaxLength(synapsys::utils::kPasswordMaxLength);
    auto* passwordBlock = new QVBoxLayout;
    passwordBlock->setSpacing(6);
    passwordBlock->addWidget(passwordLabel_);
    passwordBlock->addWidget(password_);
    v->addLayout(passwordBlock);

    written_ = new QCheckBox(this);
    v->addWidget(written_);

    error_ = new QLabel(this);
    error_->setObjectName("stepError");
    error_->setWordWrap(true);
    error_->setTextFormat(Qt::PlainText);
    error_->hide();
    v->addWidget(error_);

    finish_ = new QPushButton(this);
    finish_->setObjectName("stepNext");
    v->addWidget(finish_);

    connect(copy_, &QPushButton::clicked, this, [this] {
        if (!own_) QApplication::clipboard()->setText(code_);
    });
    connect(useOwn_, &QPushButton::clicked, this, &ApoptosisStep::chooseOwn);
    connect(written_, &QCheckBox::toggled, this, &ApoptosisStep::refreshFinish);
    connect(password_, &QLineEdit::textChanged, this, &ApoptosisStep::refreshFinish);
    connect(password_, &QLineEdit::returnPressed, finish_, &QPushButton::click);
    connect(finish_, &QPushButton::clicked, this, [this] {
        if (!finish_->isEnabled()) return;
        const QString password = own_ ? ownPassword_ : (askPassword_ ? password_->text() : QString());

        // Handed on as copies of their own: what is kept past this step must
        // survive clearCode() overwriting the buffers held here.
        emit finished(QString(code_.constData(), code_.size()), own_, QString(password.constData(), password.size()));
    });

    retranslate();
}

void ApoptosisStep::setUp(Occasion occasion, int step, int steps, bool armed, const QString& username, bool askPassword) {
    clearCode();
    occasion_ = occasion;
    step_ = step;
    steps_ = steps;
    armed_ = armed;
    username_ = username;
    askPassword_ = askPassword;

    code_ = synapsys::utils::newApoptosisCode();
    own_ = false;
    codeBox_->setText(code_);
    offNote_->setVisible(!armed_);
    passwordLabel_->setVisible(askPassword_);
    password_->setVisible(askPassword_);
    retranslate();
    setBusy(false);
}

void ApoptosisStep::clearCode() {
    // Off the clipboard too, if that is where it was put and it is still there.
    QClipboard* clipboard = QApplication::clipboard();
    if (!code_.isEmpty() && clipboard->text() == code_) clipboard->clear();

    // The widgets first, so nothing on screen still holds the text; then the
    // buffers themselves are overwritten, not a copy of them.
    codeBox_->clear();
    password_->clear();
    for (QString* secret : { &code_, &ownPassword_ }) synapsys::crypto::wipeShared(*secret);
    own_ = false;
    written_->setChecked(false);
    error_->hide();
}

void ApoptosisStep::setBusy(bool busy, const QString& error) {
    busy_ = busy;
    for (QWidget* w : { static_cast<QWidget*>(useOwn_), static_cast<QWidget*>(password_), static_cast<QWidget*>(written_) })
        w->setEnabled(!busy);
    // Nothing to copy once the holder's own was chosen: it is never shown.
    copy_->setEnabled(!busy && !own_);
    error_->setText(error);
    error_->setVisible(!error.isEmpty());
    refreshFinish();
}

void ApoptosisStep::refreshFinish() {
    const bool passwordThere = !askPassword_ || own_ || !password_->text().isEmpty();
    finish_->setEnabled(!busy_ && written_->isChecked() && passwordThere && !code_.isEmpty());
}

void ApoptosisStep::chooseOwn() {
    OwnCodeDialog dialog(username_, this);
    if (dialog.exec() != QDialog::Accepted) return;

    // The generated one is never used now: forgotten, and off the clipboard.
    QClipboard* clipboard = QApplication::clipboard();
    if (!own_ && clipboard->text() == code_) clipboard->clear();
    // Copies of their own, so wiping them later reaches no one else's buffer.
    const QString chosenCode = dialog.code();
    const QString chosenPassword = dialog.password();
    codeBox_->setText(tr("label.ownChosen"));
    synapsys::crypto::wipeShared(code_);
    synapsys::crypto::wipeShared(ownPassword_);
    code_ = QString(chosenCode.constData(), chosenCode.size());
    ownPassword_ = QString(chosenPassword.constData(), chosenPassword.size());
    own_ = true;

    // Never shown: whoever chose it knows it.
    copy_->setEnabled(false);
    passwordLabel_->hide();
    password_->hide();
    written_->setChecked(true);
    refreshFinish();
}

void ApoptosisStep::retranslate() {
    title_->setText(occasion_ == Occasion::NextSignIn ? tr("label.oneMoreTitle") : tr("label.title"));
    subtitle_->setVisible(occasion_ != Occasion::NextSignIn);
    // One call: the numbers never take each other's places.
    subtitle_->setText((occasion_ == Occasion::OwnerSetup ? tr("label.ownerStep") : tr("label.step"))
                           .arg(QString::number(step_), QString::number(steps_)));
    explain_->setText(tr("label.explain"));
    advice_->setText(tr("label.advice"));
    useOwn_->setText(tr("button.useOwn"));
    copy_->setText(tr("button.copy"));
    offText_->setText(tr("label.notArmed"));
    passwordLabel_->setText(tr("label.password"));
    written_->setText(tr("label.written"));
    finish_->setText(tr("button.finish"));
    if (own_) codeBox_->setText(tr("label.ownChosen"));
}

void ApoptosisStep::refit() {
    if (!layout() || width() <= 0) return;
    const int need = layout()->totalHeightForWidth(width());
    if (need > 0 && need != height()) setFixedHeight(need);
}

void ApoptosisStep::fitTo(int available) {
    setFixedWidth(std::clamp(available, kMinWidth, kMaxWidth));
    refit();
}

void ApoptosisStep::showEvent(QShowEvent* event) {
    QFrame::showEvent(event);
    refit();
}

bool ApoptosisStep::event(QEvent* event) {
    // Its own layout changed, as when the theme's fonts arrive or a note
    // shows: its height follows.
    const bool result = QFrame::event(event);
    if (event->type() == QEvent::LayoutRequest) refit();
    return result;
}

void ApoptosisStep::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QFrame::changeEvent(event);
}
