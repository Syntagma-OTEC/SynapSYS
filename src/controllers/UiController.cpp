#include "UiController.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "ui_mainwindow.h"
#include "src/ui/components/elements/EmojiPicker/EmojiPicker.h"
#include <QClipboard>
#include <QDebug>
#include <QActionGroup>


#include <QTimer>

#include "src/ui/components/views/UsersTreeView.h"
#include "src/model/Role.h"

using synapsys::controller::UiController;
using synapsys::theme::ThemeInfo;
using synapsys::i18n::LanguageInfo;

UiController::UiController(Ui::MainWindow* ui, QMainWindow* mainWindow, ThemeManager* themeManager, TranslationManager* translationManager, QObject* parent)
    : QObject(parent), ui(ui), mainWindow(mainWindow), themeManager(themeManager), translationManager(translationManager), stackedWidget(nullptr),
      pgLogin(nullptr), pgChat(nullptr), messageModel(nullptr) {
    setupUiComponents();
}

UiController::~UiController() {
    delete messageModel;
}

void UiController::setupUiComponents() {
    ui->setupUi(mainWindow);

    ui->menubar->hide();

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
        auto* delegate = static_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate());
        const QModelIndex previous = delegate->hoveredIndex();
        delegate->setHoveredIndex(index);

        if (previous.isValid())
            ui->listMessages->viewport()->update(ui->listMessages->visualRect(previous));
        if (index.isValid())
            ui->listMessages->viewport()->update(ui->listMessages->visualRect(index));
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

    static_cast<UsersTreeView*>(ui->usrTreeView)->setUsersModel(usersTreeModel);
    connect(static_cast<UsersTreeView*>(ui->usrTreeView), &UsersTreeView::startDmRequested,
            this, &UiController::requestStartDm);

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
    connect(ui->actionChangeProfile, &QAction::triggered, this, &UiController::editProfileActionTriggered);
    auto* edit = qobject_cast<DynQTextEdit*>(ui->inputMessage);
    Q_ASSERT(edit);

    connect(edit, &DynQTextEdit::emojiButtonClicked, this, &UiController::handleEmojiButton);
    connect(ui->actionManageChannels, &QAction::triggered, this, &UiController::setupChannelManager);

    setupThemeMenu();
    setupLanguageMenu();
}

void UiController::updateAdminMenu(const User& user) {
    using namespace model;
    Role role = roleFromString(user.role());
    bool isAdmin      = (role == Role::Administrator);
    bool isModOrAbove = roleAtLeast(role, Role::Moderator);

    ui->menuAdministration->menuAction()->setVisible(isModOrAbove);

    ui->actionManageChannels->setVisible(isAdmin);
    ui->actionManageChannels->setEnabled(isAdmin);

    ui->actionManageUsers->setVisible(isModOrAbove);
    ui->actionManageUsers->setEnabled(isModOrAbove);

    ui->txtSysMsg->setVisible(isModOrAbove);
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
    ui->menubar->show();

    if(!emojiPicker) {
        emojiPicker = new EmojiPicker(mainWindow);
        emojiPicker->setWindowFlags(Qt::Popup);

        connect(emojiPicker, &EmojiPicker::emojiSelected, this, &UiController::emojiSelected);
    }
}

void UiController::showAuthUI() {
    ui->menuAdministration->menuAction()->setVisible(false);
    ui->actionManageChannels->setEnabled(false);
    ui->actionManageUsers->setEnabled(false);

    stackedWidget->setCurrentWidget(pgLogin);
    ui->actionDisconnect->setEnabled(false);
    ui->actionEditConnection->setEnabled(true);
    ui->actionChangeProfile->setEnabled(false);

    ui->menubar->hide();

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
        menu.addAction(
            QCoreApplication::translate("UiController", "contextAction.editMessage.text"),
            [=]{ emit editMessageRequested(index); }
        );

    if (!deleted && (isOwn || isAdmin))
        menu.addAction(
        QCoreApplication::translate("UiController", "contextAction.deleteMessage.text"),
            [=]{ emit deleteMessageRequested(index); }
        );

    if (isAdmin) {
        menu.addSeparator();
        QString msgId = index.data(UiMessageModel::MessageIdRole).toString();
        menu.addAction(
        QCoreApplication::translate("UiController", "contextAction.copyMessageId.text"),
            [msgId]{ QApplication::clipboard()->setText(msgId); }
        );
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


void UiController::setupThemeMenu() {
    if (!themeManager) return;

    ui->menuTheme->clear();

    // Exclusive checkable actions — one theme active at a time, radio-button style.
    auto* group = new QActionGroup(ui->menuTheme);
    group->setExclusive(true);

    const QString activeId = themeManager->currentThemeId();


    for (const theme::ThemeInfo& theme : themeManager->availableThemes()) {
        // Theme names (built-in and user-defined alike) are shown as-is —
        // themes aren't translated.
        QAction* action = ui->menuTheme->addAction(theme.displayName);
        action->setCheckable(true);
        action->setChecked(theme.id == activeId);
        action->setData(theme.id);
        group->addAction(action);

        connect(action, &QAction::triggered, this, [this, id = theme.id]() {
            if (!themeManager->applyTheme(id)) {
                qWarning() << "Failed to apply theme:" << id;
            }
        });
    }

    connect(themeManager, &ThemeManager::themeChanged,
            this, &UiController::onActiveThemeChanged, Qt::UniqueConnection);
}

void UiController::onActiveThemeChanged(const QString& id) {
    // Keeps the checkmark correct even if the theme was applied from
    // somewhere other than this menu (e.g. restored at startup).
    for (QAction* action : ui->menuTheme->actions()) {
        action->setChecked(action->data().toString() == id);
    }
}

void UiController::setupLanguageMenu() {
    if (!translationManager) return;

    ui->menuLanguage->clear();

    auto* group = new QActionGroup(ui->menuLanguage);
    group->setExclusive(true);

    const QString activeCode = translationManager->currentLanguage();

    for (const LanguageInfo& lang : translationManager->availableLanguages()) {
        // Language names are shown in their own language ("Deutsch", not
        // "German") and aren't translated.
        QAction* action = ui->menuLanguage->addAction(lang.displayName);
        action->setCheckable(true);
        action->setChecked(lang.code == activeCode);
        action->setData(lang.code);
        group->addAction(action);

        connect(action, &QAction::triggered, this, [this, code = lang.code]() {
            if (!translationManager->setLanguage(code)) {
                qWarning() << "Failed to apply language:" << code;
            }
        });
    }

    connect(translationManager, &TranslationManager::languageChanged,
            this, &UiController::onActiveLanguageChanged, Qt::UniqueConnection);
}

void UiController::onActiveLanguageChanged(const QString& code) {
    for (QAction* action : ui->menuLanguage->actions()) {
        action->setChecked(action->data().toString() == code);
    }
}
