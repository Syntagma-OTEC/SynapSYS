#include "ChannelModerationEditor.h"

#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/MemberCard/RolePicker.h"
#include "src/ui/components/elements/MemberCard/RolePill.h"
#include "src/utils/DateTimeFormat.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QFrame>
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

    /** @brief How long a lock lasts, in minutes; 0 until someone lifts it. */
    constexpr int kLockChoices[] = { 15, 30, 60, 360, 1440, 0 };

    QLabel* note(const QString& text, QWidget* parent) {
        auto* l = new QLabel(text, parent);
        l->setObjectName("memberNote");
        l->setTextFormat(Qt::PlainText);   // The lock's note carries a member's name.
        l->setWordWrap(true);
        return l;
    }
}

ChannelModerationEditor::ChannelModerationEditor(synapsys::session::ClientSession* session, QWidget* parent)
    : QWidget(parent), session_(session) {
    setObjectName("channelModeration");

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(12);

    // Slow mode: one length for everyone, moderators aside.
    auto* slowCard = new QFrame(this);
    slowCard->setObjectName("permissionBox");
    auto* slowRow = new QHBoxLayout(slowCard);
    slowRow->setContentsMargins(14, 12, 14, 12);
    slowRow->setSpacing(12);
    auto* slowText = new QVBoxLayout;
    slowText->setSpacing(2);
    auto* slowTitle = new QLabel(tr("label.slowMode"), slowCard);
    slowTitle->setObjectName("permissionName");
    slowText->addWidget(slowTitle);
    slowText->addWidget(note(tr("label.slowModeNote"), slowCard));
    slowRow->addLayout(slowText, 1);

    slow_ = new QComboBox(slowCard);
    for (int seconds : kSlowChoices) {
        QString text = seconds == 0 ? tr("label.slowOff")
                     : seconds < 60 ? tr("label.slowSeconds").arg(seconds)
                     : seconds < 3600 ? tr("label.slowMinutes").arg(seconds / 60)
                     : tr("label.slowHours").arg(seconds / 3600);
        slow_->addItem(text, seconds);
    }
    slowRow->addWidget(slow_, 0, Qt::AlignVCenter);
    v->addWidget(slowCard);

    // The lock: on or off, how long, and who may still write.
    auto* lockCard = new QFrame(this);
    lockCard->setObjectName("permissionBox");
    auto* lockLayout = new QVBoxLayout(lockCard);
    lockLayout->setContentsMargins(14, 12, 14, 12);
    lockLayout->setSpacing(10);

    locked_ = new QCheckBox(tr("label.channelLocked"), lockCard);
    locked_->setObjectName("permissionName");
    lockLayout->addWidget(locked_);
    lockLayout->addWidget(note(tr("label.channelLockedNote"), lockCard));

    lockBody_ = new QWidget(lockCard);
    lockBody_->setObjectName("channelModerationLock");
    auto* body = new QVBoxLayout(lockBody_);
    body->setContentsMargins(0, 4, 0, 0);
    body->setSpacing(8);

    body->addWidget(new QLabel(tr("label.lockUntil"), lockBody_));
    auto* chips = new QHBoxLayout;
    chips->setSpacing(6);
    until_ = new QButtonGroup(this);
    for (int minutes : kLockChoices) {
        const QString text = minutes == 0 ? tr("button.lockUntilUnlocked")
                           : minutes < 60 ? tr("button.lockMinutes").arg(minutes)
                           : minutes == 60 ? tr("button.lock1Hour")
                           : tr("button.lockHours").arg(minutes / 60);
        auto* chip = new QPushButton(text, lockBody_);
        chip->setProperty("class", "chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        until_->addButton(chip, minutes);
        chips->addWidget(chip);
    }
    chips->addStretch(1);
    body->addLayout(chips);
    untilNote_ = note(QString(), lockBody_);
    body->addWidget(untilNote_);

    body->addWidget(new QLabel(tr("label.lockOpenTo"), lockBody_));
    auto* pillRow = new QHBoxLayout;
    pillRow->setSpacing(6);
    pills_ = new QWidget(lockBody_);
    pills_->setObjectName("channelModerationPills");
    new FlowLayout(pills_, 6);
    pillRow->addWidget(pills_, 1);
    addRole_ = new QPushButton(QStringLiteral("+"), lockBody_);
    addRole_->setObjectName("memberCardAdd");
    addRole_->setAccessibleName(tr("tooltip.lockAddRole"));
    addRole_->setToolTip(tr("tooltip.lockAddRole"));
    addRole_->setCursor(Qt::PointingHandCursor);
    pillRow->addWidget(addRole_, 0, Qt::AlignTop);
    body->addLayout(pillRow);
    body->addWidget(note(tr("label.lockOpenToNote"), lockBody_));
    lockLayout->addWidget(lockBody_);
    v->addWidget(lockCard);

    auto* saveRow = new QHBoxLayout;
    status_ = note(QString(), this);
    saveRow->addWidget(status_, 1);
    save_ = new QPushButton(tr("button.saveModeration"), this);
    save_->setProperty("class", "primary");
    saveRow->addWidget(save_);
    v->addLayout(saveRow);

    picker_ = new RolePicker(this);

    connect(slow_, &QComboBox::currentIndexChanged, this, &ChannelModerationEditor::refreshState);
    connect(locked_, &QCheckBox::toggled, this, [this](bool on) {
        // Locking afresh starts with the shortest length picked, so it never lasts by surprise.
        if (on && !savedLocked_ && until_->checkedId() == -1) until_->button(kLockChoices[0])->setChecked(true);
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
    connect(save_, &QPushButton::clicked, this, [this] {
        const QByteArray body = payload();
        if (QJsonDocument::fromJson(body).object()["ops"].toArray().isEmpty()) return;
        setBusy(true);
        status_->clear();
        emit saveRequested(body);
    });

    hide();
}

void ChannelModerationEditor::showFor(quint64 channelId) {
    channel_ = channelId;
    if (channelId == 0 || !session_ || !session_->canIn(channelId, ManageChannels)) {
        hide();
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
    refreshState();
    show();
}

bool ChannelModerationEditor::dirty() const {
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
    save_->setEnabled(!busy_ && dirty());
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
