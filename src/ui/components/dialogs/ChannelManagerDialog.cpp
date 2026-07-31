#include "src/ui/components/dialogs/ChannelManagerDialog.h"
#include <QInputDialog>
#include <QMessageBox>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QUuid>

ChannelManagerDialog::ChannelManagerDialog(QStandardItemModel *sourceModelPtr, QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::ChannelManagerDialog)
    , sourceModel(sourceModelPtr) {
    ui->setupUi(this);

    workingModel = new QStandardItemModel(this);
    workingModel->setColumnCount(1);
    copyModelStructure(sourceModel, workingModel);

    ui->tree->setModel(workingModel);
    ui->tree->setHeaderHidden(true);
    ui->tree->setIndentation(0);
    ui->tree->expandAll();
    ui->tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->tree->setDragDropMode(QAbstractItemView::NoDragDrop);

    connect(ui->btnAddCategory, &QPushButton::clicked, this, &ChannelManagerDialog::onAddCategory);
    connect(ui->btnAddChannel,  &QPushButton::clicked, this, &ChannelManagerDialog::onAddChannel);
    connect(ui->btnEdit,        &QPushButton::clicked, this, &ChannelManagerDialog::onEditSelected);
    connect(ui->btnDelete,      &QPushButton::clicked, this, &ChannelManagerDialog::onDeleteSelected);

    connect(ui->tree->selectionModel(), &QItemSelectionModel::currentChanged,
            this, &ChannelManagerDialog::onCurrentChanged);

    onCurrentChanged({}, {});
}

ChannelManagerDialog::~ChannelManagerDialog() {
    delete workingModel;
    delete ui;
}

void ChannelManagerDialog::copyModelStructure(const QStandardItemModel *src, QStandardItemModel *dst) {
    dst->clear();
    for (int r = 0; r < src->rowCount(); ++r) {
        if (auto *cat = src->item(r)) {
            dst->appendRow(deepClone(cat));
        }
    }
}

QStandardItem* ChannelManagerDialog::deepClone(const QStandardItem *src) const {
    if (!src) return nullptr;
    auto *clone = src->clone();
    for (int i = 0; i < src->rowCount(); ++i) {
        if (auto *child = src->child(i)) {
            clone->appendRow(deepClone(child));
        }
    }
    return clone;
}

QString ChannelManagerDialog::getItemIdString(const QStandardItem *item) const {
    if (!item) return {};
    QVariant v = item->data(PersistentIdRole);
    if (v.userType() == QMetaType::QString) return v.toString();
    if (v.canConvert<qlonglong>()) return QString::number(v.toULongLong());
    return {};
}

bool ChannelManagerDialog::isTempId(const QString &idStr) const {
    return idStr.startsWith("temp-");
}

void ChannelManagerDialog::onAddCategory() {
    bool ok;
    QString name = QInputDialog::getText(this, tr("label.newCategoryTitle"), tr("label.categoryNameLabel"), QLineEdit::Normal, "", &ok);    if (!ok || name.trimmed().isEmpty()) return;
    name = name.trimmed();

    QString tempId = "temp-" + QUuid::createUuid().toString(QUuid::WithoutBraces);

    auto *catItem = new QStandardItem(name);
    catItem->setData(tempId, PersistentIdRole);
    workingModel->appendRow(catItem);
    tempIdToItem[tempId] = catItem;

    addCreateCategoryOp(tempId, name);

    ui->tree->expandAll();
    ui->tree->setCurrentIndex(catItem->index());
}

void ChannelManagerDialog::addCreateCategoryOp(const QString &tempId, const QString &name) {
    operations.emplace_back(
        Operation::Type::CreateCategory,
        tempId,
        0,
        QString{},
        name
        );
}

void ChannelManagerDialog::onAddChannel() {
    QModelIndex idx = ui->tree->currentIndex();
    if (!idx.isValid() || idx.parent().isValid()) {
        QMessageBox::information(this, tr("label.actionRequiredTitle"), tr("errorMsg.selectCategoryFirst"));        return;
    }

    bool ok;
    QString name = QInputDialog::getText(this, tr("label.newChannelTitle"), tr("label.channelNameLabel"), QLineEdit::Normal, "", &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    name = name.trimmed();

    QStandardItem *catItem = workingModel->itemFromIndex(idx);
    QString parentIdStr = getItemIdString(catItem);

    QString tempId = "temp-" + QUuid::createUuid().toString(QUuid::WithoutBraces);

    auto *chItem = new QStandardItem(name);
    chItem->setData(tempId, PersistentIdRole);
    catItem->appendRow(chItem);
    tempIdToItem[tempId] = chItem;

    addCreateChannelOp(tempId, parentIdStr, name);

    ui->tree->expand(idx);
    ui->tree->setCurrentIndex(chItem->index());
}

void ChannelManagerDialog::addCreateChannelOp(const QString &tempId, const QString &parentIdStr, const QString &name) {
    operations.emplace_back(
        Operation::Type::CreateChannel,
        tempId,
        0,
        parentIdStr,
        name
    );
}

void ChannelManagerDialog::onEditSelected() {
    QModelIndex idx = ui->tree->currentIndex();
    if (!idx.isValid()) return;

    QStandardItem *item = workingModel->itemFromIndex(idx);
    if (!item) return;

    QString oldName = item->text();

    bool ok;
    QString newName = QInputDialog::getText(this, tr("label.renameTitle"), tr("label.newNameLabel"), QLineEdit::Normal, oldName, &ok);
    if (!ok || newName.trimmed().isEmpty() || newName.trimmed() == oldName) return;

    newName = newName.trimmed();
    item->setText(newName);

    addUpdateOp(item, newName);
}

void ChannelManagerDialog::addUpdateOp(QStandardItem *item, const QString &newName) {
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

void ChannelManagerDialog::onDeleteSelected() {
    QModelIndex idx = ui->tree->currentIndex();
    if (!idx.isValid()) return;

    QStandardItem *item = workingModel->itemFromIndex(idx);
    if (!item) return;

    QString name = item->text();
    QString msg = tr("label.deleteConfirmMsg").arg(name);

    if (QMessageBox::question(this, tr("label.confirmTitle"), msg, QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes)
        return;

    addDeleteOp(item);

    // Remove from model
    if (!idx.parent().isValid()) {
        workingModel->removeRow(idx.row());
    } else {
        QStandardItem *parent = workingModel->itemFromIndex(idx.parent());
        parent->removeRow(idx.row());
    }
}

void ChannelManagerDialog::addDeleteOp(QStandardItem *item) {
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

void ChannelManagerDialog::onSetDefault() {
    QModelIndex idx = ui->tree->currentIndex();
    if (!idx.isValid() || !idx.parent().isValid()) {
        QMessageBox::information(this, tr("label.invalidTitle"), tr("errorMsg.selectChannelFirst"));
        return;
    }

    QStandardItem* item = workingModel->itemFromIndex(idx);
    QString idStr = getItemIdString(item);
    if (isTempId(idStr)) {
        QMessageBox::information(this, tr("label.invalidTitle"), tr("errorMsg.cannotSetTempDefault"));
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
}

void ChannelManagerDialog::onCurrentChanged(const QModelIndex &current, const QModelIndex &) {
    bool hasSel = current.isValid();
    bool isCat  = hasSel && !current.parent().isValid();

    ui->btnAddChannel->setEnabled(isCat);
    ui->btnEdit->setEnabled(hasSel);
    ui->btnDelete->setEnabled(hasSel);
}

bool ChannelManagerDialog::hasMeaningfulChanges() const {
    return !operations.empty();
}

QByteArray ChannelManagerDialog::buildBatchUpdatePayload() const {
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
        }
        obj["type"] = typeStr;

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

void ChannelManagerDialog::accept() {
    if (!hasMeaningfulChanges()) {
        qDebug() << "NO CHANGES -> REJECT";
        QDialog::reject();
        return;
    }

    QByteArray payload = buildBatchUpdatePayload();

    emit requestChannelUpdate(payload);

    QDialog::accept();
}

void ChannelManagerDialog::applyServerIdMappings(const QHash<QString, uint64_t> &tempToReal) {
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
}
