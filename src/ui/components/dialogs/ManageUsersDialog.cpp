#include "ManageUsersDialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>

ManageUsersDialog::ManageUsersDialog(AdminUserModel *model, qint64 currentUserId, QWidget *parent)
    : QDialog(parent), model_(model), currentUserId_(currentUserId) {
    setWindowTitle(tr("Manage Users"));
    resize(640, 420);

    table_ = new QTableView(this);
    table_->setModel(model_);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setStretchLastSection(true);

    btnPromote_ = new QPushButton(tr("Promote to Admin"), this);
    btnDemote_ = new QPushButton(tr("Demote to Member"), this);
    btnKick_ = new QPushButton(tr("Kick"), this);
    btnBan_ = new QPushButton(tr("Ban"), this);
    btnUnban_ = new QPushButton(tr("Unban"), this);
    btnDelete_ = new QPushButton(tr("Delete Account"), this);

    auto* btnLayout = new QHBoxLayout();
    for (auto* b : {btnPromote_, btnDemote_, btnKick_, btnBan_, btnUnban_, btnDelete_})
        btnLayout->addWidget(b);

    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->addWidget(table_);
    mainLayout->addLayout(btnLayout);

    connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, this, &ManageUsersDialog::updateButtonStates);
    connect(model_, &QAbstractItemModel::modelReset, this, &ManageUsersDialog::updateButtonStates);

    connect(btnPromote_, &QPushButton::clicked, this, &ManageUsersDialog::onPromote);
    connect(btnDemote_,  &QPushButton::clicked, this, &ManageUsersDialog::onDemote);
    connect(btnKick_,    &QPushButton::clicked, this, &ManageUsersDialog::onKick);
    connect(btnBan_,     &QPushButton::clicked, this, &ManageUsersDialog::onBan);
    connect(btnUnban_,   &QPushButton::clicked, this, &ManageUsersDialog::onUnban);
    connect(btnDelete_,  &QPushButton::clicked, this, &ManageUsersDialog::onDelete);

    updateButtonStates();
}

QString ManageUsersDialog::selectedUserId() const {
    auto rows = table_->selectionModel()->selectedRows();
    if (rows.empty()) return {};
    return QString::number(model_->data(rows.first(), AdminUserModel::UserIdRole).toLongLong());
}

bool ManageUsersDialog::selectedIsSelf() const {
    auto rows = table_->selectionModel()->selectedRows();
    if (rows.empty()) return false;
    return model_->data(rows.first(), AdminUserModel::UserIdRole).toLongLong() == currentUserId_;
}

bool ManageUsersDialog::selectedIsBanned() const {
    auto rows = table_->selectionModel()->selectedRows();
    if (rows.empty()) return false;
    return model_->data(rows.first(), AdminUserModel::BannedRole).toBool();
}

void ManageUsersDialog::updateButtonStates() {
    bool hasSelection = !table_->selectionModel()->selectedRows().isEmpty();
    bool self = selectedIsSelf();
    bool banned = selectedIsBanned();

    btnPromote_->setEnabled(hasSelection && !self);
    btnDemote_->setEnabled(hasSelection && !self);
    btnKick_->setEnabled(hasSelection && !self);
    btnBan_->setEnabled(hasSelection && !self && !banned);
    btnUnban_->setEnabled(hasSelection && banned);
    btnDelete_->setEnabled(hasSelection && !self);
}

void ManageUsersDialog::onPromote() { emit requestUserAction("promote", selectedUserId()); }
void ManageUsersDialog::onDemote()  { emit requestUserAction("demote", selectedUserId()); }
void ManageUsersDialog::onKick()    { emit requestUserAction("kick", selectedUserId()); }
void ManageUsersDialog::onBan()     { emit requestUserAction("ban", selectedUserId()); }
void ManageUsersDialog::onUnban()   { emit requestUserAction("unban", selectedUserId()); }

void ManageUsersDialog::onDelete() {
    if (QMessageBox::question(this, tr("Delete Account"),tr("This permanently deletes the account. Continue?")) == QMessageBox::Yes) {
        emit requestUserAction("delete", selectedUserId());
    }
}