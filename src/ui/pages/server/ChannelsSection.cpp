#include "ChannelsSection.h"
#include "ui_channelsSection.h"
#include "src/ui/components/dialogs/ChannelPermissionsDialog.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/session/ClientSession.h"
#include <QPushButton>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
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
    ui->tree->setHeaderHidden(true);
    ui->tree->setIndentation(0);
    ui->tree->expandAll();
    ui->tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->tree->setDragDropMode(QAbstractItemView::NoDragDrop);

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
    if (!operations.empty() || saving_) return;
    copyModelStructure(sourceModel, workingModel);
    ui->tree->expandAll();
    onCurrentChanged(ui->tree->currentIndex(), {});
}

void ChannelsSection::discard() {
    operations.clear();
    tempIdToItem.clear();
    reloadIfUnchanged();
}

void ChannelsSection::save() {
    if (!hasMeaningfulChanges() || saving_) return;
    const QByteArray payload = buildBatchUpdatePayload();
    // Nothing more is changed here until the server has answered.
    saving_ = true;
    setEnabled(false);
    emit requestChannelUpdate(payload);
}

void ChannelsSection::onSaveFailed() {
    saving_ = false;
    setEnabled(true);
    updateSaveButtons();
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

QStandardItem* ChannelsSection::deepClone(const QStandardItem *src) const {
    if (!src) return nullptr;
    auto *clone = src->clone();
    for (int i = 0; i < src->rowCount(); ++i) {
        if (auto *child = src->child(i)) {
            clone->appendRow(deepClone(child));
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

    // Held as a persistent index: the tree can be rebuilt while the name is asked for.
    const QPersistentModelIndex category(idx);
    synapsys::ui::askForText(this, tr("label.newChannelTitle"), tr("label.channelNameLabel"), QString(), [this, category](QString name) {
        name = name.trimmed();
        if (name.isEmpty() || !category.isValid()) return;

        QStandardItem *catItem = workingModel->itemFromIndex(category);
        QString parentIdStr = getItemIdString(catItem);

        QString tempId = "temp-" + QUuid::createUuid().toString(QUuid::WithoutBraces);

        auto *chItem = new QStandardItem(name);
        chItem->setData(tempId, PersistentIdRole);
        catItem->appendRow(chItem);
        tempIdToItem[tempId] = chItem;

        addCreateChannelOp(tempId, parentIdStr, name);

        ui->tree->expand(category);
        ui->tree->setCurrentIndex(chItem->index());
        updateSaveButtons();
    });
}

void ChannelsSection::addCreateChannelOp(const QString &tempId, const QString &parentIdStr, const QString &name) {
    operations.emplace_back(
        Operation::Type::CreateChannel,
        tempId,
        0,
        parentIdStr,
        name
    );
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

    if (isTempId(idStr)) {
        // Remove pending create operation if exists
        auto it = std::remove_if(
            operations.begin(), operations.end(),
            [&](const Operation &op) {
                return (op.type == Operation::Type::CreateCategory || op.type == Operation::Type::CreateChannel) && op.tempId == idStr;
            }
        );
        operations.erase(it, operations.end());

        tempIdToItem.remove(idStr);
    }
    else {
        operations.emplace_back(
            isCat ? Operation::Type::DeleteCategory : Operation::Type::DeleteChannel,
            QString{},
            idStr.toULongLong(),
            QString{},
            QString{}
        );
    }
}

void ChannelsSection::onSetDefault() {
    QModelIndex idx = ui->tree->currentIndex();
    if (!idx.isValid() || !idx.parent().isValid()) {
        synapsys::ui::showNotice(this, QMessageBox::Information, tr("label.invalidTitle"), tr("errorMsg.selectChannelFirst"));
        return;
    }

    QStandardItem* item = workingModel->itemFromIndex(idx);
    QString idStr = getItemIdString(item);
    if (isTempId(idStr)) {
        synapsys::ui::showNotice(this, QMessageBox::Information, tr("label.invalidTitle"), tr("errorMsg.cannotSetTempDefault"));
        return;
    }

    uint64_t realId = idStr.toULongLong();
    operations.emplace_back(
        Operation::Type::SetDefaultChannel,
        QString{},
        realId,
        QString{},
        QString{}
    );
    updateSaveButtons();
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
    updateSaveButtons();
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
        if ((op.type != Operation::Type::SetPermissions && op.type != Operation::Type::ClearPermissions) || op.id != id || op.category != isCat) continue;
        current.erase(std::remove_if(current.begin(), current.end(), [&](const synapsys::model::Overwrite& w) { return w.roleId == op.roleId; }), current.end());
        if (op.type == Operation::Type::SetPermissions) current.append({ op.roleId, op.allow, op.deny });
    }

    auto* dialog = new ChannelPermissionsDialog(session_, item->text(), current);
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
    return !operations.empty();
}

QByteArray ChannelsSection::buildBatchUpdatePayload() const {
    QJsonArray opsArray;

    for (const auto &op : operations) {
        QJsonObject obj;

        QString typeStr;
        switch (op.type) {
        case Operation::Type::CreateCategory:       typeStr = "create_category"; break;
        case Operation::Type::UpdateCategory:       typeStr = "update_category"; break;
        case Operation::Type::DeleteCategory:       typeStr = "delete_category"; break;
        case Operation::Type::CreateChannel:        typeStr = "create_channel";  break;
        case Operation::Type::UpdateChannel:        typeStr = "update_channel";  break;
        case Operation::Type::DeleteChannel:        typeStr = "delete_channel";  break;
        case Operation::Type::SetDefaultChannel:    typeStr = "set_default_channel"; break;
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

        opsArray.append(obj);

        qDebug() << "Sending op:" << obj;
    }

    QJsonObject root;
    root["ops"] = opsArray;

    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

void ChannelsSection::onSaved(const QHash<QString, uint64_t> &tempToReal) {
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
    saving_ = false;
    setEnabled(true);
    updateSaveButtons();
}
