#include "InvitesSection.h"
#include "src/theme/Typography.h"

#include "src/prefs/DateTimeFormat.h"
#include "src/ui/base/Icons.h"
#include "src/ui/shell/OverlayMessages.h"
#include "src/ui/pages/settings/SettingsCard.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/widgets/FlowRow.h"

#include <algorithm>

#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QDateTime>
#include <QFontDatabase>
#include <QEvent>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

using synapsys::ui::SettingsCard;

namespace {
    /** @brief The id of the Custom length in the group; the others are their hours. */
    constexpr int kCustom = 0;

    /** @brief Narrower than this, a row's words go under its code: beside it, with two buttons, they would not fit. */
    constexpr int kRowWordsUnderBelow = 600;

    /** @brief Most invites shown: as many as the server lets wait at once. */
    constexpr int kInvitesShown = 200;

    /** @brief Edge of the empty state's icon. */
    constexpr int kEmptyIcon = 28;

    /** @return The system's fixed-width font, for what has to be copied letter for letter. */
    QFont monospace() {
        QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font = synapsys::theme::textFont(synapsys::theme::Text::Heading, font);
        return font;
    }

    /** @brief Sets a property and lets the style sheet see it. */
    void setStyleProperty(QWidget* widget, const char* name, const QVariant& value) {
        if (widget->property(name) == value) return;
        widget->setProperty(name, value);
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
    }

    /**
     * @class EmptyIcon
     * @brief An icon in the theme's muted colour, looked up whenever it is painted, so a theme change reaches it.
     */
    class EmptyIcon : public QLabel {
    public:
        EmptyIcon(QStringView name, QWidget* parent) : QLabel(parent), icon_(synapsys::ui::themedIcon(name)) {
            setFixedSize(kEmptyIcon, kEmptyIcon);
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter painter(this);
            icon_.paint(&painter, rect());
        }

    private:
        QIcon icon_;
    };

    /** @brief A card's chips on as many lines as the width needs, on one while there is room. */
    FlowRow* chipRow(const char* objectName, QWidget* parent) {
        auto* row = new FlowRow(parent, 6);
        row->setObjectName(QLatin1String(objectName));
        row->setLineAlignment(Qt::AlignVCenter);
        return row;
    }

    /** @brief A chip of a group of lengths, one checked at a time. */
    QPushButton* chip(const QString& text, QWidget* parent) {
        auto* chip = new QPushButton(text, parent);
        chip->setProperty("class", "chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        return chip;
    }
}

InvitesSection::InvitesSection(QWidget* parent) : QWidget(parent) {
    setObjectName("invitesSection");

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    auto* column = new synapsys::ui::SettingsColumn(this);
    v->addWidget(column);

    // Whether invites register accounts at all: a raid measure, for whoever may ban.
    pauseCard_ = new SettingsCard(column);
    auto* pauseBody = new QVBoxLayout;
    pauseBody->setSpacing(10);

    pauseNote_ = new QLabel(pauseCard_);
    pauseNote_->setObjectName("settingsRowHint");
    pauseNote_->setWordWrap(true);
    pauseBody->addWidget(pauseNote_);

    // The lengths, then the button at the row's right end; one under the other when the section is narrow.
    auto* pauseRow = new QHBoxLayout;
    pauseRow->setSpacing(12);
    auto* pauseChips = chipRow("invitePauseChoices", pauseCard_);
    pauseChoices_ = pauseChips;
    pauseLengths_ = new QButtonGroup(this);
    const QList<QPair<int, QString>> pauseLengths = {
        {15, tr("button.pause15Minutes")}, {60, tr("button.pause1Hour")}, {360, tr("button.pause6Hours")},
        {1440, tr("button.pause24Hours")}, {0, tr("button.pauseUntilResumed")},
    };
    for (const auto& [minutes, text] : pauseLengths) {
        QPushButton* length = chip(text, pauseChips);
        pauseLengths_->addButton(length, minutes);
        pauseChips->addWidget(length);
    }
    pauseLengths_->button(60)->setChecked(true);

    pause_ = synapsys::ui::settingsButton("destructive", pauseCard_);
    pause_->setText(tr("button.pauseInvites"));
    resume_ = synapsys::ui::settingsButton("secondary", pauseCard_);
    resume_->setText(tr("button.resumeInvites"));

    // The chips take what the button leaves, so they stay on one line while they fit.
    pauseRow->addWidget(pauseChips, 1);
    pauseRow->addWidget(pause_, 0, Qt::AlignVCenter);
    pauseRow->addWidget(resume_, 0, Qt::AlignVCenter);
    pauseBody->addLayout(pauseRow);
    pauseCard_->addBlock(pauseBody);
    pauseCard_->addWrappingRow(pauseRow);

    connect(pause_, &QPushButton::clicked, this, [this] {
        pause_->setEnabled(false);
        emit requestInvitePause(pauseLengths_->checkedId());
    });
    connect(resume_, &QPushButton::clicked, this, [this] {
        resume_->setEnabled(false);
        emit requestInviteResume();
    });
    column->addCard(pauseCard_);
    refreshPause();

    // A new invite: the button in the heading, how long it lasts under it.
    createCard_ = new SettingsCard(column);
    createCard_->setTitle(tr("label.inviteNewHeading"));
    create_ = synapsys::ui::settingsButton("primary", createCard_);
    create_->setText(tr("dialog.invite.create.button"));
    createCard_->addHeaderWidget(create_);
    connect(create_, &QPushButton::clicked, this, &InvitesSection::create);

    auto* validRow = new QHBoxLayout;
    validRow->setSpacing(12);
    auto* validFor = new QLabel(tr("label.inviteValidFor"), createCard_);
    validFor->setObjectName("settingsRowName");
    validRow->addWidget(validFor, 0, Qt::AlignVCenter);

    // The lengths on one line while there is room, the custom hours after them.
    auto* chips = chipRow("inviteLengths", createCard_);
    lengths_ = new QButtonGroup(this);
    const QList<QPair<int, QString>> lengths = {
        {1, tr("button.invite1Hour")},   {24, tr("button.invite1Day")},   {72, tr("button.invite3Days")},
        {168, tr("button.invite1Week")}, {720, tr("button.invite30Days")}, {kCustom, tr("button.inviteCustom")},
    };
    for (const auto& [hours, text] : lengths) {
        QPushButton* length = chip(text, chips);
        lengths_->addButton(length, hours);
        chips->addWidget(length);
    }
    lengths_->button(72)->setChecked(true);

    hours_ = new QSpinBox(chips);
    hours_->setRange(1, 720);
    hours_->setValue(72);
    hours_->setSuffix(tr("label.hoursSuffix"));
    hours_->setAccessibleName(tr("label.inviteValidFor"));
    hours_->setVisible(false);
    chips->addWidget(hours_);
    validRow->addWidget(chips, 1);

    connect(lengths_, &QButtonGroup::idClicked, this, [this](int id) {
        hours_->setVisible(id == kCustom);
        if (id == kCustom) hours_->setFocus();
        else hours_->setValue(id);
    });

    createCard_->addBlock(validRow);
    createCard_->addWrappingRow(validRow);
    column->addCard(createCard_);

    // The invites made here, newest first; or what goes here and how to make the first.
    listCard_ = new SettingsCard(column);
    list_ = new QWidget(listCard_);
    listLayout_ = new QVBoxLayout(list_);
    listLayout_->setContentsMargins(0, 0, 0, 0);
    listLayout_->setSpacing(0);
    list_->installEventFilter(this);
    listCard_->addBlock(list_, false);

    empty_ = new QWidget(listCard_);
    auto* emptyLayout = new QVBoxLayout(empty_);
    emptyLayout->setContentsMargins(16, 22, 16, 22);
    emptyLayout->setSpacing(8);
    auto* emptyText = new QLabel(tr("label.inviteEmpty"), empty_);
    emptyText->setObjectName("settingsRowHint");
    emptyText->setWordWrap(true);
    emptyText->setAlignment(Qt::AlignCenter);

    // The heading's button makes the first one too; this one is not filled, so the heading's stays the one that is.
    auto* emptyCreate = synapsys::ui::settingsButton("secondary", empty_);
    emptyCreate->setText(tr("dialog.invite.create.button"));
    connect(emptyCreate, &QPushButton::clicked, this, &InvitesSection::create);
    emptyLayout->addWidget(new EmptyIcon(u"ticket", empty_), 0, Qt::AlignHCenter);
    emptyLayout->addWidget(emptyText);
    emptyLayout->addWidget(emptyCreate, 0, Qt::AlignHCenter);
    listCard_->addBlock(empty_);

    // Either one comes first under the heading, with its stronger line.
    empty_->setProperty("first", true);
    column->addCard(listCard_);
    refreshList();
}

void InvitesSection::create() {
    create_->setEnabled(false);
    emit requestInvite(hours());
}

void InvitesSection::setPermissions(bool mayCreate, bool mayPause) {
    const bool gained = mayCreate && !mayCreate_;
    mayCreate_ = mayCreate;
    mayPause_ = mayPause;
    createCard_->setVisible(mayCreate);

    // The codes are only for whoever may make them: gone with the permission, asked for when it comes.
    if (!mayCreate) setInvites(QJsonArray());
    else if (gained && isVisible()) emit requestInviteList();

    refreshList();
    refreshPause();
}

void InvitesSection::setPause(const QJsonObject& state) {
    paused_ = state["paused"].toBool();
    pausedIndefinitely_ = paused_ && state["indefinite"].toBool();
    pausedUntil_ = paused_ ? state["until"].toString().toLongLong() : 0;
    pause_->setEnabled(true);
    resume_->setEnabled(true);
    refreshPause();
}

void InvitesSection::onPauseFailed(const QString& error) {
    pause_->setEnabled(true);
    resume_->setEnabled(true);
    synapsys::ui::showNotice(this, QMessageBox::Warning, tr("messageBox.invitePauseFailed.title"), error);
}

void InvitesSection::onConnectionEnded() {
    create_->setEnabled(true);
    pause_->setEnabled(true);
    resume_->setEnabled(true);
}

void InvitesSection::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    emit requestInvitePauseState();
    if (mayCreate_) emit requestInviteList();
}

void InvitesSection::refreshPause() {
    // Paused, everyone who sees the page is told; not paused, only whoever may pause sees the card.
    pauseCard_->setVisible(paused_ || mayPause_);
    pauseChoices_->setVisible(!paused_ && mayPause_);
    pause_->setVisible(!paused_ && mayPause_);
    resume_->setVisible(paused_ && mayPause_);

    if (paused_) {
        const QDateTime until = QDateTime::fromMSecsSinceEpoch(pausedUntil_).toLocalTime();
        pauseCard_->setTitle(pausedIndefinitely_ ? tr("label.invitesPausedIndefinitely")
            : tr("label.invitesPausedUntil").arg(DateTimeFormat::instance().formatDate(until.date()),
                                                 DateTimeFormat::instance().formatTime(until.time())));
        pauseNote_->setText(tr("label.invitesPausedNote"));
    } else {
        pauseCard_->setTitle(tr("label.invitePauseHeading"));
        pauseNote_->setText(tr("label.invitePauseNote"));
    }

    // Red edges while it holds.
    pauseCard_->setDanger(paused_);
}

int InvitesSection::hours() const {
    return lengths_->checkedId() == kCustom ? hours_->value() : lengths_->checkedId();
}

void InvitesSection::onInviteCreated(const QString& code, const QString& expiresAt) {
    Q_UNUSED(expiresAt)
    create_->setEnabled(true);

    // The list with it follows this answer from the server, to everyone who may make invites.
    latest_ = code;
    focusLatest_ = true;
}

void InvitesSection::setInvites(const QJsonArray& invites) {
    while (QLayoutItem* item = listLayout_->takeAt(0)) {
        delete item->widget();
        delete item;
    }

    // Newest first; one that has run out since is not shown, though the server has not said so yet.
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (qsizetype i = invites.size() - 1; i >= 0 && listLayout_->count() < kInvitesShown; --i) {
        const QJsonObject invite = invites.at(i).toObject();
        const QString code = invite["code"].toString();
        const QDateTime expires = QDateTime::fromString(invite["expiresAt"].toString(), Qt::ISODate);
        if (code.isEmpty() || !expires.isValid() || expires < now) continue;
        addInvite(code, expires, invite["by"].toString());
    }

    fitRows();
    refreshList();
    focusLatest_ = false;
}

bool InvitesSection::eventFilter(QObject* watched, QEvent* event) {
    if (watched == list_ && event->type() == QEvent::Resize) fitRows();
    return QWidget::eventFilter(watched, event);
}

void InvitesSection::fitRows() {
    const bool under = list_->width() < kRowWordsUnderBelow;
    for (auto* words : list_->findChildren<QBoxLayout*>("inviteRowWords")) {
        words->setDirection(under ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        words->setSpacing(under ? 2 : 14);
    }
}

void InvitesSection::onRevokeFailed(const QString& error) {
    synapsys::ui::showNotice(this, QMessageBox::Warning, tr("messageBox.inviteRevokeFailed.title"), error);

    // Used or revoked by someone else meanwhile, most likely: the list says which.
    if (mayCreate_) emit requestInviteList();
}

void InvitesSection::revoke(const QString& code) {
    emit requestInviteRevoke(code);
}

void InvitesSection::onInviteFailed(const QString& error) {
    create_->setEnabled(true);
    synapsys::ui::showNotice(this, QMessageBox::Warning, tr("messageBox.inviteFailed.title"), error);
}

void InvitesSection::copy(QPushButton* button, const QString& code) {
    QApplication::clipboard()->setText(code);
    button->setText(tr("button.copied"));
    QTimer::singleShot(1500, button, [button] { button->setText(tr("button.copy")); });
}

void InvitesSection::addInvite(const QString& code, const QDateTime& expires, const QString& by) {
    auto* row = new QWidget(list_);
    row->setObjectName("settingsRow");
    row->setAttribute(Qt::WA_StyledBackground, true);
    row->setMinimumHeight(52);
    row->setProperty("code", code);
    row->setProperty("expires", expires);
    row->setProperty("by", by);

    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(16, 8, 16, 8);
    h->setSpacing(14);

    // The code is the server's text: shown as it is, never as markup.
    auto* codeLabel = synapsys::ui::plainLabel(new QLabel(code, row));
    codeLabel->setObjectName("inviteRowCode");
    codeLabel->setFont(monospace());
    codeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto* info = synapsys::ui::plainLabel(new QLabel(row));
    info->setObjectName("settingsRowHint");
    info->setWordWrap(true);

    // As wide for Copied as for Copy, so the row does not move while it says so.
    auto* copyButton = synapsys::ui::settingsButton("secondary", row);
    copyButton->setText(tr("button.copied"));
    copyButton->ensurePolished();
    const int copiedWidth = copyButton->sizeHint().width();
    copyButton->setText(tr("button.copy"));
    copyButton->setMinimumWidth(std::max(copiedWidth, copyButton->sizeHint().width()));
    connect(copyButton, &QPushButton::clicked, this, [this, copyButton, code] { copy(copyButton, code); });

    // Anyone who may make invites may withdraw one, whoever made it: the server records who did.
    auto* revokeButton = synapsys::ui::settingsButton("destructive", row);
    revokeButton->setText(tr("button.revokeInvite"));
    connect(revokeButton, &QPushButton::clicked, this, [this, code] { revoke(code); });

    // The code and what it says about it: one line, or two when the list is narrow; see fitRows().
    auto* words = new QBoxLayout(QBoxLayout::LeftToRight);
    words->setObjectName("inviteRowWords");
    words->addWidget(codeLabel, 0, Qt::AlignVCenter);
    words->addWidget(info, 1, Qt::AlignVCenter);

    h->addLayout(words, 1);
    h->addWidget(copyButton, 0, Qt::AlignVCenter);
    h->addWidget(revokeButton, 0, Qt::AlignVCenter);

    listLayout_->addWidget(row);
    if (focusLatest_ && code == latest_) copyButton->setFocus();
}

void InvitesSection::refreshList() {
    const int count = listLayout_->count();

    // Shown while there are invites, or while the viewer may make one; the empty state says how.
    listCard_->setVisible(count > 0 || mayCreate_);
    listCard_->setTitle(tr("label.inviteListHeading"), count > 0 ? tr("label.inviteListNote").arg(count) : QString());
    list_->setVisible(count > 0);
    empty_->setVisible(count == 0);

    const DateTimeFormat& format = DateTimeFormat::instance();
    for (int i = 0; i < count; ++i) {
        QWidget* row = listLayout_->itemAt(i)->widget();
        const QString by = row->property("by").toString();
        const bool mine = ownId_ != 0 && by == QString::number(ownId_);

        // The one made here last stands out; the top row draws the heading's stronger line.
        const bool newest = mine && !latest_.isEmpty() && row->property("code").toString() == latest_;
        setStyleProperty(row, "newest", newest);
        setStyleProperty(row, "first", i == 0);

        // Who made it: a name is a member's own text, put in as it is, never as markup.
        const QDateTime when = row->property("expires").toDateTime().toLocalTime();
        const QString date = format.formatDate(when.date());
        const QString time = format.formatTime(when.time());
        QString text;
        if (mine)               text = (newest ? tr("label.inviteInfoNew") : tr("label.inviteInfo")).arg(date, time);
        else if (by.isEmpty())  text = tr("label.inviteInfoConsole").arg(date, time);
        else {
            const QString name = memberName_ ? memberName_(by.toULongLong()) : QString();
            text = tr("label.inviteInfoBy").arg(name.isEmpty() ? tr("label.inviteByFormerMember") : name, date, time);
        }
        row->findChild<QLabel*>("settingsRowHint")->setText(text);
    }
}
