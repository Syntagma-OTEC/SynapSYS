#include "UiController.h"
#include "../ui/components/UiMessageDelegate.h"
#include "ui_mainwindow.h"
#include "../ui/components/floatingElements/EmojiPicker/EmojiPicker.h"
#include <QClipboard>
#include <QDebug>


#include <QTimer>

#include "UsersTreeView.h"
#include "src/model/Role.h"

using nerv::controller::UiController;

UiController::UiController(Ui::MainWindow* ui, QMainWindow* mainWindow, QObject* parent)
    : QObject(parent), ui(ui), mainWindow(mainWindow), stackedWidget(nullptr),
      pgLogin(nullptr), pgChat(nullptr), messageModel(nullptr) {
    setupUiComponents();
}

UiController::~UiController() {
    delete messageModel;
}

void UiController::setupUiComponents() {
    ui->setupUi(mainWindow);

    messageModel = new UiMessageModel(this);
    ui->listMessages->setModel(messageModel);
    ui->listMessages->setItemDelegate(new UiMessageDelegate(this));
    ui->listMessages->setMouseTracking(true);
    ui->listMessages->viewport()->setMouseTracking(true);
    ui->listMessages->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->listMessages->setSelectionMode(QAbstractItemView::NoSelection);
    ui->listMessages->viewport()->installEventFilter(this);
    ui->listMessages->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->listMessages, &QListView::customContextMenuRequested,
            this, &UiController::onMessageContextMenu);

    connect(ui->listMessages, &QListView::entered,
    this, [this](const QModelIndex& index) {
        static_cast<UiMessageDelegate*>(
            ui->listMessages->itemDelegate())->setHoveredIndex(index);
        ui->listMessages->viewport()->update();
    });

    channelModel = new QStandardItemModel(this);
    ui->channelTree->setModel(channelModel);
    ui->channelTree->setHeaderHidden(true);
    ui->channelTree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->channelTree->setContextMenuPolicy(Qt::ActionsContextMenu);

    ui->channelTree->setDragEnabled(false);
    ui->channelTree->setAcceptDrops(false);
    ui->channelTree->setDropIndicatorShown(false);
    ui->channelTree->setDragDropMode(QAbstractItemView::NoDragDrop);

    usersTreeModel = new UsersTreeModel(this);
    static_cast<UsersTreeView*>(ui->usrTreeView)->setUsersModel(usersTreeModel);

    adminUserModel = new AdminUserModel(this);
    connect(ui->actionManageUsers, &QAction::triggered, this, &UiController::openManageUsersDialog);

    mainWindow->setMinimumSize(1280, 720);
    mainWindow->resize(1280, 720);

    stackedWidget = new QStackedWidget(mainWindow);
    mainWindow->setCentralWidget(stackedWidget);

    pgLogin = ui->pgLogin;
    pgChat = ui->pgChat;

    stackedWidget->addWidget(pgLogin);
    stackedWidget->addWidget(pgChat);

    stackedWidget->setCurrentWidget(pgLogin);
    ui->actionDisconnect->setEnabled(false);
    ui->actionChangeProfile->setEnabled(false);

    ui->menuAdministration->menuAction()->setVisible(false);
    ui->actionManageChannels->setEnabled(false);
    ui->actionManageUsers->setEnabled(false);

    connect(ui->btnLogin, &QPushButton::clicked, this, &UiController::loginButtonClicked);
    connect(ui->btnRegister, &QPushButton::clicked, this, &UiController::registerButtonClicked);
    connect(ui->actionDisconnect, &QAction::triggered, this, &UiController::disconnectActionTriggered);
    connect(ui->actionEditConnection, &QAction::triggered, this, &UiController::editConnectionActionTriggered);
    connect(ui->actionChangeProfile, &QAction::triggered, this, &UiController::editProfileActionTriggered);
    auto* edit = qobject_cast<DynQTextEdit*>(ui->inputMessage);
    Q_ASSERT(edit);

    connect(edit, &DynQTextEdit::emojiButtonClicked, this, &UiController::handleEmojiButton);
    connect(ui->actionManageChannels, &QAction::triggered, this, &UiController::setupChannelManager);
}

void UiController::updateAdminMenu(const User& user) {
    using namespace nerv::model;
    Role role = roleFromString(user.role());
    bool isAdmin      = (role == Role::Administrator);
    bool isModOrAbove = roleAtLeast(role, Role::Moderator);

    ui->menuAdministration->menuAction()->setVisible(isModOrAbove);

    ui->actionManageChannels->setVisible(isAdmin);
    ui->actionManageChannels->setEnabled(isAdmin);

    ui->actionManageUsers->setVisible(isModOrAbove);
    ui->actionManageUsers->setEnabled(isModOrAbove);
}

QStackedWidget* UiController::getStackedWidget() const { return stackedWidget; }
QWidget* UiController::getLoginPage() const { return pgLogin; }
QWidget* UiController::getChatPage() const { return pgChat; }
UiMessageModel* UiController::getMessageModel() const { return messageModel; }
QStandardItemModel* UiController::getChannelModel() const { return channelModel; }

void UiController::showChatUI() {
    stackedWidget->setCurrentWidget(pgChat);
    ui->actionDisconnect->setEnabled(true);
    ui->actionEditConnection->setEnabled(false);
    ui->actionChangeProfile->setEnabled(true);

    if(!emojiPicker) {
        emojiPicker = new EmojiPicker(mainWindow);
        emojiPicker->setWindowFlags(Qt::Popup);

        connect(emojiPicker, &EmojiPicker::emojiSelected, this, &UiController::emojiSelected);
    }

    QTimer::singleShot(0, mainWindow, [this]() {
        qDebug() << "mainWindow size:" << mainWindow->size();
        qDebug() << "stackedWidget geometry:" << stackedWidget->geometry();
        qDebug() << "pgChat geometry:" << pgChat->geometry();
        qDebug() << "channelTree geometry:" << ui->channelTree->geometry();
        qDebug() << "listMessages geometry:" << ui->listMessages->geometry();
        qDebug() << "inputMessage geometry:" << ui->inputMessage->geometry();
        qDebug() << "usrTreeView geometry:" << ui->usrTreeView->geometry();
        qDebug() << "txtSysMsg geometry:" << ui->txtSysMsg->geometry();
        qDebug() << "chatLayout margins:" << ui->chatLayout->contentsMargins();
    });
}

void UiController::showAuthUI() {
    ui->menuAdministration->menuAction()->setVisible(false);
    ui->actionManageChannels->setEnabled(false);
    ui->actionManageUsers->setEnabled(false);

    stackedWidget->setCurrentWidget(pgLogin);
    ui->actionDisconnect->setEnabled(false);
    ui->actionEditConnection->setEnabled(true);
    ui->actionChangeProfile->setEnabled(false);

    if (emojiPicker) {
        emojiPicker->hide();
        emojiPicker->deleteLater();
        emojiPicker = nullptr;
    }
}

void UiController::handleEmojiButton(QWidget* anchor) {
    if (!emojiPicker) return;

    currentEmojiTarget = qobject_cast<DynQTextEdit*>(anchor);
    if (!currentEmojiTarget) return;

    emojiPicker->adjustSize();

    QPoint global = anchor->mapToGlobal(
                QPoint(anchor->width() - emojiPicker->width(), 0)
                );
    global.ry() -= emojiPicker->height();

    emojiPicker->move(global);
    emojiPicker->show();
    emojiPicker->raise();
}


void UiController::setupChannelManager() {
    if (channelManagerDialog && !channelManagerDialog->isHidden()) {
        channelManagerDialog->raise();
        channelManagerDialog->activateWindow();
        return;
    }

    if (channelManagerDialog) {
        channelManagerDialog->deleteLater();
        channelManagerDialog = nullptr;
    }

    channelManagerDialog = new ChannelManagerDialog(getChannelModel(), mainWindow);

    connect(channelManagerDialog, &ChannelManagerDialog::requestChannelUpdate, this, &UiController::requestChannelUpdate);

    channelManagerDialog->exec();

    int result = channelManagerDialog ? channelManagerDialog->result() : QDialog::Rejected;

    if (result == QDialog::Accepted) {
        ui->channelTree->expandAll();
    }
}

void UiController::onMessageContextMenu(const QPoint& pos) {
    QModelIndex index = ui->listMessages->indexAt(pos);
    if (!index.isValid()) return;

    // auto* delegate = static_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate());
    bool isOwn    = index.data(UiMessageModel::UsernameRole).toString()
                    == currentUsername_;  // set via setter
    bool isAdmin  = currentRole_ == "administrator";
    bool deleted  = index.data(UiMessageModel::DeletedRole).toBool();

    QMenu menu;

    if (!deleted && isOwn)
        menu.addAction("Edit Message", [=]{ emit editMessageRequested(index); });

    if (!deleted && (isOwn || isAdmin))
        menu.addAction("Delete Message", [=]{ emit deleteMessageRequested(index); });

    if (isAdmin) {
        menu.addSeparator();
        QString msgId = index.data(UiMessageModel::MessageIdRole).toString();
        menu.addAction("Copy Message ID", [msgId]{
            QApplication::clipboard()->setText(msgId);
        });
    }

    if (!menu.isEmpty())
        menu.exec(ui->listMessages->viewport()->mapToGlobal(pos));
}

void UiController::openManageUsersDialog() {
    if (manageUsersDialog) {
        manageUsersDialog->raise();
        manageUsersDialog->activateWindow();
        return;
    }

    manageUsersDialog = new ManageUsersDialog(adminUserModel, currentUserId_, currentRole_, mainWindow);
    manageUsersDialog->setAttribute(Qt::WA_DeleteOnClose);

    connect(manageUsersDialog, &ManageUsersDialog::requestUserAction, this, &UiController::requestUserManagementAction);
    connect(manageUsersDialog, &QObject::destroyed, this, [this]() {
        manageUsersDialog = nullptr;
    });

    manageUsersDialog->show();
}
