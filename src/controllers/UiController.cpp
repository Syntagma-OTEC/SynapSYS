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
#include "src/ui/components/elements/Sidebar/ServerHeader.h"
#include "src/ui/components/elements/Sidebar/SidebarSwitch.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/pages/PageStack.h"
#include "src/ui/pages/ServerSettingsPage.h"
#include "src/ui/pages/server/ChannelsSection.h"
#include "src/ui/pages/server/InvitesSection.h"
#include "src/ui/pages/server/RolesSection.h"
#include <QClipboard>
#include <QUrl>
#include <QDesktopServices>
#include <QDebug>
#include <QMenu>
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
        // Over the whole window, the viewer showing its own title.
        synapsys::ui::OverlayOptions options;
        options.fill = true;
        options.heading = false;
        synapsys::ui::Overlay::open(new ImageViewerDialog(images, image), mainWindow, options);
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
        synapsys::ui::showNotice(mainWindow, QMessageBox::Warning,
                                 QCoreApplication::translate("UiController", "messageBox.saveFileFailed.title"),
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

    connect(ui->btnLogin, &QPushButton::clicked, this, &UiController::loginButtonClicked);
    connect(ui->btnRegister, &QPushButton::clicked, this, &UiController::registerButtonClicked);
    auto* edit = qobject_cast<DynQTextEdit*>(ui->inputMessage);
    Q_ASSERT(edit);

    connect(edit, &DynQTextEdit::emojiButtonClicked, this, &UiController::handleEmojiButton);

    // The language is chosen in the user settings; the sidebar's tabs follow
    // a switch made there.
    if (translationManager)
        connect(translationManager, &TranslationManager::languageChanged,
                this, &UiController::onActiveLanguageChanged, Qt::UniqueConnection);

    // The ways out of the chat, from the sidebar: the settings of the account
    // and of the server, and disconnecting.
    connect(selfPanel_, &SelfPanel::settingsRequested, this, &UiController::editProfileActionTriggered);
    connect(selfPanel_, &SelfPanel::disconnectRequested, this, &UiController::disconnectActionTriggered);
    connect(serverHeader_, &ServerHeader::settingsRequested, this, &UiController::openServerSettings);
}

void UiController::setSession(session::ClientSession* session) {
    session_ = session;
    connect(session_, &session::ClientSession::permissionsChanged, this, &UiController::updateAdminAccess);
    connect(session_, &session::ClientSession::cleared, this, &UiController::updateAdminAccess);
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

    serverHeader_ = new ServerHeader(ui->pgChat);
    sidebarSwitch_ = new SidebarSwitch(ui->pgChat);
    sidebarPages_ = new QStackedWidget(ui->pgChat);
    sidebarPages_->setObjectName("sidebarPages");
    sidebarPages_->addWidget(ui->channelTree);
    sidebarPages_->addWidget(ui->dmConversationsView);
    selfPanel_ = new SelfPanel(ui->pgChat);

    // As wide as the channel tree always was.
    const int width = ui->channelTree->maximumWidth();
    for (QWidget* w : std::initializer_list<QWidget*>{ serverHeader_, sidebarSwitch_, sidebarPages_, selfPanel_ }) {
        w->setMaximumWidth(width);
        w->setSizePolicy(QSizePolicy::Fixed, w->sizePolicy().verticalPolicy());
    }
    sidebarPages_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    ui->dmConversationsView->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);

    column->addWidget(serverHeader_);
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

void UiController::updateAdminAccess() {
    using namespace model;
    // The same permissions the server settings page lists its sections by.
    const bool in = session_ && session_->isAuthenticated();
    const bool any = in && (session_->can(ManageChannels) || session_->can(ManagePermissions)
                            || session_->can(KickMembers) || session_->can(BanMembers) || session_->can(DeleteAccounts)
                            || session_->can(ManageRoles) || session_->can(ViewAccountIds) || session_->can(CreateInvites));
    serverHeader_->setSettingsVisible(any);

    // An open page follows the change; with nothing left to show, it closes.
    if (serverSettings_ && !serverSettings_->updatePermissions()) pages_->close(serverSettings_, true);
}

void UiController::setServerIdentity(const QString& name, const QString& iconBase64) {
    serverHeader_->setServer(name, iconBase64);
    if (serverSettings_) serverSettings_->setServerName(name);
}

void UiController::openServerSettings() {
    if (pages_->raise(ServerSettingsPage::pageKey())) return;
    auto* page = new ServerSettingsPage(serverHeader_->name(), channelModel, adminUserModel, session_);
    if (!page->hasVisibleSection()) {
        delete page;
        return;
    }
    connect(page, &ServerSettingsPage::requestChannelUpdate, this, &UiController::requestChannelUpdate);
    connect(page, &ServerSettingsPage::requestRoleManage, this, &UiController::requestRoleManage);
    connect(page, &ServerSettingsPage::requestUserAction, this, &UiController::requestUserManagementAction);
    connect(page, &ServerSettingsPage::requestInvite, this, &UiController::requestInviteCreate);
    serverSettings_ = page;
    pages_->open(page);
}

void UiController::onRoleManageResult(bool success, const QString& action, const QString& roleId, const QString& error) {
    if (serverSettings_) serverSettings_->roles()->onManageResult(success, action, roleId, error);
    else if (!success) synapsys::ui::showNotice(mainWindow, QMessageBox::Warning,
                                                QCoreApplication::translate("UiController", "messageBox.roleChangeFailed.title"), error);
}

void UiController::onInviteCreated(const QString& code, const QString& expiresAt) {
    if (serverSettings_) serverSettings_->invites()->onInviteCreated(code, expiresAt);
}

void UiController::onInviteCreateFailed(const QString& error) {
    if (serverSettings_) serverSettings_->invites()->onInviteFailed(error);
}

void UiController::onChannelBatchApplied(const QHash<QString, uint64_t>& mappings) {
    if (serverSettings_) serverSettings_->channels()->onSaved(mappings);
    channelModel->layoutChanged();
    ui->channelTree->expandAll();
}

void UiController::onChannelBatchFailed() {
    if (serverSettings_) serverSettings_->channels()->onSaveFailed();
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

    if(!emojiPicker) {
        emojiPicker = new EmojiPicker(mainWindow);
        emojiPicker->setWindowFlags(Qt::Popup);

        connect(emojiPicker, &EmojiPicker::emojiSelected, this, &UiController::emojiSelected);
    }
}

void UiController::showAuthUI() {
    serverHeader_->setSettingsVisible(false);

    // Pages and overlays that act on the server are for this login only.
    pages_->closeAll(synapsys::ui::Scope::Session);
    synapsys::ui::Overlay::closeAll(mainWindow, synapsys::ui::Scope::Session);
    if (memberCard_) memberCard_->hide();
    sidebarSwitch_->setPage(SidebarSwitch::Page::Channels);

    pages_->setBase(pgLogin);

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
                // The messages as selected now, whatever happens while the channel is chosen.
                const QStringList ids = bulkSelectedIds_.values();
                askForTargetChannel([this, ids](const QString& target) {
                    emit bulkMoveMessagesRequested(ids, target);
                    setBulkSelectModeActive(false);
                });
            });
        }
    }

    if (!menu.isEmpty())
        menu.exec(ui->listMessages->viewport()->mapToGlobal(pos));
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

void UiController::onActiveLanguageChanged(const QString& code) {
    Q_UNUSED(code)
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
        synapsys::ui::showNotice(mainWindow, QMessageBox::Information,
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
        synapsys::ui::showNotice(mainWindow, QMessageBox::Information,
            QCoreApplication::translate("UiController", "messageBox.linkRefused.title"),
            QCoreApplication::translate("UiController", "messageBox.linkRefused.body").arg(href));
        return;
    }

    // A link whose text is not its address is the classic disguise, so it
    // shows where it really goes before anything opens.
    const bool masked = text.trimmed() != href && text.trimmed() != url.toDisplayString();
    if (masked) {
        synapsys::ui::askToConfirm(mainWindow,
            QCoreApplication::translate("UiController", "messageBox.openLink.title"),
            QCoreApplication::translate("UiController", "messageBox.openLink.body").arg(url.toDisplayString()),
            [url] { QDesktopServices::openUrl(url); });
        return;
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

void UiController::askForTargetChannel(std::function<void(const QString&)> onChosen) {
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
    if (names.isEmpty()) return;

    synapsys::ui::askForItem(mainWindow,
        QCoreApplication::translate("UiController", "label.moveToChannelTitle"),
        QCoreApplication::translate("UiController", "label.moveToChannelPrompt"),
        names, [names, nameToId, onChosen = std::move(onChosen)](int index) {
            onChosen(nameToId.value(names[index]));
        });
}