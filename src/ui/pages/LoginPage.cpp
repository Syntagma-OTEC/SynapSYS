#include "LoginPage.h"
#include "ui_loginPage.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/PageShade.h"
#include "src/ui/components/elements/PasswordChecklist/PasswordChecklist.h"
#include "src/ui/components/elements/Sidebar/PanelButton.h"
#include "src/ui/pages/login/ApoptosisStep.h"
#include "src/ui/pages/login/RecoveryForm.h"
#include "src/ui/pages/login/LoginFields.h"
#include "src/ui/pages/login/RecoveryStep.h"
#include "src/ui/pages/login/RegisterForm.h"
#include "src/ui/PlainText.h"
#include "src/ui/Icons.h"

#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QRadialGradient>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QVBoxLayout>

namespace {
    /** @brief How large the icon over the heading is. */
    constexpr int kLogoSize = 72;

    /** @brief Under this width the servers fold away: the rail beside a card, with room around it. */
    constexpr int kFoldServersBelow = 760;

    /** @brief From this width of the stage the rules' card is beside the form; under it, below. */
    constexpr int kSideBySideFrom = 820;

    /** @brief How wide the rules' card is beside the form. */
    constexpr int kSideCardWidth = 320;

    /** @brief Where the button for the folded servers sits, from the top left. */
    constexpr int kServersButtonInset = 12;

    /** @brief The room around the cards, kept when they are taller than the window and scroll; less in a narrow one. */
    constexpr int kStageMargin = 32;
    constexpr int kNarrowStageMargin = 12;
    constexpr int kNarrowStageBelow = 560;
}

LoginPage::LoginPage(QWidget* parent) : QWidget(parent), ui_(new Ui::LoginPage) {
    setObjectName("loginPage");
    ui_->setupUi(this);
    // Names the server, in its own words: shown as text, never as markup.
    synapsys::ui::plainLabel(ui_->loginSubtitle);

    register_ = new RegisterForm(ui_->loginViews);
    recovery_ = new RecoveryForm(ui_->loginViews);
    ui_->viewsLayout->addWidget(register_);
    ui_->viewsLayout->addWidget(recovery_);

    // Beside the card while a new password is chosen: what it has to be, and
    // why the app is what holds it to that.
    sideCard_ = new QFrame(ui_->loginStage);
    sideCard_->setObjectName("loginSideCard");
    sideCard_->setFixedWidth(kSideCardWidth);

    auto* side = new QVBoxLayout(sideCard_);
    side->setContentsMargins(28, 32, 28, 32);
    side->setSpacing(10);

    rulesHeading_ = new QLabel(sideCard_);
    rulesHeading_->setObjectName("loginSideHeading");
    side->addWidget(rulesHeading_);
    side->addWidget(register_->checklist());
    side->addWidget(recovery_->checklist());
    register_->checklist()->setWrapping(true);
    recovery_->checklist()->setWrapping(true);
    side->addSpacing(18);

    whyHeading_ = new QLabel(sideCard_);
    whyHeading_->setObjectName("loginSideHeading");
    whyText_ = new QLabel(sideCard_);
    whyText_->setObjectName("loginSideText");
    whyText_->setWordWrap(true);
    side->addWidget(whyHeading_);
    side->addWidget(whyText_);
    side->addStretch(1);

    // The two cards side by side where the one card was; alone, it sits exactly as before.
    auto* cards = new QWidget(ui_->loginStage);
    cards->setObjectName("loginCards");
    auto* row = new QHBoxLayout(cards);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(20);
    ui_->stageLayout->removeWidget(ui_->loginCard);
    row->addWidget(ui_->loginCard);
    row->addWidget(sideCard_);
    cards_ = cards;

    // Over the register form: what the chosen server said of its Apoptosis Codes, before anyone joins.
    codesNote_ = new QFrame(ui_->loginStage);
    codesNote_->setObjectName("loginCodesNote");
    auto* noteRow = new QHBoxLayout(codesNote_);
    noteRow->setContentsMargins(16, 12, 16, 12);
    noteRow->setSpacing(12);
    codesIcon_ = new QLabel(codesNote_);
    codesText_ = new QLabel(codesNote_);
    codesText_->setObjectName("loginCodesText");
    codesText_->setWordWrap(true);
    codesText_->setTextFormat(Qt::RichText);
    codesLink_ = new QLabel(codesNote_);
    codesLink_->setObjectName("loginCodesLink");
    codesLink_->setTextFormat(Qt::RichText);
    codesLink_->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    connect(codesLink_, &QLabel::linkActivated, this, [this] { emit aboutServerRequested(); });
    noteRow->addWidget(codesIcon_, 0, Qt::AlignTop);
    noteRow->addWidget(codesText_, 1);
    noteRow->addWidget(codesLink_, 0, Qt::AlignVCenter);
    codesNote_->hide();

    // The recovery details after a new account, in place of the forms until Next.
    step_ = new RecoveryStep(ui_->loginStage);
    step_->hide();
    connect(step_, &RecoveryStep::finished, this, [this] {
        step_->clearDetails();
        step_->hide();
        emit recoveryStepFinished();

        // Step 3, in the same place: the new account's Apoptosis Code.
        codeStep_->setUp(ApoptosisStep::Occasion::Registration, 3, synapsys::ui::login::kRegistrationSteps,
                         codesState_ == 1, stepUsername_, false);
        codeStep_->show();
        fitToWidth();
        stageScroll_->verticalScrollBar()->setValue(0);
        update();
    });

    // The code after the recovery details, until Finish; then signing in under the new name.
    codeStep_ = new ApoptosisStep(ui_->loginStage);
    codeStep_->hide();
    connect(codeStep_, &ApoptosisStep::finished, this, [this](const QString& code, bool own, const QString&) {
        emit apoptosisStepFinished(code, own);
        stepShown_ = false;
        codeStep_->clearCode();
        codeStep_->hide();
        cards_->show();
        refreshServersEnabled();
        showSignIn(stepUsername_);
        stepUsername_.clear();
    });

    // The notice, the cards and the step, one under the other.
    column_ = new QWidget(ui_->loginStage);
    column_->setObjectName("loginColumn");
    auto* columnLayout = new QVBoxLayout(column_);
    columnLayout->setContentsMargins(0, 0, 0, 0);
    columnLayout->setSpacing(16);
    columnLayout->addWidget(codesNote_);
    columnLayout->addWidget(cards, 0, Qt::AlignHCenter);
    columnLayout->addWidget(step_);
    columnLayout->addWidget(codeStep_, 0, Qt::AlignHCenter);

    // Centred across by the columns stretching either side, not by alignment: an aligned widget is asked
    // how tall it is for the whole cell's width, and the cards, narrower than that, got too little height.
    ui_->stageLayout->addWidget(column_, 0, 1, Qt::AlignVCenter);
    ui_->stageLayout->setColumnStretch(0, 1);
    ui_->stageLayout->setColumnStretch(2, 1);
    ui_->stageLayout->setContentsMargins(kStageMargin, kStageMargin, kStageMargin, kStageMargin);
    cardsRow_ = row;

    // The stage scrolls when the window is shorter than the cards; the page's glow shows through it.
    stageScroll_ = new QScrollArea(this);
    stageScroll_->setObjectName("loginScroll");
    stageScroll_->setFrameShape(QFrame::NoFrame);
    stageScroll_->setWidgetResizable(true);
    stageScroll_->viewport()->setAutoFillBackground(false);
    ui_->pageLayout->removeWidget(ui_->loginStage);
    stageScroll_->setWidget(ui_->loginStage);
    ui_->pageLayout->addWidget(stageScroll_);

    // The glow follows the cards as they scroll.
    for (QScrollBar* bar : { stageScroll_->verticalScrollBar(), stageScroll_->horizontalScrollBar() })
        connect(bar, &QScrollBar::valueChanged, this, qOverload<>(&QWidget::update));

    // Folded away, the servers open from a button at the top left, over a shade that closes them.
    serversButton_ = new PanelButton(QStringLiteral(":/icons/assets/icons/menu.svg"), QStringLiteral("text-bright"), this);
    serversButton_->setObjectName("loginServersButton");
    serversButton_->move(kServersButtonInset, kServersButtonInset);
    serversButton_->hide();
    connect(serversButton_, &QToolButton::clicked, this, [this] { openServers(!serversOpen_); });

    shade_ = new synapsys::ui::PageShade(this);
    connect(shade_, &synapsys::ui::PageShade::clicked, this, [this] { openServers(false); });

    // A server picked from them closes them again.
    connect(ui_->serverListView, &QAbstractItemView::clicked, this, [this] { openServers(false); });

    connect(register_, &RegisterForm::cancelled, this, [this] { showSignIn(); });
    connect(recovery_, &RecoveryForm::cancelled, this, [this] { showSignIn(); });

    // Enter in either field signs in, as the button does.
    connect(ui_->inputUname, &QLineEdit::returnPressed, ui_->btnLogin, &QPushButton::click);
    connect(ui_->inputPass, &QLineEdit::returnPressed, ui_->btnLogin, &QPushButton::click);

    refreshLogo();
    retranslate();

    // The glow follows the theme's accent.
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed,
            this, qOverload<>(&QWidget::update));
    showSignIn();
}

LoginPage::~LoginPage() {
    delete ui_;
}

void LoginPage::setServerName(const QString& serverName) {
    serverName_ = serverName;
    register_->setServerName(serverName);
    recovery_->setServerName(serverName);
    retranslate();
}

void LoginPage::setCodesState(int state) {
    codesState_ = state;
    refreshCodesNote();
}

void LoginPage::refreshCodesNote() {
    // Only over the form that makes an account, and only once the server has said.
    const bool shown = codesState_ >= 0 && !register_->isHidden() && !stepShown_;
    codesNote_->setVisible(shown);
    if (!shown) return;

    const bool armed = codesState_ == 1;
    codesNote_->setProperty("armed", armed);
    codesNote_->style()->unpolish(codesNote_);
    codesNote_->style()->polish(codesNote_);
    codesIcon_->setPixmap(synapsys::ui::tintedIcon(u"shield", armed ? QStringLiteral("danger") : QStringLiteral("text-muted"))
                              .pixmap(20, 20));
    codesText_->setText(armed ? tr("label.codesArmed") : tr("label.codesOff"));
    // In the page's quiet link colour, underlined, as the board draws it.
    const QString linkColour = synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")).name();
    codesLink_->setText(QStringLiteral("<a href=\"about\" style=\"color: %1;\">%2</a>")
                            .arg(linkColour, tr("link.whatThisMeans").toHtmlEscaped()));
    codesLink_->setVisible(armed);

    // As wide as the cards under it, never wider; and as tall as its words are
    // wrapped at that width, kept up front: the stage is sized by size hints,
    // which do not know a label wraps, and the cards below were squeezed by
    // the line it did not count.
    const int width = cards_->sizeHint().width();
    codesNote_->setMaximumWidth(width);
    QLayout* layout = codesNote_->layout();
    codesNote_->setMinimumHeight(layout->hasHeightForWidth() ? layout->totalHeightForWidth(width) : 0);
}

void LoginPage::showRecoveryStep(const QString& username, const QString& accountId,
                                 const QStringList& backupCodes, const QStringList& mnemonic) {
    stepUsername_ = username;
    stepShown_ = true;
    fitToWidth();
    step_->setDetails(accountId, backupCodes, mnemonic, 2, synapsys::ui::login::kRegistrationSteps, false);

    // The forms go, and with them anything typed into them.
    register_->clear();
    recovery_->clear();
    cards_->hide();
    codesNote_->hide();
    step_->show();
    openServers(false);
    refreshServersEnabled();
    stageScroll_->verticalScrollBar()->setValue(0);
    update();
}

void LoginPage::setBusy(bool busy) {
    busy_ = busy;
    refreshServersEnabled();
}

void LoginPage::refreshServersEnabled() {
    // Another server chosen now would take the step or the wait away from under it.
    const bool free = !busy_ && !stepShown_;
    ui_->serverListView->setEnabled(free);
    ui_->btnAddServer->setEnabled(free);
    serversButton_->setEnabled(free);
}

QWidget* LoginPage::stage() const {
    return stageScroll_;
}

void LoginPage::showView(QWidget* view) {
    // The recovery step holds the page: no form replaces it before Next.
    if (stepShown_) return;

    // One shown, the others hidden rather than stacked: a stacked widget is
    // as tall as its tallest page, and would stretch the others to match.
    for (QWidget* each : std::initializer_list<QWidget*>{ ui_->signInView, register_, recovery_ })
        each->setVisible(each == view);

    // The rules beside the form that chooses a password, and only that form's.
    register_->checklist()->setVisible(view == register_);
    recovery_->checklist()->setVisible(view == recovery_);
    sideCard_->setVisible(view == register_ || view == recovery_);
    refreshCodesNote();

    // A form left behind keeps nothing: not a password, a backup code or a
    // seed phrase for whoever opens it next.
    if (view != register_) register_->clear();
    if (view != recovery_) recovery_->clear();
    update();
}

void LoginPage::showSignIn(const QString& username) {
    showView(ui_->signInView);
    if (!username.isEmpty()) {
        ui_->inputUname->setText(username);
        ui_->inputPass->clear();
        ui_->inputPass->setFocus(Qt::OtherFocusReason);
    }
}

void LoginPage::showRegister() {
    showView(register_);
    register_->focusFirst();
}

void LoginPage::showRecovery() {
    showView(recovery_);
    recovery_->focusFirst();
}

void LoginPage::refreshLogo() {
    const QPixmap icon(QStringLiteral(":/style/assets/icon.png"));
    if (icon.isNull()) return;

    const qreal ratio = devicePixelRatioF();
    QPixmap logo = icon.scaled(QSize(kLogoSize, kLogoSize) * ratio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    logo.setDevicePixelRatio(ratio);
    ui_->loginLogo->setPixmap(logo);
}

void LoginPage::retranslate() {
    ui_->loginSubtitle->setText(serverName_.isEmpty() ? tr("label.noServerChosen")
                                                      : tr("label.signInTo").arg(serverName_));
    rulesHeading_->setText(tr("label.passwordRulesHeading"));
    whyHeading_->setText(tr("label.passwordWhyHeading"));
    whyText_->setText(tr("label.passwordWhyText"));
    serversButton_->setToolTip(tr("tooltip.showServers"));
    refreshCodesNote();
    serversButton_->setAccessibleName(tr("tooltip.showServers"));
}

void LoginPage::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    fitToWidth();
}

void LoginPage::fitToWidth() {
    // The servers go behind the button when the card would be left too little room beside them.
    const bool fold = width() < kFoldServersBelow;
    if (fold != serversFolded_) {
        serversFolded_ = fold;

        if (fold) {
            ui_->pageLayout->removeWidget(ui_->serverRail);
            ui_->serverRail->hide();
        } else {
            openServers(false);
            ui_->pageLayout->insertWidget(0, ui_->serverRail);
            ui_->serverRail->show();
        }

        serversButton_->setVisible(fold);
        serversButton_->raise();
    }

    // Closer to the edges when the window is barely wider than a card.
    const int margin = width() < kNarrowStageBelow ? kNarrowStageMargin : kStageMargin;
    ui_->stageLayout->setContentsMargins(margin, kStageMargin, margin, kStageMargin);

    // The rules under the form, when the two cards do not fit side by side; under it, as wide as it.
    const bool sideBySide = width() - (fold ? 0 : ui_->serverRail->width()) >= kSideBySideFrom;
    cardsRow_->setDirection(sideBySide ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    sideCard_->setFixedWidth(sideBySide ? kSideCardWidth : ui_->loginCard->minimumWidth());

    // The step as wide as the board draws it, within the stage's room, a scrollbar's width kept free:
    // the step is often taller than the window, and its scrollbar must not push it into scrolling across.
    const int scrollbar = style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    const int room = width() - (fold ? 0 : ui_->serverRail->width()) - 2 * margin - scrollbar;
    step_->fitTo(room);
    codeStep_->fitTo(room);

    if (serversOpen_) openServers(true);
}

void LoginPage::openServers(bool open) {
    if (open && !serversFolded_) return;

    serversOpen_ = open;
    if (!open) {
        // Only the folded rail goes away; beside the cards it stays, whatever was clicked in it.
        if (serversFolded_) ui_->serverRail->hide();
        shade_->hide();
        return;
    }

    // Down the left edge, as tall as the page, as wide as it is beside the cards.
    ui_->serverRail->setGeometry(0, 0, ui_->serverRail->maximumWidth(), height());
    ui_->serverRail->show();
    shade_->cover(ui_->serverRail);
    ui_->serverListView->setFocus(Qt::PopupFocusReason);
}

void LoginPage::keyPressEvent(QKeyEvent* event) {
    if (serversOpen_ && event->key() == Qt::Key_Escape) {
        openServers(false);
        event->accept();
        return;
    }

    QWidget::keyPressEvent(event);
}

void LoginPage::paintEvent(QPaintEvent*) {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    QPainter p(this);
    p.fillRect(rect(), colors.color("bg-base"));

    // A soft light behind the card, or both cards, or the step, in the accent, fading out well before the edges.
    QRect card(ui_->loginCard->mapTo(this, QPoint(0, 0)), ui_->loginCard->size());
    if (sideCard_->isVisible()) card = card.united(QRect(sideCard_->mapTo(this, QPoint(0, 0)), sideCard_->size()));
    if (stepShown_) {
        QWidget* shown = codeStep_->isVisible() ? static_cast<QWidget*>(codeStep_) : static_cast<QWidget*>(step_);
        card = QRect(shown->mapTo(this, QPoint(0, 0)), shown->size());
    }
    const QPointF centre = card.center();
    const qreal radius = std::max(card.width(), card.height()) * 1.1;

    QColor accent = colors.color("accent");
    QRadialGradient glow(centre, radius);
    accent.setAlpha(64);
    glow.setColorAt(0.0, accent);
    accent.setAlpha(20);
    glow.setColorAt(0.55, accent);
    accent.setAlpha(0);
    glow.setColorAt(1.0, accent);
    p.fillRect(rect(), glow);
}

void LoginPage::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        ui_->retranslateUi(this);
        retranslate();
    }

    QWidget::changeEvent(event);
}
