#include "PrivateAccessBox.h"

#include "PermissionParts.h"
#include "src/session/ClientSession.h"
#include "src/theme/DisplayPrefs.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/widgets/ToggleSwitch.h"
#include "AdminUserModel.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace synapsys::model;
using namespace synapsys::ui::permissions;

namespace {
    /** @brief The tab's own words: the box was part of it, and keeps its translations. */
    QString text(const char* key) { return QCoreApplication::translate("ChannelPermissionsPane", key); }

    bool listed(const QVector<Overwrite>& set, const Overwrite& who) {
        return std::any_of(set.cbegin(), set.cend(), [&](const Overwrite& w) { return w.sameSubject(who); });
    }
}

PrivateAccessBox::PrivateAccessBox(const Look& look, QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("permissionBox"));
    setProperty("warning", false);
    setAttribute(Qt::WA_StyledBackground, true);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // What it is and means; the private box adds its switch.
    auto* head = new QWidget(this);
    head->setObjectName(QStringLiteral("permissionPart"));
    auto* h = new QHBoxLayout(head);
    h->setContentsMargins(14, 14, 14, 14);
    h->setSpacing(12);
    h->addWidget(new Glyph(look.required ? kKeyPath : kLockPath, "text-primary", 18, head), 0, Qt::AlignVCenter);

    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    const QString title = look.required ? text("label.requiredRoles") : look.category ? text("label.privateCategory") : text("label.privateChannel");
    words->addWidget(label(title, "permissionBoxTitle", head));
    const QString about = !look.note.isEmpty() ? look.note
                        : look.required ? text(look.category ? "label.requiredRolesCategoryAbout" : "label.requiredRolesAbout")
                        : look.category ? text("label.privateCategoryAbout")
                        : look.isPrivate ? text("label.privateChannelOn") : text("label.privateChannelOff");
    words->addWidget(label(about, "permissionHint", head, true));
    h->addLayout(words, 1);
    v->addWidget(head);

    if (!look.required) {
        auto* toggle = new ToggleSwitch(head);
        toggle->setObjectName(QStringLiteral("privateSwitch"));
        toggle->setAccessibleName(title);
        toggle->setChecked(look.isPrivate);
        toggle->setEnabled(look.canToggle);
        connect(toggle, &QAbstractButton::clicked, this, [this, toggle](bool on) { emit toggled(on, globalRect(toggle)); });
        h->addWidget(toggle, 0, Qt::AlignVCenter);
        if (!look.isPrivate) return;
    }

    // Who may still see it, and the button to add more.
    auto* access = new QWidget(this);
    access->setObjectName(QStringLiteral("permissionPart"));
    auto* a = new QVBoxLayout(access);
    a->setContentsMargins(14, 10, 14, 12);
    a->setSpacing(6);

    auto* top = new QHBoxLayout;
    top->setSpacing(10);
    top->addWidget(label(look.required ? text("label.requiredRolesList") : look.category ? text("label.whoCanAccessCategory")
                                                                                      : text("label.whoCanAccessChannel"),
                         "permissionBoxTitle", access, true), 1);
    auto* add = new QPushButton(look.required ? text("button.addRole") : text("button.addMembersOrRoles"), access);
    add->setObjectName(QStringLiteral("btnAddAccess"));
    add->setCursor(Qt::PointingHandCursor);
    add->setEnabled(look.canAdd);
    connect(add, &QPushButton::clicked, this, [this, add] { emit addRequested(globalRect(add)); });
    top->addWidget(add, 0, Qt::AlignVCenter);
    a->addLayout(top);

    if (look.access.isEmpty())
        a->addWidget(label(look.required ? text("label.noRoleRequired") : text("label.onlyAdministrators"), "permissionHint", access, true));

    if (look.shutOut && !look.access.isEmpty()) {
        auto* note = new QHBoxLayout;
        note->setSpacing(10);
        note->addWidget(label(text("label.requiredShutOut"), "permissionHint", access, true), 1);
        auto* letIn = new QPushButton(text("button.letThemIn"), access);
        letIn->setEnabled(look.canAdd || look.canToggle);
        connect(letIn, &QPushButton::clicked, this, &PrivateAccessBox::letInRequested);
        note->addWidget(letIn, 0, Qt::AlignVCenter);
        a->addLayout(note);
    }

    for (const Entry& s : look.access) {
        auto* row = new QFrame(access);
        row->setObjectName(QStringLiteral("permissionRow"));
        row->setFixedHeight(synapsys::theme::DisplayPrefs::textPx(32));
        auto* r = new QHBoxLayout(row);
        r->setContentsMargins(0, 0, 0, 0);
        r->setSpacing(10);

        // The dot as on the left: round for a role, square for a member.
        r->addWidget(new Dot(s.colour.isValid() ? s.colour : token("text-disabled"), s.who.member, row));

        auto* name = synapsys::ui::plainLabel(new QLabel(s.name, row));
        name->setObjectName(QStringLiteral("permissionName"));
        name->setToolTip(synapsys::ui::plainToolTip(s.name));
        r->addWidget(name, 1);
        QLabel* kind = label(s.clash ? text("label.viewDeniedHere") : s.who.member ? text("label.kindMember") : text("label.kindRole"), "permissionHint", row);
        if (s.clash) kind->setToolTip(text("tooltip.viewDeniedHere"));
        r->addWidget(kind);
        if (s.clash) {
            auto* fix = new QPushButton(text("button.fixClash"), row);
            fix->setToolTip(text("tooltip.fixClash"));
            fix->setEnabled(s.removable);
            const Overwrite who = s.who;
            connect(fix, &QPushButton::clicked, this, [this, who] { emit fixRequested(who); });
            r->addWidget(fix);
        }

        auto* remove = new RoundButton(kCrossPath, 20, false, row);
        const QString removeTip = look.required ? text("tooltip.stopRequiring") : text("tooltip.removeAccess");
        remove->setToolTip(removeTip);
        remove->setAccessibleName(removeTip);
        remove->setEnabled(s.removable);
        const Overwrite who = s.who;
        connect(remove, &QAbstractButton::clicked, this, [this, who] { emit removed(who); });
        r->addWidget(remove);
        a->addWidget(row);
    }

    v->addWidget(access);
}

namespace synapsys::ui {

QVector<Overwrite> privateEntries(const QVector<Overwrite>& set, const QVector<Overwrite>& access) {
    QVector<Overwrite> out;

    // @everyone loses it first, so a set cut short part-way is closed, never open to all; whatever else it says stays.
    Overwrite everyone;
    everyone.id = kEveryoneRoleId;
    Overwrite closed = entryFor(set, everyone);
    closed.allow &= ~quint64(ViewChannel);
    closed.deny |= ViewChannel;
    out.append(closed);

    // Then those let in, to see it whatever else their entry says.
    for (const Overwrite& who : access) {
        if (who.isEveryone() || listed(out, who)) continue;
        Overwrite entry = entryFor(set, who);
        entry.allow |= ViewChannel;
        entry.deny &= ~quint64(ViewChannel);
        out.append(entry);
    }
    return out;
}

void accessCandidates(const synapsys::session::ClientSession& session, const AdminUserModel* members,
                      const QVector<Overwrite>& present, QVector<SubjectPicker::Candidate>& roles,
                      QVector<SubjectPicker::Candidate>& people) {
    roles.clear();
    people.clear();

    // Roles below the user's own, none the owner's and no divider; @everyone is always listed.
    QVector<RoleDef> everyRole = session.roles();
    std::sort(everyRole.begin(), everyRole.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    for (const RoleDef& r : std::as_const(everyRole)) {
        Overwrite who;
        who.id = r.id;
        if (r.divider || r.isBuiltin() || !session.canManage(r) || listed(present, who)) continue;
        roles.append({ who, r.name, QString(), r.color ? QColor::fromRgb(r.color) : QColor() });
    }

    // Members the user outranks: never themselves, never the owner, nobody banned.
    for (int r = 0; members && r < members->rowCount(); ++r) {
        const AdminUserEntry* entry = members->entryAt(r);
        if (!entry || entry->banned || entry->userId <= 0 || entry->userId == session.user().userId()) continue;
        if (!session.outranks(entry->roles)) continue;

        Overwrite who;
        who.id = static_cast<quint64>(entry->userId);
        who.member = true;
        if (listed(present, who)) continue;

        const bool named = !entry->displayName.isEmpty();
        people.append({ who, named ? entry->displayName : entry->username, named ? entry->username : QString(), entry->colour });
    }
    std::stable_sort(people.begin(), people.end(), [](const SubjectPicker::Candidate& a, const SubjectPicker::Candidate& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
}

}
