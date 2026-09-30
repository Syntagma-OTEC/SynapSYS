#include "RolesDialog.h"

#include "src/session/ClientSession.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QJsonArray>
#include <QColorDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace synapsys::model;

namespace {
    constexpr int kRoleIdRole = Qt::UserRole + 1;

    /** @brief What a permission is called in the editor. */
    QString permissionLabel(Permission p) {
        switch (p) {
            case Administrator:     return QCoreApplication::translate("RolesDialog", "label.permissionAdministrator");
            case ManageRoles:       return QCoreApplication::translate("RolesDialog", "label.permissionManageRoles");
            case ManageChannels:    return QCoreApplication::translate("RolesDialog", "label.permissionManageChannels");
            case ManagePermissions: return QCoreApplication::translate("RolesDialog", "label.permissionManagePermissions");
            case CreateInvites:     return QCoreApplication::translate("RolesDialog", "label.permissionCreateInvites");
            case KickMembers:       return QCoreApplication::translate("RolesDialog", "label.permissionKickMembers");
            case BanMembers:        return QCoreApplication::translate("RolesDialog", "label.permissionBanMembers");
            case DeleteAccounts:    return QCoreApplication::translate("RolesDialog", "label.permissionDeleteAccounts");
            case ViewAccountIds:    return QCoreApplication::translate("RolesDialog", "label.permissionViewAccountIds");
            case ViewChannel:       return QCoreApplication::translate("RolesDialog", "label.permissionViewChannel");
            case SendMessages:      return QCoreApplication::translate("RolesDialog", "label.permissionSendMessages");
            case AttachFiles:       return QCoreApplication::translate("RolesDialog", "label.permissionAttachFiles");
            case MentionEveryone:   return QCoreApplication::translate("RolesDialog", "label.permissionMentionEveryone");
            case ManageMessages:    return QCoreApplication::translate("RolesDialog", "label.permissionManageMessages");
        }
        return QString();
    }

    /** @brief What a permission lets one do, shown on hover. */
    QString permissionHint(Permission p) {
        switch (p) {
            case Administrator:     return QCoreApplication::translate("RolesDialog", "tooltip.permissionAdministrator");
            case ManageRoles:       return QCoreApplication::translate("RolesDialog", "tooltip.permissionManageRoles");
            case ManageChannels:    return QCoreApplication::translate("RolesDialog", "tooltip.permissionManageChannels");
            case ManagePermissions: return QCoreApplication::translate("RolesDialog", "tooltip.permissionManagePermissions");
            case CreateInvites:     return QCoreApplication::translate("RolesDialog", "tooltip.permissionCreateInvites");
            case KickMembers:       return QCoreApplication::translate("RolesDialog", "tooltip.permissionKickMembers");
            case BanMembers:        return QCoreApplication::translate("RolesDialog", "tooltip.permissionBanMembers");
            case DeleteAccounts:    return QCoreApplication::translate("RolesDialog", "tooltip.permissionDeleteAccounts");
            case ViewAccountIds:    return QCoreApplication::translate("RolesDialog", "tooltip.permissionViewAccountIds");
            case ViewChannel:       return QCoreApplication::translate("RolesDialog", "tooltip.permissionViewChannel");
            case SendMessages:      return QCoreApplication::translate("RolesDialog", "tooltip.permissionSendMessages");
            case AttachFiles:       return QCoreApplication::translate("RolesDialog", "tooltip.permissionAttachFiles");
            case MentionEveryone:   return QCoreApplication::translate("RolesDialog", "tooltip.permissionMentionEveryone");
            case ManageMessages:    return QCoreApplication::translate("RolesDialog", "tooltip.permissionManageMessages");
        }
        return QString();
    }
}

RolesDialog::RolesDialog(synapsys::session::ClientSession* session, QWidget* parent)
    : QDialog(parent), session_(session)
{
    setObjectName("rolesDialog");
    setWindowTitle(tr("dialog.roles.title"));
    setMinimumSize(760, 520);
    resize(840, 560);

    auto* root = new QHBoxLayout(this);
    root->setSpacing(12);
    root->addWidget(buildListPane(), 4);
    root->addWidget(buildEditorPane(), 7);

    connect(session_, &synapsys::session::ClientSession::rolesChanged, this, &RolesDialog::reload);
    connect(session_, &synapsys::session::ClientSession::permissionsChanged, this, &RolesDialog::updateControls);

    reload();
}

QWidget* RolesDialog::buildListPane() {
    auto* pane = new QWidget(this);
    auto* layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);

    list_ = new QListWidget(pane);
    list_->setObjectName("rolesList");
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(list_, 1);
    connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* current, QListWidgetItem*) {
        if (dirty_ && current && current->data(kRoleIdRole).toULongLong() != selectedId_) {
            // Leaving edits behind is a choice, not an accident.
            if (QMessageBox::question(this, tr("messageBox.discardChanges.title"), tr("messageBox.discardChanges.body"),
                                      QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
                QSignalBlocker hold(list_);
                for (int i = 0; i < list_->count(); ++i)
                    if (list_->item(i)->data(kRoleIdRole).toULongLong() == selectedId_) { list_->setCurrentRow(i); break; }
                return;
            }
        }
        selectedId_ = current ? current->data(kRoleIdRole).toULongLong() : 0;
        showSelected();
    });

    auto* order = new QHBoxLayout;
    btnUp_ = new QToolButton(pane);
    btnUp_->setText(QStringLiteral("▲"));
    btnUp_->setToolTip(tr("tooltip.moveRoleUp"));
    btnDown_ = new QToolButton(pane);
    btnDown_->setText(QStringLiteral("▼"));
    btnDown_->setToolTip(tr("tooltip.moveRoleDown"));
    order->addWidget(btnUp_);
    order->addWidget(btnDown_);
    order->addStretch(1);
    layout->addLayout(order);
    connect(btnUp_, &QToolButton::clicked, this, [this] { move(true); });
    connect(btnDown_, &QToolButton::clicked, this, [this] { move(false); });

    auto* buttons = new QHBoxLayout;
    btnCreate_ = new QPushButton(tr("dialog.roles.create.button"), pane);
    btnCreate_->setProperty("class", "secondary");
    btnDelete_ = new QPushButton(tr("dialog.roles.delete.button"), pane);
    btnDelete_->setProperty("class", "destructive");
    buttons->addWidget(btnCreate_);
    buttons->addWidget(btnDelete_);
    layout->addLayout(buttons);
    connect(btnCreate_, &QPushButton::clicked, this, &RolesDialog::create);
    connect(btnDelete_, &QPushButton::clicked, this, &RolesDialog::removeSelected);

    return pane;
}

QWidget* RolesDialog::buildEditorPane() {
    auto* frame = new QWidget(this);
    frame->setObjectName("roleEditor");
    frame->setAttribute(Qt::WA_StyledBackground, true);
    auto* v = new QVBoxLayout(frame);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(8);

    readOnly_ = new QLabel(frame);
    readOnly_->setObjectName("memberNote");
    readOnly_->setWordWrap(true);
    v->addWidget(readOnly_);

    editor_ = new QWidget(frame);
    auto* ev = new QVBoxLayout(editor_);
    ev->setContentsMargins(0, 0, 0, 0);

    auto* form = new QFormLayout;
    name_ = new QLineEdit(editor_);
    name_->setMaxLength(kRoleNameMaxLength);
    form->addRow(tr("label.roleName"), name_);
    colorButton_ = new QPushButton(editor_);
    // Width fixed for the swatch, height from the font, so the hex code fits.
    colorButton_->setFixedWidth(96);
    colorButton_->setCursor(Qt::PointingHandCursor);
    form->addRow(tr("label.roleColor"), colorButton_);
    hoist_ = new QCheckBox(tr("label.roleHoist"), editor_);
    mentionable_ = new QCheckBox(tr("label.roleMentionable"), editor_);
    form->addRow(QString(), hoist_);
    form->addRow(QString(), mentionable_);
    ev->addLayout(form);

    auto markDirty = [this] { if (!filling_) { dirty_ = true; updateControls(); } };
    connect(name_, &QLineEdit::textEdited, this, markDirty);
    connect(hoist_, &QCheckBox::toggled, this, markDirty);
    connect(mentionable_, &QCheckBox::toggled, this, markDirty);
    connect(colorButton_, &QPushButton::clicked, this, [this, markDirty] {
        const QColor picked = QColorDialog::getColor(color_ ? QColor::fromRgb(color_) : Qt::white, this, tr("dialog.roleColor.title"));
        if (!picked.isValid()) return;
        color_ = static_cast<quint32>(picked.rgb()) & 0xFFFFFF;
        paintColorButton();
        markDirty();
    });

    auto* serverBox = new QGroupBox(tr("label.serverPermissions"), editor_);
    auto* serverGrid = new QGridLayout(serverBox);
    auto* channelBox = new QGroupBox(tr("label.channelPermissions"), editor_);
    auto* channelGrid = new QGridLayout(channelBox);
    int serverRow = 0, channelRow = 0;
    for (Permission p : allPermissions()) {
        auto* box = new QCheckBox(permissionLabel(p), editor_);
        box->setToolTip(permissionHint(p));
        permissionBoxes_.insert(p, box);
        connect(box, &QCheckBox::toggled, this, markDirty);
        if (kChannelPermissions & p) channelGrid->addWidget(box, channelRow / 2, channelRow % 2), ++channelRow;
        else                          serverGrid->addWidget(box, serverRow / 2, serverRow % 2), ++serverRow;
    }
    ev->addWidget(serverBox);
    ev->addWidget(channelBox);
    ev->addStretch(1);

    auto* actions = new QHBoxLayout;
    actions->addStretch(1);
    btnRevert_ = new QPushButton(tr("dialog.roles.revert.button"), editor_);
    btnRevert_->setProperty("class", "secondary");
    btnSave_ = new QPushButton(tr("dialog.roles.save.button"), editor_);
    btnSave_->setProperty("class", "primary");
    actions->addWidget(btnRevert_);
    actions->addWidget(btnSave_);
    ev->addLayout(actions);
    connect(btnRevert_, &QPushButton::clicked, this, &RolesDialog::showSelected);
    connect(btnSave_, &QPushButton::clicked, this, &RolesDialog::save);

    v->addWidget(editor_, 1);
    return frame;
}

std::optional<RoleDef> RolesDialog::selected() const {
    return selectedId_ ? session_->role(selectedId_) : std::nullopt;
}

void RolesDialog::reload() {
    QVector<RoleDef> roles = session_->roles();
    std::sort(roles.begin(), roles.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    QSignalBlocker hold(list_);
    list_->clear();
    int selectRow = -1;
    // The theme pads list rows in QSS, which the default delegate does not
    // count in its size hint, so the height is set here or the rows overlap.
    const int rowHeight = list_->fontMetrics().height() + 14;
    for (const RoleDef& r : roles) {
        auto* item = new QListWidgetItem(r.name, list_);
        item->setData(kRoleIdRole, QString::number(r.id));
        item->setSizeHint(QSize(0, rowHeight));
        if (r.color) item->setForeground(QColor::fromRgb(r.color));
        if (!session_->canManage(r) && !r.isEveryone()) item->setToolTip(tr("reason.roleAboveYou"));
        if (r.id == selectedId_) selectRow = list_->count() - 1;
    }
    hold.unblock();

    if (selectRow < 0 && list_->count() > 0) selectRow = 0;
    dirty_ = false;
    if (selectRow >= 0) list_->setCurrentRow(selectRow);
    else { selectedId_ = 0; showSelected(); }
}

void RolesDialog::paintColorButton() {
    if (color_ == 0) {
        colorButton_->setText(tr("label.noColor"));
        colorButton_->setStyleSheet(QString());
        return;
    }
    const QColor c = QColor::fromRgb(color_);
    colorButton_->setText(c.name().toUpper());
    colorButton_->setStyleSheet(QStringLiteral("QPushButton { background: %1; color: %2; border-radius: 6px; }")
        .arg(c.name(), c.lightnessF() > 0.6 ? QStringLiteral("#000") : QStringLiteral("#fff")));
}

void RolesDialog::showSelected() {
    const auto role = selected();
    filling_ = true;
    dirty_ = false;
    editor_->setVisible(role.has_value());
    if (role) {
        name_->setText(role->name);
        color_ = role->color;
        paintColorButton();
        hoist_->setChecked(role->hoist);
        mentionable_->setChecked(role->mentionable);
        for (auto it = permissionBoxes_.constBegin(); it != permissionBoxes_.constEnd(); ++it)
            it.value()->setChecked((role->permissions & it.key()) != 0);
    }
    filling_ = false;
    updateControls();
}

void RolesDialog::updateControls() {
    const auto role = selected();
    const bool mayManage = session_->can(ManageRoles);
    // The owner role is fixed for everyone but its holder, who may name and colour it.
    const bool ownerOwn = role && role->isOwner() && session_->isOwner();
    const bool editable = role && ((mayManage && (role->isEveryone() || session_->canManage(*role))) || ownerOwn);
    const quint64 mine = session_->serverPermissions();

    if (!role) readOnly_->setText(tr("label.selectRole"));
    else if (ownerOwn) readOnly_->setText(tr("label.ownerRoleNoteOwner"));
    else if (role->isOwner()) readOnly_->setText(tr("label.ownerRoleNote"));
    else if (role->isEveryone()) readOnly_->setText(tr("label.everyoneRoleNote"));
    else if (!mayManage) readOnly_->setText(tr("reason.noPermission"));
    else if (!editable) readOnly_->setText(tr("reason.roleAboveYou"));
    else readOnly_->setText(QString());
    readOnly_->setVisible(!readOnly_->text().isEmpty());

    // @everyone has no name, colour or place of its own to change.
    const bool identity = editable && role && !role->isEveryone();
    name_->setEnabled(identity);
    colorButton_->setEnabled(identity);
    hoist_->setEnabled(identity && !ownerOwn);
    mentionable_->setEnabled(identity && !ownerOwn);

    for (auto it = permissionBoxes_.constBegin(); it != permissionBoxes_.constEnd(); ++it) {
        const quint64 bit = it.key();
        bool allowed = editable && !ownerOwn;
        // Only what the actor holds can be handed out; what the role already
        // has may stay or go either way.
        if (allowed && !(mine & bit) && !hasPermission(mine, Administrator) && !(role->permissions & bit)) allowed = false;
        if (allowed && role->isEveryone() && (kNeverOnEveryone & bit)) allowed = false;
        it.value()->setEnabled(allowed);
    }

    btnSave_->setEnabled(editable && dirty_ && !name_->text().trimmed().isEmpty());
    btnRevert_->setEnabled(editable && dirty_);
    btnCreate_->setEnabled(mayManage);
    btnDelete_->setEnabled(identity && !role->isOwner());
    if (ownerOwn) { btnUp_->setEnabled(false); btnDown_->setEnabled(false); return; }

    // Reordering swaps with the neighbour, so both have to be within reach.
    const int row = list_->currentRow();
    auto manageableAt = [this](int r) {
        if (r < 0 || r >= list_->count()) return false;
        const auto other = session_->role(list_->item(r)->data(kRoleIdRole).toULongLong());
        return other && !other->isEveryone() && session_->canManage(*other);
    };
    btnUp_->setEnabled(identity && manageableAt(row) && manageableAt(row - 1));
    btnDown_->setEnabled(identity && manageableAt(row) && manageableAt(row + 1));
}

quint64 RolesDialog::editedPermissions() const {
    quint64 perms = 0;
    for (auto it = permissionBoxes_.constBegin(); it != permissionBoxes_.constEnd(); ++it)
        if (it.value()->isChecked()) perms |= it.key();
    return perms;
}

void RolesDialog::save() {
    const auto role = selected();
    if (!role) return;
    QJsonObject body;
    body["action"] = QStringLiteral("update");
    body["roleId"] = QString::number(role->id);
    if (role->isOwner()) {
        // Only what the server lets change on it.
        body["name"] = name_->text().trimmed();
        body["color"] = static_cast<qint64>(color_);
        emit requestRoleManage(body);
        return;
    }
    body["permissions"] = QString::number(editedPermissions());
    if (!role->isEveryone()) {
        body["name"] = name_->text().trimmed();
        body["color"] = static_cast<qint64>(color_);
        body["hoist"] = hoist_->isChecked();
        body["mentionable"] = mentionable_->isChecked();
    }
    emit requestRoleManage(body);
}

void RolesDialog::create() {
    QJsonObject body;
    body["action"] = QStringLiteral("create");
    body["name"] = tr("label.newRoleName");
    body["permissions"] = QString::number(0);
    emit requestRoleManage(body);
}

void RolesDialog::removeSelected() {
    const auto role = selected();
    if (!role || role->isBuiltin()) return;
    if (QMessageBox::question(this, tr("messageBox.roleDelete.title"), tr("messageBox.roleDelete.body").arg(role->name),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    QJsonObject body;
    body["action"] = QStringLiteral("delete");
    body["roleId"] = QString::number(role->id);
    emit requestRoleManage(body);
}

void RolesDialog::move(bool up) {
    const int row = list_->currentRow();
    const int other = up ? row - 1 : row + 1;
    if (row < 0 || other < 0 || other >= list_->count()) return;
    // The two swap slots; the server keeps every position the pair already holds.
    QJsonArray order;
    order.append(list_->item(up ? row : other)->data(kRoleIdRole).toString());
    order.append(list_->item(up ? other : row)->data(kRoleIdRole).toString());
    QJsonObject body;
    body["action"] = QStringLiteral("reorder");
    body["order"] = order;
    emit requestRoleManage(body);
}

void RolesDialog::onManageResult(bool success, const QString& action, const QString& roleId, const QString& error) {
    if (!success) {
        QMessageBox::warning(this, tr("messageBox.roleChangeFailed.title"), error);
        return;
    }
    // The list itself follows the role broadcast; here only the selection moves.
    if (action == QLatin1String("create")) selectedId_ = roleId.toULongLong();
    dirty_ = false;
    updateControls();
}
