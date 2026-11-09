#include "ThreadAudience.h"

#include "src/model/Role.h"
#include "src/model/Thread.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/MemberCard/RolePill.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"
#include "src/ui/pages/server/SubjectPicker.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

using synapsys::model::Overwrite;
using synapsys::model::RoleDef;

namespace {
    QString text(const char* context, const char* key) { return QCoreApplication::translate(context, key); }

    QLabel* plain(const QString& words, const char* name, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QLatin1String(name));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    /** @return A section's label: small capitals, as the other pop-ups have them. */
    QLabel* section(const QString& words, QWidget* parent) {
        QLabel* l = plain(words.toUpper(), "createChannelSection", parent);
        l->setWordWrap(false);
        QFont f = l->font();
        f.setLetterSpacing(QFont::PercentageSpacing, 104);
        l->setFont(f);
        return l;
    }

    QPushButton* button(const QString& words, const char* cls, QWidget* parent) {
        auto* b = new QPushButton(words, parent);
        b->setProperty("class", QLatin1String(cls));
        b->setCursor(Qt::PointingHandCursor);
        return b;
    }
}

// --- ThreadAudienceChips ----------------------------------------------------

ThreadAudienceChips::ThreadAudienceChips(synapsys::session::ClientSession* session, const QVector<Person>& people, quint64 starter,
                                         const QString& emptyText, QWidget* parent)
    : QWidget(parent), session_(session), people_(people), starter_(starter) {
    setObjectName(QStringLiteral("threadAudience"));

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 2, 0, 2);
    row->setSpacing(6);

    auto* column = new QVBoxLayout;
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    pills_ = new QWidget(this);
    pills_->setObjectName(QStringLiteral("channelModerationPills"));
    new FlowLayout(pills_, 6);
    column->addWidget(pills_);
    empty_ = plain(emptyText, "createChannelWhere", this);
    column->addWidget(empty_);
    row->addLayout(column, 1);

    const QString tip = text("ThreadAudienceChips", "tooltip.threadAddPeople");
    add_ = new QPushButton(QStringLiteral("+"), this);
    add_->setObjectName(QStringLiteral("memberCardAdd"));
    add_->setAccessibleName(tip);
    add_->setToolTip(tip);
    add_->setCursor(Qt::PointingHandCursor);
    row->addWidget(add_, 0, Qt::AlignTop);

    picker_ = new SubjectPicker(this);
    connect(add_, &QPushButton::clicked, this, &ThreadAudienceChips::openPicker);
    connect(picker_, &SubjectPicker::picked, this, [this](const QVector<Overwrite>& picked) {
        for (const Overwrite& who : picked) {
            if (who.member && !members_.contains(who.id) && members_.size() < synapsys::model::kMaxPrivateThreadMembers)
                members_.append(who.id);
            else if (!who.member && !roles_.contains(who.id) && roles_.size() < synapsys::model::kMaxPrivateThreadRoles)
                roles_.append(who.id);
        }
        rebuild();
        emit changed();
    });

    rebuild();
}

void ThreadAudienceChips::setAudience(const QVector<quint64>& roles, const QVector<quint64>& members) {
    roles_ = roles;
    members_ = members;
    rebuild();
}

void ThreadAudienceChips::setEditable(bool editable) {
    editable_ = editable;
    rebuild();
}

void ThreadAudienceChips::openPicker() {
    if (!session_) return;

    // Roles but @everyone and the dividers, highest first, while there is room for one.
    QVector<SubjectPicker::Candidate> roles;
    if (roles_.size() < synapsys::model::kMaxPrivateThreadRoles) {
        QVector<RoleDef> every = session_->roles();
        std::sort(every.begin(), every.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });
        for (const RoleDef& r : std::as_const(every)) {
            if (r.isEveryone() || r.divider || roles_.contains(r.id)) continue;
            Overwrite who;
            who.id = r.id;
            roles.append({ who, r.name, QString(), r.color ? QColor::fromRgb(r.color) : QColor() });
        }
    }

    // Members but its starter, and nobody twice.
    QVector<SubjectPicker::Candidate> members;
    if (members_.size() < synapsys::model::kMaxPrivateThreadMembers) {
        for (const Person& p : std::as_const(people_)) {
            if (p.id == starter_ || members_.contains(p.id)) continue;
            Overwrite who;
            who.id = p.id;
            who.member = true;
            members.append({ who, p.name, p.username, QColor() });
        }
    }
    if (roles.isEmpty() && members.isEmpty()) return;

    picker_->popUp(roles, members, QRect(add_->mapToGlobal(QPoint(0, 0)), add_->size()));
}

void ThreadAudienceChips::rebuild() {
    QLayout* flow = pills_->layout();
    while (QLayoutItem* item = flow->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    // Roles first, as the picker lists them, then people; one gone from the server is left out.
    for (quint64 id : std::as_const(roles_)) {
        const auto role = session_ ? session_->role(id) : std::nullopt;
        if (!role) continue;
        std::function<void()> remove;
        if (editable_) remove = [this, id] { roles_.removeAll(id); rebuild(); emit changed(); };
        flow->addWidget(new RolePill(role->name, role->color ? QColor::fromRgb(role->color) : QColor(), remove, pills_));
    }
    for (quint64 id : std::as_const(members_)) {
        const auto it = std::find_if(people_.cbegin(), people_.cend(), [id](const Person& p) { return p.id == id; });
        if (it == people_.cend()) continue;
        std::function<void()> remove;
        if (editable_) remove = [this, id] { members_.removeAll(id); rebuild(); emit changed(); };
        auto* pill = new RolePill(it->name, QColor(), remove, pills_);
        pill->setRemoveTip(text("ThreadAudienceChips", "tooltip.threadRemovePerson"));
        flow->addWidget(pill);
    }

    const bool none = flow->count() == 0;
    pills_->setVisible(!none);
    empty_->setVisible(none);
    add_->setVisible(editable_);
    add_->setEnabled(roles_.size() < synapsys::model::kMaxPrivateThreadRoles
                     || members_.size() < synapsys::model::kMaxPrivateThreadMembers);
}

// --- ThreadStartDialog --------------------------------------------------------

ThreadStartDialog::ThreadStartDialog(synapsys::session::ClientSession* session, const QVector<ThreadAudienceChips::Person>& people,
                                     const QString& channelName, const QString& suggestion, bool mayBePrivate, quint64 me,
                                     QWidget* parent)
    : QDialog(parent) {
    const char* ctx = "ThreadStartDialog";
    setObjectName(QStringLiteral("threadStartDialog"));
    setWindowTitle(text(ctx, "label.startThreadTitle"));
    setMinimumWidth(440);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(6);

    // Under the title: what this is, and where.
    root->addWidget(plain(text(ctx, "label.threadStartIn").arg(channelName), "createChannelWhere", this));
    root->addSpacing(8);

    // Its name.
    QLabel* nameLabel = section(text(ctx, "label.threadNameLabel"), this);
    root->addWidget(nameLabel);
    name_ = new QLineEdit(suggestion, this);
    name_->setMaxLength(synapsys::model::kThreadNameMax);
    name_->setPlaceholderText(text(ctx, "placeholder.threadName"));
    nameLabel->setBuddy(name_);
    root->addWidget(name_);

    // Private: who is in it, besides this account and whoever manages private threads.
    if (mayBePrivate) {
        root->addSpacing(10);
        auto* row = new QHBoxLayout;
        auto* words = new QVBoxLayout;
        words->setSpacing(2);
        const QString title = text(ctx, "label.threadPrivate");
        words->addWidget(plain(title, "voiceRoomPttTitle", this));
        words->addWidget(plain(text(ctx, "label.threadPrivateNote"), "createChannelWhere", this));
        row->addLayout(words, 1);
        private_ = new ToggleSwitch(this);
        private_->setCheckable(true);
        private_->setAccessibleName(title);
        row->addWidget(private_, 0, Qt::AlignVCenter);
        root->addLayout(row);

        who_ = new QWidget(this);
        who_->setObjectName(QStringLiteral("threadAudience"));
        auto* whoColumn = new QVBoxLayout(who_);
        whoColumn->setContentsMargins(0, 6, 0, 0);
        whoColumn->setSpacing(6);
        whoColumn->addWidget(section(text(ctx, "label.threadWhoIsIn"), who_));
        chips_ = new ThreadAudienceChips(session, people, me, text(ctx, "label.threadOnlyYou"), who_);
        whoColumn->addWidget(chips_);
        whoColumn->addWidget(plain(text(ctx, "label.threadAudienceLimits").arg(synapsys::model::kMaxPrivateThreadRoles)
                                       .arg(synapsys::model::kMaxPrivateThreadMembers), "createChannelWhere", who_));
        root->addWidget(who_);
        connect(private_, &QAbstractButton::toggled, this, &ThreadStartDialog::refresh);
    }
    root->addSpacing(14);

    // Cancel and Start at the right.
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* cancel = button(text(ctx, "button.cancel"), "secondary", this);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(cancel);
    start_ = button(text(ctx, "button.startThread"), "primary", this);
    start_->setDefault(true);
    connect(start_, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(start_);
    root->addLayout(buttons);

    connect(name_, &QLineEdit::textChanged, this, &ThreadStartDialog::refresh);
    refresh();
    name_->setFocus();
    name_->selectAll();
}

QString ThreadStartDialog::name() const { return name_->text(); }
bool ThreadStartDialog::isPrivate() const { return private_ && private_->isChecked(); }
QVector<quint64> ThreadStartDialog::roles() const { return isPrivate() ? chips_->roles() : QVector<quint64>(); }
QVector<quint64> ThreadStartDialog::members() const { return isPrivate() ? chips_->members() : QVector<quint64>(); }

void ThreadStartDialog::refresh() {
    if (who_) who_->setVisible(isPrivate());
    start_->setEnabled(!name_->text().simplified().isEmpty());
    if (isVisible()) adjustSize();
}

// --- ThreadPeopleDialog -------------------------------------------------------

ThreadPeopleDialog::ThreadPeopleDialog(synapsys::session::ClientSession* session, const QVector<ThreadAudienceChips::Person>& people,
                                       const QString& threadName, const QString& channelName, quint64 starter,
                                       const QString& starterName, const QVector<quint64>& roles, const QVector<quint64>& members,
                                       bool canEdit, bool canLeave, QWidget* parent)
    : QDialog(parent), roles0_(roles), members0_(members) {
    const char* ctx = "ThreadPeopleDialog";
    setObjectName(QStringLiteral("threadPeopleDialog"));
    setWindowTitle(text(ctx, "dialog.threadPeople.title"));
    setMinimumWidth(440);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(6);

    // Under the title: which thread, and where.
    root->addWidget(plain(text(ctx, "label.threadPeopleOf").arg(threadName, channelName), "createChannelWhere", this));
    root->addSpacing(8);

    // Who started it: always in it.
    root->addWidget(section(text(ctx, "label.threadStartedBy"), this));
    auto* starterRow = new QWidget(this);
    starterRow->setObjectName(QStringLiteral("threadAudience"));
    auto* starterFlow = new FlowLayout(starterRow, 6);
    starterFlow->addWidget(new RolePill(starterName, QColor(), {}, starterRow));
    root->addWidget(starterRow);
    root->addSpacing(8);

    // The roles and people put in it.
    root->addWidget(section(text(ctx, "label.threadRolesAndPeople"), this));
    chips_ = new ThreadAudienceChips(session, people, starter, text(ctx, "label.threadNobodyElse"), this);
    chips_->setAudience(roles, members);
    chips_->setEditable(canEdit);
    root->addWidget(chips_);
    root->addWidget(plain(text(ctx, "label.threadModeratorsSee"), "createChannelWhere", this));
    root->addSpacing(14);

    // Leave at the left; Cancel and Save, or Close, at the right.
    auto* buttons = new QHBoxLayout;
    if (canLeave) {
        auto* leave = new QPushButton(text(ctx, "button.leaveThread"), this);
        leave->setObjectName(QStringLiteral("threadLeave"));
        leave->setCursor(Qt::PointingHandCursor);
        connect(leave, &QPushButton::clicked, this, [this] { done(kLeave); });
        buttons->addWidget(leave);
    }
    buttons->addStretch(1);
    if (canEdit) {
        auto* cancel = button(text(ctx, "button.cancel"), "secondary", this);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        buttons->addWidget(cancel);
        save_ = button(text(ctx, "button.save"), "primary", this);
        save_->setDefault(true);
        save_->setEnabled(false);
        connect(save_, &QPushButton::clicked, this, &QDialog::accept);
        buttons->addWidget(save_);
        connect(chips_, &ThreadAudienceChips::changed, this, [this] {
            save_->setEnabled(chips_->roles() != roles0_ || chips_->members() != members0_);
        });
    } else {
        auto* close = button(text(ctx, "button.close"), "secondary", this);
        close->setDefault(true);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        buttons->addWidget(close);
    }
    root->addLayout(buttons);
}

QVector<quint64> ThreadPeopleDialog::roles() const { return chips_->roles(); }
QVector<quint64> ThreadPeopleDialog::members() const { return chips_->members(); }
