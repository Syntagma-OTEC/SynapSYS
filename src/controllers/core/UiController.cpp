#include "src/model/PeerRef.h"
#include "src/ui/base/rows/ServerIcon.h"
#include "src/ui/people/friends/FriendMenu.h"
#include "src/store/BlockedUsers.h"
#include "UiController.h"
#include "src/controllers/sources/MemberSource.h"
#include "src/store/SavedMessages.h"

#include "src/ui/notify/NotifyMenus.h"
#include "src/theme/DisplayPrefs.h"
#include "src/model/Card.h"
#include "src/ui/chat/markdown/MessageDocument.h"
#include "src/ui/channels/CreateChannelDialog.h"
#include "src/ui/media/ImageViewerDialog.h"
#include "src/ui/pages/settings/server/PrivateAccessBox.h"
#include "src/store/AttachmentFiles.h"
#include "src/store/AttachmentImages.h"
#include "src/platform/CredentialStore.h"
#include "src/platform/RevealInFolder.h"
#include "src/content/TextSanitize.h"
#include "src/media/InlineVideo.h"
#include "src/ui/chat/attachments/SaveAttachment.h"
#include "src/store/GifFavorites.h"
#include "src/media/PictureMovie.h"
#include "src/media/AvatarCache.h"
#include "src/store/AvatarStore.h"
#include "src/ui/chat/UiMessageDelegate.h"
#include "src/media/ExpressionCatalog.h"
#include "src/ui/pages/settings/server/ExpressionsSection.h"
#include "src/ui/sidebar/PresenceMenu.h"
#include "src/ui/base/widgets/NoticeBar.h"
#include "src/ui/pages/settings/server/LimitsSection.h"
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
#include "src/ui/pages/settings/server/ServerProfileSection.h"
#include "src/ui/pages/settings/server/ChannelsSection.h"
#include "src/ui/pages/settings/server/AuditLogSection.h"
#include "src/ui/pages/settings/server/PlexusSection.h"
#include "src/ui/pages/settings/server/InvitesSection.h"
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
#include <QMouseEvent>
#include <QSet>

#include <QScrollBar>
#include <QTimer>

#include "src/ui/people/UsersTreeView.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/controllers/servers/TemplateImportController.h"
#include "src/controllers/reflex/ReflexController.h"
#include "src/ui/pages/settings/server/reflexes/ReflexesSection.h"
#include "src/ui/pages/settings/server/TemplateSection.h"
#include "src/ui/base/widgets/CurrentPageStack.h"
#include "src/store/PersonalNotes.h"
#include "src/store/PersonalCalendar.h"

using synapsys::controller::UiController;
using synapsys::controller::TemplateImportController;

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

    /** This server's rules for a bound list's message menu: what its channel's permissions, the conversation or the thread allow, and the entries' actions as UiController's requests. */
    class HomeMenuRules : public MessageMenuRules {
    public:
        HomeMenuRules(UiController* ui, DynQTextEdit* composer, std::function<quint64()> channel, bool main);

        Offers offers(const QModelIndex& index) const override;
        void addFriendEntry(QMenu& menu, const QModelIndex& index) const override;

    private:
        /** @return Whether the row is this account's own message. */
        bool own(const QModelIndex& index) const;

        UiController* ui_;
        DynQTextEdit* composer_;            ///< Where the list's replies are written; whether one may reply.
        std::function<quint64()> channel_;  ///< Whose permissions hold in the list.
        bool main_;                         ///< The channel's own list (conversations and notebooks too).
    };
}

namespace {
    /**
     * @brief The smallest the window gets. On a desktop, enough for the chat with its channels beside it,
     * still half or a quarter of a 1920 × 1080 screen; a phone is smaller, and every page lays out down to 480 × 360.
     */
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    constexpr QSize kMinimumWindow(480, 360);
#else
    constexpr QSize kMinimumWindow(800, 480);
#endif

    /**
     * @brief Points the list's hover at the message under @p pos: none over the
     * welcome or a day's line, which share the row of the message under them.
     */
    /** @return A row with the part of its hover bar that stands above it: what a change to its hover repaints. */
    QRect hoverArea(QListView* view, const QModelIndex& index) {
        return view->visualRect(index).adjusted(0, -UiMessageDelegate::hoverBarReach() - 1, 0, 0);
    }

    /** @return Whether @p pos is on the hovered message's bar, which reaches above its row. */
    bool onHoverBar(QListView* view, const QPoint& pos) {
        auto* delegate = static_cast<UiMessageDelegate*>(view->itemDelegate());
        const QModelIndex hovered = delegate->hoveredIndex();
        return hovered.isValid() && delegate->hoverBarRect(view->visualRect(hovered), hovered).contains(pos);
    }

    void hoverAt(QListView* view, const QPoint& pos) {
        auto* delegate = static_cast<UiMessageDelegate*>(view->itemDelegate());

        // On the bar's half above the message, the pointer is still on the message the bar is for.
        if (onHoverBar(view, pos)) return;

        QModelIndex under = view->indexAt(pos);
        if (under.isValid() && !delegate->isOnMessage(view->visualRect(under), under, pos)) under = QModelIndex();

        const QModelIndex previous = delegate->hoveredIndex();
        if (under == previous) return;

        delegate->setHoveredIndex(under);
        if (previous.isValid()) view->viewport()->update(hoverArea(view, previous));
        if (under.isValid()) view->viewport()->update(hoverArea(view, under));
    }

    /** @brief The most of an address a question shows; the rest would only push the question out of sight. */
    constexpr qsizetype kMaxShownAddress = 1000;

    /** @brief An address as a question shows it: every character plain ASCII, nothing that breaks a line. */
    QString shownAddress(const QUrl& url) {
        return synapsys::text::leftCodePoints(synapsys::text::withoutControls(url.toString(QUrl::FullyEncoded)), kMaxShownAddress);
    }

    /**
     * @brief Whether a link's host is written in anything but plain ASCII.
     *
     * Such a host can be drawn exactly like another; in its punycode form
     * (xn--) it cannot. A host already sent as punycode counts too.
     */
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
      loginPage_(loginPage), chatPage_(chatPage), messageModel(nullptr) {
    setupUiComponents();
}

UiController::~UiController() {
    delete messageModel;
}

void UiController::bindMessageList(UiMessageView* view, UiMessageModel* model, DynQTextEdit* composer,
                                   std::function<quint64()> channel, bool main) {
    lists_.append({ view, model, composer, channel, main, {}, nullptr,
                    std::make_shared<synapsys::controller::HomeMenuRules>(this, composer, channel, main) });
    connect(model, &UiMessageModel::picturesNeeded, this, &UiController::picturesNeeded);
    UiMessageDelegate* msgDelegate = wireRows(view, model, true, main);
    lists_.last().delegate = msgDelegate;

    view->setModel(model);
    view->setItemDelegate(msgDelegate);
    view->setOwnDelegate(msgDelegate);

    // The channel's composer opens the emoji picker from setupUiComponents(); any other from here.
    if (!main && composer) connect(composer, &DynQTextEdit::emojiButtonClicked, this, &UiController::handleEmojiButton);

    bindView(view);
}

void UiController::bindView(UiMessageView* view) {
    // AvatarCache decodes off the paint thread and finishes later, so a changed
    // avatar needs this to repaint rather than waiting for an unrelated event.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady,
        view, [view](const QString&) {
            view->viewport()->update();
    });

    view->setMouseTracking(true);
    view->viewport()->setMouseTracking(true);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setSelectionMode(QAbstractItemView::NoSelection);
    view->viewport()->installEventFilter(this);
    view->setContextMenuPolicy(Qt::CustomContextMenu);

    connect(view, &QListView::customContextMenuRequested,
            this, [this, view](const QPoint& pos) { onMessageContextMenu(view, pos); });

    // Where the pointer is, not just which row: the row's welcome and day line are not the message.
    connect(view, &QListView::entered, view, [view](const QModelIndex&) {
        hoverAt(view, view->viewport()->mapFromGlobal(QCursor::pos()));
    });

    // Stars drawn on GIFs in messages follow the favourites, wherever they change.
    connect(&synapsys::network::GifFavorites::instance(), &synapsys::network::GifFavorites::changed,
            view, [view] { view->viewport()->update(); });

    // Images arrive and animations advance off the paint path; one repaint
    // per frame at most, however many of them changed in it.
    auto* imageRepaint = new QTimer(view);
    imageRepaint->setSingleShot(true);
    imageRepaint->setInterval(33);
    connect(imageRepaint, &QTimer::timeout, view, [view] { view->viewport()->update(); });
    connect(&synapsys::utils::AttachmentImages::instance(), &synapsys::utils::AttachmentImages::changed,
            imageRepaint, [imageRepaint](const QString&) { if (!imageRepaint->isActive()) imageRepaint->start(); });
    connect(&synapsys::utils::AttachmentFiles::instance(), &synapsys::utils::AttachmentFiles::changed,
            imageRepaint, [imageRepaint](const QString&) { if (!imageRepaint->isActive()) imageRepaint->start(); });

    // A new list can change how tall a message is: laid out again once, however many pictures came at a time.
    connect(&synapsys::utils::ExpressionCatalog::instance(), &synapsys::utils::ExpressionCatalog::changed,
            view, [view] { view->scheduleRelayout(); view->viewport()->update(); });

    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, view, [view] {
        view->viewport()->update();
    });
}

UiMessageDelegate* UiController::addListModel(UiMessageView* view, UiMessageModel* model,
                                              std::shared_ptr<synapsys::controller::MessageMenuRules> rules) {
    const MessageList* bound = listFor(view);
    const bool first = !bound;
    lists_.append({ view, model, bound ? bound->composer : nullptr, {}, false, {}, nullptr, std::move(rules) });
    UiMessageDelegate* rows = wireRows(view, model, false, false);
    lists_.last().delegate = rows;

    // Its rows come whole and anew: the reader stays where they were, or with the newest.
    struct Place { bool following = true; QString anchor; int offset = 0; };
    auto place = std::make_shared<Place>();
    connect(model, &QAbstractItemModel::modelAboutToBeReset, view, [view, model, place] {
        if (view->model() != model) return;
        place->following = view->followsNewest() || model->rowCount() == 0;
        const QModelIndex top = place->following ? QModelIndex() : view->indexAt(QPoint(4, 4));
        place->anchor = top.data(UiMessageModel::MessageIdRole).toString();
        place->offset = top.isValid() ? view->visualRect(top).top() : 0;
    });
    connect(model, &QAbstractItemModel::modelReset, view, [view, model, place] {
        if (view->model() != model) return;
        const int row = place->anchor.isEmpty() ? -1 : model->rowForMessageId(place->anchor);
        if (place->following || row < 0) {
            view->scrollToBottom();
            return;
        }
        view->scrollTo(model->index(row), QAbstractItemView::PositionAtTop);
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->value() - place->offset);
    });
    connect(model, &QAbstractItemModel::rowsAboutToBeInserted, view, [view, model, place] {
        if (view->model() == model) place->following = view->followsNewest();
    });
    connect(model, &QAbstractItemModel::rowsInserted, view, [view, model, place] {
        if (view->model() == model && place->following) view->scrollToBottom();
    });

    // A list of its own (a hub thread's replies): shown at once, behaving as every list.
    if (first) {
        view->setModel(model);
        view->setItemDelegate(rows);
        view->setOwnDelegate(rows);
        bindView(view);
    }
    return rows;
}

void UiController::showListModel(UiMessageView* view, UiMessageModel* model) {
    if (!model)
        if (const MessageList* own = listFor(view)) model = own->model;
    if (!model || view->model() == model) return;
    // A video or sound playing in a card belongs to the rows that go.
    if (inlineVideo_) inlineVideo_->stop();
    for (const MessageList& list : std::as_const(lists_)) {
        if (list.view != view || list.model != model) continue;
        // The row under the pointer was the other model's.
        if (auto* shown = qobject_cast<UiMessageDelegate*>(view->itemDelegate())) shown->setHoveredIndex(QModelIndex());
        view->setModel(model);
        view->setItemDelegate(list.delegate);
        view->viewport()->update();
        return;
    }
}

UiMessageDelegate* UiController::wireRows(UiMessageView* view, UiMessageModel* model, bool homeActions, bool main) {
    auto msgDelegate = new UiMessageDelegate(view);

    // Cozy or compact, as the display settings say, and at once when they change.
    using synapsys::theme::DisplayPrefs;
    msgDelegate->setCompact(DisplayPrefs::instance().density() == DisplayPrefs::Density::Compact);
    connect(&DisplayPrefs::instance(), &DisplayPrefs::densityChanged, msgDelegate, [view, msgDelegate](DisplayPrefs::Density density) {
        msgDelegate->setCompact(density == DisplayPrefs::Density::Compact);
        view->scheduleRelayout();
        view->viewport()->update();
    });

    // An animated avatar moves while it is on screen: where this list drew one, and nowhere else.
    connect(&AvatarCache::instance(), &AvatarCache::framesAdvanced, msgDelegate, [view, msgDelegate] {
        msgDelegate->repaintMoving(view, UiMessageDelegate::Motion::Avatars);
    });

    // Show and Hide on a placeholder of messages from someone blocked.
    connect(msgDelegate, &UiMessageDelegate::blockedRunToggled, model, [model](const QModelIndex& index) {
        model->toggleBlockedRun(index.row());
    });

    connect(msgDelegate, &UiMessageDelegate::gifStarToggled, this, [this](const QModelIndex& index, int image) {
        const auto images = index.data(UiMessageModel::AttachmentsRole)
                                .value<QVector<synapsys::utils::MessageMarkup::Attachment>>();
        if (image >= 0 && image < images.size()) toggleGifFavorite(images[image]);
    });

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

    // The server's emoji and stickers too, where this list drew them, a frame at most as often.
    auto* emojiRepaint = new QTimer(msgDelegate);
    emojiRepaint->setSingleShot(true);
    emojiRepaint->setInterval(33);
    connect(emojiRepaint, &QTimer::timeout, msgDelegate, [view, msgDelegate] {
        msgDelegate->repaintMoving(view, UiMessageDelegate::Motion::Emoji);
    });
    connect(&synapsys::utils::ExpressionCatalog::instance(), &synapsys::utils::ExpressionCatalog::framesAdvanced,
            emojiRepaint, [emojiRepaint] { if (!emojiRepaint->isActive()) emojiRepaint->start(); });

    // More on a hover bar opens the row's menu under the button.
    connect(msgDelegate, &UiMessageDelegate::moreRequested, this, [this, view](const QModelIndex& index, const QPoint& at) {
        onMessageContextMenu(view, view->visualRect(index).center(), index, at);
    });

    // A file's card: saved where the user says, shown in its folder once it
    // is there, never opened; a video plays in its card.
    connect(msgDelegate, &UiMessageDelegate::fileSaveRequested, this, &UiController::saveFileAttachment);
    connect(msgDelegate, &UiMessageDelegate::fileShowRequested, this, [msgDelegate](const QModelIndex& index, int i) {
        const auto files = index.data(UiMessageModel::FilesRole).value<QVector<synapsys::utils::MessageMarkup::FileAttachment>>();
        if (i < 0 || i >= files.size()) return;

        const QString path = synapsys::utils::AttachmentFiles::instance().statusFor(files[i], msgDelegate->isDmContext()).savedPath;
        if (!path.isEmpty()) synapsys::utils::revealInFolder(path);
    });
    connect(msgDelegate, &UiMessageDelegate::playRequested, this, &UiController::playFileAttachment);

    // The hover bar's thread button and Pin, as its menu has them.
    connect(msgDelegate, &UiMessageDelegate::threadRequested, this, &UiController::openThreadOf);
    connect(msgDelegate, &UiMessageDelegate::pinRequested, this, [this](const QModelIndex& index) {
        emit pinMessageRequested(index.data(UiMessageModel::MessageIdRole).toString(), !index.data(UiMessageModel::PinnedRole).toBool());
    });

    // Another place's rows (a hub's): edits, deletes, reactions and threads as this list's requests; its people and links are its source's.
    if (!homeActions) {
        connect(msgDelegate, &UiMessageDelegate::threadChipClicked, this, &UiController::threadOpenRequested);
        connect(msgDelegate, &UiMessageDelegate::editRequested, this, &UiController::editMessageRequested);
        connect(msgDelegate, &UiMessageDelegate::deleteRequested, this, &UiController::deleteMessageRequested);
        connect(msgDelegate, &UiMessageDelegate::reactionToggled, this, &UiController::reactionToggleRequested);
        connect(msgDelegate, &UiMessageDelegate::reactionPickerRequested, this, &UiController::reactionPickerRequested);
        return msgDelegate;
    }

    // An author's name or picture opens their card beside it, and so does a mention of someone.
    connect(msgDelegate, &UiMessageDelegate::authorClicked, this, [this](const QModelIndex& index, const QRect& anchor) {
        showCardFor(index.data(UiMessageModel::UserIdRole).toString().toULongLong(), anchor);
    });
    connect(msgDelegate, &UiMessageDelegate::userMentionClicked, this, &UiController::showCardFor);

    // Choosing messages to delete or move together is the channel's list's alone.
    if (main) connect(msgDelegate, &UiMessageDelegate::checkToggled, this, &UiController::onBulkCheckToggled);

    connect(msgDelegate, &UiMessageDelegate::linkActivated, this, &UiController::openMessageLink);

    // A note's hover bar: Forward, and Add to calendar.
    connect(msgDelegate, &UiMessageDelegate::forwardRequested, this, [this](const QModelIndex& index) { emit forwardMessageRequested(index); });
    connect(msgDelegate, &UiMessageDelegate::calendarRequested, this, [this](const QModelIndex& index) {
        if (session_) emit noteToCalendarRequested(session_->currentNotebookId(), index.data(UiMessageModel::MessageIdRole).toString());
    });
    return msgDelegate;
}

void UiController::openThreadOf(const QModelIndex& index) {
    const QString thread = index.data(UiMessageModel::ThreadIdRole).toString();
    if (!thread.isEmpty()) emit threadOpenRequested(thread);
    else emit threadCreateRequested(index);
}

const UiController::MessageList* UiController::listFor(const QObject* viewOrModel) const {
    for (const MessageList& list : lists_)
        if (list.view == viewOrModel || list.model == viewOrModel) return &list;
    return nullptr;
}

void UiController::setupUiComponents() {
    messageModel = new UiMessageModel(this);
    bindMessageList(ui->listMessages, messageModel, ui->inputMessage,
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
            emit requestUserManagementAction(QStringLiteral("add_role"), QString::number(userId), QString::number(roleId));
        });
        connect(memberCard_, &MemberCard::roleRemoveRequested, this, &UiController::removeRoleFromCard);
        connect(memberCard_, &MemberCard::endTimeoutRequested, this, [this](quint64 userId) {
            emit requestUserManagementAction(QStringLiteral("end_timeout"), QString::number(userId), QString());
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
        emit requestUserManagementAction(QStringLiteral("remove_role"), QString::number(userId), QString::number(roleId));
    };

    // Taking from oneself the role that lets one give roles back is asked about first:
    // nobody below can undo it.
    const bool self = static_cast<qint64>(userId) == session_->user().userId();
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
    info.userId       = static_cast<quint64>(me.userId());
    info.username     = me.username();
    info.displayName  = me.displayName();
    info.avatarBase64 = me.profilePicture();
    info.bannerHash   = me.bannerHash();
    info.bio          = me.bio();
    info.customStatus = me.customStatus();
    info.roles        = me.roles();
    info.createdAt    = me.createdAt();
    info.mark         = PresenceMenu::markFor(session_->shownPresence());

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
    connect(page, &ServerSettingsPage::requestRoleManage, this, &UiController::requestRoleManage);
    connect(page, &ServerSettingsPage::requestUserAction, this, &UiController::requestUserManagementAction);
    connect(page, &ServerSettingsPage::requestInvite, this, &UiController::requestInviteCreate);
    connect(page, &ServerSettingsPage::requestTimeout, this, &UiController::requestTimeout);
    connect(page, &ServerSettingsPage::requestInvitePause, this, &UiController::requestInvitePause);
    connect(page, &ServerSettingsPage::requestInviteResume, this, &UiController::requestInviteResume);
    connect(page, &ServerSettingsPage::requestInvitePauseState, this, &UiController::requestInvitePauseState);
    connect(page, &ServerSettingsPage::requestInviteList, this, &UiController::requestInviteList);
    connect(page, &ServerSettingsPage::requestInviteRevoke, this, &UiController::requestInviteRevoke);
    page->invites()->setMemberNames([this](quint64 id) { return messageModel->nameForUserId(id); });
    connect(page, &ServerSettingsPage::requestAuditLog, this, &UiController::requestAuditLog);
    connect(page, &ServerSettingsPage::requestPlexus, this, &UiController::requestPlexus);
    connect(page, &ServerSettingsPage::requestHub, this, &UiController::requestHub);
    connect(page, &ServerSettingsPage::requestSettings, this, &UiController::requestServerSettings);
    connect(page, &ServerSettingsPage::requestSettingUpdate, this, &UiController::requestServerSettingUpdate);
    connect(page, &ServerSettingsPage::requestServerProfileSave, this, &UiController::requestServerProfileSave);
    connect(page, &ServerSettingsPage::requestExpressionAdd, this, &UiController::requestExpressionAdd);
    connect(page, &ServerSettingsPage::requestExpressionRename, this, &UiController::requestExpressionRename);
    connect(page, &ServerSettingsPage::requestExpressionDelete, this, &UiController::requestExpressionDelete);

    page->expressions()->setUploaderNames([this](quint64 id) { return messageModel->nameForUserId(id); });

    // The Template section talks to its controller; both ends go with the page.
    if (templateImporter_) {
        TemplateSection* templates = page->templates();
        connect(templates, &TemplateSection::requestState, templateImporter_, &TemplateImportController::requestState);
        connect(templates, &TemplateSection::requestImport, templateImporter_, &TemplateImportController::importPlan);
        connect(templateImporter_, &TemplateImportController::stateReceived, templates, &TemplateSection::onState);
        connect(templateImporter_, &TemplateImportController::importFailed, templates, &TemplateSection::onImportFailed);
        connect(templateImporter_, &TemplateImportController::imported, templates, &TemplateSection::onImported);
        connect(templateImporter_, &TemplateImportController::forumsSettled, templates, &TemplateSection::onForumsSettled);
        connect(templateImporter_, &TemplateImportController::rolesPagesSettled, templates, &TemplateSection::onRolesPagesSettled);
        connect(templateImporter_, &TemplateImportController::reflexesImported, templates, &TemplateSection::onReflexesImported);
        connect(templates, &TemplateSection::requestExport, templateImporter_, &TemplateImportController::exportTemplate);
        connect(templateImporter_, &TemplateImportController::exported, templates, &TemplateSection::onExported);
        connect(templateImporter_, &TemplateImportController::exportFailed, templates, &TemplateSection::onExportFailed);
    }
    // The Reflexes section likewise: requests to its controller, answers back while the page is open.
    if (reflexController_) {
        using synapsys::controller::ReflexController;
        ReflexesSection* reflexes = page->reflexes();
        reflexes->setMemberNames([this](quint64 id) { return messageModel->nameForUserId(id); });
        reflexes->setController(reflexController_);

        // Members to test as and to look up in saved values: everyone in the roster but the banned, by name.
        reflexes->setMemberList([this] {
            QVector<QPair<QString, QString>> out;
            for (int g = 0; g < usersTreeModel->rowCount(); ++g) {
                const QStandardItem* group = usersTreeModel->item(g);
                for (int r = 0; group && r < group->rowCount(); ++r) {
                    const QStandardItem* user = group->child(r);
                    const auto status = static_cast<UsersTreeModel::UserStatus>(user->data(UsersTreeModel::StatusRole).toInt());
                    if (status == UsersTreeModel::UserStatus::Banned) continue;
                    out.append({ user->data(UsersTreeModel::ShownNameRole).toString(),
                                 QString::number(user->data(UsersTreeModel::UserIdRole).toULongLong()) });
                }
            }
            std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first.localeAwareCompare(b.first) < 0; });
            return out;
        });
        connect(reflexes, &ReflexesSection::requestList, reflexController_, &ReflexController::requestList);
        connect(reflexes, &ReflexesSection::requestReflex, reflexController_, &ReflexController::requestReflex);
        connect(reflexes, &ReflexesSection::requestSave, reflexController_,
                [this](const QString& id, const QJsonObject& definition, bool enabled, const QString& picture, bool confirmEveryone) {
                    reflexController_->save(id, definition, enabled, picture, confirmEveryone, QStringLiteral("editor"));
                });
        connect(reflexes, &ReflexesSection::requestRemove, reflexController_, &ReflexController::remove);
        connect(reflexes, &ReflexesSection::requestEnable, reflexController_, &ReflexController::setEnabled);
        connect(reflexes, &ReflexesSection::requestPauseAll, reflexController_, &ReflexController::setPausedAll);
        connect(reflexController_, &ReflexController::listReceived, reflexes, &ReflexesSection::onList);
        connect(reflexController_, &ReflexController::reflexReceived, reflexes, &ReflexesSection::onReflex);
        connect(reflexController_, &ReflexController::reflexFailed, reflexes, &ReflexesSection::onReflexFailed);
        connect(reflexController_, &ReflexController::saved, reflexes, &ReflexesSection::onSaved);
        connect(reflexController_, &ReflexController::saveFailed, reflexes, &ReflexesSection::onSaveFailed);
        connect(reflexController_, &ReflexController::removed, reflexes, &ReflexesSection::onRemoved);
        connect(reflexController_, &ReflexController::actionFailed, reflexes, &ReflexesSection::onActionFailed);
        connect(reflexController_, &ReflexController::enableRefused, reflexes, &ReflexesSection::onEnableRefused);
    }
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
        return model::channelPermissions(session_->roles(), user.roles(), session_->isOwner(), static_cast<quint64>(user.userId()), set);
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
            for (const model::Overwrite& entry : std::as_const(entries))
                ops.append(QJsonObject{ {"type", "set_permissions"}, {"kind", "channel"}, {"client_id", temp},
                                        {entry.member ? "userId" : "roleId", QString::number(entry.id)},
                                        {"allow", QString::number(entry.allow)}, {"deny", QString::number(entry.deny)} });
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

void UiController::onInviteCreated(const QString& code, const QString& expiresAt) {
    if (serverSettings_) serverSettings_->invites()->onInviteCreated(code, expiresAt);
}

void UiController::onInvitePauseReceived(const QJsonObject& state) {
    if (serverSettings_) serverSettings_->invites()->setPause(state);
}

void UiController::onInvitePauseFailed(const QString& error) {
    if (serverSettings_) serverSettings_->invites()->onPauseFailed(error);
}

void UiController::onInvitesReceived(const QJsonArray& invites) {
    if (!serverSettings_) return;
    serverSettings_->invites()->setOwnUserId(static_cast<quint64>(session_->user().userId()));
    serverSettings_->invites()->setInvites(invites);
}

void UiController::onInviteRevokeFailed(const QString& error) {
    if (serverSettings_) serverSettings_->invites()->onRevokeFailed(error);
}

void UiController::onInviteCreateFailed(const QString& error) {
    if (serverSettings_) serverSettings_->invites()->onInviteFailed(error);
}

void UiController::onAuditLogReceived(const QJsonObject& response) {
    if (serverSettings_) serverSettings_->auditLog()->onPage(response);
}

void UiController::onPlexusFrame(quint32 magic, const QJsonObject& obj) {
    if (serverSettings_) serverSettings_->plexus()->onFrame(magic, obj);
}

void UiController::onServerSettings(const QJsonObject& settings) {
    if (serverSettings_) serverSettings_->limits()->onSettings(settings);
}

void UiController::onExpressionAnswered(const QString& op, const QJsonObject& answer) {
    if (serverSettings_) serverSettings_->expressions()->onAnswer(op, answer);
}

void UiController::onServerSettingRefused(const QString& error) {
    if (serverSettings_) serverSettings_->limits()->onRefused(error);
}

void UiController::onServerProfileSaved() {
    if (serverSettings_) serverSettings_->profile()->onSaved();
}

void UiController::onServerProfileRefused(const QString& error) {
    if (serverSettings_) serverSettings_->profile()->onRefused(error);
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

    // A reflex's picture, now here, in every list that shows its posts.
    for (const MessageList& list : lists_)
        if (list.model) list.model->refreshProfilePictures();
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
    const auto status = static_cast<UsersTreeModel::UserStatus>(index.data(UsersTreeModel::StatusRole).toInt());
    info.mark   = UsersTreeModel::markFor(status);
    info.banned = status == UsersTreeModel::UserStatus::Banned;
    return info;
}

UiMessageModel* UiController::getMessageModel() const { return messageModel; }
QStandardItemModel* UiController::getChannelModel() const { return channelModel; }

void UiController::showChatUI() {
    pages_->setBase(chatPage_);

    if(!emojiPicker) {
        emojiPicker = new EmojiPicker(mainWindow);
        emojiPicker->setWindowFlags(Qt::Popup);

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
    // Only one the picker may play: a canvas within its limit.
    else if (PictureMovie::decodable(file, synapsys::network::GifFavorites::kMaxCanvas))
        favorites.add(file, gif.name, QSize(gif.width, gif.height));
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
    const bool self = userId == static_cast<quint64>(session_->user().userId());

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

void UiController::setMessageMenuExtension(UiMessageView* view, std::function<void(QMenu&, const QModelIndex&)> extend) {
    for (MessageList& list : lists_)
        if (list.view == view) list.extendMenu = std::move(extend);
}

void UiController::onMessageContextMenu(UiMessageView* view, const QPoint& pos, const QModelIndex& row, const QPoint& shownAt) {
    const MessageList* list = listFor(view->model());
    if (!list) list = listFor(view);
    if (!list) return;

    using synapsys::ui::menuIcon;
    QModelIndex index = row.isValid() ? row : view->indexAt(pos);
    // Where it opens: under the pointer, or under the button that asked for it.
    const QPoint at = shownAt.isNull() ? view->viewport()->mapToGlobal(pos) : shownAt;

    // A blocked message out of sight, or folded under its placeholder, has no menu until it is shown.
    using Blocked = UiMessageModel::Blocked;
    const int blocked = index.data(UiMessageModel::BlockedRole).toInt();
    if (blocked == static_cast<int>(Blocked::Gone) || blocked == static_cast<int>(Blocked::Folded)) return;

    // Where the list's permissions come from: the open channel, or a thread's channel.
    const quint64 channel = list->channel ? list->channel() : 0;

    synapsys::ui::Menu menu;
    // Entries that destroy something, gathered here and added last, after a line.
    QList<QAction*> dangerous;

    if (index.isValid()) {
        // The menu runs its own event loop, and the list changes under it: a
        // row number may name another message when an action fires. A
        // persistent index follows its message, and goes invalid with it
        // or with a reset, which the handlers take as nothing to act on.
        const QPersistentModelIndex held(index);
        const QString heldId = index.data(UiMessageModel::MessageIdRole).toString();

        // A note in a personal notebook: changed, pinned, copied, passed on, moved or deleted, and nothing else.
        if (list->main && session_ && !session_->currentNotebookId().isEmpty()) {
            if (index.data(UiMessageModel::DividerRole).toBool()) return;
            const bool pinned = index.data(UiMessageModel::PinnedRole).toBool();
            const QString body = index.data(UiMessageModel::BodyRole).toString();
            menu.addAction(menuIcon(u"edit"), QCoreApplication::translate("UiController", "contextAction.editNote.text"),
                           [=]{ emit editMessageRequested(QModelIndex(held)); });
            menu.addAction(menuIcon(u"pin"), QCoreApplication::translate("UiController", pinned ? "contextAction.unpinNote.text"
                                                                                                : "contextAction.pinNote.text"),
                           [=]{ emit pinMessageRequested(heldId, !pinned); });
            if (!body.isEmpty())
                menu.addAction(menuIcon(u"copy"), QCoreApplication::translate("UiController", "contextAction.copyText.text"),
                               [body]{ QApplication::clipboard()->setText(body); });
            if (mayForward_ && mayForward_(index))
                menu.addAction(menuIcon(u"fwd"), QCoreApplication::translate("UiController", "contextAction.forwardNote.text"),
                               [=]{ emit forwardMessageRequested(QModelIndex(held)); });
            if (synapsys::network::PersonalCalendar::instance().isOpen()) {
                const QString notebook = session_->currentNotebookId();
                menu.addAction(menuIcon(u"calendar"), QCoreApplication::translate("UiController", "contextAction.noteToCalendar.text"),
                               [=]{ emit noteToCalendarRequested(notebook, heldId); });
            }

            // Into any other notebook.
            const QString here = session_->currentNotebookId();
            QVector<QPair<QString, QString>> others;
            for (const auto& n : synapsys::network::PersonalNotes::instance().notebooks())
                if (n.id != here) others.append({ n.name, n.id });
            if (!others.isEmpty()) {
                QMenu* into = menu.addMenu(menuIcon(u"move"), QCoreApplication::translate("UiController", "contextAction.moveNote.text"));
                for (const auto& [name, id] : std::as_const(others))
                    into->addAction(menuIcon(u"notebook"), synapsys::ui::Menu::fitted(*into, name), [=] { emit moveNoteRequested(heldId, id); });
            }

            menu.addSeparator();
            synapsys::ui::Menu::markDanger(menu.addAction(QCoreApplication::translate("UiController", "contextAction.deleteNote.text"),
                                                          [=]{ emit deleteMessageRequested(QModelIndex(held)); }), u"del");
            menu.exec(at);
            return;
        }

        // An answer only this user sees is this device's alone: what can be done with it is its own part of the menu.
        if (index.data(UiMessageModel::PrivateRole).toBool()) {
            if (list->extendMenu) list->extendMenu(menu, index);
            if (!menu.isEmpty()) menu.exec(at);
            return;
        }

        // What the list's place offers for it (this server's rules, or a hub's), laid out the same way for both.
        MessageMenuRules* rules = list->rules.get();
        if (!rules || !rules->hasMenu(index)) return;
        const MessageMenuRules::Offers o = rules->offers(index);
        const auto words = [](const char* key) { return QCoreApplication::translate("UiController", key); };

        // What to do with it: answer, react, talk about it in a thread, pin it, change it.
        if (o.reply)
            menu.addAction(menuIcon(u"reply"), words("contextAction.replyMessage.text"), [=]{ emit replyMessageRequested(QModelIndex(held)); });
        if (o.react)
            menu.addAction(menuIcon(u"react"), words("contextAction.addReaction.text"), [=]{ if (held.isValid()) emit reactionPickerRequested(held, QRect(at, QSize(1, 1))); });

        using Thread = MessageMenuRules::Thread;
        if (o.thread != Thread::None) {
            const QString label = o.thread == Thread::Open  ? words("contextAction.openThread.text")
                                : o.thread == Thread::Start ? words("contextAction.createThread.text")
                                                            : QCoreApplication::translate("UiMessageDelegate", "tooltip.hubReplyInThread");
            menu.addAction(menuIcon(u"thread"), label, [=]{ if (held.isValid()) openThreadOf(held); });
        }

        // Passed on somewhere else, or kept to read again; a pin's notice is neither.
        if (o.forward)
            menu.addAction(menuIcon(u"fwd"), words("contextAction.forwardMessage.text"), [=]{ emit forwardMessageRequested(QModelIndex(held)); });

        // Into a list as an item: from a channel, never a conversation, and only lists this account adds items to.
        if (!o.lists.isEmpty()) {
            QMenu* into = menu.addMenu(menuIcon(u"list"), words("contextAction.addToList.text"));
            const QString where = QString::number(channel);
            const QString item = o.listWords;
            for (const auto& [name, id] : o.lists)
                into->addAction(synapsys::ui::Menu::fitted(*into, name), [=] { emit addToListRequested(id, where, heldId, item); });
        }

        if (o.save)
            menu.addAction(menuIcon(u"save"),
                synapsys::ui::withHint(words(o.saved ? "contextAction.unsaveMessage.text" : "contextAction.saveMessage.text"),
                                       words("contextAction.saveMessage.hint")),
                [=]{ emit saveMessageRequested(QModelIndex(held)); });

        // A copy into a personal notebook: any of them, or one made for it.
        if (o.notes) {
            const auto& notes = synapsys::network::PersonalNotes::instance();
            QMenu* into = menu.addMenu(menuIcon(u"notebook"), words("contextAction.saveToNotes.text"));
            for (const auto& n : notes.notebooks()) {
                const QString id = n.id;
                into->addAction(menuIcon(u"notebook"), synapsys::ui::Menu::fitted(*into, n.name), [=] { emit saveToNotesRequested(QModelIndex(held), id); });
            }
            if (!notes.notebooks().isEmpty()) into->addSeparator();
            into->addAction(menuIcon(u"plus"), words("contextAction.newNotebook.text"), [=] { emit saveToNotesRequested(QModelIndex(held), QString()); });
        }

        if (o.pin) {
            const bool pinned = o.pinned;
            menu.addAction(menuIcon(u"pin"), words(pinned ? "contextAction.unpinMessage.text" : "contextAction.pinMessage.text"),
                           [=]{ if (held.isValid()) emit pinMessageRequested(held.data(UiMessageModel::MessageIdRole).toString(), !pinned); });
        }

        if (o.edit)
            menu.addAction(menuIcon(u"edit"), words("contextAction.editMessage.text"), [=]{ if (held.isValid()) emit editMessageRequested(held); });

        // A post is changed in the dialog it was written in.
        if (o.editPost)
            menu.addAction(menuIcon(u"edit"), words("contextAction.editPost.text"), [=]{ emit postEditRequested(QModelIndex(held)); });

        // A card's words stay as they were answered on; it can be closed, and a form's answers read.
        if (o.cardAnswers)
            menu.addAction(menuIcon(u"list"), words("contextAction.formAnswers.text"), [=]{ emit cardAnswersRequested(QModelIndex(held)); });
        if (o.cardClose)
            menu.addAction(menuIcon(u"close"), words(o.poll ? "contextAction.closePoll.text" : "contextAction.closeForm.text"),
                           [=]{ emit cardCloseRequested(QModelIndex(held)); });

        // On a reaction's chip, those who manage a channel's messages may take
        // that reaction off for everyone; the server checks the same.
        auto* delegate = static_cast<UiMessageDelegate*>(view->itemDelegate());
        if (o.clearReactions) {
            const QString key = delegate->reactionKeyAt(view->visualRect(index), index, pos);
            if (!key.isEmpty())
                menu.addAction(menuIcon(u"close"), words("contextAction.removeReaction.text"), [=]{ emit reactionClearRequested(heldId, key); });
        }

        // Right-clicked on one of its images: that image's own actions.
        const int image = delegate->imageAt(view->visualRect(index), index, pos);
        if (image >= 0) {
            menu.addSeparator();
            const auto images = index.data(UiMessageModel::AttachmentsRole)
                                    .value<QVector<synapsys::utils::MessageMarkup::Attachment>>();
            const auto attachment = images.value(image);
            const bool here = !synapsys::utils::AttachmentImages::instance().fileFor(attachment).isEmpty();
            QAction* save = menu.addAction(menuIcon(u"download"), words("contextAction.saveImage.text"),
                [this, attachment] { ImageViewerDialog::saveAs(attachment, mainWindow); });
            QAction* copy = menu.addAction(menuIcon(u"image"), words("contextAction.copyImage.text"),
                [attachment] { ImageViewerDialog::copy(attachment); });

            save->setEnabled(here);
            copy->setEnabled(here);

            // A GIF someone sent can be kept, the same as one found in the picker.
            if (attachment.type == QLatin1String("gif")) {
                auto& favorites = synapsys::network::GifFavorites::instance();
                const QByteArray file = here ? synapsys::utils::AttachmentImages::instance().fileFor(attachment) : QByteArray();
                const QString hash = file.isEmpty() ? QString() : synapsys::network::GifFavorites::hashOf(file);
                const bool starred = !hash.isEmpty() && favorites.contains(hash);
                QAction* star = menu.addAction(menuIcon(u"star"),
                    words(starred ? "contextAction.unfavoriteGif.text" : "contextAction.favoriteGif.text"),
                    [this, attachment] { toggleGifFavorite(attachment); });
                star->setEnabled(!file.isEmpty() && favorites.isOpen());
            }
        }

        // Reading it again later, and taking its words, its id or its author along.
        if (o.lineBeforeCopy) menu.addSeparator();

        if (o.markUnread != 0) {
            const QString where = QString::number(o.markUnread);
            menu.addAction(menuIcon(u"unread"),
                synapsys::ui::withHint(words("contextAction.markUnread.text"), words("contextAction.markUnread.hint")),
                [=]{ emit markUnreadRequested(where, heldId); });
        }

        if (!o.copyText.isEmpty()) {
            const QString text = o.copyText;
            menu.addAction(menuIcon(u"copy"), words("contextAction.copyText.text"), [text]{ QApplication::clipboard()->setText(text); });
        }

        if (o.copyId)
            menu.addAction(menuIcon(u"id"), words("contextAction.copyMessageId.text"), [heldId]{ QApplication::clipboard()->setText(heldId); });

        if (o.profile)
            menu.addAction(menuIcon(u"user"), words("contextAction.profile.text"), [=]{ if (held.isValid()) rules->profile(held, at); });

        rules->addFriendEntry(menu, index);

        // The server's reflexes, in a section of their own.
        if (o.extend && list->extendMenu) list->extendMenu(menu, index);

        using Removal = MessageMenuRules::Removal;
        if (o.removal != Removal::None)
            dangerous << synapsys::ui::Menu::markDanger(menu.addAction(
                o.removal == Removal::Delete ? words("contextAction.deleteMessage.text")
                                             : QCoreApplication::translate("UiMessageDelegate", "tooltip.hubRemovePost"),
                [=]{ if (held.isValid()) emit deleteMessageRequested(held); }), u"del");
    }

    // Choosing several messages is a channel's (a hub's list has no channel here).
    const bool manages = list->channel && session_ && session_->canIn(channel, model::ManageMessages);
    if (manages) {
        menu.addSeparator();
        menu.addAction(menuIcon(bulkModeActive_ ? u"close" : u"select"), bulkModeActive_
                ? QCoreApplication::translate("UiController", "contextAction.exitSelectMode.text")
                : QCoreApplication::translate("UiController", "contextAction.selectMessages.text"),
            [this]{ setBulkSelectModeActive(!bulkModeActive_); });

        if (bulkModeActive_ && !bulkSelectedIds_.isEmpty()) {
            menu.addAction(menuIcon(u"move"), QCoreApplication::translate("UiController", "contextAction.moveSelected.text"), [this]{
                // The messages as selected now, whatever happens while the channel is chosen.
                const QStringList ids = bulkSelectedIds_.values();
                askForTargetChannel([this, ids](const QString& target) {
                    emit bulkMoveMessagesRequested(ids, target);
                    setBulkSelectModeActive(false);
                });
            });
            dangerous << synapsys::ui::Menu::markDanger(menu.addAction(
                QCoreApplication::translate("UiController", "contextAction.deleteSelected.text"), [this]{
                emit bulkDeleteMessagesRequested(bulkSelectedIds_.values());
                setBulkSelectModeActive(false);
            }), u"del");
        }
    }

    // Deleting goes last, after a line, in red.
    if (!dangerous.isEmpty()) {
        for (QAction* action : dangerous) menu.removeAction(action);
        menu.addSeparator();
        menu.addActions(dangerous);
    }

    if (!menu.isEmpty())
        menu.exec(at);
}

void UiController::saveFileAttachment(const QModelIndex& index, int fileIndex) {
    const auto files = index.data(UiMessageModel::FilesRole).value<QVector<synapsys::utils::MessageMarkup::FileAttachment>>();
    if (fileIndex < 0 || fileIndex >= files.size()) return;

    const MessageList* list = listFor(index.model());
    if (!list) return;

    auto* delegate = static_cast<UiMessageDelegate*>(list->view->itemDelegate());
    SaveAttachment::ask(mainWindow, files[fileIndex], delegate->isDmContext());
}

void UiController::playFileAttachment(const QModelIndex& index, int fileIndex) {
    const auto files = index.data(UiMessageModel::FilesRole).value<QVector<synapsys::utils::MessageMarkup::FileAttachment>>();
    const auto posters = index.data(UiMessageModel::PostersRole).value<QVector<synapsys::utils::MessageMarkup::Attachment>>();
    if (fileIndex < 0 || fileIndex >= files.size()) return;

    const MessageList* list = listFor(index.model());
    if (!list) return;

    auto* delegate = static_cast<UiMessageDelegate*>(list->view->itemDelegate());

    // Right where it is, in its card; one at a time.
    if (!inlineVideo_) {
        inlineVideo_ = new InlineVideo(mainWindow, chatPage_->sounds(), this);
        connect(inlineVideo_, &InlineVideo::cardShowsSound, chatPage_, &ChatPage::setSoundInCard);
    }
    if (files[fileIndex].kind == synapsys::utils::MessageMarkup::FileAttachment::Kind::Audio) {
        // Where it plays from, for its bar in the sidebar once that is left: the channel open, or none in a conversation.
        const QString channel = session_ && !delegate->isDmContext() && session_->currentChannelId() != 0
                              ? QString::number(session_->currentChannelId()) : QString();
        inlineVideo_->playSound(list->view, index, fileIndex, files[fileIndex], delegate->isDmContext(), channel);
        return;
    }
    inlineVideo_->play(list->view, index, fileIndex, files[fileIndex],
                       fileIndex < posters.size() ? posters[fileIndex] : synapsys::utils::MessageMarkup::Attachment(),
                       delegate->isDmContext());
}

void UiController::setBulkSelectModeActive(bool active) {
    bulkModeActive_ = active;

    // Choosing messages is no time for a video in a card.
    if (active && inlineVideo_) inlineVideo_->stop();

    bulkSelectedIds_.clear();

    UiMessageDelegate* delegate = lists_.first().delegate;
    delegate->setBulkModeActive(active);
    delegate->setCheckedIds(&bulkSelectedIds_);
    ui->listMessages->doItemsLayout();
    ui->listMessages->viewport()->update();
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

bool UiController::eventFilter(QObject* obj, QEvent* event) {
    UiMessageView* view = nullptr;
    for (const MessageList& list : std::as_const(lists_))
        if (list.view && obj == list.view->viewport()) view = list.view;

    if (view) {
        auto* delegate = static_cast<UiMessageDelegate*>(view->itemDelegate());

        // The hovered message's bar stands partly over the row above: a click or a tooltip there
        // is the bar's, not that row's.
        const QEvent::Type type = event->type();
        if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease || type == QEvent::MouseButtonDblClick
            || type == QEvent::ToolTip) {
            const QPoint pos = type == QEvent::ToolTip ? static_cast<QHelpEvent*>(event)->pos()
                                                       : static_cast<QMouseEvent*>(event)->pos();
            const QModelIndex hovered = delegate->hoveredIndex();
            if (onHoverBar(view, pos) && view->indexAt(pos) != hovered) {
                QStyleOptionViewItem option;
                option.rect = view->visualRect(hovered);
                option.font = view->font();
                option.widget = view;
                QAbstractItemDelegate* rows = delegate;
                if (type == QEvent::ToolTip) rows->helpEvent(static_cast<QHelpEvent*>(event), view, option, hovered);
                else if (type == QEvent::MouseButtonRelease) rows->editorEvent(event, view->model(), option, hovered);
                return true;
            }
        }

        // The hover actions light up individually, which needs the pointer's
        // position and not just which row it is over.
        if (event->type() == QEvent::MouseMove) {
            const QPoint pos = static_cast<QMouseEvent*>(event)->pos();
            delegate->setHoveredPos(pos);

            // Within a row too: from its welcome down onto its message, and back.
            hoverAt(view, pos);
            const QModelIndex hovered = delegate->hoveredIndex();

            const QModelIndex under = view->indexAt(pos);
            const bool clickable = onHoverBar(view, pos)
                || (under.isValid() && delegate->isClickableAt(view->visualRect(under), under, pos));
            view->viewport()->setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);

            // Repainted only when the pointer moves onto or off a part that lights up under it.
            if (hovered.isValid() && delegate->hoverChanged(view->visualRect(hovered), hovered, pos))
                view->viewport()->update(hoverArea(view, hovered));

            // A hub's quiet row shows its "Why?" under the pointer.
            if (under.isValid() && UiMessageDelegate::isHubQuietRow(under)) view->viewport()->update(view->visualRect(under));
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
                view->viewport()->update(hoverArea(view, prev));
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
    // Kept by place, not by name: two categories can hold a channel of the
    // same name, and the messages must go to the one that was picked.
    QStringList names;
    QStringList ids;
    QSet<QString> taken;

    for (int cat = 0; cat < channelModel->rowCount(); ++cat) {
        QStandardItem* category = channelModel->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* chItem = category->child(row);
            QString idStr = chItem->data(PersistentIdRole).toString();
            if (idStr.isEmpty() || idStr.startsWith("temp-")) continue;

            const QString label = category->text() + " / " + chItem->text();

            // The same words twice would leave the user guessing which is which.
            QString shown = label;
            for (int n = 2; taken.contains(shown); ++n) shown = label + QStringLiteral(" (%1)").arg(n);
            taken.insert(shown);
            names << shown;
            ids << idStr;
        }
    }
    if (names.isEmpty()) return;

    synapsys::ui::askForItem(mainWindow,
        QCoreApplication::translate("UiController", "label.moveToChannelTitle"),
        QCoreApplication::translate("UiController", "label.moveToChannelPrompt"),
        names, [ids, onChosen = std::move(onChosen)](int index) {
            if (index >= 0 && index < ids.size()) onChosen(ids[index]);
        });
}
// --- This server's menu rules -----------------------------------------------------------------------------------

namespace synapsys::controller {

HomeMenuRules::HomeMenuRules(UiController* ui, DynQTextEdit* composer, std::function<quint64()> channel, bool main)
    : ui_(ui), composer_(composer), channel_(std::move(channel)), main_(main) {}

bool HomeMenuRules::own(const QModelIndex& index) const {
    return index.data(UiMessageModel::UsernameRole).toString() == ui_->currentUsername_;
}

MessageMenuRules::Offers HomeMenuRules::offers(const QModelIndex& index) const {
    Offers o;
    const session::ClientSession* session = ui_->session_;
    const quint64 channel = channel_ ? channel_() : 0;
    const bool isOwn = own(index);

    // Other people's messages go only where the server lets this account manage them;
    // a post, where it may manage its kind of content.
    const bool isItem = index.data(UiMessageModel::PostTitleRole).isValid();
    const quint64 moderates = isItem && session ? model::managePermission(session->channelType(channel)) : 0;
    const bool manages = session && (moderates != 0 ? session->canIn(channel, static_cast<model::Permission>(moderates))
                                                    : session->canIn(channel, model::ManageMessages));
    const bool deleted = index.data(UiMessageModel::DeletedRole).toBool();
    const bool divider = index.data(UiMessageModel::DividerRole).toBool();
    // A conversation's own events are this device's, and not anyone's to delete.
    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    const bool event = messageId.startsWith(QStringLiteral("divider-"));
    const bool inDm = main_ && session && !session->currentDmPeerId().isEmpty();
    const bool notice = !index.data(UiMessageModel::NoticeTargetRole).toString().isEmpty();
    const bool shown = !deleted && !divider;

    o.reply = shown && composer_ && composer_->isEnabled() && composer_->isVisible();
    o.react = shown;

    // A conversation branching off it, in a channel's own list: opened if there is one, started if there may be.
    if (main_ && !inDm && shown && !notice && channel != 0) {
        if (!index.data(UiMessageModel::ThreadIdRole).toString().isEmpty())
            o.thread = Thread::Open;
        else if (session && session->canIn(channel, model::SendMessages) && model::holdsMessages(session->channelType(channel)))
            o.thread = Thread::Start;
    }

    o.forward = shown && !notice && !event && ui_->mayForward_ && ui_->mayForward_(index);

    // Into a list as an item: from a channel, never a conversation, and only lists this account adds items to.
    const QString words = index.data(UiMessageModel::ContentRole).toString();
    if (main_ && !inDm && shown && !notice && !event && channel != 0 && session && !words.trimmed().isEmpty()) {
        for (quint64 id : session->channelIds())
            if (session->channelType(id) == model::ChannelType::List && session->threadParent(id) == 0
                && session->canIn(id, model::ViewChannel) && session->canIn(id, model::CreateListItems))
                o.lists.append({ ui_->getMessageModel()->nameForChannelId(id), id });
        std::sort(o.lists.begin(), o.lists.end(), [](const auto& a, const auto& b) { return a.first.localeAwareCompare(b.first) < 0; });
        o.listWords = words;
    }

    o.save = shown && !notice && !event && network::SavedMessages::instance().isOpen();
    o.saved = o.save && network::SavedMessages::instance().containsMessage(messageId);
    o.notes = shown && !notice && !event && network::PersonalNotes::instance().isOpen();

    // Both people in a conversation may pin; in a channel, those it allows. A
    // thread's messages are not pinned: its channel's pins are the channel's.
    o.pin = shown && main_ && (inDm || (session && session->canIn(channel, model::PinMessages)));
    o.pinned = index.data(UiMessageModel::PinnedRole).toBool();

    // A card's words stay as they were answered on; a forward stays the copy it is; a post is edited in its dialog.
    const QJsonObject card = index.data(UiMessageModel::CardRole).toJsonObject();
    const bool forward = index.data(UiMessageModel::ForwardRole).isValid();
    o.edit = shown && isOwn && card.isEmpty() && !isItem && !forward;
    o.editPost = !deleted && isOwn && isItem;
    if (!card.isEmpty() && (isOwn || manages)) {
        o.poll = card["kind"].toString() == model::cards::kPoll;
        o.cardAnswers = !o.poll;
        o.cardClose = !model::cards::isClosed(card["state"].toObject(), QDateTime::currentDateTimeUtc());
    }

    o.clearReactions = !deleted && !inDm && channel != 0 && session && session->canIn(channel, model::ManageMessages);

    // Reading it again later, and taking its words or its id along.
    const QString body = index.data(UiMessageModel::BodyRole).toString();
    const bool unreadable = !main_ || inDm || channel == 0 || deleted || divider || event || messageId.toULongLong() == 0;
    o.lineBeforeCopy = !unreadable || (!deleted && !body.isEmpty()) || manages;
    o.markUnread = unreadable ? 0 : channel;
    if (shown) o.copyText = body;
    o.copyId = manages;
    o.extend = shown;
    if (!deleted && !event && (isOwn || manages)) o.removal = Removal::Delete;
    return o;
}

void HomeMenuRules::addFriendEntry(QMenu& menu, const QModelIndex& index) const {
    // Add friend: the author, someone here, or the linked server's person of the conversation open.
    const bool deleted = index.data(UiMessageModel::DeletedRole).toBool();
    const bool divider = index.data(UiMessageModel::DividerRole).toBool();
    const bool event = index.data(UiMessageModel::MessageIdRole).toString().startsWith(QStringLiteral("divider-"));
    if (deleted || divider || event || own(index)) return;

    const quint64 author = index.data(UiMessageModel::UserIdRole).toULongLong();
    const QString dmPeer = ui_->session_ ? ui_->session_->currentDmPeerId() : QString();
    const bool inDm = main_ && !dmPeer.isEmpty();
    if (author != 0 && author < (quint64(1) << 63))
        ui::friends::addEntry(menu, QString(), QString::number(author), index.data(UiMessageModel::UsernameRole).toString(), QString());
    else if (inDm && network::peer::isRemote(dmPeer) && network::peer::numericId(dmPeer) == author)
        ui::friends::addEntryForPeer(menu, dmPeer, QString());
}

}
