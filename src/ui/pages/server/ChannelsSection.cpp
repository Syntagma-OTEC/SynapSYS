#include "ChannelsSection.h"
#include "ui_channelsSection.h"
#include "src/ui/components/dialogs/ChannelPermissionsDialog.h"
#include "src/ui/components/dialogs/CreateChannelDialog.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/session/ClientSession.h"
#include <QPushButton>
#include <QToolButton>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QUuid>
#include <algorithm>

ChannelsSection::ChannelsSection(QStandardItemModel *sourceModelPtr, synapsys::session::ClientSession* session, QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::ChannelsSection)
    , sourceModel(sourceModelPtr)
    , session_(session) {
    ui->setupUi(this);

    // Beside the edit and delete buttons: who may do what in the selected item.
    btnPermissions_ = new QPushButton(tr("button.permissions"), this);
    ui->horizontalLayout->insertWidget(ui->horizontalLayout->indexOf(ui->btnDelete) + 1, btnPermissions_);
    connect(btnPermissions_, &QPushButton::clicked, this, &ChannelsSection::onEditPermissions);

    // Styled before the tree is filled: expandAll() lays the rows out at
    // once, and with uniform row heights the first height it measures is the
    // one every row keeps. Measured unstyled, that is without the item padding.
    ensurePolished();

    workingModel = new QStandardItemModel(this);
    workingModel->setColumnCount(1);
    copyModelStructure(sourceModel, workingModel);

    ui->tree->setModel(workingModel);
    // The row being edited is marked, whichever kind it is.
    ui->tree->setHighlightsCurrent(true);
    ui->tree->setHeaderHidden(true);
    ui->tree->setIndentation(0);
    ui->tree->expandAll();
    ui->tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->tree->setDragDropMode(QAbstractItemView::NoDragDrop);

    // The order, as for roles: one place at a time, under the tree.
    btnUp_ = new QToolButton(this);
    btnUp_->setObjectName("btnMoveUp");
    btnUp_->setText(QStringLiteral("▲"));
    btnUp_->setToolTip(tr("tooltip.moveChannelUp"));

    btnDown_ = new QToolButton(this);
    btnDown_->setObjectName("btnMoveDown");
    btnDown_->setText(QStringLiteral("▼"));
    btnDown_->setToolTip(tr("tooltip.moveChannelDown"));

    ui->saveRow->insertWidget(0, btnUp_);
    ui->saveRow->insertWidget(1, btnDown_);

    connect(btnUp_, &QToolButton::clicked, this, [this] { step(true); });
    connect(btnDown_, &QToolButton::clicked, this, [this] { step(false); });

    connect(ui->btnAddCategory, &QPushButton::clicked, this, &ChannelsSection::onAddCategory);
    connect(ui->btnAddChannel,  &QPushButton::clicked, this, &ChannelsSection::onAddChannel);
    connect(ui->btnEdit,        &QPushButton::clicked, this, &ChannelsSection::onEditSelected);
    connect(ui->btnDelete,      &QPushButton::clicked, this, &ChannelsSection::onDeleteSelected);

    connect(ui->tree->selectionModel(), &QItemSelectionModel::currentChanged,
            this, &ChannelsSection::onCurrentChanged);

    connect(ui->btnSave,    &QPushButton::clicked, this, &ChannelsSection::save);
    connect(ui->btnDiscard, &QPushButton::clicked, this, &ChannelsSection::discard);

    // The server sends the tree out again after every change anyone makes.
    // Queued, since it arrives as a reset and then one row at a time.
    auto queueReload = [this] {
        QMetaObject::invokeMethod(this, &ChannelsSection::reloadIfUnchanged, Qt::QueuedConnection);
    };
    connect(sourceModel, &QAbstractItemModel::modelReset, this, queueReload);
    connect(sourceModel, &QAbstractItemModel::rowsInserted, this, queueReload);
    connect(sourceModel, &QAbstractItemModel::rowsRemoved, this, queueReload);
    connect(sourceModel, &QAbstractItemModel::dataChanged, this, queueReload);

    onCurrentChanged({}, {});
}

void ChannelsSection::reloadIfUnchanged() {
    if (hasMeaningfulChanges() || saving_) return;
    copyModelStructure(sourceModel, workingModel);
    ui->tree->expandAll();
    onCurrentChanged(ui->tree->currentIndex(), {});
}

void ChannelsSection::discard() {
    operations.clear();
    tempIdToItem.clear();
    layoutChanged_ = false;
    reloadIfUnchanged();
}

void ChannelsSection::save() {
    if (!hasMeaningfulChanges() || saving_) return;

    const QByteArray payload = buildBatchUpdatePayload();

    // A batch of nothing is refused, and would only make the server send
    // everyone the tree again: what changed may have come to nothing.
    if (QJsonDocument::fromJson(payload).object()["ops"].toArray().isEmpty()) return;

    // Nothing more is changed here until the server has answered.
    saving_ = true;
    setEnabled(false);
    emit requestChannelUpdate(payload);
}

void ChannelsSection::onSaveFailed() {
    // Only an answer to a save made here: another admin's failed batch is not ours.
    if (!saving_) return;

    // The server applies a batch as far as it gets, so the operations kept
    // here no longer match what it has; sending them again would repeat the
    // ones that went through. What it has is shown instead.
    operations.clear();
    tempIdToItem.clear();
    layoutChanged_ = false;
    saving_ = false;
    setEnabled(true);
    reloadIfUnchanged();
    updateSaveButtons();

    synapsys::ui::showNotice(this, QMessageBox::Warning, tr("messageBox.channelSaveFailed.title"),
                             tr("messageBox.channelSaveFailed.body"));
}

bool ChannelsSection::selectItem(quint64 id, bool category) {
    const QString wanted = QString::number(id);

    // Categories at the top, their channels one level down; threads are never copied here.
    QStandardItem* found = nullptr;
    for (int c = 0; c < workingModel->rowCount() && !found; ++c) {
        QStandardItem* cat = workingModel->item(c);
        if (category) {
            if (getItemIdString(cat) == wanted) found = cat;
            continue;
        }

        for (int r = 0; r < cat->rowCount() && !found; ++r)
            if (getItemIdString(cat->child(r)) == wanted) found = cat->child(r);
    }
    if (!found) return false;

    if (found->parent()) ui->tree->expand(found->parent()->index());
    ui->tree->setCurrentIndex(found->index());
    ui->tree->scrollTo(found->index());
    return true;
}

void ChannelsSection::updateSaveButtons() {
    ui->btnSave->setEnabled(hasMeaningfulChanges() && !saving_);
    ui->btnDiscard->setEnabled(hasMeaningfulChanges() && !saving_);
}

ChannelsSection::~ChannelsSection() {
    delete workingModel;
    delete ui;
}

void ChannelsSection::copyModelStructure(const QStandardItemModel *src, QStandardItemModel *dst) {
    dst->clear();
    for (int r = 0; r < src->rowCount(); ++r) {
        if (auto *cat = src->item(r)) {
            dst->appendRow(deepClone(cat));
        }
    }
}

QStandardItem* ChannelsSection::deepClone(const QStandardItem *src, int depth) const {
    if (!src) return nullptr;

    auto *clone = src->clone();
    // Categories and their channels; a channel's threads are not edited here.
    if (depth >= 1) return clone;

    for (int i = 0; i < src->rowCount(); ++i) {
        if (auto *child = src->child(i)) {
            clone->appendRow(deepClone(child, depth + 1));
        }
    }
    return clone;
}

QString ChannelsSection::getItemIdString(const QStandardItem *item) const {
    if (!item) return {};
    QVariant v = item->data(PersistentIdRole);
    if (v.userType() == QMetaType::QString) return v.toString();
    if (v.canConvert<qlonglong>()) return QString::number(v.toULongLong());
    return {};
}

bool ChannelsSection::isTempId(const QString &idStr) const {
    return idStr.startsWith("temp-");
}

void ChannelsSection::onAddCategory() {
    synapsys::ui::askForText(this, tr("label.newCategoryTitle"), tr("label.categoryNameLabel"), QString(), [this](QString name) {
        name = name.trimmed();
        if (name.isEmpty()) return;

        QString tempId = "temp-" + QUuid::createUuid().toString(QUuid::WithoutBraces);

        auto *catItem = new QStandardItem(name);
        catItem->setData(tempId, PersistentIdRole);
        workingModel->appendRow(catItem);
        tempIdToItem[tempId] = catItem;

        addCreateCategoryOp(tempId, name);

        ui->tree->expandAll();
        ui->tree->setCurrentIndex(catItem->index());
        updateSaveButtons();
    });
}

void ChannelsSection::addCreateCategoryOp(const QString &tempId, const QString &name) {
    operations.emplace_back(
        Operation::Type::CreateCategory,
        tempId,
        0,
        QString{},
        name
        );
}

void ChannelsSection::onAddChannel() {
    QModelIndex idx = ui->tree->currentIndex();
    if (!idx.isValid() || idx.parent().isValid()) {
        synapsys::ui::showNotice(this, QMessageBox::Information, tr("label.actionRequiredTitle"), tr("errorMsg.selectCategoryFirst"));
        return;
    }

    // Held as a persistent index: the tree can be rebuilt while the dialog is open.
    const QPersistentModelIndex category(idx);
    auto* dialog = new CreateChannelDialog(idx.data().toString());

    // One rules channel to a server, counting one about to be made.
    for (int cat = 0; cat < workingModel->rowCount(); ++cat)
        for (int r = 0; r < workingModel->item(cat)->rowCount(); ++r)
            if (workingModel->item(cat)->child(r)->data(ChannelTypeRole).toInt() == static_cast<int>(synapsys::model::ChannelType::Rules))
                dialog->setTypeUnavailable(synapsys::model::ChannelType::Rules, tr("label.rulesChannelExists"));

    connect(dialog, &QDialog::accepted, this, [this, dialog, category] {
        const QString name = dialog->name();
        if (name.isEmpty() || !category.isValid()) return;

        QStandardItem *catItem = workingModel->itemFromIndex(category);
        QString parentIdStr = getItemIdString(catItem);

        QString tempId = "temp-" + QUuid::createUuid().toString(QUuid::WithoutBraces);

        auto *chItem = new QStandardItem(name);
        chItem->setData(tempId, PersistentIdRole);
        chItem->setData(static_cast<int>(dialog->type()), ChannelTypeRole);
        catItem->appendRow(chItem);
        tempIdToItem[tempId] = chItem;

        addCreateChannelOp(tempId, parentIdStr, name, dialog->type());

        ui->tree->expand(category);
        ui->tree->setCurrentIndex(chItem->index());
        updateSaveButtons();
    });

    // It shows its own heading, as the board has it.
    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, this, options);
}

void ChannelsSection::addCreateChannelOp(const QString &tempId, const QString &parentIdStr, const QString &name,
                                         synapsys::model::ChannelType type) {
    Operation op(
        Operation::Type::CreateChannel,
        tempId,
        0,
        parentIdStr,
        name
    );
    op.channelType = type;
    operations.push_back(op);
}

void ChannelsSection::onEditSelected() {
    QModelIndex idx = ui->tree->currentIndex();
    if (!idx.isValid()) return;

    QStandardItem *item = workingModel->itemFromIndex(idx);
    if (!item) return;

    const QString oldName = item->text();
    const QPersistentModelIndex target(idx);
    synapsys::ui::askForText(this, tr("label.renameTitle"), tr("label.newNameLabel"), oldName, [this, target, oldName](QString newName) {
        newName = newName.trimmed();
        if (newName.isEmpty() || newName == oldName || !target.isValid()) return;

        QStandardItem *item = workingModel->itemFromIndex(target);
        item->setText(newName);

        addUpdateOp(item, newName);
        updateSaveButtons();
    });
}

void ChannelsSection::addUpdateOp(QStandardItem *item, const QString &newName) {
    QString idStr = getItemIdString(item);
    if (idStr.isEmpty()) return;

    bool isCat = !item->parent();

    QString temp;
    uint64_t realId = 0;

    if (isTempId(idStr)) {
        temp = idStr;
    } else {
        realId = idStr.toULongLong();
    }

    operations.emplace_back(
        isCat ? Operation::Type::UpdateCategory : Operation::Type::UpdateChannel,
        temp,
        realId,
        QString{},
        newName
    );
}

void ChannelsSection::onDeleteSelected() {
    QModelIndex idx = ui->tree->currentIndex();
    if (!idx.isValid()) return;

    QStandardItem *item = workingModel->itemFromIndex(idx);
    if (!item) return;

    // Their messages go with them, so it says so.
    const QString name = item->text();
    const QString msg = idx.parent().isValid() ? tr("label.deleteChannelConfirmMsg").arg(name)
                                               : tr("label.deleteCategoryConfirmMsg").arg(name);

    const QPersistentModelIndex target(idx);
    synapsys::ui::askToConfirm(this, tr("label.confirmTitle"), msg, [this, target] {
        if (!target.isValid()) return;
        addDeleteOp(workingModel->itemFromIndex(target));

        // Remove from model
        if (!target.parent().isValid()) {
            workingModel->removeRow(target.row());
        } else {
            QStandardItem *parent = workingModel->itemFromIndex(target.parent());
            parent->removeRow(target.row());
        }
        updateSaveButtons();
    });
}

void ChannelsSection::addDeleteOp(QStandardItem *item) {
    QString idStr = getItemIdString(item);
    if (idStr.isEmpty()) return;

    bool isCat = !item->parent();

    // What was not made yet goes from the batch, every operation on it with
    // it: a channel made in a category that is deleted is deleted too, and
    // its item with the category's, so nothing may point at it afterwards.
    QSet<QString> unmade;
    if (isTempId(idStr)) unmade.insert(idStr);
    for (int i = 0; i < item->rowCount(); ++i) {
        const QString childId = getItemIdString(item->child(i));
        if (isTempId(childId)) unmade.insert(childId);
    }

    if (!unmade.isEmpty()) {
        operations.erase(std::remove_if(operations.begin(), operations.end(),
                                        [&](const Operation &op) { return unmade.contains(op.tempId); }),
                         operations.end());
        for (const QString& id : unmade) tempIdToItem.remove(id);
    }

    if (!isTempId(idStr)) {
        operations.emplace_back(
            isCat ? Operation::Type::DeleteCategory : Operation::Type::DeleteChannel,
            QString{},
            idStr.toULongLong(),
            QString{},
            QString{}
        );
    }
}

void ChannelsSection::onCurrentChanged(const QModelIndex &current, const QModelIndex &) {
    using namespace synapsys::model;
    bool hasSel = current.isValid();
    bool isCat  = hasSel && !current.parent().isValid();
    const bool structure = session_ && session_->can(ManageChannels);
    const bool permissions = session_ && session_->can(ManagePermissions);
    // Overwrites attach to a real id; a channel not yet created has none.
    const bool real = hasSel && !isTempId(getItemIdString(workingModel->itemFromIndex(current)));

    ui->btnAddCategory->setEnabled(structure);
    ui->btnAddChannel->setEnabled(structure && isCat);
    ui->btnEdit->setEnabled(structure && hasSel);
    ui->btnDelete->setEnabled(structure && hasSel);
    btnPermissions_->setEnabled(permissions && real);
    updateOrderButtons();
    updateSaveButtons();
}

bool ChannelsSection::stepTarget(bool up, QModelIndex& parent, int& row) const {
    const QModelIndex current = ui->tree->currentIndex();
    if (!current.isValid()) return false;

    const QModelIndex from = current.parent();
    const int count = workingModel->rowCount(from);

    if (!from.isValid()) {
        // A category, swapped with the one beside it.
        if (up ? current.row() == 0 : current.row() == count - 1) return false;
        parent = QModelIndex();
        row = up ? current.row() - 1 : current.row() + 2;
    } else if (up ? current.row() > 0 : current.row() < count - 1) {
        parent = from;
        row = up ? current.row() - 1 : current.row() + 2;
    } else {
        // Past the end of its category, into the next one along.
        const int next = from.row() + (up ? -1 : 1);
        if (next < 0 || next >= workingModel->rowCount()) return false;
        parent = workingModel->index(next, 0);
        row = up ? workingModel->rowCount(parent) : 0;
    }
    return canMove(current, parent);
}

void ChannelsSection::step(bool up) {
    QModelIndex parent;
    int row = -1;
    if (stepTarget(up, parent, row)) moveItem(ui->tree->currentIndex(), parent, row);
}

void ChannelsSection::updateOrderButtons() {
    QModelIndex parent;
    int row = -1;
    btnUp_->setEnabled(stepTarget(true, parent, row));
    btnDown_->setEnabled(stepTarget(false, parent, row));
}

void ChannelsSection::onEditPermissions() {
    QModelIndex idx = ui->tree->currentIndex();
    if (!idx.isValid() || !session_) return;

    QStandardItem* item = workingModel->itemFromIndex(idx);
    const QString idStr = getItemIdString(item);
    if (idStr.isEmpty() || isTempId(idStr)) return;

    const bool isCat = !item->parent();
    const quint64 id = idStr.toULongLong();

    // Edits made here earlier in this dialog show as the starting point.
    QVector<synapsys::model::Overwrite> current = session_->overwritesFor(id, isCat);
    for (const Operation& op : operations) {
        if ((op.type != Operation::Type::SetPermissions && op.type != Operation::Type::ClearPermissions)
            || op.id != id || op.category != isCat)
            continue;

        current.erase(std::remove_if(current.begin(), current.end(), [&](const synapsys::model::Overwrite& w) {
            return w.roleId == op.roleId;
        }), current.end());
        if (op.type == Operation::Type::SetPermissions) current.append({ op.roleId, op.allow, op.deny });
    }

    // A channel offers what its kind has: the messages' permissions, and its own content's pair; a category, all of them.
    quint64 shown = synapsys::model::kChannelPermissions;
    if (!isCat) {
        const auto type = static_cast<synapsys::model::ChannelType>(item->data(ChannelTypeRole).toInt());
        shown = (synapsys::model::kChannelPermissions & ~synapsys::model::kContentPermissions)
              | synapsys::model::createPermission(type) | synapsys::model::managePermission(type);
    }

    auto* dialog = new ChannelPermissionsDialog(session_, item->text(), current, shown);
    connect(dialog, &QDialog::accepted, this, [this, dialog, id, isCat] {
        for (const ChannelPermissionsDialog::Change& c : dialog->changes()) {
            // The last word on a role wins, so an earlier op on the same one goes.
            operations.erase(std::remove_if(operations.begin(), operations.end(), [&](const Operation& op) {
                return (op.type == Operation::Type::SetPermissions || op.type == Operation::Type::ClearPermissions)
                    && op.id == id && op.category == isCat && op.roleId == c.roleId;
            }), operations.end());

            Operation op(c.cleared ? Operation::Type::ClearPermissions : Operation::Type::SetPermissions, QString{}, id);
            op.category = isCat;
            op.roleId = c.roleId;
            op.allow = c.allow;
            op.deny = c.deny;
            operations.push_back(op);
        }
        updateSaveButtons();
    });
    synapsys::ui::Overlay::open(dialog, this);
}

bool ChannelsSection::hasMeaningfulChanges() const {
    return !operations.empty() || layoutChanged_;
}

bool ChannelsSection::canMove(const QModelIndex& item, const QModelIndex& parent) const {
    using namespace synapsys::model;
    if (!item.isValid() || item.model() != workingModel || saving_) return false;
    if (!session_ || !session_->can(ManageChannels)) return false;

    // A category stays among the categories, and a channel goes into one.
    if (!item.parent().isValid()) return !parent.isValid();
    if (!parent.isValid() || parent.model() != workingModel || parent.parent().isValid()) return false;
    if (parent == item.parent()) return true;

    // Elsewhere it takes on another category's permissions, which the server
    // allows only with Manage Permissions. One not made yet has none to change.
    return isTempId(getItemIdString(workingModel->itemFromIndex(item))) || session_->can(ManagePermissions);
}

bool ChannelsSection::moveItem(const QModelIndex& index, const QModelIndex& parent, int row) {
    if (!canMove(index, parent)) return false;

    QStandardItem* item = workingModel->itemFromIndex(index);
    QStandardItem* from = item->parent() ? item->parent() : workingModel->invisibleRootItem();
    QStandardItem* to = parent.isValid() ? workingModel->itemFromIndex(parent) : workingModel->invisibleRootItem();
    const int fromRow = index.row();
    row = std::clamp(row, 0, to->rowCount());
    if (from == to) {
        if (row == fromRow || row == fromRow + 1) return false; // where it already is
        if (row > fromRow) --row;
    }

    const bool category = from == workingModel->invisibleRootItem();
    const bool wasExpanded = ui->tree->isExpanded(index);
    // Taken and put back, the same item: its children, its data and every
    // pointer to it stay as they were.
    to->insertRow(row, from->takeRow(fromRow));
    if (category) ui->tree->setExpanded(item->index(), wasExpanded);
    else ui->tree->expand(to->index());
    ui->tree->setCurrentIndex(item->index());

    layoutChanged_ = true;
    updateOrderButtons();
    updateSaveButtons();
    return true;
}

QByteArray ChannelsSection::buildBatchUpdatePayload() const {
    QJsonArray opsArray;

    // What is made comes first, so everything after can name it, and a
    // channel is made in the category it is in by now.
    std::vector<Operation> ordered;
    for (const auto &op : operations)
        if (op.type == Operation::Type::CreateCategory) ordered.push_back(op);

    for (const auto &op : operations) {
        if (op.type != Operation::Type::CreateChannel) continue;
        QStandardItem* item = tempIdToItem.value(op.tempId, nullptr);
        if (!item || !item->parent()) continue;
        Operation placed = op;
        placed.parentId = getItemIdString(item->parent());
        ordered.push_back(placed);
    }

    for (const auto &op : operations)
        if (op.type != Operation::Type::CreateCategory && op.type != Operation::Type::CreateChannel) ordered.push_back(op);

    for (const auto &op : ordered) {
        QJsonObject obj;

        QString typeStr;
        switch (op.type) {
        case Operation::Type::CreateCategory:       typeStr = "create_category"; break;
        case Operation::Type::UpdateCategory:       typeStr = "update_category"; break;
        case Operation::Type::DeleteCategory:       typeStr = "delete_category"; break;
        case Operation::Type::CreateChannel:        typeStr = "create_channel";  break;
        case Operation::Type::UpdateChannel:        typeStr = "update_channel";  break;
        case Operation::Type::DeleteChannel:        typeStr = "delete_channel";  break;
        case Operation::Type::SetPermissions:       typeStr = "set_permissions"; break;
        case Operation::Type::ClearPermissions:     typeStr = "clear_permissions"; break;
        }
        obj["type"] = typeStr;

        if (op.type == Operation::Type::SetPermissions || op.type == Operation::Type::ClearPermissions) {
            obj["kind"] = op.category ? "category" : "channel";
            obj["roleId"] = QString::number(op.roleId);
            if (op.type == Operation::Type::SetPermissions) {
                obj["allow"] = QString::number(op.allow);
                obj["deny"]  = QString::number(op.deny);
            }
        }

        // Send client_id for creates
        if ((op.type == Operation::Type::CreateCategory ||
             op.type == Operation::Type::CreateChannel) &&
            !op.tempId.isEmpty()) {
            obj["client_id"] = op.tempId;
        }

        // Send identifier: client_id if temp, real id otherwise
        if (!op.tempId.isEmpty()) {
            obj["client_id"] = op.tempId;
        } else if (op.id != 0) {
            obj["id"] = QString::number(op.id);
        }

        // Category parent for channels
        if ((op.type == Operation::Type::CreateChannel ||
             op.type == Operation::Type::UpdateChannel) &&
            !op.parentId.isEmpty()) {
            obj["category_id"] = op.parentId;
        }

        if (!op.name.isEmpty()) {
            obj["name"] = op.name;
        }

        if (op.type == Operation::Type::CreateChannel)
            obj["channel_type"] = synapsys::model::channelTypeKey(op.channelType);

        opsArray.append(obj);
    }

    // The order, last, once anything was moved: every category and its
    // channels as they stand, made ones by the ids they were made under.
    if (layoutChanged_) {
        QJsonArray layout;
        for (int r = 0; r < workingModel->rowCount(); ++r) {
            const QStandardItem* category = workingModel->item(r);
            QJsonArray channels;
            for (int c = 0; c < category->rowCount(); ++c) channels.append(getItemIdString(category->child(c)));
            layout.append(QJsonObject{ {"category", getItemIdString(category)}, {"channels", channels} });
        }
        opsArray.append(QJsonObject{ {"type", "set_layout"}, {"layout", layout} });
    }

    QJsonObject root;
    root["ops"] = opsArray;

    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

void ChannelsSection::onSaved(const QHash<QString, uint64_t> &tempToReal) {
    // Only an answer to a save made here: a batch someone else saved must not
    // put this page's unsaved working copy in place of the server's tree.
    if (!saving_) return;

    for (auto it = tempToReal.constBegin(); it != tempToReal.constEnd(); ++it) {
        QString temp = it.key();
        uint64_t real = it.value();

        if (QStandardItem *item = tempIdToItem.value(temp, nullptr)) {
            item->setData(QString::number(real), PersistentIdRole);
        }
    }

    sourceModel->clear();
    sourceModel->setColumnCount(1);

    for (int r = 0; r < workingModel->rowCount(); ++r) {
        if (QStandardItem *cat = workingModel->item(r)) {
            sourceModel->appendRow(deepClone(cat));
        }
    }

    // Sent and applied: what is shown is now what the server has.
    operations.clear();
    tempIdToItem.clear();
    layoutChanged_ = false;
    saving_ = false;
    setEnabled(true);
    updateSaveButtons();
}
