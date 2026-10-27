#include "LockPage.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/PlainText.h"
#include "src/ui/SecretWipe.h"
#include "src/ui/pages/ApoptosisCodePage.h"
#include "src/utils/PasswordPolicy.h"

#include <QEvent>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

namespace {
    constexpr int kCardWidth = 400;
    constexpr int kAvatar = 64;

    /** @return The account's first letter on a circle, as an account without a picture shows. */
    QPixmap initialAvatar(const QString& username, qreal ratio) {
        QPixmap pixmap(QSize(kAvatar, kAvatar) * ratio);
        pixmap.setDevicePixelRatio(ratio);
        pixmap.fill(Qt::transparent);

        const auto& colors = synapsys::theme::ThemeColors::instance();
        QPainter p(&pixmap);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(colors.color("accent"));
        p.drawEllipse(QRectF(0, 0, kAvatar, kAvatar));

        QFont font = p.font();
        font.setPixelSize(22);
        font.setWeight(QFont::DemiBold);
        p.setFont(font);
        p.setPen(Qt::white);
        const QString initial = username.isEmpty() ? QString() : QString(username.at(0).toUpper());
        p.drawText(QRectF(0, 0, kAvatar, kAvatar), Qt::AlignCenter, initial);
        return pixmap;
    }
}

LockPage::LockPage(synapsys::ui::Scope scope, const QString& username, const QString& serverName, QWidget* parent)
    : Page(pageKey(), scope, parent) {
    // Closed only by the password, or by signing out.
    setClosable(false);
    setTitleShown(false);
    setFullWidth(true);

    auto* bodyLayout = new QVBoxLayout(body());
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    scroll_ = new QScrollArea(body());
    scroll_->setObjectName("loginScroll");
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->viewport()->setAutoFillBackground(false);
    auto* stage = new QWidget;
    stage->setObjectName("loginStage");
    auto* stageLayout = new QVBoxLayout(stage);
    stageLayout->setContentsMargins(16, 24, 16, 24);

    // The card: who is signed in where, then the password.
    auto* card = new QFrame(stage);
    card->setObjectName("loginCard");
    card->setFixedWidth(kCardWidth);
    card_ = card;
    auto* v = new QVBoxLayout(card);
    v->setContentsMargins(36, 32, 36, 32);
    v->setSpacing(16);

    auto* who = new QVBoxLayout;
    who->setSpacing(10);
    auto* avatar = new QLabel(card);
    avatar->setFixedSize(kAvatar, kAvatar);
    avatar->setPixmap(initialAvatar(username, devicePixelRatioF()));
    auto* title = new QLabel(tr("label.welcomeBack"), card);
    title->setObjectName("lockTitle");
    auto* where = synapsys::ui::plainLabel(new QLabel(tr("label.accountOn").arg(username, serverName), card));
    where->setObjectName("loginSubtitle");
    where->setWordWrap(true);
    where->setAlignment(Qt::AlignCenter);
    who->addWidget(avatar, 0, Qt::AlignHCenter);
    who->addWidget(title, 0, Qt::AlignHCenter);
    who->addWidget(where);
    v->addLayout(who);

    auto* field = new QVBoxLayout;
    field->setSpacing(6);
    auto* label = new QLabel(tr("label.password"), card);
    label->setProperty("class", "fieldLabel");
    password_ = new QLineEdit(card);
    password_->setEchoMode(QLineEdit::Password);
    password_->setMaxLength(synapsys::utils::kPasswordMaxLength);
    label->setBuddy(password_);
    field->addWidget(label);
    field->addWidget(password_);
    v->addLayout(field);

    error_ = new QLabel(card);
    error_->setObjectName("stepError");
    error_->setWordWrap(true);
    error_->setTextFormat(Qt::PlainText);
    error_->hide();
    v->addWidget(error_);

    unlock_ = new QPushButton(tr("button.unlock"), card);
    unlock_->setObjectName("loginPrimary");
    unlock_->setProperty("class", "primary");
    unlock_->setDefault(true);
    v->addWidget(unlock_);

    signOut_ = new QPushButton(tr("button.signOutInstead"), card);
    signOut_->setProperty("class", "link");
    signOut_->setCursor(Qt::PointingHandCursor);
    // A link has no least height of its own: kept whole, so a short window scrolls the card instead.
    signOut_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    v->addWidget(signOut_, 0, Qt::AlignHCenter);

    stageLayout->addStretch(1);
    stageLayout->addWidget(card, 0, Qt::AlignHCenter);
    stageLayout->addStretch(1);
    scroll_->setWidget(stage);
    bodyLayout->addWidget(scroll_);

    for (QScrollBar* bar : { scroll_->verticalScrollBar(), scroll_->horizontalScrollBar() })
        connect(bar, &QScrollBar::valueChanged, this, qOverload<>(&QWidget::update));

    // Its height follows what it holds: the error's lines, a long name.
    card_->installEventFilter(this);

    connect(unlock_, &QPushButton::clicked, this, &LockPage::submit);
    connect(password_, &QLineEdit::returnPressed, this, &LockPage::submit);
    connect(signOut_, &QPushButton::clicked, this, &LockPage::signOutRequested);
}

QWidget* LockPage::initialFocus() {
    return password_;
}

void LockPage::setBusy(bool busy, const QString& error) {
    password_->setEnabled(!busy);
    unlock_->setEnabled(!busy);
    signOut_->setEnabled(!busy);

    error_->setText(error);
    error_->setVisible(!error.isEmpty());
    if (!busy) password_->setFocus(Qt::OtherFocusReason);
}

void LockPage::submit() {
    if (!password_->isEnabled() || password_->text().isEmpty()) return;

    // Out of the field before anything else: nothing is left in it to read.
    QString password = password_->text();
    password_->clear();
    setBusy(true);
    emit unlockRequested(password);
    synapsys::ui::wipeInPlace(password);
}

void LockPage::refit() {
    // A word-wrapped line's height is only known at the card's width, which a layout does not ask for.
    const int height = card_->layout()->totalHeightForWidth(card_->width());
    if (height > 0 && height != card_->height()) card_->setFixedHeight(height);
}

void LockPage::showEvent(QShowEvent* event) {
    Page::showEvent(event);
    refit();
}

bool LockPage::eventFilter(QObject* watched, QEvent* event) {
    if (watched == card_ && event->type() == QEvent::LayoutRequest) refit();
    return Page::eventFilter(watched, event);
}

void LockPage::paintEvent(QPaintEvent*) {
    paintStepGlow(this, QRect(card_->mapTo(this, QPoint(0, 0)), card_->size()));
}
