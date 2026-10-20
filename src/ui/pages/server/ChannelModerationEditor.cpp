#include "ChannelModerationEditor.h"

#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/MemberCard/RolePicker.h"
#include "src/ui/components/elements/MemberCard/RolePill.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"
#include "src/utils/DateTimeFormat.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

using namespace synapsys::model;

namespace {
    /** @brief The slow mode lengths the server takes, in seconds; 0 is off. */
    constexpr int kSlowChoices[] = { 0, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200, 21600 };

    /** @brief How long a lock lasts, in minutes, in the order the chips show them; 0 until someone lifts it. */
    constexpr int kLockChoices[] = { 0, 15, 30, 60, 360, 1440 };

    /** @brief The length a fresh lock starts with: the shortest, so it never lasts by surprise. */
    constexpr int kFirstLock = 15;

    QLabel* note(const QString& text, QWidget* parent) {
        auto* l = new QLabel(text, parent);
        l->setObjectName("memberNote");
        l->setTextFormat(Qt::PlainText);   // The lock's note carries a member's name.
        l->setWordWrap(true);
        return l;
    }

    /** @brief The small name in front of the lengths or the roles. */
    QLabel* partName(const QString& text, QWidget* parent) {
        auto* l = new QLabel(text, parent);
        l->setObjectName("settingsRowHint");
        l->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        return l;
    }
}

ChannelModerationEditor::ChannelModerationEditor(synapsys::session::ClientSession* session, QWidget* parent)
    : SettingsCard(parent), session_(session) {
    setTitle(tr("label.moderationCard"));

    // Slow mode: one length for everyone, moderators aside.
    slow_ = new QComboBox(this);
    for (int seconds : kSlowChoices) {
        QString text = seconds == 0 ? tr("label.slowOff")
                     : seconds < 60 ? tr("label.slowSeconds").arg(seconds)
                     : seconds < 3600 ? tr("label.slowMinutes").arg(seconds / 60)
                     : tr("label.slowHours").arg(seconds / 3600);
        slow_->addItem(text, seconds);
    }
    addRow(slow_, tr("label.slowMode"), tr("label.slowModeNote"));

    // The lock: on or off as a switch, then how long and who may still write.
    locked_ = new ToggleSwitch(this);
    addRow(locked_, tr("label.channelLocked"), tr("label.channelLockedNote"));

    auto* lock = new QVBoxLayout;
    lock->setSpacing(10);

    // How long: the lengths on one row, with when it lifts under them.
    auto* untilRow = new QHBoxLayout;
    untilRow->setSpacing(12);
    untilName_ = partName(tr("label.lockUntil"), this);
    untilRow->addWidget(untilName_, 0, Qt::AlignTop);

    auto* untilColumn = new QVBoxLayout;
    untilColumn->setSpacing(4);
    auto* chips = new QWidget(this);
    auto* chipFlow = new FlowLayout(chips, 6);
    until_ = new QButtonGroup(this);
    for (int minutes : kLockChoices) {
        const QString text = minutes == 0 ? tr("button.lockUntilUnlocked")
                           : minutes < 60 ? tr("label.slowMinutes").arg(minutes)
                           : tr("label.slowHours").arg(minutes / 60);
        auto* chip = new QPushButton(text, chips);
        chip->setProperty("class", "chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        until_->addButton(chip, minutes);
        chipFlow->addWidget(chip);
    }
    untilColumn->addWidget(chips);
    untilNote_ = note(QString(), this);
    untilColumn->addWidget(untilNote_);
    untilRow->addLayout(untilColumn, 1);
    lock->addLayout(untilRow);

    // Who may still write: their pills, each with its X, and the + that adds more.
    auto* openRow = new QHBoxLayout;
    openRow->setSpacing(12);
    openToName_ = partName(tr("label.lockOpenTo"), this);
    openRow->addWidget(openToName_, 0, Qt::AlignTop);

    auto* openColumn = new QVBoxLayout;
    openColumn->setSpacing(4);
    auto* pillRow = new QHBoxLayout;
    pillRow->setSpacing(6);
    pills_ = new QWidget(this);
    pills_->setObjectName("channelModerationPills");
    new FlowLayout(pills_, 6);
    pillRow->addWidget(pills_, 1);
    addRole_ = new QPushButton(QStringLiteral("+"), this);
    addRole_->setObjectName("memberCardAdd");
    addRole_->setAccessibleName(tr("tooltip.lockAddRole"));
    addRole_->setToolTip(tr("tooltip.lockAddRole"));
    addRole_->setCursor(Qt::PointingHandCursor);
    pillRow->addWidget(addRole_, 0, Qt::AlignTop);
    openColumn->addLayout(pillRow);
    openColumn->addWidget(note(tr("label.lockOpenToNote"), this));
    openRow->addLayout(openColumn, 1);
    lock->addLayout(openRow);

    // Under the switch, without a line of its own: it belongs to the lock. The
    // names go over what they name when the card is narrow.
    lockBody_ = addBlock(lock, false);
    addWrappingRow(untilRow);
    addWrappingRow(openRow);

    // Whether the last save went through, under everything else.
    status_ = addNote(QString());
    status_->hide();

    picker_ = new RolePicker(this);

    connect(slow_, &QComboBox::currentIndexChanged, this, &ChannelModerationEditor::refreshState);
    connect(locked_, &QAbstractButton::toggled, this, [this](bool on) {
        // Locking afresh starts with the shortest length picked, so it never lasts by surprise.
        if (on && !savedLocked_ && until_->checkedId() == -1) until_->button(kFirstLock)->setChecked(true);
        untilTouched_ = untilTouched_ || on != savedLocked_;
        refreshState();
    });
    connect(until_, &QButtonGroup::idClicked, this, [this] {
        untilTouched_ = true;
        refreshState();
    });
    connect(addRole_, &QPushButton::clicked, this, [this] {
        if (!session_) return;

        // Any role but @everyone and the dividers, and none already open.
        QVector<quint64> offered;
        for (const RoleDef& r : session_->roles())
            if (!r.isEveryone() && !r.divider && !exempt_.contains(r.id)) offered.append(r.id);
        if (offered.isEmpty() || exempt_.size() >= kLockMaxExempt) return;
        picker_->popUp(session_->roles(), offered, QRect(addRole_->mapToGlobal(QPoint(0, 0)), addRole_->size()));
    });
    connect(picker_, &RolePicker::picked, this, [this](const QVector<quint64>& roles) {
        for (quint64 role : roles)
            if (!exempt_.contains(role) && exempt_.size() < kLockMaxExempt) exempt_.append(role);
        rebuildPills();
        refreshState();
    });

    hide();
}

void ChannelModerationEditor::alignNames() {
    untilName_->ensurePolished();
    openToName_->ensurePolished();
    addRole_->ensurePolished();
    QAbstractButton* chip = until_->buttons().constFirst();
    chip->ensurePolished();

    // One width for both names, and each as tall as the first line beside it, so they sit level with it.
    const int width = std::max(untilName_->sizeHint().width(), openToName_->sizeHint().width());
    untilName_->setMinimumWidth(width);
    openToName_->setMinimumWidth(width);
    untilName_->setMinimumHeight(chip->sizeHint().height());
    openToName_->setMinimumHeight(std::max(chip->sizeHint().height(), addRole_->sizeHint().height()));
}

bool ChannelModerationEditor::save() {
    if (busy_ || !dirty()) return false;

    const QByteArray body = payload();
    if (QJsonDocument::fromJson(body).object()["ops"].toArray().isEmpty()) return false;

    setBusy(true);
    status_->clear();
    status_->hide();
    emit saveRequested(body);
    return true;
}

void ChannelModerationEditor::showFor(quint64 channelId) {
    channel_ = channelId;
    if (channelId == 0 || !session_ || !session_->canIn(channelId, ManageChannels)) {
        hide();
        emit changed();
        return;
    }

    const auto m = session_->moderation(channelId);
    savedSlow_ = m.slowSeconds;
    savedLocked_ = m.lockActive(QDateTime::currentMSecsSinceEpoch());
    savedUntil_ = savedLocked_ ? m.lockUntilMs : 0;
    savedExempt_ = savedLocked_ ? m.exempt : QVector<quint64>();
    savedBy_ = savedLocked_ ? m.lockedBy : 0;
    exempt_ = savedExempt_;
    untilTouched_ = false;

    const QSignalBlocker holdSlow(slow_), holdLock(locked_);
    slow_->setCurrentIndex(std::max(0, slow_->findData(savedSlow_)));
    locked_->setChecked(savedLocked_);

    // A lock in force shows when it lifts, with no length picked until one is chosen anew.
    until_->setExclusive(false);
    for (QAbstractButton* b : until_->buttons()) b->setChecked(false);
    until_->setExclusive(true);
    if (savedLocked_ && savedUntil_ == 0) until_->button(0)->setChecked(true);

    rebuildPills();
    status_->clear();
    status_->hide();
    alignNames();
    show();
    refreshState();
}

bool ChannelModerationEditor::dirty() const {
    // Nothing is unsaved in a card not shown: a category, a channel not yet made, or one the user may not change.
    if (channel_ == 0 || isHidden()) return false;

    return slow_->currentData().toInt() != savedSlow_ || locked_->isChecked() != savedLocked_
        || (locked_->isChecked() && (untilTouched_ || exempt_ != savedExempt_));
}

void ChannelModerationEditor::setBusy(bool busy) {
    busy_ = busy;
    refreshState();
}

void ChannelModerationEditor::saved(bool ok) {
    // Saved is what the tree will say: nothing left to save, and the tree's next
    // copy shows over it, the lock's exact end included.
    if (ok) {
        if (untilTouched_ && locked_->isChecked() && until_->checkedId() > 0)
            savedUntil_ = QDateTime::currentMSecsSinceEpoch() + qint64(until_->checkedId()) * 60 * 1000;
        else if (untilTouched_ && locked_->isChecked())
            savedUntil_ = 0;
        savedSlow_ = slow_->currentData().toInt();
        savedLocked_ = locked_->isChecked();
        savedExempt_ = savedLocked_ ? exempt_ : QVector<quint64>();
        untilTouched_ = false;
    }

    setBusy(false);
    status_->setText(ok ? tr("label.moderationSaved") : tr("label.moderationNotSaved"));
    status_->show();
}

void ChannelModerationEditor::rebuildPills() {
    QLayout* flow = pills_->layout();
    while (QLayoutItem* item = flow->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    if (!session_) return;

    for (quint64 id : exempt_) {
        const auto role = session_->role(id);
        if (!role) continue;
        auto* pill = new RolePill(role->name, role->color ? QColor::fromRgb(role->color) : QColor(), [this, id] {
            exempt_.removeAll(id);
            rebuildPills();
            refreshState();
        }, pills_);
        flow->addWidget(pill);
    }
}

void ChannelModerationEditor::refreshState() {
    const bool on = locked_->isChecked();
    lockBody_->setVisible(on);

    if (savedLocked_ && !untilTouched_) {
        // The lock in force: who set it, then when it lifts.
        QString text = savedUntil_ == 0 ? tr("label.lockLiftsByHand") : liftsAt(savedUntil_);
        const QString who = savedBy_ && nameOf_ ? nameOf_(savedBy_) : QString();
        if (!who.isEmpty()) text = tr("label.lockedBy").arg(who) + QLatin1Char(' ') + text;
        untilNote_->setText(text);
    } else if (on && until_->checkedId() > 0) {
        untilNote_->setText(liftsAt(QDateTime::currentMSecsSinceEpoch() + qint64(until_->checkedId()) * 60 * 1000));
    } else {
        untilNote_->setText(on ? tr("label.lockLiftsByHand") : QString());
    }

    addRole_->setEnabled(!busy_ && exempt_.size() < kLockMaxExempt);
    slow_->setEnabled(!busy_);
    locked_->setEnabled(!busy_);
    emit changed();
}

QString ChannelModerationEditor::liftsAt(qint64 untilMs) {
    const QTime end = QDateTime::fromMSecsSinceEpoch(untilMs).toLocalTime().time();

    // The same rounding as a time-out's time left in Members.
    const qint64 left = std::max<qint64>(0, untilMs - QDateTime::currentMSecsSinceEpoch());
    const qint64 minutes = std::max<qint64>(1, (left + 59999) / 60000);
    const QString length = minutes < 60 ? QCoreApplication::translate("MembersSection", "label.leftMinutes").arg(minutes)
                         : minutes < 48 * 60 ? QCoreApplication::translate("MembersSection", "label.leftHours").arg((minutes + 59) / 60)
                         : QCoreApplication::translate("MembersSection", "label.leftDays").arg((minutes + 1439) / 1440);

    return tr("label.lockLiftsAt").arg(DateTimeFormat::instance().formatTime(end), length);
}

QByteArray ChannelModerationEditor::payload() const {
    QJsonArray ops;
    const QString id = QString::number(channel_);

    if (slow_->currentData().toInt() != savedSlow_)
        ops.append(QJsonObject{ {"type", "set_slowmode"}, {"id", id}, {"seconds", slow_->currentData().toInt()} });

    const bool on = locked_->isChecked();
    if (!on && savedLocked_) {
        ops.append(QJsonObject{ {"type", "set_lock"}, {"id", id}, {"locked", false} });
    } else if (on && (!savedLocked_ || untilTouched_ || exempt_ != savedExempt_)) {
        // A length chosen anew, or the time it already had left, rounded up.
        int minutes = until_->checkedId() >= 0 ? until_->checkedId() : 0;
        if (savedLocked_ && !untilTouched_ && savedUntil_ != 0) {
            const qint64 left = savedUntil_ - QDateTime::currentMSecsSinceEpoch();
            minutes = static_cast<int>(std::clamp<qint64>((left + 59999) / 60000, 1, kLockMaxMinutes));
        }

        QJsonArray exempt;
        for (quint64 role : exempt_) exempt.append(QString::number(role));
        ops.append(QJsonObject{ {"type", "set_lock"}, {"id", id}, {"locked", true}, {"minutes", minutes}, {"exempt", exempt} });
    }

    return QJsonDocument(QJsonObject{ {"ops", ops} }).toJson(QJsonDocument::Compact);
}
