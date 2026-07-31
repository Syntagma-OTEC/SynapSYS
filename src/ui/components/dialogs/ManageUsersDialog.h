#pragma once

#include <QDialog>
#include <QTableView>
#include <QPushButton>
#include "src/ui/components/models/AdminUserModel.h"

class ManageUsersDialog : public QDialog {
    Q_OBJECT
public:
    explicit ManageUsersDialog(AdminUserModel* model, qint64 currentUserId, const QString& currentUserRole, QWidget* parent = nullptr);

    signals:
        void requestUserAction(const QString& action, const QString& userId);

private slots:
    void updateButtonStates();
    void onPromote();
    void onDemote();
    void onKick();
    void onBan();
    void onUnban();
    void onDelete();

private:
    AdminUserModel* model_;
    qint64 currentUserId_;
    QString currentUserRole_;
    QTableView* table_;
    QPushButton *btnPromote_, *btnDemote_, *btnKick_, *btnBan_, *btnUnban_, *btnDelete_;
    bool isAdmin_ = false;

    QString selectedUserId() const;
    bool selectedIsSelf() const;
    bool selectedIsBanned() const;
    bool selectedOutranksActor() const;
};
