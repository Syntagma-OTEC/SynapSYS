#include "MembersSection.h"

#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"
#include "src/ui/components/models/FilterProxyModel.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/PlainText.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/DateTimeFormat.h"

#include <QApplication>
#include <algorithm>
#include <QButtonGroup>
#include <QClipboard>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QPushButton>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

using namespace synapsys::model;

/**
 * @class MemberFilterProxy
 * @brief Search by name, one filter chip, and staff first.
 */
class MemberFilterProxy : public FilterProxyModel {
public:
    /** @brief The filter chips. */
    enum class Filter { All, Online, Staff, Banned };

    using FilterProxyModel::FilterProxyModel;

    /**
     * @brief Sets the text names must contain.
     * @param text The search, any case.
     */
    void setSearch(const QString& text) {
        changeRowFilter([&] { search_ = text.trimmed(); });
    }

    /**
     * @brief Sets the chip in force.
     * @param filter The chip.
     */
    void setFilter(Filter filter) {
        changeRowFilter([&] { filter_ = filter; });
    }

    /**
     * @brief Whether a row passes a chip, search aside; for the counts.
     * @param index The row, in the source model.
     * @param filter The chip.
     * @return true if it passes.
     */
    static bool passes(const QModelIndex& index, Filter filter) {
        switch (filter) {
            case Filter::All:    return true;
            case Filter::Online: return index.data(AdminUserModel::OnlineRole).toBool() && !index.data(AdminUserModel::BannedRole).toBool();
            case Filter::Staff:  return index.data(AdminUserModel::RankRole).toInt() > kEveryonePosition;
            case Filter::Banned: return index.data(AdminUserModel::BannedRole).toBool();
        }
        return true;
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override {
        const QModelIndex index = sourceModel()->index(row, 0, parent);
        if (!passes(index, filter_)) return false;
        // By the name shown or the username: either is how someone is looked for.
        return search_.isEmpty() || index.data(Qt::DisplayRole).toString().contains(search_, Qt::CaseInsensitive)
            || index.data(AdminUserModel::UsernameRole).toString().contains(search_, Qt::CaseInsensitive);
    }

    // Staff first, then who is online, banned last, and by name within that.
    bool lessThan(const QModelIndex& a, const QModelIndex& b) const override {
        const bool bannedA = a.data(AdminUserModel::BannedRole).toBool(), bannedB = b.data(AdminUserModel::BannedRole).toBool();
        if (bannedA != bannedB) return bannedB;

        const int rankA = a.data(AdminUserModel::RankRole).toInt(), rankB = b.data(AdminUserModel::RankRole).toInt();
        if (rankA != rankB) return rankA > rankB;

        const bool onA = a.data(AdminUserModel::OnlineRole).toBool(), onB = b.data(AdminUserModel::OnlineRole).toBool();
        if (onA != onB) return onA;

        return QString::localeAwareCompare(a.data().toString(), b.data().toString()) < 0;
    }

private:
    QString search_;
    Filter  filter_ = Filter::All;
};

namespace {
    QLabel* sectionLabel(const QString& text, QWidget* parent, bool danger = false) {
        auto* l = new QLabel(text, parent);
        l->setObjectName(danger ? QStringLiteral("memberSectionDanger") : QStringLiteral("memberSection"));
        return l;
    }

    QPushButton* actionButton(const QString& text, QWidget* parent, const char* cls = "secondary") {
        auto* b = new QPushButton(text, parent);
        b->setProperty("class", cls);
        b->setMinimumHeight(30);
        return b;
    }
}

MembersSection::MembersSection(AdminUserModel* model, synapsys::session::ClientSession* session, QWidget* parent)
    : QWidget(parent), model_(model), session_(session), currentUserId_(session->user().userId())
{
    setObjectName("membersSection");
    setMinimumHeight(460);

    proxy_ = new MemberFilterProxy(this);
    proxy_->setSourceModel(model_);
    proxy_->setDynamicSortFilter(true);
    proxy_->sort(0);

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(12);
    root->addWidget(buildListPane(), 5);
    root->addWidget(buildDetailPane(), 6);

    // A roster update resets the model; the member being looked at stays selected.
    connect(proxy_, &QAbstractItemModel::modelAboutToBeReset, this, [this] { restoringSelection_ = true; });
    connect(proxy_, &QAbstractItemModel::modelReset, this, [this] {
        restoreSelection();
        updateChipCounts();
    });
    connect(proxy_, &QAbstractItemModel::layoutChanged, this, &MembersSection::restoreSelection);

    // Avatars decode off the paint thread and arrive later.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString&) {
        list_->viewport()->update();
        refreshDetail();
    });
    connect(&AvatarCache::instance(), &AvatarCache::framesAdvanced, list_->viewport(), qOverload<>(&QWidget::update));
    connect(&DateTimeFormat::instance(), &DateTimeFormat::changed, this, &MembersSection::refreshDetail);

    // A role taken away, or a role changed under us, changes what is offered.
    connect(session_, &synapsys::session::ClientSession::permissionsChanged, this, &MembersSection::refreshDetail);
    connect(session_, &synapsys::session::ClientSession::rolesChanged, this, &MembersSection::refreshDetail);

    updateChipCounts();
    refreshDetail();
}

QWidget* MembersSection::buildListPane() {
    auto* pane = new QWidget(this);
    auto* layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);

    search_ = new QLineEdit(pane);
    search_->setPlaceholderText(tr("placeholder.searchMembers"));
    search_->setClearButtonEnabled(true);
    layout->addWidget(search_);
    connect(search_, &QLineEdit::textChanged, this, [this](const QString& text) { proxy_->setSearch(text); });

    auto* chipRow = new QHBoxLayout;
    chipRow->setSpacing(6);
    chips_ = new QButtonGroup(this);
    chips_->setExclusive(true);

    const QVector<MemberFilterProxy::Filter> filters = {
        MemberFilterProxy::Filter::All, MemberFilterProxy::Filter::Online,
        MemberFilterProxy::Filter::Staff, MemberFilterProxy::Filter::Banned };
    for (auto f : filters) {
        auto* chip = new QPushButton(pane);
        chip->setProperty("class", "chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        chips_->addButton(chip, static_cast<int>(f));
        chipRow->addWidget(chip);
    }

    chipRow->addStretch(1);
    chips_->button(static_cast<int>(MemberFilterProxy::Filter::All))->setChecked(true);
    connect(chips_, &QButtonGroup::idClicked, this, [this](int id) {
        proxy_->setFilter(static_cast<MemberFilterProxy::Filter>(id));
        restoreSelection();
    });
    layout->addLayout(chipRow);

    list_ = new QListView(pane);
    list_->setObjectName("memberList");
    list_->setModel(proxy_);
    list_->setItemDelegate(new MemberItemDelegate(currentUserId_, list_));
    list_->setMouseTracking(true);
    list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setUniformItemSizes(true);
    layout->addWidget(list_, 1);

    connect(list_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& current) {
        if (restoringSelection_) return;
        selectedUserId_ = current.isValid() ? current.data(AdminUserModel::UserIdRole).toLongLong() : 0;
        refreshDetail();
    });
    return pane;
}

QWidget* MembersSection::buildDetailPane() {
    auto* frame = new QWidget(this);
    frame->setObjectName("memberDetail");
    frame->setAttribute(Qt::WA_StyledBackground, true);
    auto* frameLayout = new QVBoxLayout(frame);

    detailPages_ = new QStackedWidget(frame);
    detailPages_->setObjectName("memberDetailPages");
    frameLayout->addWidget(detailPages_);

    auto* empty = new QLabel(tr("label.selectMember"), detailPages_);
    empty->setAlignment(Qt::AlignCenter);
    empty->setWordWrap(true);
    empty->setObjectName("memberEmpty");
    detailPages_->addWidget(empty);

    auto* page = new QWidget(detailPages_);
    page->setObjectName("memberDetailPage");
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(6);

    auto* header = new QHBoxLayout;
    header->setSpacing(14);
    avatar_ = new QLabel(page);
    avatar_->setFixedSize(64, 64);
    header->addWidget(avatar_);

    auto* nameCol = new QVBoxLayout;
    nameCol->setSpacing(4);

    // Names, role names and account ids are other people's text: plain, never markup.
    name_ = synapsys::ui::plainLabel(new QLabel(page));
    QFont nameFont = name_->font();
    nameFont.setPointSizeF(nameFont.pointSizeF() * 1.35);
    nameFont.setBold(true);
    name_->setFont(nameFont);

    // The username under a display name, as on a member card.
    handle_ = synapsys::ui::plainLabel(new QLabel(page));
    handle_->setObjectName("memberCardHandle");

    rolePill_ = synapsys::ui::plainLabel(new QLabel(page));
    rolePill_->setObjectName("memberRolePill");

    nameCol->addStretch(1);
    nameCol->addWidget(name_);
    nameCol->addWidget(handle_);
    nameCol->addWidget(rolePill_, 0, Qt::AlignLeft);
    nameCol->addStretch(1);
    header->addLayout(nameCol, 1);
    v->addLayout(header);
    v->addSpacing(6);

    joined_ = new QLabel(page);
    status_ = new QLabel(page);
    v->addWidget(joined_);
    v->addWidget(status_);

    accountRow_ = new QWidget(page);
    accountRow_->setObjectName("memberAccountRow");
    auto* acc = new QHBoxLayout(accountRow_);
    acc->setContentsMargins(0, 0, 0, 0);

    accountId_ = synapsys::ui::plainLabel(new QLabel(accountRow_));
    accountId_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    accountId_->setFont(mono);

    copyAccountId_ = new QToolButton(accountRow_);
    copyAccountId_->setText(tr("button.copy"));
    copyAccountId_->setToolTip(tr("tooltip.copyAccountId"));

    connect(copyAccountId_, &QToolButton::clicked, this, [this] {
        if (const AdminUserEntry* e = selectedEntry()) QApplication::clipboard()->setText(e->accountId);
    });

    acc->addWidget(accountId_);
    acc->addWidget(copyAccountId_);
    acc->addStretch(1);
    v->addWidget(accountRow_);

    // Roles: the ones the member holds as chips, each removable, and a menu
    // of the ones the actor may hand out.
    roleSection_ = new QWidget(page);
    roleSection_->setObjectName("memberRoleSection");
    auto* roleLayout = new QVBoxLayout(roleSection_);
    roleLayout->setContentsMargins(0, 10, 0, 0);
    roleLayout->addWidget(sectionLabel(tr("label.sectionRoles"), roleSection_));

    roleChips_ = new QWidget(roleSection_);
    roleChips_->setObjectName("memberRoleChips");
    auto* chipsLayout = new QHBoxLayout(roleChips_);
    chipsLayout->setContentsMargins(0, 0, 0, 0);
    chipsLayout->setSpacing(6);
    roleLayout->addWidget(roleChips_);

    auto* roleButtons = new QHBoxLayout;
    btnAddRole_ = actionButton(tr("dialog.manageUsers.addRole.button"), roleSection_);
    addRoleMenu_ = new QMenu(btnAddRole_);
    btnAddRole_->setMenu(addRoleMenu_);

    // A roster or role update that came while the menu was open rebuilds it
    // once it has closed; later, so the entry just chosen is still there to fire.
    connect(addRoleMenu_, &QMenu::aboutToHide, this, [this] {
        if (!addRoleMenuStale_) return;
        QMetaObject::invokeMethod(this, [this] {
            if (addRoleMenuStale_ && !addRoleMenu_->isVisible()) refreshDetail();
        }, Qt::QueuedConnection);
    });

    roleButtons->addWidget(btnAddRole_);
    roleButtons->addStretch(1);
    roleLayout->addLayout(roleButtons);
    v->addWidget(roleSection_);

    modSection_ = new QWidget(page);
    modSection_->setObjectName("memberModerationSection");
    auto* modLayout = new QVBoxLayout(modSection_);
    modLayout->setContentsMargins(0, 10, 0, 0);
    modLayout->addWidget(sectionLabel(tr("label.sectionModeration"), modSection_));

    auto* modButtons = new QHBoxLayout;
    btnKick_  = actionButton(tr("dialog.manageUsers.kick.button"), modSection_);
    btnBan_   = actionButton(tr("dialog.manageUsers.ban.button"), modSection_);
    btnUnban_ = actionButton(tr("dialog.manageUsers.unban.button"), modSection_);

    modButtons->addWidget(btnKick_);
    modButtons->addWidget(btnBan_);
    modButtons->addWidget(btnUnban_);
    modButtons->addStretch(1);
    modLayout->addLayout(modButtons);
    v->addWidget(modSection_);

    // Deleting an account stands apart from everything else, as it cannot be undone.
    dangerSection_ = new QWidget(page);
    dangerSection_->setObjectName("memberDangerSection");
    auto* dangerLayout = new QVBoxLayout(dangerSection_);
    dangerLayout->setContentsMargins(0, 10, 0, 0);
    dangerLayout->addWidget(sectionLabel(tr("label.sectionDanger"), dangerSection_, true));

    auto* dangerButtons = new QHBoxLayout;
    btnDelete_ = actionButton(tr("dialog.manageUsers.deleteAccount.button"), dangerSection_, "destructive");
    dangerButtons->addWidget(btnDelete_);
    dangerButtons->addStretch(1);
    dangerLayout->addLayout(dangerButtons);
    v->addWidget(dangerSection_);
    v->addStretch(1);

    detailPages_->addWidget(page);

    connect(btnKick_,    &QPushButton::clicked, this, [this] { act(QStringLiteral("kick")); });
    connect(btnBan_,     &QPushButton::clicked, this, [this] { act(QStringLiteral("ban")); });
    connect(btnUnban_,   &QPushButton::clicked, this, [this] { act(QStringLiteral("unban")); });
    connect(btnDelete_,  &QPushButton::clicked, this, [this] {
        const AdminUserEntry* e = selectedEntry();
        if (!e) return;

        // Named, so a wrong selection is caught before it is too late. Held
        // by id: the roster can change while the question is up.
        const qint64 target = e->userId;
        synapsys::ui::askToConfirm(this, tr("messageBox.accountDelete.title"),
                                   tr("messageBox.accountDeleteNamed.body").arg(e->username),
                                   [this, target] {
            if (selectedUserId_ == target) act(QStringLiteral("delete"));
        });
    });
    return frame;
}

void MembersSection::updateChipCounts() {
    const QStringList labels = { tr("label.filterAll"), tr("label.filterOnline"), tr("label.filterStaff"), tr("label.filterBanned") };
    for (int id = 0; id < labels.size(); ++id) {
        int count = 0;
        for (int row = 0; row < model_->rowCount(); ++row)
            if (MemberFilterProxy::passes(model_->index(row), static_cast<MemberFilterProxy::Filter>(id))) ++count;
        chips_->button(id)->setText(QStringLiteral("%1 · %2").arg(labels[id]).arg(count));
    }
}

void MembersSection::restoreSelection() {
    restoringSelection_ = true;
    QModelIndex found;
    for (int row = 0; row < proxy_->rowCount(); ++row) {
        const QModelIndex i = proxy_->index(row, 0);
        if (i.data(AdminUserModel::UserIdRole).toLongLong() == selectedUserId_) { found = i; break; }
    }

    if (found.isValid()) list_->setCurrentIndex(found);
    else                 list_->clearSelection();
    restoringSelection_ = false;
    refreshDetail();
}

const AdminUserEntry* MembersSection::selectedEntry() const {
    if (selectedUserId_ == 0) return nullptr;
    for (int row = 0; row < model_->rowCount(); ++row)
        if (const AdminUserEntry* e = model_->entryAt(row); e && e->userId == selectedUserId_) return e;
    return nullptr;
}

void MembersSection::offer(QPushButton* button, bool allowed, const QString& reason) {
    button->setEnabled(allowed);
    button->setToolTip(allowed ? QString() : reason);
}

void MembersSection::act(const QString& action, const QString& roleId) {
    if (const AdminUserEntry* e = selectedEntry())
        emit requestUserAction(action, QString::number(e->userId), roleId);
}

void MembersSection::refreshRoles(const AdminUserEntry& e) {
    auto* chips = static_cast<QHBoxLayout*>(roleChips_->layout());
    // Later, not now: this can run from inside a chip's own clicked().
    while (QLayoutItem* item = chips->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    // Never under the user's pointer: clearing an open menu deletes the entry
    // they are about to choose, and rebuilding it moves the rest under them.
    const bool menuOpen = addRoleMenu_->isVisible();
    addRoleMenuStale_ = menuOpen;
    if (!menuOpen) addRoleMenu_->clear();

    const QPalette pal = palette();

    // As the server decides it: Manage Roles, and a rank above the member's
    // unless they are oneself; then each role by its own place and permissions.
    const bool mayManage = session_->mayChangeRolesOf(static_cast<quint64>(e.userId), e.roles);
    const QString whyNot = !session_->can(ManageRoles) ? tr("reason.noPermission") : tr("reason.outranked");

    // Held roles, highest first; the owner role is shown but never removable.
    QVector<RoleDef> held;
    for (const RoleDef& r : session_->roles())
        if (!r.isEveryone() && (e.roles.contains(r.id) || (r.isOwner() && e.roles.contains(kOwnerRoleId)))) held.append(r);
    std::sort(held.begin(), held.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    for (const RoleDef& r : held) {
        const MemberItemDelegate::Pill pill = MemberItemDelegate::pillFor(r.color ? QColor::fromRgb(r.color) : QColor(), pal);
        const bool removable = mayManage && session_->mayTake(r);
        const QString label = synapsys::ui::literalMnemonic(r.name);

        auto* chip = new QPushButton(removable ? label + QStringLiteral("  \u2715") : label, roleChips_);
        chip->setFlat(true);
        chip->setCursor(removable ? Qt::PointingHandCursor : Qt::ArrowCursor);
        chip->setEnabled(removable);
        chip->setToolTip(removable ? synapsys::ui::plainToolTip(tr("tooltip.removeRole").arg(r.name))
                                   : mayManage ? tr("reason.roleAboveYou") : whyNot);
        chip->setStyleSheet(QStringLiteral("QPushButton { background: rgba(%1,%2,%3,%4); color: %5; border-radius: 9px;"
                                           " padding: 2px 10px; font-weight: bold; border: none; }"
                                           "QPushButton:disabled { color: %5; }")
            .arg(pill.fill.red()).arg(pill.fill.green()).arg(pill.fill.blue()).arg(pill.fill.alpha())
            .arg(pill.text.name()));

        const QString roleId = QString::number(r.id);
        connect(chip, &QPushButton::clicked, this, [this, roleId] { act(QStringLiteral("remove_role"), roleId); });
        chips->addWidget(chip);
    }

    if (held.isEmpty()) {
        auto* none = new QLabel(tr("label.noRoles"), roleChips_);
        none->setObjectName("memberNote");
        chips->addWidget(none);
    }
    chips->addStretch(1);

    // What may be handed out: roles that can be held, below the actor's top,
    // with no permission the actor lacks, and not already held.
    if (!menuOpen && mayManage) {
        for (const RoleDef& r : session_->roles()) {
            if (e.roles.contains(r.id) || !session_->mayGive(r)) continue;

            QAction* add = addRoleMenu_->addAction(synapsys::ui::literalMnemonic(r.name));
            const QString roleId = QString::number(r.id);
            connect(add, &QAction::triggered, this, [this, roleId] { act(QStringLiteral("add_role"), roleId); });
        }
    }

    btnAddRole_->setEnabled(mayManage && !addRoleMenu_->isEmpty());
    btnAddRole_->setToolTip(mayManage ? (addRoleMenu_->isEmpty() ? tr("reason.noRolesToGive") : QString()) : whyNot);
}

void MembersSection::refreshDetail() {
    const AdminUserEntry* e = selectedEntry();
    detailPages_->setCurrentIndex(e ? 1 : 0);
    if (!e) return;

    const QPalette pal = palette();
    const QColor presence = e->banned ? QColor(0xe2, 0x4b, 0x4a) : e->online ? QColor(0x63, 0x99, 0x22) : QColor(0x88, 0x87, 0x80);
    avatar_->setPixmap(MemberItemDelegate::avatarFor(e->username, e->avatar, 64, presence, pal.window().color()));

    const QString shown = e->displayName.isEmpty() ? e->username : e->displayName;
    name_->setText(shown + (e->userId == currentUserId_ ? QStringLiteral("  ") + tr("label.you") : QString()));
    handle_->setText(e->username);
    handle_->setVisible(!e->displayName.isEmpty());

    const RoleDef top = model_->topRoleOf(e->roles);
    const MemberItemDelegate::Pill pill = MemberItemDelegate::pillFor(model_->colorFor(e->roles), pal);
    rolePill_->setText(MemberItemDelegate::roleName(top));
    rolePill_->setStyleSheet(QStringLiteral("QLabel { background: rgba(%1,%2,%3,%4); color: %5; border-radius: 9px;"
                                            " padding: 2px 10px; font-weight: bold; }")
        .arg(pill.fill.red()).arg(pill.fill.green()).arg(pill.fill.blue()).arg(pill.fill.alpha())
        .arg(pill.text.name()));

    joined_->setText(e->createdAt.isValid()
        ? tr("label.joinedOn").arg(DateTimeFormat::instance().formatDate(e->createdAt.toLocalTime().date()))
        : QString());
    joined_->setVisible(e->createdAt.isValid());
    status_->setText(e->banned ? tr("label.statusBanned") : e->online ? tr("label.statusOnlineNow") : tr("label.statusOffline"));

    accountRow_->setVisible(session_->can(ViewAccountIds) && !e->accountId.isEmpty());
    accountId_->setText(e->accountId);

    // The same rules the server applies: the permission for the action, never
    // yourself, and never someone of your rank or above.
    const bool self = e->userId == currentUserId_;
    const bool outranked = !session_->outranks(e->roles);
    const QString why = self ? tr("reason.thatsYou") : outranked ? tr("reason.outranked") : tr("reason.noPermission");
    const bool inReach = !self && !outranked;

    roleSection_->setVisible(session_->can(ManageRoles));
    refreshRoles(*e);

    const bool mayKick = session_->can(KickMembers), mayBan = session_->can(BanMembers);
    modSection_->setVisible(mayKick || mayBan);
    btnKick_->setVisible(mayKick);
    btnBan_->setVisible(mayBan && !e->banned);
    btnUnban_->setVisible(mayBan && e->banned);

    offer(btnKick_, inReach && !e->banned, e->banned ? tr("reason.alreadyBanned") : why);
    offer(btnBan_, inReach, why);
    offer(btnUnban_, !outranked, tr("reason.outranked"));

    dangerSection_->setVisible(session_->can(DeleteAccounts));
    offer(btnDelete_, inReach, why);
}
