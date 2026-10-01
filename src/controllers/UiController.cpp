#include "UiController.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/dialogs/ImageViewerDialog.h"
#include "src/utils/AttachmentFiles.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/RevealInFolder.h"
#include "src/ui/components/dialogs/VideoPlayerDialog.h"
#include "src/ui/components/elements/Attachments/SaveAttachment.h"
#include "src/network/GifFavorites.h"
#include "src/utils/AvatarCache.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "ui_mainwindow.h"
#include "src/ui/components/elements/EmojiPicker/EmojiPicker.h"
#include "src/ui/components/elements/Sidebar/SelfPanel.h"
#include "src/ui/components/elements/Sidebar/SidebarSwitch.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/PageStack.h"
#include <QClipboard>
#include <QUrl>
#include <QDesktopServices>
#include <QDebug>
#include <QInputDialog>
#include <QMessageBox>
#include <QMouseEvent>


#include <QTimer>

#include "src/ui/components/views/UsersTreeView.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"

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

    auto msgDelegate = new UiMessageDelegate(this);

    messageModel = new UiMessageModel(this);
    ui->listMessages->setModel(messageModel);
    ui->listMessages->setItemDelegate(msgDelegate);
    // AvatarCache decodes off the paint thread and finishes later, so a changed
    // avatar needs this to repaint rather than waiting for an unrelated event.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady,
        ui->listMessages, [this](const QString&) {
            ui->listMessages->viewport()->update();
    });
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

    connect(msgDelegate, &UiMessageDelegate::checkToggled, this, &UiController::onBulkCheckToggled);
    connect(msgDelegate, &UiMessageDelegate::linkActivated, this, &UiController::openMessageLink);
    connect(msgDelegate, &UiMessageDelegate::gifStarToggled, this, [this](const QModelIndex& index, int image) {
        const auto images = index.data(UiMessageModel::AttachmentsRole)
                                .value<QVector<synapsys::utils::MessageMarkup::Attachment>>();
        if (image >= 0 && image < images.size()) toggleGifFavorite(images[image]);
    });
    // Stars drawn on GIFs in messages follow the favourites, wherever they change.
    connect(&synapsys::network::GifFavorites::instance(), &synapsys::network::GifFavorites::changed,
            ui->listMessages, [this] { ui->listMessages->viewport()->update(); });

    connect(msgDelegate, &UiMessageDelegate::imageActivated, this, [this](const QModelIndex& index, int image) {
        const auto images = index.data(UiMessageModel::AttachmentsRole)
                                .value<QVector<synapsys::utils::MessageMarkup::Attachment>>();
        if (image < 0 || image >= images.size()) return;
        auto* viewer = new ImageViewerDialog(images, image, mainWindow);
        viewer->show();
    });

    // Images arrive and animations advance off the paint path; one repaint
    // per frame at most, however many of them changed in it.
    auto* imageRepaint = new QTimer(this);
    imageRepaint->setSingleShot(true);
    imageRepaint->setInterval(33);
    connect(imageRepaint, &QTimer::timeout, ui->listMessages, [this] { ui->listMessages->viewport()->update(); });
    connect(&synapsys::utils::AttachmentImages::instance(), &synapsys::utils::AttachmentImages::changed,
            imageRepaint, [imageRepaint](const QString&) { if (!imageRepaint->isActive()) imageRepaint->start(); });
    connect(&synapsys::utils::AttachmentFiles::instance(), &synapsys::utils::AttachmentFiles::changed,
            imageRepaint, [imageRepaint](const QString&) { if (!imageRepaint->isActive()) imageRepaint->start(); });

    // A file's card: saved where the user says, shown in its folder once it
    // is there, never opened; a video plays in its own window.
    connect(msgDelegate, &UiMessageDelegate::fileSaveRequested, this, &UiController::saveFileAttachment);
    connect(msgDelegate, &UiMessageDelegate::fileShowRequested, this, [this](const QModelIndex& index, int i) {
        const auto files = index.data(UiMessageModel::FilesRole).value<QVector<synapsys::utils::MessageMarkup::FileAttachment>>();
        if (i < 0 || i >= files.size()) return;
        auto* delegate = static_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate());
        const QString path = synapsys::utils::AttachmentFiles::instance().statusFor(files[i], delegate->isDmContext()).savedPath;
        if (!path.isEmpty()) synapsys::utils::revealInFolder(path);
    });
    connect(msgDelegate, &UiMessageDelegate::videoPlayRequested, this, &UiController::playVideoAttachment);
    connect(&synapsys::utils::AttachmentFiles::instance(), &synapsys::utils::AttachmentFiles::saveFailed, this, [this](const QString&) {
        QMessageBox::warning(mainWindow, QCoreApplication::translate("UiController", "messageBox.saveFileFailed.title"),
                             QCoreApplication::translate("UiController", "messageBox.saveFileFailed.body"));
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

    setupSidebar();

    usersTreeModel = new UsersTreeModel(this);
    static_cast<UsersTreeView*>(ui->usrTreeView)->setUsersModel(usersTreeModel);

    connect(static_cast<UsersTreeView*>(ui->usrTreeView), &UsersTreeView::memberClicked,
            this, &UiController::onMemberClicked);

    adminUserModel = new AdminUserModel(this);
    connect(ui->actionManageUsers, &QAction::triggered, this, &UiController::openManageUsersDialog);

    // Not in the .ui: the two newer administration actions are added here so
    // the form stays as Designer left it.
    actionManageRoles_ = ui->menuAdministration->addAction(QCoreApplication::translate("UiController", "label.actionManageRoles"));
    actionCreateInvite_ = ui->menuAdministration->addAction(QCoreApplication::translate("UiController", "label.actionCreateInvite"));
    connect(actionManageRoles_, &QAction::triggered, this, &UiController::openRolesDialog);
    connect(actionCreateInvite_, &QAction::triggered, this, &UiController::openInviteDialog);

    mainWindow->setMinimumSize(1280, 720);
    mainWindow->resize(1280, 720);

    stackedWidget = new QStackedWidget(mainWindow);
    mainWindow->setCentralWidget(stackedWidget);

    pgLogin = ui->pgLogin;
    pgChat = ui->pgChat;

    // An optional wallpaper behind the chat, and hand-painted colours that
    // follow the theme (and the panels' opacity) whenever either changes.
    new synapsys::theme::WallpaperSurface(pgChat, this);
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, [this] {
        ui->listMessages->viewport()->update();
    });

    stackedWidget->addWidget(pgLogin);
    stackedWidget->addWidget(pgChat);

    stackedWidget->setCurrentWidget(pgLogin);
    // After the two pages it switches between, so it is gone before any page it opens.
    pages_ = new synapsys::ui::PageStack(stackedWidget);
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

    // Theme and language are chosen in the profile dialog; the menu only
    // has to follow a switch made there.
    if (translationManager)
        connect(translationManager, &TranslationManager::languageChanged,
                this, &UiController::onActiveLanguageChanged, Qt::UniqueConnection);

    helpMenu_ = ui->menubar->addMenu(QCoreApplication::translate("UiController", "menu.help.text"));
    aboutAction_ = helpMenu_->addAction(QCoreApplication::translate("UiController", "action.about.text"));

    connect(aboutAction_, &QAction::triggered, this, [this] {
        QMessageBox::about(mainWindow,
            QCoreApplication::translate("UiController", "messageBox.about.title"),
            QCoreApplication::translate("UiController", "messageBox.about.body")
                .arg(QStringLiteral(SYNAPSYS_VERSION)));
    });
}

void UiController::setSession(session::ClientSession* session) {
    session_ = session;
    connect(session_, &session::ClientSession::permissionsChanged, this, &UiController::updateAdminMenu);
    connect(session_, &session::ClientSession::cleared, this, &UiController::updateAdminMenu);
    connect(session_, &session::ClientSession::userChanged, selfPanel_, &SelfPanel::setUser);
    // Opening a conversation from anywhere, a member's card included, brings its list up.
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, [this](const QString& peer) {
        if (!peer.isEmpty()) sidebarSwitch_->setPage(SidebarSwitch::Page::Messages);
    });
}

void UiController::setupSidebar() {
    QVBoxLayout* column = ui->leftSideLayout;
    column->removeWidget(ui->channelTree);
    column->removeWidget(ui->dmConversationsView);

    sidebarSwitch_ = new SidebarSwitch(ui->pgChat);
    sidebarPages_ = new QStackedWidget(ui->pgChat);
    sidebarPages_->setObjectName("sidebarPages");
    sidebarPages_->addWidget(ui->channelTree);
    sidebarPages_->addWidget(ui->dmConversationsView);
    selfPanel_ = new SelfPanel(ui->pgChat);

    // As wide as the channel tree always was.
    const int width = ui->channelTree->maximumWidth();
    for (QWidget* w : std::initializer_list<QWidget*>{ sidebarSwitch_, sidebarPages_, selfPanel_ }) {
        w->setMaximumWidth(width);
        w->setSizePolicy(QSizePolicy::Fixed, w->sizePolicy().verticalPolicy());
    }
    sidebarPages_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    ui->dmConversationsView->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);

    column->addWidget(sidebarSwitch_);
    column->addWidget(sidebarPages_, 1);
    column->addWidget(selfPanel_);

    connect(sidebarSwitch_, &SidebarSwitch::pageChanged, this, [this](SidebarSwitch::Page page) {
        sidebarPages_->setCurrentWidget(page == SidebarSwitch::Page::Messages
            ? static_cast<QWidget*>(ui->dmConversationsView) : static_cast<QWidget*>(ui->channelTree));
    });
    connect(ui->dmConversationsView, &DmConversationsView::unreadTotalChanged, sidebarSwitch_, &SidebarSwitch::setUnreadCount);
    connect(selfPanel_, &SelfPanel::clicked, this, &UiController::showOwnCard);
}

MemberCard* UiController::memberCard() {
    if (!memberCard_) {
        memberCard_ = new MemberCard(session_, mainWindow);
        connect(memberCard_, &MemberCard::sendMessageRequested, this, &UiController::requestStartDm);
        connect(memberCard_, &MemberCard::editProfileRequested, this, &UiController::editProfileActionTriggered);
    }
    return memberCard_;
}

void UiController::showOwnCard(const QRect& anchor) {
    if (!session_ || !session_->isAuthenticated()) return;
    const User& me = session_->user();
    MemberCard::Info info;
    info.userId       = static_cast<quint64>(me.userId());
    info.username     = me.username();
    info.avatarBase64 = me.profilePicture();
    info.bannerHash   = me.bannerHash();
    info.bio          = me.bio();
    info.customStatus = me.customStatus();
    info.roles        = me.roles();
    info.createdAt    = me.createdAt();
    info.online       = true;
    memberCard()->showFor(info, anchor, MemberCard::Placement::Above);
}

void UiController::updateAdminMenu() {
    using namespace model;
    // Each action follows the permission the server checks for it; the menu
    // shows when any of them does.
    const bool in = session_ && session_->isAuthenticated();
    const bool channels = in && (session_->can(ManageChannels) || session_->can(ManagePermissions));
    const bool users    = in && (session_->can(KickMembers) || session_->can(BanMembers) || session_->can(DeleteAccounts)
                                 || session_->can(ManageRoles) || session_->can(ViewAccountIds));
    const bool roles    = in && session_->can(ManageRoles);
    const bool invites  = in && session_->can(CreateInvites);
    const bool any      = channels || users || roles || invites;

    ui->menuAdministration->menuAction()->setVisible(any);

    ui->actionManageChannels->setVisible(channels);
    ui->actionManageChannels->setEnabled(channels);

    ui->actionManageUsers->setVisible(users);
    ui->actionManageUsers->setEnabled(users);

    actionManageRoles_->setVisible(roles);
    actionManageRoles_->setEnabled(roles);
    actionCreateInvite_->setVisible(invites);
    actionCreateInvite_->setEnabled(invites);

    ui->txtSysMsg->setVisible(any);
}

void UiController::onRoleManageResult(bool success, const QString& action, const QString& roleId, const QString& error) {
    if (rolesDialog_) rolesDialog_->onManageResult(success, action, roleId, error);
    else if (!success) QMessageBox::warning(mainWindow, QCoreApplication::translate("UiController", "messageBox.roleChangeFailed.title"), error);
}

void UiController::onInviteCreated(const QString& code, const QString& expiresAt) {
    if (inviteDialog_) inviteDialog_->onInviteCreated(code, expiresAt);
}

void UiController::onInviteCreateFailed(const QString& error) {
    if (inviteDialog_) inviteDialog_->onInviteFailed(error);
}

void UiController::onImagesStored() {
    if (memberCard_ && memberCard_->isVisible()) memberCard_->refreshImages();
}

void UiController::onMemberClicked(const QModelIndex& index, const QRect& rowRect) {
    if (!session_) return;
    MemberCard::Info info;
    info.userId       = index.data(UsersTreeModel::UserIdRole).toULongLong();
    info.username     = index.data(UsersTreeModel::UsernameRole).toString();
    info.avatarBase64 = index.data(UsersTreeModel::AvatarBase64Role).toString();
    info.bannerHash   = index.data(UsersTreeModel::BannerHashRole).toString();
    info.bio          = index.data(UsersTreeModel::BioRole).toString();
    info.customStatus = index.data(UsersTreeModel::CustomStatusRole).toString();
    info.roles        = index.data(UsersTreeModel::RoleIdsRole).value<QVector<quint64>>();
    info.createdAt    = index.data(UsersTreeModel::CreatedAtRole).toDateTime();
    const auto status = static_cast<UsersTreeModel::UserStatus>(index.data(UsersTreeModel::StatusRole).toInt());
    info.online = status == UsersTreeModel::UserStatus::Online;
    info.banned = status == UsersTreeModel::UserStatus::Banned;
    memberCard()->showFor(info, rowRect);
}

QStackedWidget* UiController::getStackedWidget() const { return stackedWidget; }
QWidget* UiController::getLoginPage() const { return pgLogin; }
QWidget* UiController::getChatPage() const { return pgChat; }
UiMessageModel* UiController::getMessageModel() const { return messageModel; }
QStandardItemModel* UiController::getChannelModel() const { return channelModel; }

void UiController::showChatUI() {
    pages_->setBase(pgChat);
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
    actionManageRoles_->setEnabled(false);
    actionCreateInvite_->setEnabled(false);

    // Dialogs, pages and overlays that act on the server are for this login only.
    for (QDialog* d : std::initializer_list<QDialog*>{ manageUsersDialog, rolesDialog_, inviteDialog_, channelManagerDialog })
        if (d) d->close();
    pages_->closeAll(synapsys::ui::Scope::Session);
    synapsys::ui::Overlay::closeAll(mainWindow, synapsys::ui::Scope::Session);
    if (memberCard_) memberCard_->hide();
    sidebarSwitch_->setPage(SidebarSwitch::Page::Channels);

    pages_->setBase(pgLogin);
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

    channelManagerDialog = new ChannelManagerDialog(getChannelModel(), session_, mainWindow);

    connect(channelManagerDialog, &ChannelManagerDialog::requestChannelUpdate, this, &UiController::requestChannelUpdate);

    channelManagerDialog->exec();

    int result = channelManagerDialog ? channelManagerDialog->result() : QDialog::Rejected;

    if (result == QDialog::Accepted) {
        ui->channelTree->expandAll();
    }
}

void UiController::toggleGifFavorite(const synapsys::utils::MessageMarkup::Attachment& gif) {
    const QByteArray file = synapsys::utils::AttachmentImages::instance().fileFor(gif);
    if (file.isEmpty()) return;
    auto& favorites = synapsys::network::GifFavorites::instance();
    const QString hash = synapsys::network::GifFavorites::hashOf(file);
    if (favorites.contains(hash)) favorites.remove(hash);
    else favorites.add(file, gif.name, QSize(gif.width, gif.height));
}

void UiController::onMessageContextMenu(const QPoint& pos) {
    QModelIndex index = ui->listMessages->indexAt(pos);

    QMenu menu;

    if (index.isValid()) {
        bool isOwn    = index.data(UiMessageModel::UsernameRole).toString() == currentUsername_;
        // Other people's messages go only where the server lets this account manage them.
        bool manages  = session_ && session_->canIn(session_->currentChannelId(), model::ManageMessages);
        bool deleted  = index.data(UiMessageModel::DeletedRole).toBool();
        bool divider  = index.data(UiMessageModel::MessageIdRole).toString().startsWith(QStringLiteral("divider-"));

        if (!deleted && !divider && ui->inputMessage->isEnabled())
            menu.addAction(
                QCoreApplication::translate("UiController", "contextAction.replyMessage.text"),
                [=]{ emit replyMessageRequested(index); }
            );

        if (!deleted && isOwn)
            menu.addAction(
                QCoreApplication::translate("UiController", "contextAction.editMessage.text"),
                [=]{ emit editMessageRequested(index); }
            );

        if (!deleted && (isOwn || manages))
            menu.addAction(
                QCoreApplication::translate("UiController", "contextAction.deleteMessage.text"),
                [=]{ emit deleteMessageRequested(index); }
            );

        // Right-clicked on one of its images: that image's own actions first.
        auto* delegate = static_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate());
        const int image = delegate->imageAt(ui->listMessages->visualRect(index), index, pos);
        if (image >= 0) {
            const auto images = index.data(UiMessageModel::AttachmentsRole)
                                    .value<QVector<synapsys::utils::MessageMarkup::Attachment>>();
            const auto attachment = images.value(image);
            const bool here = !synapsys::utils::AttachmentImages::instance().fileFor(attachment).isEmpty();
            QAction* save = menu.addAction(QCoreApplication::translate("UiController", "contextAction.saveImage.text"),
                [this, attachment] { ImageViewerDialog::saveAs(attachment, mainWindow); });
            QAction* copy = menu.addAction(QCoreApplication::translate("UiController", "contextAction.copyImage.text"),
                [attachment] { ImageViewerDialog::copy(attachment); });
            save->setEnabled(here);
            copy->setEnabled(here);
            // A GIF someone sent can be kept, the same as one found in the picker.
            if (attachment.type == QLatin1String("gif")) {
                auto& favorites = synapsys::network::GifFavorites::instance();
                const QByteArray file = here ? synapsys::utils::AttachmentImages::instance().fileFor(attachment) : QByteArray();
                const QString hash = file.isEmpty() ? QString() : synapsys::network::GifFavorites::hashOf(file);
                const bool starred = !hash.isEmpty() && favorites.contains(hash);
                QAction* star = menu.addAction(starred
                        ? QCoreApplication::translate("UiController", "contextAction.unfavoriteGif.text")
                        : QCoreApplication::translate("UiController", "contextAction.favoriteGif.text"),
                    [this, attachment] { toggleGifFavorite(attachment); });
                star->setEnabled(!file.isEmpty() && favorites.isOpen());
            }
            menu.addSeparator();
        }

        if (manages) {
            menu.addSeparator();
            QString msgId = index.data(UiMessageModel::MessageIdRole).toString();
            menu.addAction(
                QCoreApplication::translate("UiController", "contextAction.copyMessageId.text"),
                [msgId]{ QApplication::clipboard()->setText(msgId); }
            );
        }
    }

    const bool manages = session_ && session_->canIn(session_->currentChannelId(), model::ManageMessages);
    if (manages) {
        menu.addSeparator();
        menu.addAction(bulkModeActive_
                ? QCoreApplication::translate("UiController", "contextAction.exitSelectMode.text")
                : QCoreApplication::translate("UiController", "contextAction.selectMessages.text"),
            [this]{ setBulkSelectModeActive(!bulkModeActive_); });

        if (bulkModeActive_ && !bulkSelectedIds_.isEmpty()) {
            menu.addAction(QCoreApplication::translate("UiController", "contextAction.deleteSelected.text"), [this]{
                emit bulkDeleteMessagesRequested(bulkSelectedIds_.values());
                setBulkSelectModeActive(false);
            });
            menu.addAction(QCoreApplication::translate("UiController", "contextAction.moveSelected.text"), [this]{
                QString target = promptForTargetChannel();
                if (!target.isEmpty()) {
                    emit bulkMoveMessagesRequested(bulkSelectedIds_.values(), target);
                    setBulkSelectModeActive(false);
                }
            });
        }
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

    manageUsersDialog = new ManageUsersDialog(adminUserModel, session_, mainWindow);
    manageUsersDialog->setAttribute(Qt::WA_DeleteOnClose);

    connect(manageUsersDialog, &ManageUsersDialog::requestUserAction, this, &UiController::requestUserManagementAction);
    connect(manageUsersDialog, &QObject::destroyed, this, [this]() {
        manageUsersDialog = nullptr;
    });

    manageUsersDialog->show();
}

void UiController::openRolesDialog() {
    if (rolesDialog_) {
        rolesDialog_->raise();
        rolesDialog_->activateWindow();
        return;
    }

    rolesDialog_ = new RolesDialog(session_, mainWindow);
    rolesDialog_->setAttribute(Qt::WA_DeleteOnClose);
    connect(rolesDialog_, &RolesDialog::requestRoleManage, this, &UiController::requestRoleManage);
    connect(rolesDialog_, &QObject::destroyed, this, [this] { rolesDialog_ = nullptr; });
    rolesDialog_->show();
}

void UiController::saveFileAttachment(const QModelIndex& index, int fileIndex) {
    const auto files = index.data(UiMessageModel::FilesRole).value<QVector<synapsys::utils::MessageMarkup::FileAttachment>>();
    if (fileIndex < 0 || fileIndex >= files.size()) return;
    auto* delegate = static_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate());
    SaveAttachment::ask(mainWindow, files[fileIndex], delegate->isDmContext());
}

void UiController::playVideoAttachment(const QModelIndex& index, int fileIndex) {
    const auto files = index.data(UiMessageModel::FilesRole).value<QVector<synapsys::utils::MessageMarkup::FileAttachment>>();
    const auto posters = index.data(UiMessageModel::PostersRole).value<QVector<synapsys::utils::MessageMarkup::Attachment>>();
    if (fileIndex < 0 || fileIndex >= files.size()) return;
    auto* delegate = static_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate());
    auto* player = new VideoPlayerDialog(files[fileIndex],
                                         fileIndex < posters.size() ? posters[fileIndex] : synapsys::utils::MessageMarkup::Attachment(),
                                         delegate->isDmContext(), mainWindow);
    player->show();
}

void UiController::openInviteDialog() {
    if (inviteDialog_) {
        inviteDialog_->raise();
        inviteDialog_->activateWindow();
        return;
    }

    inviteDialog_ = new InviteDialog(mainWindow);
    inviteDialog_->setAttribute(Qt::WA_DeleteOnClose);
    connect(inviteDialog_, &InviteDialog::requestInvite, this, &UiController::requestInviteCreate);
    connect(inviteDialog_, &QObject::destroyed, this, [this] { inviteDialog_ = nullptr; });
    inviteDialog_->show();
}


void UiController::onActiveLanguageChanged(const QString& code) {
    Q_UNUSED(code)
    // retranslateUi covers what Designer made; the actions added in code
    // are re-read here so a language switch reaches the whole menu.
    actionManageRoles_->setText(QCoreApplication::translate("UiController", "label.actionManageRoles"));
    actionCreateInvite_->setText(QCoreApplication::translate("UiController", "label.actionCreateInvite"));
    helpMenu_->setTitle(QCoreApplication::translate("UiController", "menu.help.text"));
    aboutAction_->setText(QCoreApplication::translate("UiController", "action.about.text"));
    sidebarSwitch_->retranslate();
}

void UiController::setBulkSelectModeActive(bool active) {
    bulkModeActive_ = active;
    bulkSelectedIds_.clear();
    auto* delegate = static_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate());
    delegate->setBulkModeActive(active);
    delegate->setCheckedIds(&bulkSelectedIds_);
    ui->listMessages->doItemsLayout();
    ui->listMessages->viewport()->update();
}

void UiController::openMessageLink(const QString& href, const QString& text) {
    // A channel link opens the channel, here, and never leaves the app.
    if (href.startsWith(QLatin1String(MessageDocument::kChannelLinkScheme))) {
        const QString id = href.mid(int(qstrlen(MessageDocument::kChannelLinkScheme)));
        for (int cat = 0; cat < channelModel->rowCount(); ++cat) {
            QStandardItem* category = channelModel->item(cat);
            for (int row = 0; row < category->rowCount(); ++row) {
                if (category->child(row)->data(PersistentIdRole).toString() != id) continue;
                ui->channelTree->setCurrentIndex(category->child(row)->index());
                return;
            }
        }
        QMessageBox::information(mainWindow,
            QCoreApplication::translate("UiController", "messageBox.channelGone.title"),
            QCoreApplication::translate("UiController", "messageBox.channelGone.body"));
        return;
    }

    const QUrl url(href);

    // Only the web and mail. Anything else (file:, a custom handler, a bare
    // path) is not opened from someone else's message at all.
    const QString scheme = url.scheme().toLower();
    if (!url.isValid() || (scheme != QLatin1String("http") && scheme != QLatin1String("https")
                           && scheme != QLatin1String("mailto"))) {
        QMessageBox::information(mainWindow,
            QCoreApplication::translate("UiController", "messageBox.linkRefused.title"),
            QCoreApplication::translate("UiController", "messageBox.linkRefused.body").arg(href));
        return;
    }

    // A link whose text is not its address is the classic disguise, so it
    // shows where it really goes before anything opens.
    const bool masked = text.trimmed() != href && text.trimmed() != url.toDisplayString();
    if (masked) {
        const auto answer = QMessageBox::question(mainWindow,
            QCoreApplication::translate("UiController", "messageBox.openLink.title"),
            QCoreApplication::translate("UiController", "messageBox.openLink.body").arg(url.toDisplayString()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) return;
    }

    QDesktopServices::openUrl(url);
}

bool UiController::eventFilter(QObject* obj, QEvent* event) {
    if (obj == ui->listMessages->viewport()) {
        auto* delegate = static_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate());

        // The hover actions light up individually, which needs the pointer's
        // position and not just which row it is over.
        if (event->type() == QEvent::MouseMove) {
            const QModelIndex hovered = delegate->hoveredIndex();
            const QPoint pos = static_cast<QMouseEvent*>(event)->pos();
            delegate->setHoveredPos(pos);

            const QModelIndex under = ui->listMessages->indexAt(pos);
            const bool clickable = under.isValid()
                && delegate->isClickableAt(ui->listMessages->visualRect(under), under, pos);
            ui->listMessages->viewport()->setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
            if (hovered.isValid())
                ui->listMessages->viewport()->update(ui->listMessages->visualRect(hovered));
        }

        if (event->type() == QEvent::Leave) {
            const QModelIndex prev = delegate->hoveredIndex();

            // Clearing it matters: leaving the list otherwise leaves the action
            // bar drawn on whichever row the pointer left from.
            delegate->setHoveredIndex(QModelIndex());
            delegate->setHoveredPos(QPoint(-1, -1));

            // Repaint just the row that lost hover: a full viewport update would repaint
            // every visible row for a change to one.
            if (prev.isValid())
                ui->listMessages->viewport()->update(ui->listMessages->visualRect(prev));
        }
    }
    return QObject::eventFilter(obj, event);
}

void UiController::onBulkCheckToggled(const QModelIndex& index) {
    QString msgId = index.data(UiMessageModel::MessageIdRole).toString();
    if (msgId.isEmpty()) return;
    if (bulkSelectedIds_.contains(msgId)) bulkSelectedIds_.remove(msgId);
    else bulkSelectedIds_.insert(msgId);
    ui->listMessages->viewport()->update(ui->listMessages->visualRect(index));
}

QString UiController::promptForTargetChannel() {
    QStringList names;
    QHash<QString, QString> nameToId;
    for (int cat = 0; cat < channelModel->rowCount(); ++cat) {
        QStandardItem* category = channelModel->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* chItem = category->child(row);
            QString idStr = chItem->data(PersistentIdRole).toString();
            if (idStr.isEmpty() || idStr.startsWith("temp-")) continue;
            QString label = category->text() + " / " + chItem->text();
            names << label;
            nameToId[label] = idStr;
        }
    }
    if (names.isEmpty()) return {};

    bool ok = false;
    QString picked = QInputDialog::getItem(mainWindow,
        QCoreApplication::translate("UiController", "label.moveToChannelTitle"),
        QCoreApplication::translate("UiController", "label.moveToChannelPrompt"),
        names, 0, false, &ok);
    return (ok && !picked.isEmpty()) ? nameToId.value(picked) : QString();
}