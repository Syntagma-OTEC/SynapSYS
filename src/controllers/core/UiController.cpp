#include "src/ui/base/widgets/BusyOverlay.h"
#include "src/ui/base/rows/ServerIcon.h"
#include "src/ui/people/friends/FriendMenu.h"
#include "src/store/BlockedUsers.h"
#include "UiController.h"
#include "src/controllers/sources/MemberSource.h"

#include "src/ui/notify/NotifyMenus.h"
#include "src/ui/chat/markdown/MessageDocument.h"
#include "src/ui/channels/CreateChannelDialog.h"
#include "src/ui/pages/settings/server/PrivateAccessBox.h"
#include "src/store/AttachmentFiles.h"
#include "src/platform/CredentialStore.h"
#include "src/content/TextSanitize.h"
#include "src/store/AvatarStore.h"
#include "src/ui/sidebar/PresenceMenu.h"
#include "src/ui/base/widgets/NoticeBar.h"
#include "ui_chatPage.h"
#include "ui_loginPage.h"
#include "src/ui/composer/emoji/EmojiPicker.h"
#include "src/ui/sidebar/SelfPanel.h"
#include "src/ui/servers/ServerHeader.h"
#include "src/ui/sidebar/SidebarSwitch.h"
#include "src/ui/pages/chat/ChatPage.h"
#include "src/ui/base/Menu.h"
#include "src/ui/pages/login/LoginPage.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/shell/OverlayMessages.h"
#include "src/ui/shell/PageStack.h"
#include "src/ui/pages/settings/server/ServerSettingsPage.h"
#include "src/ui/pages/settings/server/ChannelsSection.h"
#include "src/ui/pages/settings/server/RolesSection.h"

#include <algorithm>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>
#include <QCheckBox>
#include <QClipboard>
#include <QCursor>
#include <QUrl>
#include <QUrlQuery>
#include <QDesktopServices>
#include <QDebug>
#include <QMenu>
#include <QSet>

#include "src/ui/people/UsersTreeView.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/pages/settings/server/TemplateSection.h"
#include "src/ui/base/widgets/CurrentPageStack.h"

using synapsys::controller::UiController;

namespace synapsys::controller {

    /** This server's roster in the members column, through the open channel's viewers: a member's card and menu as UiController's. */
    class HomeMemberSource : public MemberSource {
    public:
        HomeMemberSource(UiController* ui, UsersTreeView* list) : MemberSource(ui), ui_(ui), list_(list) {}

        QAbstractItemModel* model() const override { return list_ ? list_->rosterRows() : nullptr; }

        void openCard(const QModelIndex& row, const QRect& globalRow) override { ui_->onMemberClicked(row, globalRow); }

        void openMenu(const QModelIndex& row, const QPoint& globalPos) override { ui_->onMemberContextMenu(row, globalPos); }

    private:
        UiController* ui_;
        QPointer<UsersTreeView> list_;   ///< Goes with the page when the window closes.
    };
}

namespace {
    /** @brief The smallest the window gets. */
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    constexpr QSize kMinimumWindow(480, 360);
#else
    constexpr QSize kMinimumWindow(800, 480);
#endif

    /** @brief The most of an address a question shows; the rest would only push the question out of sight. */
    constexpr qsizetype kMaxShownAddress = 1000;

    /** @brief An address as a question shows it: every character plain ASCII, nothing that breaks a line. */
    QString shownAddress(const QUrl& url) {
        return synapsys::text::leftCodePoints(synapsys::text::withoutControls(url.toString(QUrl::FullyEncoded)), kMaxShownAddress);
    }

    /** @brief Whether a link's host is written in anything but plain ASCII. */
    bool foreignHost(const QUrl& url) {
        const QString ascii = url.host(QUrl::FullyEncoded);
        for (const QString& label : ascii.split(QLatin1Char('.')))
            if (label.startsWith(QLatin1String("xn--"), Qt::CaseInsensitive)) return true;

        const QString decoded = url.host(QUrl::FullyDecoded);
        for (const QChar c : decoded)
            if (c.unicode() > 0x7E) return true;
        return false;
    }
}
using synapsys::theme::ThemeInfo;
using synapsys::i18n::LanguageInfo;

UiController::UiController(LoginPage* loginPage, ChatPage* chatPage, QMainWindow* mainWindow, ThemeManager* themeManager, TranslationManager* translationManager, QObject* parent)
    : QObject(parent), ui(chatPage->form()), loginUi_(loginPage->form()), mainWindow(mainWindow),
      themeManager(themeManager), translationManager(translationManager), stackedWidget(nullptr),
      loginPage_(loginPage), chatPage_(chatPage), messageModel(nullptr),
      messageLists_(new MessageListController(this, chatPage, mainWindow)) {
    setupUiComponents();
}

UiController::~UiController() {
    delete messageModel;
}

void UiController::setupUiComponents() {
    messageModel = new UiMessageModel(this);
    messageLists_->bindMessageList(ui->listMessages, messageModel, ui->inputMessage,
                    [this] { return session_ ? session_->currentChannelId() : quint64(0); }, true);

    connect(&synapsys::utils::AttachmentFiles::instance(), &synapsys::utils::AttachmentFiles::saveFailed, this, [this](const QString&) {
        synapsys::ui::showNotice(mainWindow, synapsys::ui::Notice::Warning,
                                 QCoreApplication::translate("UiController", "messageBox.saveFileFailed.title"),
                                 QCoreApplication::translate("UiController", "messageBox.saveFileFailed.body"));
    });

    channelModel = new QStandardItemModel(this);
    ui->channelTree->setModel(channelModel);
    ui->channelTree->setHeaderHidden(true);
    ui->channelTree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->channelTree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->channelTree, &QWidget::customContextMenuRequested, this, &UiController::onChannelTreeContextMenu);

    ui->channelTree->setDragEnabled(false);
    ui->channelTree->setAcceptDrops(false);
    ui->channelTree->setDropIndicatorShown(false);
    ui->channelTree->setDragDropMode(QAbstractItemView::NoDragDrop);

    // The left column is the chat page's own; the controller only wires it.
    serverHeader_ = chatPage_->serverHeader();
    sidebarSwitch_ = chatPage_->sidebarSwitch();
    selfPanel_ = chatPage_->selfPanel();
    connect(selfPanel_, &SelfPanel::clicked, this, &UiController::showOwnCard);

    // Pictures are read from the store when a row is drawn, never copied into the rows.
    const auto pictureSource = [](const QString& hash) { return synapsys::utils::AvatarStore::instance().get(hash); };
    usersTreeModel = new UsersTreeModel(this);
    usersTreeModel->setPictureSource(pictureSource);
    static_cast<UsersTreeView*>(ui->usrTreeView)->setUsersModel(usersTreeModel);
    // A click on a member: their card; a right click: their card, a message, their id, and the server's reflexes.
    homeMembers_ = new HomeMemberSource(this, static_cast<UsersTreeView*>(ui->usrTreeView));

    adminUserModel = new AdminUserModel(this);
    adminUserModel->setPictureSource(pictureSource);

    mainWindow->resize(1280, 720);

    // Sized by the page it shows: the login page asks nothing of the chat, nor the chat of a settings page.
    // Small enough to sit in half or a quarter of a screen, where the chat folds its side columns to fit;
    // a floor rather than the window's minimum, so a page that needs more still gets it.
    auto* pages = new synapsys::ui::CurrentPageStack(mainWindow);
    pages->setFloor(kMinimumWindow);
    stackedWidget = pages;
    mainWindow->setCentralWidget(stackedWidget);

    // An optional wallpaper behind the chat, and hand-painted colours that
    // follow the theme (and the panels' opacity) whenever either changes.
    // It goes with the page it paints, and stops watching the application then.
    new synapsys::theme::WallpaperSurface(chatPage_, chatPage_);

    stackedWidget->addWidget(loginPage_);
    stackedWidget->addWidget(chatPage_);

    stackedWidget->setCurrentWidget(loginPage_);

    // After the two pages it switches between, so it is gone before any page it opens.
    pages_ = new synapsys::ui::PageStack(stackedWidget);

    connect(loginUi_->btnLogin, &QPushButton::clicked, this, &UiController::loginButtonClicked);
    connect(loginUi_->btnRegister, &QPushButton::clicked, this, &UiController::registerButtonClicked);

    // Staying logged in needs somewhere safe to keep the login. A build with
    // no credential store never offers it; one whose store is not running
    // says so when it is asked for, instead of quietly not remembering.
    if (!synapsys::utils::CredentialStore::hasBackend()) {
        loginUi_->chkAutoLogin->setChecked(false);
        loginUi_->chkAutoLogin->setEnabled(false);
        loginUi_->chkAutoLogin->setToolTip(
            QCoreApplication::translate("UiController", "tooltip.autoLoginUnavailable"));
    } else {
        connect(loginUi_->chkAutoLogin, &QCheckBox::clicked, this, [this](bool checked) {
            if (!checked || synapsys::utils::CredentialStore::available()) return;

            loginUi_->chkAutoLogin->setChecked(false);

            // Not the login's: there is none yet.
            synapsys::ui::OverlayOptions options;
            options.scope = synapsys::ui::Scope::App;
            synapsys::ui::showNotice(mainWindow, synapsys::ui::Notice::Info,
                QCoreApplication::translate("UiController", "messageBox.autoLoginUnavailable.title"),
                QCoreApplication::translate("UiController", "messageBox.autoLoginUnavailable.body"), options);
        });
    }

    auto* edit = qobject_cast<DynQTextEdit*>(ui->inputMessage);
    Q_ASSERT(edit);

    connect(edit, &DynQTextEdit::emojiButtonClicked, this, &UiController::handleEmojiButton);

    // The ways out of the chat, from the sidebar: the account's settings from
    // its panel, the server's and disconnecting from its header.
    connect(selfPanel_, &SelfPanel::settingsRequested, this, &UiController::editProfileActionTriggered);
    connect(serverHeader_, &ServerHeader::disconnectRequested, this, &UiController::disconnectActionTriggered);
    connect(serverHeader_, &ServerHeader::settingsRequested, this, &UiController::openServerSettings);
}

void UiController::setSession(session::ClientSession* session) {
    session_ = session;
    messageLists_->setSession(session);

    connect(session_, &session::ClientSession::permissionsChanged, this, &UiController::updateAdminAccess);
    connect(session_, &session::ClientSession::cleared, this, &UiController::updateAdminAccess);
    connect(session_, &session::ClientSession::userChanged, selfPanel_, &SelfPanel::setUser);

    // What the account shows of itself, at the foot of the column, and the way to change it.
    connect(session_, &session::ClientSession::presenceChanged, this, [this] {
        selfPanel_->setPresence(session_->shownPresence());
    });
    connect(selfPanel_, &SelfPanel::presenceMenuRequested, this, [this](const QPoint& at) {
        if (!session_->isAuthenticated()) return;
        PresenceMenu::popUp(selfPanel_, at, session_->presenceChoice(),
                            [this](model::Presence p) { emit presenceChosen(p); },
                            [this] { emit shortcutsRequested(); },
                            [this] { emit shareContactRequested(); });
    });

    // The open channel is marked in the list; a conversation, or none, marks nothing.
    connect(session_, &session::ClientSession::currentChannelChanged,
            ui->channelTree, &ChannelTreeView::setActiveChannelId);
    connect(session_, &session::ClientSession::cleared, this, [this] {
        ui->channelTree->setActiveChannelId(0);
        channelBatchesFromSidebar_.clear();
    });

    // A category's "+", for those who may make channels; drawn again as that changes.
    ui->channelTree->setCreateTest([this](const QModelIndex& index) {
        return session_ && session_->isAuthenticated() && session_->can(model::ManageChannels)
               && index.data(PersistentIdRole).toString().toULongLong() != 0;
    });
    connect(ui->channelTree, &ChannelTreeView::createRequested, this, [this](const QModelIndex& category) { createChannelIn(category); });
    connect(session_, &session::ClientSession::permissionsChanged, ui->channelTree->viewport(), qOverload<>(&QWidget::update));

    // Opening a conversation from anywhere, a member's card included, brings its list up.
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, [this](const QString& peer) {
        if (!peer.isEmpty()) sidebarSwitch_->setPage(SidebarSwitch::Page::Messages);
    });

    // And a channel, from a link or the quick switcher, brings up the channels.
    connect(session_, &session::ClientSession::currentChannelChanged, this, [this](quint64 channelId) {
        if (channelId != 0) sidebarSwitch_->setPage(SidebarSwitch::Page::Channels);
    });
}

MemberCard* UiController::memberCard() {
    if (!memberCard_) {
        memberCard_ = new MemberCard(session_, mainWindow);
        if (memberMenu_) memberCard_->setMenuExtension(memberMenu_);
        connect(memberCard_, &MemberCard::sendMessageRequested, this, &UiController::requestStartDm);
        connect(memberCard_, &MemberCard::editProfileRequested, this, &UiController::editProfileActionTriggered);
        connect(memberCard_, &MemberCard::presenceChosen, this, &UiController::presenceChosen);
        connect(memberCard_, &MemberCard::blockRequested, this, &UiController::requestBlockChange);
        connect(memberCard_, &MemberCard::blockKeyRequested, this, &UiController::requestBlockChangeKey);
        auto* members = static_cast<UsersTreeView*>(ui->usrTreeView);
        connect(memberCard_, &MemberCard::hidden, members, [members] { members->setChosenUserId(0); });

        connect(memberCard_, &MemberCard::roleAddRequested, this, [this](quint64 userId, quint64 roleId) {
            emit requestUserManagementAction(QStringLiteral("add_role"), userId, QString::number(roleId));
        });
        connect(memberCard_, &MemberCard::roleRemoveRequested, this, &UiController::removeRoleFromCard);
        connect(memberCard_, &MemberCard::endTimeoutRequested, this, [this](quint64 userId) {
            emit requestUserManagementAction(QStringLiteral("end_timeout"), userId, QString());
        });

        // The card follows the member's roles while it is open: what was just
        // given or taken shows as soon as the server says so.
        const auto follow = [this] {
            if (!memberCard_->isVisible()) return;
            const QModelIndex row = usersTreeModel->indexOfUser(memberCard_->userId());
            if (!row.isValid()) return;
            memberCard_->setRoles(row.data(UsersTreeModel::RoleIdsRole).value<QVector<quint64>>());
            memberCard_->setTimedOutUntil(row.data(UsersTreeModel::TimedOutUntilRole).toLongLong());
        };
        connect(usersTreeModel, &UsersTreeModel::treeRebuilt, memberCard_, follow);
        connect(usersTreeModel, &UsersTreeModel::membersChanged, memberCard_, [this, follow](const QSet<quint64>& ids) {
            if (ids.contains(memberCard_->userId())) follow();
        });
    }

    return memberCard_;
}

void UiController::removeRoleFromCard(quint64 userId, quint64 roleId) {
    const auto role = session_ ? session_->role(roleId) : std::nullopt;
    if (!role) return;

    auto send = [this, userId, roleId] {
        emit requestUserManagementAction(QStringLiteral("remove_role"), userId, QString::number(roleId));
    };

    // Taking from oneself the role that lets one give roles back is asked about first:
    // nobody below can undo it.
    const bool self = userId == session_->user().userId();
    if (!self || !(role->permissions & (model::ManageRoles | model::Administrator))) {
        send();
        return;
    }

    memberCard_->hide();
    synapsys::ui::askToConfirm(mainWindow,
        QCoreApplication::translate("UiController", "messageBox.removeOwnRole.title"),
        QCoreApplication::translate("UiController", "messageBox.removeOwnRole.body").arg(role->name),
        send);
}

void UiController::showOwnCard(const QRect& anchor) {
    if (!session_ || !session_->isAuthenticated()) return;

    const User& me = session_->user();
    MemberCard::Info info;
    info.userId       = me.userId();
    info.username     = me.username();
    info.displayName  = me.displayName();
    info.avatarBase64 = me.profilePicture();
    info.bannerHash   = me.bannerHash();
    info.bio          = me.bio();
    info.customStatus = me.customStatus();
    info.roles        = me.roles();
    info.createdAt    = me.createdAt();
    info.mark         = synapsys::model::shownOf(session_->shownPresence());

    memberCard()->showFor(info, anchor, MemberCard::Placement::Above);
}

void UiController::updateAdminAccess() {
    using namespace model;

    // The same permissions the server settings page lists its sections by.
    const bool in = session_ && session_->isAuthenticated();
    const bool any = in && (session_->can(ManageChannels) || session_->can(ManagePermissions)
                            || session_->mayOpenMembersPage() || session_->can(CreateInvites)
                            || session_->can(ViewAuditLog) || session_->can(ManageReflexes));
    serverHeader_->setSettingsVisible(any);

    // An open page follows the change; with nothing left to show, it closes.
    if (serverSettings_ && !serverSettings_->updatePermissions()) pages_->close(serverSettings_, true);
}

void UiController::setServerIdentity(const QString& name, const QString& iconBase64) {
    serverName_ = name;
    serverStill_ = iconBase64;
    showServerProfile();
}

void UiController::setServerMotd(const QString& motd) {
    serverMotd_ = motd;
    serverHeader_->setMessage(motd);
    if (serverSettings_) serverSettings_->setServerProfile(serverName_, serverMotd_, serverStill_, serverGif_);
}

void UiController::setServerAnimatedPicture(const QString& gifBase64) {
    serverGif_ = gifBase64;
    showServerProfile();
}

void UiController::showServerProfile() {
    // The animated picture where there is one, its still one until it has come.
    const QString shown = serverGif_.isEmpty() ? serverStill_ : serverGif_;
    serverHeader_->setServer(serverName_, shown);
    synapsys::ui::servericon::setOwn(serverName_, serverStill_);
    if (serverSettings_) {
        serverSettings_->setServerName(serverName_);
        serverSettings_->setServerIcon(serverStill_);
        serverSettings_->setServerProfile(serverName_, serverMotd_, serverStill_, serverGif_);
    }
    emit serverIdentityChanged(serverName_, serverStill_);
}

void UiController::setCodesArmed(bool armed) {
    codesArmed_ = armed;
    if (serverSettings_) serverSettings_->setCodesArmed(armed);
}

void UiController::followServerIdentity(EmojiPicker* picker) {
    picker->setServer(serverHeader_->name(), serverHeader_->iconBase64());
    connect(this, &UiController::serverIdentityChanged, picker, &EmojiPicker::setServer);
}

void UiController::openServerSettings() {
    if (pages_->raise(ServerSettingsPage::pageKey())) return;

    BusyScope opening(chatPage_);
    auto* page = new ServerSettingsPage(serverHeader_->name(), channelModel, adminUserModel, session_);
    page->setServerIcon(serverStill_);
    page->setServerProfile(serverName_, serverMotd_, serverStill_, serverGif_);
    page->setCodesArmed(codesArmed_);
    if (!page->hasVisibleSection()) {
        delete page;
        return;
    }

    connect(page, &ServerSettingsPage::requestChannelUpdate, this, [this](const QByteArray& payload) {
        if (payload.isEmpty()) return;

        // Queued only when it goes out, so an answer is never matched to another request.
        if (!session_ || !session_->isAuthenticated()) {
            if (serverSettings_) serverSettings_->channels()->onSaveFailed();
            return;
        }

        channelBatchesFromSidebar_.append(false);
        emit requestChannelUpdate(payload);
    });
    connect(page->templates(), &TemplateSection::nextRequested, page, [page](TemplateSection::Next where) {
        switch (where) {
            case TemplateSection::Next::Members:  page->showSection(ServerSettingsPage::Section::Members);  break;
            case TemplateSection::Next::Channels: page->showSection(ServerSettingsPage::Section::Channels); break;
            case TemplateSection::Next::Invites:  page->showSection(ServerSettingsPage::Section::Invites);  break;
        }
    });

    emit serverSettingsOpened(page);
    serverSettings_ = page;
    pages_->open(page);
}

void UiController::openServerSettingsAt(ServerSettingsPage::Section section) {
    openServerSettings();
    if (serverSettings_) serverSettings_->showSection(section);
}

void UiController::onChannelTreeContextMenu(const QPoint& pos) {
    if (!session_ || !session_->isAuthenticated()) return;

    // A category or a channel; a thread is neither marked nor edited from here.
    const QModelIndex index = ui->channelTree->indexAt(pos);
    if (!index.isValid() || isThreadRow(index)) return;

    const quint64 id = index.data(PersistentIdRole).toString().toULongLong();
    if (id == 0) return;
    const bool category = !index.parent().isValid();

    // Reading first: marking as read and favourites, which anyone may do.
    synapsys::ui::Menu menu;
    if (channelMenuLead_) channelMenuLead_(menu, index);

    // Then, for those who may manage channels, editing it and its id.
    if (session_->can(model::ManageChannels)) {
        if (!menu.isEmpty()) menu.addSeparator();

        QAction* edit = menu.addAction(synapsys::ui::menuIcon(u"gear"),
            QCoreApplication::translate("UiController", category ? "contextAction.editCategory.text"
                                                                 : "contextAction.editChannel.text"));
        connect(edit, &QAction::triggered, this, [this, id, category] {
            openServerSettingsAt(ServerSettingsPage::Section::Channels);
            if (serverSettings_) serverSettings_->channels()->selectItem(id, category);
        });

        // A channel in this category, as its "+" makes one.
        if (category) {
            QAction* create = menu.addAction(synapsys::ui::menuIcon(u"plus"),
                QCoreApplication::translate("UiController", "contextAction.createChannel.text"));
            const QPersistentModelIndex row(index);
            connect(create, &QAction::triggered, this, [this, row] { if (row.isValid()) createChannelIn(row); });
        }

        // On the clipboard, and nothing more said.
        QAction* copy = menu.addAction(synapsys::ui::menuIcon(u"id"),
            QCoreApplication::translate("UiController", category ? "contextAction.copyCategoryId.text"
                                                                 : "contextAction.copyChannelId.text"));
        connect(copy, &QAction::triggered, this, [id] { QApplication::clipboard()->setText(QString::number(id)); });
    }

    if (!menu.isEmpty()) menu.exec(ui->channelTree->viewport()->mapToGlobal(pos));
}

void UiController::createChannelIn(const QModelIndex& index) {
    if (!session_ || !session_->isAuthenticated() || !session_->can(model::ManageChannels)) return;
    if (!index.isValid() || index.parent().isValid()) return;
    const quint64 categoryId = index.data(PersistentIdRole).toString().toULongLong();
    if (categoryId == 0) return;

    auto* dialog = new CreateChannelDialog(index.data(Qt::DisplayRole).toString());

    // One rules channel to a server.
    for (int c = 0; c < channelModel->rowCount(); ++c)
        for (int r = 0; r < channelModel->item(c)->rowCount(); ++r)
            if (channelModel->item(c)->child(r)->data(ChannelTypeRole).toInt() == static_cast<int>(model::ChannelType::Rules))
                dialog->setTypeUnavailable(model::ChannelType::Rules,
                                           QCoreApplication::translate("ChannelsSection", "label.rulesChannelExists"));

    // What this account would hold in a channel of the category with these entries.
    const auto heldWith = [this, categoryId](const QVector<model::Overwrite>& access, bool makePrivate) {
        QVector<model::Overwrite> set = session_->overwritesFor(categoryId, true);
        if (makePrivate)
            for (const model::Overwrite& entry : synapsys::ui::privateEntries(set, access)) set = model::withEntry(set, entry);
        const auto& user = session_->user();
        return model::channelPermissions(session_->roles(), user.roles(), session_->isOwner(), user.userId(), set);
    };

    // Private: the overwrites ask for Manage Permissions, and View Channel where it lands.
    QVector<SubjectPicker::Candidate> roles;
    QVector<SubjectPicker::Candidate> members;
    synapsys::ui::accessCandidates(*session_, adminUserModel, {}, roles, members);
    const bool allowed = session_->can(model::ManagePermissions) && model::hasPermission(heldWith({}, false), model::ViewChannel);
    dialog->offerPrivate(allowed, roles, members, [this, heldWith](const QVector<model::Overwrite>& access) {
        return !session_ || model::hasPermission(heldWith(access, true), model::ViewChannel);
    });

    connect(dialog, &QDialog::accepted, this, [this, dialog, categoryId] {
        if (!session_ || dialog->name().isEmpty()) return;

        // Made, and made private, in the same batch.
        const QString temp = QStringLiteral("temp-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        QJsonArray ops{ QJsonObject{ {"type", "create_channel"}, {"client_id", temp}, {"category_id", QString::number(categoryId)},
                                     {"name", dialog->name()}, {"channel_type", model::channelTypeKey(dialog->type())} } };
        if (dialog->isPrivate()) {
            // Those let in before @everyone is shut out: the server checks each entry against the ones before it, and
            // one who is not let in would no longer see the channel to let anyone else in. The batch applies whole or not at all.
            QVector<model::Overwrite> entries = synapsys::ui::privateEntries(session_->overwritesFor(categoryId, true), dialog->access());
            std::stable_partition(entries.begin(), entries.end(), [](const model::Overwrite& e) { return !e.isEveryone(); });
            for (const model::Overwrite& entry : std::as_const(entries)) {
                QJsonObject op = entry.toJson();
                op["type"] = "set_permissions";
                op["kind"] = "channel";
                op["client_id"] = temp;
                ops.append(op);
            }
        }

        if (!session_->isAuthenticated()) return;

        channelBatchesFromSidebar_.append(true);
        emit requestChannelUpdate(QJsonDocument(QJsonObject{ {"ops", ops} }).toJson(QJsonDocument::Compact));
    });

    // It shows its own heading, as the board has it.
    synapsys::ui::Overlay::openSelfTitled(dialog, mainWindow);
}

void UiController::setChannelMenuLead(std::function<void(synapsys::ui::Menu&, const QModelIndex&)> lead) {
    channelMenuLead_ = std::move(lead);
}

void UiController::onRoleManageResult(bool success, const QString& action, const QString& roleId, const QString& error) {
    if (serverSettings_) serverSettings_->roles()->onManageResult(success, action, roleId, error);
    else if (!success) synapsys::ui::showNotice(mainWindow, synapsys::ui::Notice::Warning,
                                                QCoreApplication::translate("UiController", "messageBox.roleChangeFailed.title"), error);
}

void UiController::onChannelBatchApplied(const QHash<QString, uint64_t>& mappings) {
    const bool sidebar = !channelBatchesFromSidebar_.isEmpty() && channelBatchesFromSidebar_.takeFirst();
    if (serverSettings_ && !sidebar) serverSettings_->channels()->onSaved(mappings);
    channelModel->layoutChanged();
    ui->channelTree->expandAll();
}

void UiController::showRecoveryDetails(synapsys::ui::Page* page) {
    if (synapsys::ui::Page* older = pages_->find(page->key())) pages_->close(older, true);
    pages_->open(page);
}

void UiController::onChannelBatchFailed() {
    // The "+"'s own was told of as the server's error, as every failed batch is.
    const bool sidebar = !channelBatchesFromSidebar_.isEmpty() && channelBatchesFromSidebar_.takeFirst();
    if (serverSettings_ && !sidebar) serverSettings_->channels()->onSaveFailed();
}

void UiController::onImagesStored() {
    if (memberCard_ && memberCard_->isVisible()) memberCard_->refreshImages();
}

void UiController::onMemberClicked(const QModelIndex& index, const QRect& rowRect) {
    if (!session_) return;
    memberCard()->showFor(cardInfoFor(index), rowRect);

    // Their row stays marked while the card is open.
    static_cast<UsersTreeView*>(ui->usrTreeView)->setChosenUserId(index.data(UsersTreeModel::UserIdRole).toULongLong());
}

void UiController::showCardFor(quint64 userId, const QRect& anchor) {
    if (!session_) return;

    // Only someone the roster knows: an account since deleted has no card.
    const QModelIndex row = usersTreeModel->indexOfUser(userId);
    if (!row.isValid()) return;

    memberCard()->showFor(cardInfoFor(row), anchor, MemberCard::Placement::RightOf);
}

bool UiController::showMemberCardAt(quint64 userId, const QRect& anchor, bool leftOf) {
    if (!session_) return false;
    const QModelIndex row = usersTreeModel->indexOfUser(userId);
    if (!row.isValid()) return false;
    showCardAt(cardInfoFor(row), anchor, leftOf);
    return true;
}

void UiController::showCardAt(const MemberCard::Info& info, const QRect& anchor, bool leftOf) {
    memberCard()->showFor(info, anchor, leftOf ? MemberCard::Placement::LeftOf : MemberCard::Placement::RightOf);
}

MemberCard::Info UiController::cardInfoFor(const QModelIndex& index) const {
    MemberCard::Info info;
    info.userId       = index.data(UsersTreeModel::UserIdRole).toULongLong();
    info.username     = index.data(UsersTreeModel::UsernameRole).toString();
    info.displayName  = index.data(UsersTreeModel::DisplayNameRole).toString();
    info.avatarBase64 = index.data(UsersTreeModel::AvatarBase64Role).toString();
    info.bannerHash   = index.data(UsersTreeModel::BannerHashRole).toString();
    info.bio          = index.data(UsersTreeModel::BioRole).toString();
    info.customStatus = index.data(UsersTreeModel::CustomStatusRole).toString();
    info.roles        = index.data(UsersTreeModel::RoleIdsRole).value<QVector<quint64>>();
    info.createdAt    = index.data(UsersTreeModel::CreatedAtRole).toDateTime();
    info.timedOutUntil = index.data(UsersTreeModel::TimedOutUntilRole).toLongLong();
    info.mark   = static_cast<synapsys::model::Shown>(index.data(UsersTreeModel::StatusRole).toInt());
    info.banned = info.mark == synapsys::model::Shown::Banned;
    return info;
}

UiMessageModel* UiController::getMessageModel() const { return messageModel; }
QStandardItemModel* UiController::getChannelModel() const { return channelModel; }

void UiController::showChatUI() {
    pages_->setBase(chatPage_);

    if(!emojiPicker) {
        emojiPicker = new EmojiPicker(mainWindow);

        connect(emojiPicker, &EmojiPicker::emojiSelected, this, &UiController::emojiSelected);
        connect(emojiPicker, &EmojiPicker::customEmojiSelected, this, &UiController::customEmojiSelected);
        emojiPicker->setStickersShown(true);
        followServerIdentity(emojiPicker);
        connect(emojiPicker, &EmojiPicker::stickerSelected, this, [this](quint64 id) {
            emojiPicker->hide();
            emit stickerSelected(id);
        });
    }
}

void UiController::showAuthUI() {
    endSessionUi();
    sidebarSwitch_->setPage(SidebarSwitch::Page::Channels);

    pages_->setBase(loginPage_);

    // The page comes back as it was left; the password typed into it does not.
    loginUi_->inputPass->clear();
}

void UiController::showSwitchingUI() {
    endSessionUi();

    // The Personal tab is the same on every server: it stays open if it was.
    // The lists are the server left's: gone until the other one sends its own.
    channelModel->clear();
    usersTreeModel->setRoster({});
    pages_->setBase(chatPage_);
}

void UiController::endSessionUi() {
    serverHeader_->setSettingsVisible(false);

    // The server's picture and message are its own: the next one's are not shown with them meanwhile.
    serverGif_.clear();
    serverMotd_.clear();

    // Pages and overlays that act on the server are for this login only.
    pages_->closeAll(synapsys::ui::Scope::Session);
    synapsys::ui::Overlay::closeAll(mainWindow, synapsys::ui::Scope::Session);
    if (memberCard_) memberCard_->hide();
    chatPage_->noticeBar()->hide();

    // Nor the last server's avatars, which are written out and let go.
    if (messageModel) messageModel->setAvatarScope(QString());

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
    emojiPicker->popUpOver(anchor);
}

void UiController::setMemberMenuExtension(std::function<void(QMenu&, quint64)> extend) {
    memberMenu_ = std::move(extend);
    if (memberCard_) memberCard_->setMenuExtension(memberMenu_);
}

void UiController::onMemberContextMenu(const QModelIndex& index, const QPoint& globalPos) {
    auto* tree = ui->usrTreeView;
    const quint64 userId = index.data(UsersTreeModel::UserIdRole).toULongLong();
    if (userId == 0 || !session_) return;

    using synapsys::ui::menuIcon;
    const QString username = index.data(UsersTreeModel::UsernameRole).toString();
    const QRect row(tree->viewport()->mapToGlobal(tree->visualRect(index).topLeft()), tree->visualRect(index).size());
    const bool self = userId == session_->user().userId();

    synapsys::ui::Menu menu;
    const QPersistentModelIndex member(index);
    menu.addAction(menuIcon(u"user"), QCoreApplication::translate("UiController", "contextAction.profile.text"),
                   [this, member, row] { if (member.isValid()) onMemberClicked(member, row); });
    if (!self && !username.isEmpty())
        menu.addAction(menuIcon(u"dm"), QCoreApplication::translate("UiController", "contextAction.sendMessage.text"),
                       [this, userId, username] { emit requestStartDm(QString::number(userId), username); });
    if (!self) synapsys::ui::notify::addDmMuteEntry(menu, QString::number(userId));
    if (session_->mayOpenMembersPage())
        menu.addAction(menuIcon(u"id"), QCoreApplication::translate("UiController", "contextAction.copyUserId.text"),
                       [userId] { QApplication::clipboard()->setText(QString::number(userId)); });

    // Add friend: hidden for a friend, for oneself and when friends are not wired.
    if (!self) synapsys::ui::friends::addEntry(menu, QString(), QString::number(userId), username, QString());

    // The server's reflexes for a member, in a section of their own.
    if (memberMenu_) memberMenu_(menu, userId);

    // Blocking last, after a line, in red; unblocking is not dangerous and stays plain.
    if (!self) {
        menu.addSeparator();
        if (synapsys::network::BlockedUsers::instance().isBlocked(userId)) {
            menu.addAction(menuIcon(u"block"), QCoreApplication::translate("UiController", "contextAction.unblockUser.text"),
                           [this, userId] { requestBlockChange(userId, false); });
        } else {
            QAction* block = menu.addAction(QCoreApplication::translate("UiController", "contextAction.blockUser.text"),
                                            [this, userId] { requestBlockChange(userId, true); });
            synapsys::ui::Menu::markDanger(block, u"block");
        }
    }

    menu.exec(globalPos);
}

void UiController::openMessageLink(const QString& href, const QString& text) {
    // A mention opens its person's card, by the pointer, wherever it was clicked.
    if (href.startsWith(QLatin1String(MessageDocument::kUserLinkScheme))) {
        const quint64 id = href.mid(int(qstrlen(MessageDocument::kUserLinkScheme))).toULongLong();
        if (id != 0) showCardFor(id, QRect(QCursor::pos(), QSize(1, 1)));
        return;
    }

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

        synapsys::ui::showNotice(mainWindow, synapsys::ui::Notice::Info,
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
        synapsys::ui::showNotice(mainWindow, synapsys::ui::Notice::Info,
            QCoreApplication::translate("UiController", "messageBox.linkRefused.title"),
            QCoreApplication::translate("UiController", "messageBox.linkRefused.body")
                .arg(synapsys::text::leftCodePoints(synapsys::text::withoutControls(href), kMaxShownAddress)));
        return;
    }

    // Mail is always asked about, and goes with only its recipients, subject
    // and text: cc and bcc would add people nobody sees in the message, and
    // attach or attachment would have some mail programs pick up a local file.
    if (scheme == QLatin1String("mailto")) {
        QUrl mail(url);
        const QUrlQuery given(url);
        QUrlQuery kept;
        for (const auto& [key, value] : given.queryItems(QUrl::FullyEncoded)) {
            const QString name = QUrl::fromPercentEncoding(key.toUtf8()).toLower();
            if ((name == QLatin1String("subject") || name == QLatin1String("body")) && !kept.hasQueryItem(name))
                kept.addQueryItem(name, value);
        }

        mail.setQuery(kept.isEmpty() ? QString() : kept.toString(QUrl::FullyEncoded), QUrl::StrictMode);

        synapsys::ui::askToConfirm(mainWindow,
            QCoreApplication::translate("UiController", "messageBox.openLink.title"),
            QCoreApplication::translate("UiController", "messageBox.openMailLink.body").arg(shownAddress(mail)),
            [mail] { QDesktopServices::openUrl(mail); });
        return;
    }

    // A link whose text is not its address is the classic disguise. So are
    // a host in letters that pass for others, a name and password before
    // the host ("bank.example@elsewhere"), and an address that is not
    // encrypted on its way. Each shows where it really goes, host first and
    // in plain ASCII, before anything opens.
    const bool masked = text.trimmed() != href && text.trimmed() != url.toDisplayString();
    const bool unclear = foreignHost(url) || !url.userInfo().isEmpty() || scheme != QLatin1String("https");
    if (masked || unclear) {
        synapsys::ui::askToConfirm(mainWindow,
            QCoreApplication::translate("UiController", "messageBox.openLink.title"),
            QCoreApplication::translate("UiController", "messageBox.openLink.body")
                .arg(url.host(QUrl::FullyEncoded), shownAddress(url)),
            [url] { QDesktopServices::openUrl(url); });
        return;
    }

    QDesktopServices::openUrl(url);
}

