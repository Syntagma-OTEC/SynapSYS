#include "MembersSection.h"

#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/FlowLayout/FlowRow.h"
#include "src/ui/components/elements/MemberCard/RolePicker.h"
#include "src/ui/components/elements/MemberCard/RolePill.h"
#include "src/ui/components/models/FilterProxyModel.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/pages/server/TimeoutDialog.h"
#include "src/ui/PlainText.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/DateTimeFormat.h"
#include "src/ui/CurrentPageStack.h"

#include <QApplication>
#include <algorithm>
#include <QButtonGroup>
#include <QClipboard>
#include <QDateTime>
#include <QHBoxLayout>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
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

    /** @brief One card of the details: a framed panel. */
    QFrame* panel(QWidget* parent) {
        auto* frame = new QFrame(parent);
        frame->setObjectName(QStringLiteral("memberPanel"));
        return frame;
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
    // The list as wide as a name and a role need; the details take the rest.
    QWidget* listPane = buildListPane();
    listPane->setMinimumWidth(280);
    listPane->setMaximumWidth(380);
    root->addWidget(listPane, 1);
    root->addWidget(buildDetailPane(), 2);

    // A new role list resets the model; the member being looked at stays selected.
    connect(proxy_, &QAbstractItemModel::modelAboutToBeReset, this, [this] { restoringSelection_ = true; });
    connect(proxy_, &QAbstractItemModel::modelReset, this, [this] {
        restoreSelection();
        updateChipCounts();
    });

    // A roster change touches only the members it names: a re-sort keeps the
    // selection where it is, and one leaving the list must not select another.
    connect(proxy_, &QAbstractItemModel::layoutChanged, this, [this] {
        const QModelIndex current = list_->currentIndex();
        if (!current.isValid() || current.data(AdminUserModel::UserIdRole).toLongLong() != selectedUserId_) restoreSelection();
    });
    connect(proxy_, &QAbstractItemModel::rowsAboutToBeRemoved, this, [this] { restoringSelection_ = true; });
    connect(proxy_, &QAbstractItemModel::rowsRemoved, this, &MembersSection::restoreSelection);
    connect(model_, &QAbstractItemModel::rowsInserted, this, &MembersSection::updateChipCounts);
    connect(model_, &QAbstractItemModel::rowsRemoved, this, &MembersSection::updateChipCounts);
    connect(model_, &QAbstractItemModel::dataChanged, this, [this](const QModelIndex& from, const QModelIndex& to, const QList<int>& roles) {
        if (roles.size() == 1 && roles.first() == AdminUserModel::AvatarRole) {
            const QModelIndex at = model_->indexOf(selectedUserId_);
            if (at.isValid() && at.row() >= from.row() && at.row() <= to.row()) refreshAvatar();
            return;
        }

        updateChipCounts();
        const QModelIndex at = model_->indexOf(selectedUserId_);
        if (at.isValid() && at.row() >= from.row() && at.row() <= to.row()) refreshDetail();
    });

    // Avatars decode off the paint thread and arrive later: the rows and the
    // picture showing one are drawn again, not the whole page.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString& key) {
        updateRowsShowing({ key });
        if (const AdminUserEntry* e = selectedEntry(); e && e->username == key) refreshAvatar();
    });
    connect(&AvatarCache::instance(), &AvatarCache::framesAdvancedFor, this, &MembersSection::updateRowsShowing);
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

    // On as many lines as the width needs.
    auto* chipRow = new FlowRow(pane, 6);
    chipRow->setObjectName("memberChips");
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

    chips_->button(static_cast<int>(MemberFilterProxy::Filter::All))->setChecked(true);
    connect(chips_, &QButtonGroup::idClicked, this, [this](int id) {
        proxy_->setFilter(static_cast<MemberFilterProxy::Filter>(id));
        restoreSelection();
    });
    layout->addWidget(chipRow);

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
    frameLayout->setContentsMargins(0, 0, 0, 0);

    // As large as the page it shows.
    detailPages_ = new synapsys::ui::CurrentPageStack(frame);
    detailPages_->setObjectName("memberDetailPages");
    frameLayout->addWidget(detailPages_);

    auto* empty = new QLabel(tr("label.selectMember"), detailPages_);
    empty->setAlignment(Qt::AlignCenter);
    empty->setWordWrap(true);
    empty->setObjectName("memberEmpty");
    detailPages_->addWidget(empty);

    // The member, in cards: who they are, the facts, then what may be done, the danger zone last.
    auto* page = new QWidget(detailPages_);
    page->setObjectName("memberDetailPage");
    auto* outer = new QHBoxLayout(page);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* cards = new QWidget(page);
    cards->setObjectName("memberDetailPage");
    cards->setMaximumWidth(kMaxDetailWidth);
    outer->addWidget(cards, 1);
    outer->addStretch(0);
    auto* v = new QVBoxLayout(cards);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(10);

    // Who: the picture, the name, and under it the username and whether they are here.
    auto* headerCard = panel(cards);
    auto* header = new QHBoxLayout(headerCard);
    header->setContentsMargins(14, 14, 14, 14);
    header->setSpacing(14);
    avatar_ = new QLabel(headerCard);
    avatar_->setFixedSize(64, 64);
    header->addWidget(avatar_);

    auto* nameCol = new QVBoxLayout;
    nameCol->setSpacing(4);

    // Names and account ids are other people's text: plain, never markup.
    name_ = synapsys::ui::plainLabel(new QLabel(headerCard));
    QFont nameFont = name_->font();
    nameFont.setPointSizeF(nameFont.pointSizeF() * 1.35);
    nameFont.setBold(true);
    name_->setFont(nameFont);

    status_ = synapsys::ui::plainLabel(new QLabel(headerCard));
    status_->setObjectName("memberCardHandle");
    status_->setWordWrap(true);

    nameCol->addStretch(1);
    nameCol->addWidget(name_);
    nameCol->addWidget(status_);
    nameCol->addStretch(1);
    header->addLayout(nameCol, 1);
    v->addWidget(headerCard);

    // The facts, two to a row: when they joined and their user id, then the account id across.
    auto* factsCard = panel(cards);
    auto* facts = new QGridLayout(factsCard);
    facts->setContentsMargins(14, 10, 14, 12);
    facts->setHorizontalSpacing(24);
    facts->setVerticalSpacing(8);

    joinedBlock_ = new QWidget(factsCard);
    joinedBlock_->setObjectName("memberFact");
    auto* joinedColumn = new QVBoxLayout(joinedBlock_);
    joinedColumn->setContentsMargins(0, 0, 0, 0);
    joinedColumn->setSpacing(2);
    joinedColumn->addWidget(sectionLabel(tr("label.joined"), joinedBlock_));
    joined_ = new QLabel(joinedBlock_);
    joinedColumn->addWidget(joined_);
    facts->addWidget(joinedBlock_, 0, 0, Qt::AlignTop);

    // The user id, for whoever may open this page; the account id only with
    // View Account IDs, as the server redacts it for everyone else.
    QWidget* userRow = idBlock(tr("label.userId"), tr("tooltip.copyUserId"), &userId_, [this] {
        const AdminUserEntry* e = selectedEntry();
        return e ? QString::number(e->userId) : QString();
    }, factsCard);
    userRow->setObjectName("memberUserRow");
    facts->addWidget(userRow, 0, 1, Qt::AlignTop);

    accountRow_ = idBlock(tr("label.accountId"), tr("tooltip.copyAccountId"), &accountId_, [this] {
        const AdminUserEntry* e = selectedEntry();
        return e ? e->accountId : QString();
    }, factsCard);
    accountRow_->setObjectName("memberAccountRow");
    facts->addWidget(accountRow_, 1, 0, 1, 2, Qt::AlignTop);
    facts->setColumnStretch(0, 1);
    facts->setColumnStretch(1, 1);
    v->addWidget(factsCard);

    // Roles: the ones the member holds as chips under their dividers, as a
    // member card shows them, and a "+" for the ones the actor may hand out.
    roleSection_ = panel(cards);
    auto* roleLayout = new QVBoxLayout(roleSection_);
    roleLayout->setContentsMargins(14, 10, 14, 12);
    roleLayout->setSpacing(8);
    roleLayout->addWidget(sectionLabel(tr("label.sectionRoles"), roleSection_));

    roleChips_ = new QWidget(roleSection_);
    roleChips_->setObjectName("memberRoleChips");
    auto* groups = new QVBoxLayout(roleChips_);
    groups->setContentsMargins(0, 0, 0, 0);
    groups->setSpacing(8);
    roleLayout->addWidget(roleChips_);
    v->addWidget(roleSection_);

    modSection_ = panel(cards);
    auto* modLayout = new QVBoxLayout(modSection_);
    modLayout->setContentsMargins(14, 10, 14, 12);
    modLayout->setSpacing(8);
    modLayout->addWidget(sectionLabel(tr("label.sectionModeration"), modSection_));

    auto* modButtons = new QHBoxLayout;
    btnTimeout_ = actionButton(tr("dialog.manageUsers.timeout.button"), modSection_);
    btnEndTimeout_ = actionButton(tr("dialog.manageUsers.endTimeout.button"), modSection_);
    btnKick_  = actionButton(tr("dialog.manageUsers.kick.button"), modSection_);
    btnBan_   = actionButton(tr("dialog.manageUsers.ban.button"), modSection_);
    btnUnban_ = actionButton(tr("dialog.manageUsers.unban.button"), modSection_);

    modButtons->addWidget(btnTimeout_);
    modButtons->addWidget(btnEndTimeout_);
    modButtons->addWidget(btnKick_);
    modButtons->addWidget(btnBan_);
    modButtons->addWidget(btnUnban_);
    modButtons->addStretch(1);
    modLayout->addLayout(modButtons);
    v->addWidget(modSection_);

    // Deleting an account stands apart from everything else, as it cannot be undone.
    dangerSection_ = panel(cards);
    auto* dangerLayout = new QVBoxLayout(dangerSection_);
    dangerLayout->setContentsMargins(14, 10, 14, 12);
    dangerLayout->setSpacing(8);
    dangerLayout->addWidget(sectionLabel(tr("label.sectionDanger"), dangerSection_, true));

    auto* dangerButtons = new QHBoxLayout;
    btnDelete_ = actionButton(tr("dialog.manageUsers.deleteAccount.button"), dangerSection_, "destructive");
    dangerButtons->addWidget(btnDelete_);
    dangerButtons->addStretch(1);
    dangerLayout->addLayout(dangerButtons);
    v->addWidget(dangerSection_);
    v->addStretch(1);

    detailPages_->addWidget(page);

    connect(btnTimeout_, &QPushButton::clicked, this, [this] {
        const AdminUserEntry* e = selectedEntry();
        if (!e) return;

        // Held by id: the roster can change while the dialog is up.
        const qint64 target = e->userId;
        auto* dialog = new TimeoutDialog(e->displayName.isEmpty() ? e->username : e->displayName);
        connect(dialog, &QDialog::accepted, this, [this, dialog, target] {
            if (selectedUserId_ == target) emit requestTimeout(QString::number(target), dialog->seconds(), dialog->reason());
        });
        synapsys::ui::Overlay::open(dialog, this);
    });
    connect(btnEndTimeout_, &QPushButton::clicked, this, [this] { act(QStringLiteral("end_timeout")); });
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

QWidget* MembersSection::idBlock(const QString& heading, const QString& copyTip, QLabel** value,
                                 std::function<QString()> copy, QWidget* parent) {
    auto* block = new QWidget(parent);
    auto* column = new QVBoxLayout(block);
    column->setContentsMargins(0, 6, 0, 0);
    column->setSpacing(2);
    column->addWidget(sectionLabel(heading, block));

    auto* row = new QHBoxLayout;
    row->setSpacing(10);

    // The ids come from the server: plain text, never markup.
    *value = synapsys::ui::plainLabel(new QLabel(block));
    (*value)->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    (*value)->setFont(mono);

    auto* button = new QToolButton(block);
    button->setText(tr("button.copy"));
    button->setToolTip(copyTip);
    button->setCursor(Qt::PointingHandCursor);
    connect(button, &QToolButton::clicked, this, [copy] {
        const QString text = copy();
        if (!text.isEmpty()) QApplication::clipboard()->setText(text);
    });

    row->addWidget(*value);
    row->addWidget(button);
    row->addStretch(1);
    column->addLayout(row);
    return block;
}

void MembersSection::updateChipCounts() {
    // One pass over the entries, by the rules MemberFilterProxy::passes() applies.
    int counts[4] = { 0, 0, 0, 0 };
    for (int row = 0; row < model_->rowCount(); ++row) {
        const AdminUserEntry* e = model_->entryAt(row);
        ++counts[int(MemberFilterProxy::Filter::All)];
        if (e->online && !e->banned) ++counts[int(MemberFilterProxy::Filter::Online)];
        if (e->rank > kEveryonePosition) ++counts[int(MemberFilterProxy::Filter::Staff)];
        if (e->banned) ++counts[int(MemberFilterProxy::Filter::Banned)];
    }

    const QStringList labels = { tr("label.filterAll"), tr("label.filterOnline"), tr("label.filterStaff"), tr("label.filterBanned") };
    for (int id = 0; id < labels.size(); ++id) {
        const QString text = QStringLiteral("%1 · %2").arg(labels[id]).arg(counts[id]);
        if (chips_->button(id)->text() != text) chips_->button(id)->setText(text);
    }
}

void MembersSection::restoreSelection() {
    restoringSelection_ = true;
    const QModelIndex found = proxy_->mapFromSource(model_->indexOf(selectedUserId_));

    if (found.isValid()) list_->setCurrentIndex(found);
    else                 list_->clearSelection();
    restoringSelection_ = false;
    refreshDetail();
}

void MembersSection::updateRowsShowing(const QSet<QString>& keys) {
    if (keys.isEmpty() || !list_->isVisible()) return;

    // The rows in view only, top to bottom.
    const QRect area = list_->viewport()->rect();
    for (QModelIndex row = list_->indexAt(area.topLeft()); row.isValid(); row = row.siblingAtRow(row.row() + 1)) {
        const QRect at = list_->visualRect(row);
        if (at.top() > area.bottom()) break;
        if (keys.contains(row.data(AdminUserModel::UsernameRole).toString())) list_->viewport()->update(at);
    }
}

const AdminUserEntry* MembersSection::selectedEntry() const {
    return selectedUserId_ == 0 ? nullptr : model_->entryFor(selectedUserId_);
}

QString MembersSection::leftText(qint64 ms) {
    const qint64 minutes = std::max<qint64>(1, (ms + 59999) / 60000);
    if (minutes < 60) return tr("label.leftMinutes").arg(minutes);
    if (minutes < 48 * 60) return tr("label.leftHours").arg((minutes + 59) / 60);
    return tr("label.leftDays").arg((minutes + 1439) / 1440);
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
    // As the server decides it: Manage Roles, and a rank above the member's
    // unless they are oneself; then each role by its own place and permissions.
    const bool mayManage = session_->mayChangeRolesOf(static_cast<quint64>(e.userId), e.roles);

    // Everything the chips are made of; built again only when some of it changed.
    QString shown = QString::number(e.userId) + QLatin1Char('|') + QString::number(mayManage) + QString::number(session_->can(ManageRoles));
    for (const quint64 id : e.roles) shown += QLatin1Char(',') + QString::number(id);
    for (const RoleDef& r : session_->roles())
        shown += QStringLiteral("|%1:%2:%3:%4:%5:%6%7").arg(QString::number(r.id), QString::number(r.position), QString::number(r.color),
                                                         QString::number(r.divider), QString::number(session_->mayGive(r)),
                                                         QString::number(session_->mayTake(r)), r.name);
    if (shown == rolesShown_) return;
    rolesShown_ = shown;

    // Taken out at once and deleted later: this can run from a click on one of them.
    QLayout* groups = roleChips_->layout();
    while (QLayoutItem* item = groups->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    const QString whyNot = !session_->can(ManageRoles) ? tr("reason.noPermission") : tr("reason.outranked");

    QVector<RoleDef> roles = session_->roles();
    std::sort(roles.begin(), roles.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    // Each divider heads the roles below it, down to the next one, as on a
    // member card; the roles above the first divider have no heading.
    struct Group {
        QString heading;
        QVector<RoleDef> roles;
    };
    QVector<Group> all{ Group{} };
    bool anyToGive = false;

    for (const RoleDef& r : roles) {
        if (r.divider) {
            all.append(Group{ r.name, {} });
            continue;
        }
        if (r.isEveryone()) continue;

        // The owner role is shown but never removable.
        if (e.roles.contains(r.id) || (r.isOwner() && e.roles.contains(kOwnerRoleId))) all.last().roles.append(r);
        else if (mayManage && session_->mayGive(r)) anyToGive = true;
    }
    all.erase(std::remove_if(all.begin(), all.end(), [](const Group& g) { return g.roles.isEmpty(); }), all.end());

    QWidget* lastFlow = nullptr;
    for (const Group& group : std::as_const(all)) {
        if (!group.heading.isEmpty()) groups->addWidget(RolePill::dividerHeading(group.heading, roleChips_));

        auto* flow = new QWidget(roleChips_);
        flow->setObjectName("memberRoleChips");
        new FlowLayout(flow, 6);

        for (const RoleDef& r : group.roles) {
            std::function<void()> remove;
            if (mayManage && session_->mayTake(r)) {
                const QString roleId = QString::number(r.id);
                remove = [this, roleId] { act(QStringLiteral("remove_role"), roleId); };
            }

            auto* pill = new RolePill(r.name, r.color ? QColor::fromRgb(r.color) : QColor(), remove, flow);
            if (!remove) pill->setNote(mayManage ? tr("reason.roleAboveYou") : whyNot);
            flow->layout()->addWidget(pill);
        }

        groups->addWidget(flow);
        lastFlow = flow;
    }

    if (!lastFlow) {
        lastFlow = new QWidget(roleChips_);
        lastFlow->setObjectName("memberRoleChips");
        new FlowLayout(lastFlow, 6);
        groups->addWidget(lastFlow);

        auto* none = new QLabel(tr("label.noRoles"), lastFlow);
        none->setObjectName("memberNote");
        lastFlow->layout()->addWidget(none);
    }

    // The "+" after the last chip, as on a member card; one that cannot be
    // used says why rather than going away.
    auto* plus = new QPushButton(QStringLiteral("+"), lastFlow);
    plus->setObjectName("memberCardAdd");
    plus->setCursor(Qt::PointingHandCursor);
    plus->setAccessibleName(tr("tooltip.addRoles"));
    plus->setEnabled(mayManage && anyToGive);
    plus->setToolTip(!mayManage ? whyNot
                     : anyToGive ? tr("tooltip.addRoles")
                     : tr("reason.noRolesToGive"));
    connect(plus, &QPushButton::clicked, this, [this, plus] { openPicker(plus); });
    lastFlow->layout()->addWidget(plus);

    // On a page already on screen, the new chips show only at the next turn
    // of the event loop, and until then the layout leaves them out.
    if (isVisible())
        for (QWidget* w : roleChips_->findChildren<QWidget*>())
            if (!w->testAttribute(Qt::WA_WState_ExplicitShowHide)) w->show();
}

void MembersSection::openPicker(QWidget* anchor) {
    const AdminUserEntry* e = selectedEntry();
    if (!e) return;

    if (!picker_) {
        picker_ = new RolePicker(this);

        // One request to the server for each role ticked, one after another.
        connect(picker_, &RolePicker::picked, this, [this](const QVector<quint64>& roleIds) {
            for (quint64 roleId : roleIds)
                emit requestUserAction(QStringLiteral("add_role"), QString::number(pickerFor_), QString::number(roleId));
        });
    }

    // Worked out on each opening, by the rules refreshRoles() offers the "+" by.
    QVector<quint64> offered;
    if (session_->mayChangeRolesOf(static_cast<quint64>(e->userId), e->roles))
        for (const RoleDef& r : session_->roles())
            if (!r.isEveryone() && !r.divider && !e->roles.contains(r.id) && session_->mayGive(r)) offered.append(r.id);

    pickerFor_ = e->userId;
    picker_->popUp(session_->roles(), offered, QRect(anchor->mapToGlobal(QPoint(0, 0)), anchor->size()));
}

void MembersSection::refreshAvatar() {
    const AdminUserEntry* e = selectedEntry();
    if (!e) return;

    const QColor presence = e->banned ? QColor(0xe2, 0x4b, 0x4a) : e->online ? QColor(0x63, 0x99, 0x22) : QColor(0x88, 0x87, 0x80);
    avatar_->setPixmap(MemberItemDelegate::avatarFor(e->username, model_->pictureOf(*e), 64, presence, palette().window().color()));
}

void MembersSection::refreshDetail() {
    const AdminUserEntry* e = selectedEntry();
    detailPages_->setCurrentIndex(e ? 1 : 0);
    if (!e) return;

    refreshAvatar();

    const QString shown = e->displayName.isEmpty() ? e->username : e->displayName;
    name_->setText(shown + (e->userId == currentUserId_ ? QStringLiteral("  ") + tr("label.you") : QString()));

    // Under the name: the username where a display name stands above it, and whether they are here.
    QString status = e->banned ? tr("label.statusBanned") : e->online ? tr("label.statusOnlineNow") : tr("label.statusOffline");

    // A time-out in force, and how long it has left.
    const qint64 timeoutLeft = e->timedOutUntil - QDateTime::currentMSecsSinceEpoch();
    const bool timedOut = !e->banned && timeoutLeft > 0;
    if (timedOut) status += QStringLiteral(" · ") + tr("label.statusTimedOut").arg(leftText(timeoutLeft));
    status_->setText(e->displayName.isEmpty() ? status : e->username + QStringLiteral(" · ") + status);

    joined_->setText(e->createdAt.isValid() ? DateTimeFormat::instance().formatDate(e->createdAt.toLocalTime().date()) : QString());
    joinedBlock_->setVisible(e->createdAt.isValid());

    userId_->setText(QString::number(e->userId));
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

    const bool mayKick = session_->can(KickMembers), mayBan = session_->can(BanMembers), mayTimeout = session_->can(TimeoutMembers);
    modSection_->setVisible(mayKick || mayBan || mayTimeout);

    // Nobody times out the owner or an administrator: the server refuses it too.
    const bool admin = e->roles.contains(kOwnerRoleId)
                    || hasPermission(serverPermissions(session_->roles(), e->roles, false), Administrator);
    btnTimeout_->setVisible(mayTimeout && !timedOut && !e->banned);
    btnEndTimeout_->setVisible(mayTimeout && timedOut);
    offer(btnTimeout_, inReach && !admin, admin && inReach ? tr("reason.adminNoTimeout") : why);
    offer(btnEndTimeout_, inReach, why);
    btnKick_->setVisible(mayKick);
    btnBan_->setVisible(mayBan && !e->banned);
    btnUnban_->setVisible(mayBan && e->banned);

    offer(btnKick_, inReach && !e->banned, e->banned ? tr("reason.alreadyBanned") : why);
    offer(btnBan_, inReach, why);
    offer(btnUnban_, !outranked, tr("reason.outranked"));

    dangerSection_->setVisible(session_->can(DeleteAccounts));
    offer(btnDelete_, inReach, why);
}
