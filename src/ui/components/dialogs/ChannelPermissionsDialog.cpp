#include "ChannelPermissionsDialog.h"

#include "src/session/ClientSession.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QScrollArea>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

using namespace synapsys::model;

namespace {
    constexpr int kRoleIdRole = Qt::UserRole + 1;

    QString permissionLabel(Permission p) {
        switch (p) {
            case ViewChannel:     return QCoreApplication::translate("ChannelPermissionsDialog", "label.permissionViewChannel");
            case SendMessages:    return QCoreApplication::translate("ChannelPermissionsDialog", "label.permissionSendMessages");
            case AttachFiles:     return QCoreApplication::translate("ChannelPermissionsDialog", "label.permissionAttachFiles");
            case MentionEveryone: return QCoreApplication::translate("ChannelPermissionsDialog", "label.permissionMentionEveryone");
            case ManageMessages:  return QCoreApplication::translate("ChannelPermissionsDialog", "label.permissionManageMessages");
            case PinMessages:     return QCoreApplication::translate("ChannelPermissionsDialog", "label.permissionPinMessages");
            case CreateAnnouncements: return QCoreApplication::translate("RolesSection", "label.permissionCreateAnnouncements");
            case ManageAnnouncements: return QCoreApplication::translate("RolesSection", "label.permissionManageAnnouncements");
            case CreateForumPosts: return QCoreApplication::translate("RolesSection", "label.permissionCreateForumPosts");
            case ManageForumPosts: return QCoreApplication::translate("RolesSection", "label.permissionManageForumPosts");
            case CreateListItems: return QCoreApplication::translate("RolesSection", "label.permissionCreateListItems");
            case ManageListItems: return QCoreApplication::translate("RolesSection", "label.permissionManageListItems");
            case CreatePages: return QCoreApplication::translate("RolesSection", "label.permissionCreatePages");
            case ManagePages: return QCoreApplication::translate("RolesSection", "label.permissionManagePages");
            case CreateMedia: return QCoreApplication::translate("RolesSection", "label.permissionCreateMedia");
            case ManageMedia: return QCoreApplication::translate("RolesSection", "label.permissionManageMedia");
            case CreateEvents: return QCoreApplication::translate("RolesSection", "label.permissionCreateEvents");
            case ManageEvents: return QCoreApplication::translate("RolesSection", "label.permissionManageEvents");
            default: return QString();
        }
    }
}

ChannelPermissionsDialog::ChannelPermissionsDialog(synapsys::session::ClientSession* session, const QString& targetName,
                                                   const QVector<Overwrite>& current, quint64 shown, QWidget* parent)
    : QDialog(parent), session_(session), shown_(shown & kChannelPermissions)
{
    setObjectName("channelPermissionsDialog");
    setWindowTitle(tr("dialog.channelPermissions.title").arg(targetName));
    setMinimumSize(640, 400);

    for (const Overwrite& w : current) original_.insert(w.roleId, w);

    auto* root = new QVBoxLayout(this);
    auto* split = new QHBoxLayout;
    list_ = new QListWidget(this);
    list_->setObjectName("rolesList");
    auto* pages = new QStackedWidget(this);
    split->addWidget(list_, 2);
    split->addWidget(pages, 5);
    root->addLayout(split, 1);

    QVector<RoleDef> roles = session_->roles();
    std::sort(roles.begin(), roles.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    // The theme pads list rows in QSS, which the default delegate does not
    // count in its size hint, so the height is set here or the rows overlap.
    const int rowHeight = list_->fontMetrics().height() + 14;
    for (const RoleDef& r : roles) {
        // Overwrites never touch the owner or an administrator, so there is nothing to set for them;
        // nor a divider, which nobody holds.
        if (r.isOwner() || r.divider) continue;

        auto* item = new QListWidgetItem(r.name, list_);
        item->setData(kRoleIdRole, QString::number(r.id));
        item->setSizeHint(QSize(0, rowHeight));
        if (r.color) item->setForeground(QColor::fromRgb(r.color));

        // Scrolled, for a category's every permission.
        QWidget* page = buildPage(r);
        auto* scroll = new QScrollArea(pages);
        scroll->setObjectName(QStringLiteral("sidePanelScroll"));
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setWidget(page);
        pages_.insert(r.id, scroll);
        pages->addWidget(scroll);
    }

    connect(list_, &QListWidget::currentItemChanged, this, [this, pages](QListWidgetItem* current, QListWidgetItem*) {
        if (!current) return;
        if (QWidget* page = pages_.value(current->data(kRoleIdRole).toULongLong())) pages->setCurrentWidget(page);
    });

    if (list_->count() > 0) list_->setCurrentRow(0);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}

QWidget* ChannelPermissionsDialog::buildPage(const RoleDef& role) {
    auto* page = new QWidget(this);
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(8, 0, 0, 0);

    const bool editable = session_->can(ManagePermissions) && (role.isEveryone() || session_->canManage(role));
    const quint64 mine = session_->serverPermissions();
    const Overwrite existing = original_.value(role.id);

    auto* note = new QLabel(editable ? tr("label.overwriteHint") : tr("reason.roleAboveYou"), page);
    note->setObjectName("memberNote");
    note->setWordWrap(true);
    v->addWidget(note);

    auto* grid = new QGridLayout;
    grid->setColumnStretch(0, 1);
    grid->addWidget(new QLabel(tr("label.deny"), page), 0, 1, Qt::AlignCenter);
    grid->addWidget(new QLabel(tr("label.inherit"), page), 0, 2, Qt::AlignCenter);
    grid->addWidget(new QLabel(tr("label.allow"), page), 0, 3, Qt::AlignCenter);

    int row = 1;
    bool contentHeading = false;

    for (Permission p : allPermissions()) {
        if (!(kChannelPermissions & p) || !(shown_ & p)) continue;

        // What the channel holds besides messages, under a heading of its own.
        if ((kContentPermissions & p) && !contentHeading) {
            auto* heading = new QLabel(tr("label.contentPermissions"), page);
            heading->setObjectName(QStringLiteral("sidePanelHeading"));
            grid->addWidget(heading, row++, 0, 1, 4);
            contentHeading = true;
        }

        grid->addWidget(new QLabel(permissionLabel(p), page), row, 0);
        auto* group = new QButtonGroup(page);
        group->setExclusive(true);

        for (int state : { Deny, Inherit, Allow }) {
            auto* b = new QPushButton(page);
            b->setCheckable(true);
            b->setProperty("class", "chip");
            b->setFixedSize(28, 24);
            // A chip's padding is for a word; it would leave the mark no room.
            b->setStyleSheet(QStringLiteral("padding: 0;"));
            b->setText(state == Deny ? QStringLiteral("✕") : state == Allow ? QStringLiteral("✓") : QStringLiteral("/"));
            b->setCursor(Qt::PointingHandCursor);
            group->addButton(b, state);
            grid->addWidget(b, row, 1 + state, Qt::AlignCenter);

            // Allowing is granting: only what the actor holds, unless it is already allowed.
            const bool mayAllow = hasPermission(mine, Administrator) || (mine & p) || (existing.allow & p);
            b->setEnabled(editable && (state != Allow || mayAllow));
        }

        const int current = (existing.allow & p) ? Allow : (existing.deny & p) ? Deny : Inherit;
        group->button(current)->setChecked(true);
        switches_[role.id].insert(p, group);
        ++row;
    }

    v->addLayout(grid);
    v->addStretch(1);
    return page;
}

void ChannelPermissionsDialog::read(quint64 roleId, quint64& allow, quint64& deny) const {
    // What is not offered here stays as it was.
    const Overwrite before = original_.value(roleId);
    allow = before.allow & ~shown_;
    deny = before.deny & ~shown_;

    const auto groups = switches_.value(roleId);
    for (auto it = groups.constBegin(); it != groups.constEnd(); ++it) {
        const int state = it.value()->checkedId();
        if (state == Allow) allow |= it.key();
        else if (state == Deny) deny |= it.key();
    }
}

QVector<ChannelPermissionsDialog::Change> ChannelPermissionsDialog::changes() const {
    QVector<Change> out;

    for (auto it = switches_.constBegin(); it != switches_.constEnd(); ++it) {
        quint64 allow = 0, deny = 0;
        read(it.key(), allow, deny);
        const Overwrite before = original_.value(it.key());
        if (before.allow == allow && before.deny == deny) continue;

        Change c;
        c.roleId = it.key();
        c.cleared = allow == 0 && deny == 0;
        c.allow = allow;
        c.deny = deny;
        out.append(c);
    }

    return out;
}
