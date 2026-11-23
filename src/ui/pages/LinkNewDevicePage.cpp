#include "LinkNewDevicePage.h"

#include "src/controllers/devices/CodeRecoveryController.h"
#include "src/controllers/devices/LinkController.h"
#include "src/theme/Typography.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/dialogs/BackupCodeDialog.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/crypto/LinkWords.h"

#include <QFontDatabase>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

using synapsys::controller::CodeRecoveryController;
using synapsys::controller::LinkController;

namespace {
    /** @brief The card's width on the board, and the room around it. */
    constexpr int kCardWidth = 560;
    constexpr int kStageMargin = 32;

    /** @brief How tall a word's cell is. */
    constexpr int kWordHeight = 48;

    /** @return Seconds as m:ss. */
    QString clockText(qint64 seconds) {
        seconds = std::max<qint64>(0, seconds);
        return QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
    }

    QLabel* label(const char* name, QWidget* parent, bool wrap = true) {
        auto* l = new QLabel(parent);
        l->setObjectName(QString::fromLatin1(name));
        l->setWordWrap(wrap);
        return l;
    }
}

LinkNewDevicePage::LinkNewDevicePage(LinkController* link, CodeRecoveryController* recovery, const QString& serverName,
                                     const QString& username, QWidget* parent)
    : Page(pageKey(), synapsys::ui::Scope::Session, parent), link_(link), recovery_(recovery), serverName_(serverName),
      username_(username) {
    // Closed once the device is linked, or with the session: never by Esc or a click.
    setClosable(false);
    setTitleShown(false);
    setFullWidth(true);

    auto* bodyLayout = new QVBoxLayout(body());
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    // The card in the middle, scrolling when the window is shorter than it.
    scroll_ = new QScrollArea(body());
    scroll_->setObjectName("loginScroll");
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* stage = new QWidget;
    stage->setObjectName("linkStage");
    auto* stageLayout = new QVBoxLayout(stage);
    stageLayout->setContentsMargins(kStageMargin, kStageMargin, kStageMargin, kStageMargin);
    scroll_->setWidget(stage);
    bodyLayout->addWidget(scroll_);

    card_ = new QFrame(stage);
    card_->setObjectName("linkCard");
    card_->setMaximumWidth(kCardWidth);
    card_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    // Centred by stretches, not by alignment: an aligned card would be given its height for no width at all,
    // and its wrapped lines cut off.
    auto* across = new QHBoxLayout;
    across->setContentsMargins(0, 0, 0, 0);
    across->addStretch(1);
    across->addWidget(card_, 100);
    across->addStretch(1);
    stageLayout->addStretch(1);
    stageLayout->addLayout(across);
    stageLayout->addStretch(1);

    auto* v = new QVBoxLayout(card_);
    v->setContentsMargins(28, 28, 28, 28);
    v->setSpacing(16);

    // Where and who, in capitals; the title; what to do.
    context_ = synapsys::ui::plainLabel(label("linkContext", card_));
    QFont capitals = context_->font();
    capitals.setCapitalization(QFont::AllUppercase);
    capitals.setLetterSpacing(QFont::PercentageSpacing, 106);
    context_->setFont(capitals);
    title_ = label("linkTitle", card_);
    lead_ = label("linkLead", card_);
    lead_->setTextFormat(Qt::RichText);
    reason_ = label("stepError", card_);
    reason_->hide();
    v->addWidget(context_);
    v->addWidget(title_);
    v->addWidget(lead_);
    v->addWidget(reason_);

    // Where the words are: the words, or "Confirm on your other device.", or the account coming in.
    middle_ = new QWidget(card_);
    middle_->setObjectName("linkMiddle");
    auto* middleLayout = new QVBoxLayout(middle_);
    middleLayout->setContentsMargins(0, 0, 0, 0);
    const auto addMiddle = [this, middleLayout](QWidget* page) {
        middleLayout->addWidget(page);
        middlePages_.append(page);
    };

    auto* wordsPage = new QWidget(middle_);
    wordsPage->setObjectName("linkMiddlePage");
    auto* grid = new QGridLayout(wordsPage);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(8);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono = synapsys::theme::textFont(synapsys::theme::Text::Heading, mono);
    for (int i = 0; i < synapsys::crypto::LinkWords::kWordCount; ++i) {
        auto* cell = new QFrame(wordsPage);
        cell->setObjectName("linkWordCell");
        cell->setFixedHeight(kWordHeight);
        auto* row = new QHBoxLayout(cell);
        row->setContentsMargins(12, 0, 12, 0);
        row->setSpacing(10);
        auto* number = label("linkWordNumber", cell, false);
        number->setText(QString::number(i + 1));
        auto* word = label("linkWordText", cell, false);
        word->setFont(mono);
        word->setTextInteractionFlags(Qt::TextSelectableByMouse);
        row->addWidget(number);
        row->addWidget(word, 1);
        grid->addWidget(cell, i / 3, i % 3);
        grid->setColumnStretch(i % 3, 1);
        words_.append(word);
    }
    addMiddle(wordsPage);

    auto* confirmPage = new QWidget(middle_);
    confirmPage->setObjectName("linkMiddlePage");
    auto* confirmLayout = new QVBoxLayout(confirmPage);
    confirmLayout->setContentsMargins(0, 0, 0, 0);
    confirmOther_ = label("linkConfirmOther", confirmPage);
    confirmOther_->setMinimumHeight(kWordHeight);
    confirmLayout->addWidget(confirmOther_);
    addMiddle(confirmPage);

    auto* receivingPage = new QWidget(middle_);
    receivingPage->setObjectName("linkMiddlePage");
    auto* receivingLayout = new QVBoxLayout(receivingPage);
    receivingLayout->setContentsMargins(0, 0, 0, 0);
    receivingLayout->setSpacing(8);
    receivingText_ = label("linkReceiving", receivingPage);
    receivingBar_ = new QProgressBar(receivingPage);
    receivingBar_->setObjectName("devicePopupBar");
    receivingBar_->setRange(0, 100);
    receivingBar_->setTextVisible(false);
    receivingBar_->setFixedHeight(6);
    receivingNote_ = label("linkFine", receivingPage);
    receivingLayout->addWidget(receivingText_);
    receivingLayout->addWidget(receivingBar_);
    receivingLayout->addWidget(receivingNote_);
    addMiddle(receivingPage);
    v->addWidget(middle_);

    // How long the words last, and new ones at once.
    waiting_ = new QFrame(card_);
    waiting_->setObjectName("linkWaiting");
    auto* waitingRow = new QHBoxLayout(waiting_);
    waitingRow->setContentsMargins(12, 10, 12, 10);
    waitingRow->setSpacing(10);
    auto* clockIcon = label("linkWaitingIcon", waiting_, false);
    clockIcon->setFixedSize(16, 16);
    clockIcon->setPixmap(synapsys::ui::tintedIcon(u"timeout", QStringLiteral("text-muted")).pixmap(16, 16));
    waitingText_ = label("linkWaitingText", waiting_);
    newWords_ = new QPushButton(waiting_);
    newWords_->setProperty("class", "secondary");
    newWords_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    waitingRow->addWidget(clockIcon, 0, Qt::AlignVCenter);
    waitingRow->addWidget(waitingText_, 1);
    waitingRow->addWidget(newWords_, 0, Qt::AlignVCenter);
    v->addWidget(waiting_);
    connect(newWords_, &QPushButton::clicked, this, [this] {
        reasonKey_.clear();
        if (link_) link_->startNewDevice();
        refresh();
    });

    fine_ = label("linkFine", card_);
    v->addWidget(fine_);

    auto* rule = new QFrame(card_);
    rule->setObjectName("linkRule");
    rule->setFixedHeight(1);
    v->addWidget(rule);

    // No other device at hand: Start over, a backup code (17d-3), or leave.
    noDevice_ = label("linkNoDevice", card_);
    v->addWidget(noDevice_);
    auto* actions = new QHBoxLayout;
    actions->setSpacing(8);
    startOver_ = new QPushButton(card_);
    startOver_->setObjectName("linkStartOver");
    startOver_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    useCode_ = new QPushButton(card_);
    useCode_->setProperty("class", "secondary");
    useCode_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    useCode_->setVisible(recovery_ != nullptr);
    signOut_ = new QPushButton(card_);
    signOut_->setProperty("class", "secondary");
    signOut_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    actions->addWidget(startOver_);
    actions->addWidget(useCode_);
    actions->addStretch(1);
    actions->addWidget(signOut_);
    v->addLayout(actions);
    connect(startOver_, &QPushButton::clicked, this, &LinkNewDevicePage::askStartOver);
    connect(useCode_, &QPushButton::clicked, this, [this] { openBackupCode(); });
    connect(signOut_, &QPushButton::clicked, this, &LinkNewDevicePage::signOutRequested);

    clock_ = new QTimer(this);
    clock_->setInterval(1000);
    connect(clock_, &QTimer::timeout, this, &LinkNewDevicePage::tick);
    clock_->start();

    if (link_) {
        connect(link_, &LinkController::stateChanged, this, &LinkNewDevicePage::refresh);
        connect(link_, &LinkController::failed, this, &LinkNewDevicePage::onFailed);
        connect(link_, &LinkController::progressChanged, this, &LinkNewDevicePage::refresh);
        connect(link_, &LinkController::wordsChanged, this, [this](const QStringList&) {
            wordsUntil_ = QDateTime::currentDateTimeUtc().addSecs(kWordsSeconds);
            refresh();
        });
        if (!link_->words().isEmpty()) wordsUntil_ = QDateTime::currentDateTimeUtc().addSecs(kWordsSeconds);
    }

    // A recovery with a backup code: its restore stands where the words are, its failures above them.
    if (recovery_) {
        connect(recovery_, &CodeRecoveryController::stateChanged, this, &LinkNewDevicePage::refresh);
        connect(recovery_, &CodeRecoveryController::progressChanged, this, &LinkNewDevicePage::refresh);
        connect(recovery_, &CodeRecoveryController::failed, this, &LinkNewDevicePage::onRecoveryFailed);
    }

    retranslate();
}

void LinkNewDevicePage::retranslate() {
    // One call: a server named "%2" stays a name.
    context_->setText(tr("label.linkPageContext").arg(serverName_, username_));
    title_->setText(tr("label.linkPageTitle"));
    lead_->setText(tr("label.linkPageLead"));
    confirmOther_->setText(tr("label.linkPageConfirmOther"));
    receivingNote_->setText(tr("label.linkPageReceivingNote"));
    newWords_->setText(tr("button.newWords"));
    fine_->setText(tr("label.linkPageFine"));
    noDevice_->setText(tr("label.linkPageNoDevice"));
    startOver_->setText(tr("button.startOver"));
    useCode_->setText(tr("button.useBackupCode"));
    signOut_->setText(tr("button.signOut"));
    refresh();
}

bool LinkNewDevicePage::paused() const {
    return pausedUntil_.isValid() && QDateTime::currentDateTimeUtc() < pausedUntil_;
}

void LinkNewDevicePage::refresh() {
    const QStringList words = link_ ? link_->words() : QStringList();
    for (int i = 0; i < words_.size(); ++i) words_[i]->setText(i < words.size() ? words.at(i) : QString());

    const LinkController::State state = link_ && link_->role() == LinkController::Role::NewDevice
        ? link_->state() : LinkController::State::Idle;

    // Where the words are; a recovery with a backup code takes their place while it restores.
    const bool restoring = recovery_ && recovery_->restoring();
    Shown shown = Shown::Words;
    if (restoring) shown = Shown::Receiving;
    else if (state == LinkController::State::ConfirmOnOther) shown = Shown::ConfirmOnOther;
    else if (state == LinkController::State::Transferring || state == LinkController::State::Finishing) shown = Shown::Receiving;
    for (int i = 0; i < middlePages_.size(); ++i) middlePages_[i]->setVisible(i == static_cast<int>(shown));
    middle_->setVisible(!(shown == Shown::Words && paused()));
    // "Type these words" only while there are words to type.
    lead_->setVisible(shown == Shown::Words && !paused());

    if (restoring) {
        // How far the log is read; while that is not known, the bar runs without an end.
        const int percent = recovery_->percent();
        receivingText_->setText(percent >= 0 ? tr("label.restoringPercent").arg(percent) : tr("label.restoring"));
        receivingBar_->setRange(0, percent >= 0 ? 100 : 0);
        if (percent >= 0) receivingBar_->setValue(percent);
        receivingNote_->hide();
    } else if (shown == Shown::Receiving) {
        receivingBar_->setRange(0, 100);
        receivingNote_->show();
        const qint64 total = link_->bytesTotal();
        const int percent = state == LinkController::State::Finishing ? 100
                          : total > 0 ? static_cast<int>(std::clamp<qint64>(link_->bytesDone() * 100 / total, 0, 100)) : 0;
        receivingText_->setText(tr("label.linkPageReceiving").arg(percent));
        receivingBar_->setValue(percent);
    }

    // Once the words are typed, the reason for the last try is old news.
    if (shown != Shown::Words) reasonKey_.clear();

    // Nothing else to start while a recovery restores: only Sign out stays.
    noDevice_->setVisible(!restoring);
    useCode_->setVisible(recovery_ && !restoring);
    startOver_->setVisible(!restoring);

    // The reason, one line above the words.
    QString reason;
    if (reasonKey_ == QLatin1String("WORDS_MISMATCH"))        reason = tr("label.linkReasonMismatch");
    else if (reasonKey_ == QLatin1String("DENIED"))           reason = tr("label.linkReasonDenied");
    else if (reasonKey_ == QLatin1String("EXPIRED"))          reason = tr("label.linkReasonExpired");
    else if (reasonKey_ == QLatin1String("TOO_MANY_DEVICES")) reason = tr("label.linkReasonTooMany");
    else if (reasonKey_ == QLatin1String("LINK_BUSY"))        reason = tr("label.linkReasonBusy");
    else if (reasonKey_ == QLatin1String("REPLACED"))         reason = tr("label.linkReasonReplaced");
    else if (reasonKey_ == QLatin1String("RATE_LIMITED"))
        reason = tr("label.linkReasonPaused").arg(pauseMinutes_);
    else if (reasonKey_ == QLatin1String("CODE_NO_WRAP"))     reason = tr("label.restoreReasonNoWrap");
    else if (reasonKey_ == QLatin1String("CODE_NO_IDENT"))    reason = tr("label.restoreReasonNoIdent");
    else if (reasonKey_ == QLatin1String("CODE_FULL"))        reason = tr("label.restoreReasonFull");
    else if (reasonKey_ == QLatin1String("CODE_FAILED"))      reason = tr("label.restoreReasonFailed");
    else if (!reasonKey_.isEmpty())                           reason = tr("label.linkReasonFailed");
    reason_->setText(reason);
    reason_->setVisible(!reason.isEmpty());

    waiting_->setVisible(shown == Shown::Words);
    fine_->setVisible(!restoring);
    tick();
}

void LinkNewDevicePage::tick() {
    const QDateTime now = QDateTime::currentDateTimeUtc();

    // A pause that is over: the words again.
    if (pausedUntil_.isValid() && now >= pausedUntil_) {
        pausedUntil_ = QDateTime();
        if (reasonKey_ == QLatin1String("RATE_LIMITED")) reasonKey_.clear();
        refresh();
        return;
    }

    const LinkController::State state = link_ && link_->role() == LinkController::Role::NewDevice
        ? link_->state() : LinkController::State::Idle;

    // Words the server would have dropped by now: new ones, if it has not said so first.
    if (state == LinkController::State::Waiting && wordsUntil_.isValid() && now >= wordsUntil_ && !paused()) {
        wordsUntil_ = QDateTime();
        reasonKey_ = QStringLiteral("EXPIRED");
        if (link_) link_->startNewDevice();
        return;
    }

    QString text;
    QString pattern;   // The line with a countdown in it, before the countdown goes in.
    qint64 seconds = 0;
    bool canRenew = true;
    if (paused()) {
        pattern = tr("label.linkPagePaused");
        seconds = now.secsTo(pausedUntil_);
        canRenew = false;
    } else if (state == LinkController::State::Exchanging) {
        text = tr("label.linkPageChecking");
        canRenew = false;
    } else if (state == LinkController::State::Waiting) {
        pattern = tr("label.linkPageWaiting");
        seconds = wordsUntil_.isValid() ? now.secsTo(wordsUntil_) : kWordsSeconds;
    } else if (state == LinkController::State::Failed
               && (reasonKey_ == QLatin1String("LINK_BUSY") || reasonKey_ == QLatin1String("REPLACED"))) {
        // The reason line says it; new words come by themselves a little later (busy), or by the button.
    } else {
        text = tr("label.linkPageOffline");
    }
    if (!pattern.isEmpty()) text = pattern.arg(clockText(seconds));

    reserveCountdownWidth(pattern, seconds);
    waitingText_->setText(text);
    newWords_->setEnabled(canRenew && link_);
}

void LinkNewDevicePage::reserveCountdownWidth(const QString& pattern, qint64 seconds) {
    if (pattern.isEmpty()) {
        waitingText_->setMinimumSize(0, 0);
        return;
    }

    // The widest the countdown can be drawn: as many places as it has now, each the widest digit.
    const QFontMetrics fm(waitingText_->font());
    QChar widest = QLatin1Char('0');
    for (char d = '0'; d <= '9'; ++d)
        if (fm.horizontalAdvance(QLatin1Char(d)) > fm.horizontalAdvance(widest)) widest = QLatin1Char(d);
    const QString minutes(std::max<int>(2, QString::number(std::max<qint64>(0, seconds) / 60).size()), widest);
    const int need = fm.horizontalAdvance(pattern.arg(minutes + QLatin1Char(':') + QString(2, widest))) + 2;

    // What the row leaves the line in a card at full width: the card's and the row's margins,
    // the clock, the gaps and the button.
    const QMargins card = card_->layout()->contentsMargins();
    const QMargins row = waiting_->layout()->contentsMargins();
    const int room = kCardWidth - card.left() - card.right() - row.left() - row.right()
                   - 16 - 2 * waiting_->layout()->spacing() - newWords_->sizeHint().width();

    // On one line whatever the digits, when it fits; two lines held, when it cannot.
    if (need <= room) waitingText_->setMinimumSize(need, 0);
    else waitingText_->setMinimumSize(0, 2 * fm.lineSpacing());
}

void LinkNewDevicePage::onFailed(const QString& error, int retryAfterSeconds) {
    if (!link_ || link_->role() != LinkController::Role::NewDevice) return;

    // After too many tries, linking pauses; the words come back once it may go on.
    if (error == QLatin1String("RATE_LIMITED")) {
        const int seconds = retryAfterSeconds > 0 ? retryAfterSeconds : kPauseSeconds;
        pausedUntil_ = QDateTime::currentDateTimeUtc().addSecs(seconds);
        pauseMinutes_ = std::max(1, static_cast<int>(std::ceil(seconds / 60.0)));
    }
    if (error != QLatin1String("DISCONNECTED")) reasonKey_ = error;
    refresh();
}

QWidget* LinkNewDevicePage::openBackupCode() {
    if (!recovery_ || recovery_->busy()) return nullptr;
    reasonKey_.clear();
    refresh();

    // Its own title, with the cross beside it, as the device pop-ups have.
    synapsys::ui::OverlayOptions options;
    options.heading = false;
    auto* dialog = new BackupCodeDialog(recovery_);
    synapsys::ui::Overlay::open(dialog, this, options);
    return dialog;
}

void LinkNewDevicePage::onRecoveryFailed(const QString& error) {
    // The pop-up says what the code's own answer was; what fails after it closed comes here.
    if (!recovery_ || recovery_->failedIn() == CodeRecoveryController::State::Opening) return;
    if (error == QLatin1String("NO_WRAP"))               reasonKey_ = QStringLiteral("CODE_NO_WRAP");
    else if (error == QLatin1String("NO_IDENT"))         reasonKey_ = QStringLiteral("CODE_NO_IDENT");
    else if (error == QLatin1String("TOO_MANY_DEVICES")) reasonKey_ = QStringLiteral("CODE_FULL");
    else                                                 reasonKey_ = QStringLiteral("CODE_FAILED");
    if (recovery_) recovery_->clearError();
    refresh();
}

void LinkNewDevicePage::askStartOver() {
    // Asked twice, as the seed phrase is: it cannot be undone.
    QPointer<LinkNewDevicePage> self(this);
    synapsys::ui::askToConfirm(this, tr("label.startOverTitle1"), tr("label.startOverBody1"), [self] {
        if (!self) return;
        synapsys::ui::askToConfirm(self, tr("label.startOverTitle2"), tr("label.startOverBody2"), [self] {
            if (self) emit self->startOverRequested();
        });
    });
}
