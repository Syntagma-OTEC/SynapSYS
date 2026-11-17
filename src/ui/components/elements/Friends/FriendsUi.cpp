/**
 * @file FriendsUi.cpp
 * @brief Implementation of FriendsUi.h.
 * @author SashexSRB
 */

#include "FriendsUi.h"

#include "FriendAddDialog.h"
#include "FriendMenu.h"
#include "FriendPanel.h"
#include "FriendsView.h"
#include "src/controllers/UiController.h"
#include "src/controllers/friends/FriendsController.h"
#include "src/network/ContactLink.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/session/ClientSession.h"
#include "src/ui/Menu.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/dialogs/ContactLinkDialog.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"
#include "src/ui/components/elements/Sidebar/MessagesList.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/pages/ChatColumns.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/utils/AvatarStore.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

using synapsys::controller::FriendsController;

namespace {
    QString uiText(const char* key) {
        return QCoreApplication::translate("FriendsUi", key);
    }

    /**
     * @class FriendConfirmDialog
     * @brief "Remove <name> from your friends?" or "Block <address>?": the words, Cancel, and the way on in red.
     */
    class FriendConfirmDialog : public QDialog {
    public:
        FriendConfirmDialog(const QString& title, const QString& body, const QString& confirmText) {
            setObjectName(QStringLiteral("friendConfirmDialog"));
            setWindowTitle(title);
            setFixedWidth(480 - 2 * 8 - 2);
            auto* v = new QVBoxLayout(this);
            v->setContentsMargins(16, 16, 16, 16);
            v->setSpacing(14);
            for (const auto& [words, name] : { std::pair{ title, "devicePopupTitle" }, std::pair{ body, "devicePopupText" } }) {
                auto* l = synapsys::ui::plainLabel(new QLabel(words, this));
                l->setObjectName(QLatin1String(name));
                l->setWordWrap(true);
                l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
                v->addWidget(l);
            }
            auto* row = new QHBoxLayout;
            row->setSpacing(8);
            row->addStretch(1);
            auto* cancel = new QPushButton(uiText("button.cancel"), this);
            cancel->setProperty("class", "secondary");
            cancel->setCursor(Qt::PointingHandCursor);
            cancel->setDefault(true);
            auto* go = new QPushButton(synapsys::ui::literalMnemonic(confirmText), this);
            go->setObjectName(QStringLiteral("devicePopupConfirm"));
            go->setProperty("class", "destructive");
            go->setCursor(Qt::PointingHandCursor);
            go->setAutoDefault(false);
            row->addWidget(cancel);
            row->addWidget(go);
            v->addLayout(row);
            connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
            connect(go, &QPushButton::clicked, this, &QDialog::accept);
        }
    };
}

namespace synapsys::ui {

FriendsUi* FriendsUi::attach(FriendsController* friends, synapsys::controller::UiController* ui, synapsys::session::ClientSession* session,
                             std::function<void()> leavePlace, std::function<QString()> homeName, QObject* parent) {
    // One at a time on the chat page: a second one (the UI harness's) takes the first one's place.
    static QPointer<FriendsUi> current;
    delete current.data();
    auto* out = new FriendsUi(friends, ui, session, parent);
    current = out;
    out->setLeavePlace(std::move(leavePlace));
    out->setHomeName(std::move(homeName));
    out->connectSignals();
    return out;
}

FriendsUi::FriendsUi(FriendsController* friends, synapsys::controller::UiController* ui, synapsys::session::ClientSession* session,
                     QObject* parent)
    : QObject(parent), friends_(friends), ui_(ui), session_(session) {}

FriendsUi::~FriendsUi() {
    friends::setMenuHooks({});

    // Its panel is the page's side panel: gone with it, unless the page went first.
    if (panel_) {
        if (page_ && page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
        panel_->deleteLater();
    }
}

friends::Look FriendsUi::lookOf(const QString& fp, const QString& userId, bool picture) const {
    friends::Look look;

    // Someone here: the member list's picture and display name.
    if (fp.isEmpty()) {
        UsersTreeModel* members = ui_ ? ui_->getUsersTreeModel() : nullptr;
        if (!members) return look;
        const quint64 id = userId.toULongLong();
        if (picture) look.picture = members->avatarOf(id);
        const QString shown = members->shownNameOf(id);
        if (shown != members->usernameOf(id)) look.displayName = shown;
        return look;
    }

    // A linked server's person: what their server said of them (17g-3), their picture kept under its hash.
    const auto& peers = synapsys::network::PlexusPeersStore::instance();
    const auto server = peers.byFingerprint(fp);
    if (!server) return look;
    const auto profile = peers.profileOf(synapsys::network::peer::remoteKey(server->tag, userId));
    look.displayName = profile.displayName;
    if (picture && !profile.avatarHash.isEmpty()) {
        look.picture = synapsys::utils::AvatarStore::instance().get(profile.avatarHash);
        if (!look.picture.isEmpty()) look.pictureKey = plexus::pictureKey(profile.avatarHash);
    }
    return look;
}

void FriendsUi::connectSignals() {
    ChatPage* page = ui_->chatPage();
    page_ = page;
    FriendsView* view = page->friendsView();
    FriendsList* list = view->list();

    panel_ = new FriendPanel(page);
    page->addSidePanel(panel_);
    view->setLookSource([this](const QString& fp, const QString& userId) { return lookOf(fp, userId); });

    // Sorting and searching need only the names: no picture is read for a row that is not painted.
    view->setNameSource([this](const QString& fp, const QString& userId) { return lookOf(fp, userId, false).displayName; });

    // The Messages list's row opens the page; it is marked while the page is open.
    connect(page->messagesList(), &MessagesList::friendsClicked, this, [this] { open(); });
    connect(page, &ChatPage::friendsShownChanged, this, [this, page](bool shown) {
        page->messagesList()->setFriendsChosen(shown);
        if (!shown && panel_ && page->sidePanel() == panel_) page->setSidePanel(nullptr);
        if (shown) refresh();
    });

    // The header's tabs and Add friend.
    connect(page->channelBar(), &ChannelBar::friendTabClicked, this, [view, this](int tab) {
        view->setTab(static_cast<FriendsView::Tab>(std::clamp(tab, 0, 2)));
        refreshPanel();
    });
    connect(page->channelBar(), &ChannelBar::addFriendClicked, this, [this] { openAdd(); });

    // The rows.
    connect(list, &FriendsList::friendSelected, this, [this](const QString& fp, const QString& userId) { select(fp, userId, true); });
    connect(list, &FriendsList::messageRequested, this, [this](const QString& fp, const QString& userId) {
        if (friends_) friends_->openConversation(fp, userId);
    });
    connect(list, &FriendsList::moreRequested, this, &FriendsUi::showFriendMenu);
    connect(list, &FriendsList::acceptRequested, this, [this](const QString& fp, const QString& userId) {
        if (friends_) friends_->accept(fp, userId);
    });
    connect(list, &FriendsList::ignoreRequested, this, [this](const QString& fp, const QString& userId) {
        if (friends_) friends_->ignore(fp, userId);
    });
    connect(list, &FriendsList::cancelRequested, this, [this](const QString& fp, const QString& userId) {
        if (friends_) friends_->cancelRequest(fp, userId);
    });
    connect(list, &FriendsList::blockRequested, this, [this](const QString& fp, const QString& userId) { confirm(fp, userId, true); });

    // The panel.
    connect(panel_, &FriendPanel::nicknameChanged, this, [this](const QString& fp, const QString& userId, const QString& nickname) {
        if (friends_) friends_->setNickname(fp, userId, nickname);
    });
    connect(panel_, &FriendPanel::shareMyStatusChanged, this, [this](const QString& fp, const QString& userId, bool share) {
        if (friends_) friends_->setShareMyStatus(fp, userId, share);
    });
    connect(panel_, &FriendPanel::compareClicked, this, [this](const QString& fp, const QString& userId) {
        if (friends_) friends_->compareSafetyWords(fp, userId);
    });
    connect(panel_, &FriendPanel::removeClicked, this, [this](const QString& fp, const QString& userId) { confirm(fp, userId, false); });
    connect(panel_, &FriendPanel::blockClicked, this, [this](const QString& fp, const QString& userId) { confirm(fp, userId, true); });

    // The controller's news; the linked servers' names and pictures as they come.
    if (friends_) {
        connect(friends_, &FriendsController::changed, this, &FriendsUi::refresh);
        connect(friends_, &FriendsController::requestDone, this, &FriendsUi::onRequestDone);
    }
    connect(&synapsys::network::PlexusPeersStore::instance(), &synapsys::network::PlexusPeersStore::namesChanged, this, &FriendsUi::refresh);
    connect(&synapsys::network::PlexusPeersStore::instance(), &synapsys::network::PlexusPeersStore::serversChanged, this, &FriendsUi::refresh);

    // People's menus: Add friend while a controller is there.
    friends::MenuHooks hooks;
    hooks.controller = friends_;
    hooks.isSelf = [session = QPointer<synapsys::session::ClientSession>(session_)](const QString& fp, const QString& userId) {
        return session && fp.isEmpty() && userId == QString::number(session->user().userId());
    };
    hooks.add = [self = QPointer<FriendsUi>(this)](const QString& fp, const QString& userId, const QString& who) {
        if (self) self->addFrom(fp, userId, who);
    };
    hooks.localUsername = [members = QPointer<UsersTreeModel>(ui_->getUsersTreeModel())](const QString& userId) {
        return members ? members->usernameOf(userId.toULongLong()) : QString();
    };
    friends::setMenuHooks(hooks);

    // A conversation's header, right-clicked: the person's menu with Add friend in it, when offered.
    connect(page->channelBar(), &ChannelBar::conversationMenuRequested, this, [this](const QPoint& at) {
        if (!session_) return;
        Menu menu(ui_->chatPage());
        if (friends::addEntryForPeer(menu, session_->currentDmPeerId(), QString())) menu.exec(at);
    });

    refresh();
}

void FriendsUi::open(int tab) {
    ChatPage* page = ui_->chatPage();
    auto* form = page->form();

    // Neither a channel nor a conversation is the open one: their lists show none chosen (as the Requests view does).
    {
        const QSignalBlocker hold(form->channelTree->selectionModel());
        form->channelTree->selectionModel()->clearCurrentIndex();
    }
    form->channelTree->clearSelection();
    form->channelTree->viewport()->update();
    {
        const QSignalBlocker hold(form->dmConversationsView->selectionModel());
        form->dmConversationsView->selectionModel()->clearCurrentIndex();
    }
    form->dmConversationsView->clearSelection();

    if (session_) {
        session_->setCurrentChannelId(0);
        session_->setCurrentDmPeerId(QString());
        session_->setCurrentNotebookId(QString());
        session_->setMyCalendarOpen(false);
    }
    if (leavePlace_) leavePlace_();
    if (tab >= 0) page->friendsView()->setTab(static_cast<FriendsView::Tab>(std::clamp(tab, 0, 2)));
    page->showFriends();
    refresh();
}

void FriendsUi::refresh() {
    ChatPage* page = ui_->chatPage();
    if (!friends_) {
        page->messagesList()->setFriendsOnline(-1);
        return;
    }

    // The Messages list's "n online" always; the page's rows only while it shows (it is refreshed when it opens), so a
    // busy server's presence changes rebuild nothing out of sight.
    page->messagesList()->setFriendsOnline(friends_->onlineCount());
    if (!page->isFriendsShown()) return;
    page->friendsView()->setHome(homeName());
    page->friendsView()->setPeople(friends_->friends(), friends_->pending());
    refreshHeader();
    refreshPanel();
}

void FriendsUi::refreshHeader() {
    ChatPage* page = ui_->chatPage();
    const FriendsView* view = page->friendsView();
    // One call each: counts as the language writes them.
    const QStringList tabs{ uiText("label.tabOnline").arg(QLocale().toString(view->onlineCount())),
                            uiText("label.tabAll").arg(QLocale().toString(view->friendCount())),
                            uiText("label.tabPending").arg(QLocale().toString(view->pendingCount())) };
    page->channelBar()->setFriends(uiText("label.friendsTitle"), tabs, static_cast<int>(view->tab()));
}

void FriendsUi::select(const QString& fp, const QString& userId, bool reveal) {
    if (!friends_) return;
    const auto f = friends_->friendOf(fp, userId);
    if (!f) return;
    ChatPage* page = ui_->chatPage();
    selected_ = f->key();
    page->friendsView()->list()->setSelectedKey(selected_);
    panel_->setFriend(*f, lookOf(fp, userId), friends_->sharedHubs(fp, userId));
    page->setSidePanel(panel_);

    // Folded beside a narrow window (800x480): over the middle, only when the person picked them.
    if (reveal && page->columns() && page->columns()->isFolded(ChatColumns::Side::Right))
        page->columns()->open(ChatColumns::Side::Right);
}

void FriendsUi::refreshPanel() {
    ChatPage* page = ui_->chatPage();
    FriendsList* list = page->friendsView()->list();

    // Pending shows no panel; elsewhere the friend selected, or the first one listed when that one went.
    if (page->friendsView()->tab() == FriendsView::Tab::Pending) {
        list->setSelectedKey(QString());
        if (page->sidePanel() == panel_) page->setSidePanel(nullptr);
        return;
    }
    QString key = selected_;
    QString first;
    bool listed = false;
    for (int i = 0; i < list->rows().size(); ++i) {
        if (list->rows()[i].kind != FriendsList::Row::Kind::Friend) continue;
        const QString k = list->keyAt(i);
        if (first.isEmpty()) first = k;
        listed = listed || k == key;
    }
    if (!listed) key = first;
    if (key.isEmpty()) {
        selected_.clear();
        list->setSelectedKey(QString());
        if (page->sidePanel() == panel_) page->setSidePanel(nullptr);
        return;
    }
    const int slash = int(key.indexOf(QLatin1Char('/')));
    select(key.left(slash), key.mid(slash + 1), false);
}

void FriendsUi::showFriendMenu(const QString& fp, const QString& userId, const QPoint& globalPos) {
    if (!friends_) return;
    const auto f = friends_->friendOf(fp, userId);
    if (!f) return;
    const QString addr = friends::address(*f);

    Menu menu(ui_->chatPage());
    if (f->reach != friends::Reach::Gone) {
        menu.addAction(menuIcon(u"dm"), uiText("action.message"), [this, fp, userId] {
            if (friends_) friends_->openConversation(fp, userId);
        });
        menu.addAction(menuIcon(u"shield"), uiText("action.compareSafetyWords"), [this, fp, userId] {
            if (friends_) friends_->compareSafetyWords(fp, userId);
        });
    }
    menu.addAction(menuIcon(u"close"), uiText("action.removeFriend"), [this, fp, userId] { confirm(fp, userId, false); });
    menu.addSeparator();
    // One call: an address holding "%2" stays an address; '&' stays itself.
    Menu::markDanger(menu.addAction(literalMnemonic(Menu::fitted(menu, uiText("action.blockAddress").arg(addr))),
                                    [this, fp, userId] { confirm(fp, userId, true); }), u"block");
    menu.exec(globalPos);
}

void FriendsUi::confirm(const QString& fp, const QString& userId, bool block) {
    if (!friends_) return;

    // Someone asking to be a friend has no friendship to end: Block is for them what it is for a friend.
    QString addr;
    if (const auto f = friends_->friendOf(fp, userId)) addr = friends::address(*f);
    else
        for (const auto& p : friends_->pending())
            if (p.fp == fp && p.userId == userId) addr = friends::address(p.username, p.alias);
    if (addr.isEmpty()) return;

    // One call each: names stay names.
    auto* dialog = block ? new FriendConfirmDialog(uiText("label.blockTitle").arg(addr), uiText("label.blockText"), uiText("button.block"))
                         : new FriendConfirmDialog(uiText("label.removeTitle").arg(addr), uiText("label.removeText"), uiText("button.removeFriend"));
    connect(dialog, &QDialog::accepted, this, [this, fp, userId, block] {
        if (!friends_) return;
        if (block) friends_->block(fp, userId);
        else friends_->remove(fp, userId);
    });
    OverlayOptions options;
    options.heading = false;
    Overlay::open(dialog, ui_->chatPage(), options);
}

void FriendsUi::openAdd(const QString& who, const QString& error) {
    if (addDialog_) {
        if (!who.isEmpty()) addDialog_->setAddress(who);
        addDialog_->showError(error);
        return;
    }

    QStringList aliases;
    for (const auto& server : synapsys::network::PlexusPeersStore::instance().linked())
        if (!server.alias.isEmpty()) aliases << server.alias;
    auto* dialog = new FriendAddDialog(homeName(), aliases);
    addDialog_ = dialog;
    if (!who.isEmpty()) dialog->setAddress(who);
    if (!error.isEmpty()) dialog->showError(error);
    connect(dialog, &FriendAddDialog::sendRequested, this, [this, dialog](const QString& typed) {
        if (!friends_) return;
        dialog->setBusy(true);
        friends_->addFriend(typed);
    });
    OverlayOptions options;
    options.heading = false;
    Overlay::open(dialog, ui_->chatPage(), options);
}

void FriendsUi::onRequestDone(const QString& who, const QString& error) {
    // From the pop-up: it closes and Pending shows the request; or it stays, saying why.
    if (addDialog_ && addDialog_->busy() && addDialog_->address() == who) {
        addDialog_->setBusy(false);
        if (error.isEmpty()) {
            addDialog_->accept();
            open(static_cast<int>(FriendsView::Tab::Pending));
        } else if (error == QLatin1String("key-mismatch") && showLinkMismatch(who)) {
            addDialog_->reject();
        } else {
            addDialog_->showError(friends::requestError(error, who));
        }
        return;
    }

    // From a person's menu: nothing to say when it went; the pop-up with the reason when it did not.
    if (!sentFromMenus_.remove(who)) return;
    if (error == QLatin1String("key-mismatch") && showLinkMismatch(who)) return;
    if (!error.isEmpty()) openAdd(who, friends::requestError(error, who));
}

bool FriendsUi::showLinkMismatch(const QString& who) {
    // As opening the link shows it: the red pop-up, "This is not <name> in the link"; nothing was pinned or sent.
    const std::optional<synapsys::network::ContactLink> link = synapsys::network::ContactLink::parse(who.trimmed());
    if (!link) return false;
    auto* dialog = new ContactLinkDialog(link->username, link->authority());
    dialog->setHome(homeName());
    dialog->setState(ContactLinkDialog::State::KeyMismatch);
    OverlayOptions options;
    options.heading = false;
    Overlay::open(dialog, ui_->chatPage(), options);
    return true;
}

void FriendsUi::addFrom(const QString& fp, const QString& userId, const QString& who) {
    if (!friends_) return;

    // They asked already: Add friend is yes.
    for (const auto& p : friends_->pending())
        if (p.incoming && p.fp == fp && p.userId == userId) {
            friends_->accept(fp, userId);
            return;
        }
    sentFromMenus_.insert(who);
    friends_->addFriend(who);
}

}
