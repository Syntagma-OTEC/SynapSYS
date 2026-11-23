/**
 * @file ReadingController.cpp
 * @brief Implementation of ReadingController.h.
 * @author SashexSRB
 */

#include "ReadingController.h"

#include "src/controllers/chat/ChannelUnreadController.h"
#include "src/controllers/chat/ComposerController.h"
#include "FavouritesController.h"
#include "src/controllers/core/UiController.h"
#include "src/store/FavouriteChannels.h"
#include "src/session/ClientSession.h"
#include "src/ui/Menu.h"
#include "src/ui/components/elements/ShortcutsSheet/ShortcutsSheet.h"
#include "src/ui/components/elements/Sidebar/ServerHeader.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/views/ChannelTreeView.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/ui/components/views/UnreadBadge.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QSet>
#include <QShortcut>
#include <QStandardItemModel>

namespace synapsys::controller {

namespace {
    QString text(const char* key) {
        return QCoreApplication::translate("ReadingController", key);
    }

    QString idOf(const QModelIndex& index) {
        const QVariant id = index.data(PersistentIdRole);
        return id.userType() == QMetaType::QString ? id.toString() : QString::number(id.toULongLong());
    }

    /** @return Whether @p id is a channel the server has numbered: not one still being made. */
    bool isNumbered(const QString& id) {
        return id.toULongLong() != 0;
    }
}

ReadingController::ReadingController(ChatPage* page, UiController* ui, ChannelUnreadController* unread,
                                     session::ClientSession* session, std::function<void(const QString&)> openChannel,
                                     QObject* parent)
    : QObject(parent),
      page_(page),
      ui_(ui),
      unread_(unread),
      session_(session),
      openChannel_(std::move(openChannel))
{
    Q_ASSERT(page_ && ui_ && unread_ && session_ && openChannel_);
    favourites_ = new FavouritesController(page_->favouritesTree(), ui_->getChannelModel(), this);
}

void ReadingController::connectSignals(ComposerController* composer) {
    // A favourite opens its channel, and shows which one is open, as the list does.
    ChannelTreeView* favouritesTree = page_->favouritesTree();
    connect(favourites_, &FavouritesController::channelChosen, this, [this](const QString& id) { openChannel_(id); });
    connect(session_, &session::ClientSession::currentChannelChanged, favouritesTree, &ChannelTreeView::setActiveChannelId);
    connect(session_, &session::ClientSession::cleared, favouritesTree, [favouritesTree] { favouritesTree->setActiveChannelId(0); });
    connect(favouritesTree, &QWidget::customContextMenuRequested, this, &ReadingController::showFavouritesMenu);

    // The list's menu, and the server header's.
    ui_->setChannelMenuLead([this](synapsys::ui::Menu& menu, const QModelIndex& index) { fillChannelMenu(menu, index); });
    ServerHeader* header = page_->serverHeader();
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header, &QWidget::customContextMenuRequested, this, &ReadingController::showServerMenu);

    // Unread again from a message: its menu, or Alt+click on it in the channel's list.
    connect(ui_, &UiController::markUnreadRequested, unread_, &ChannelUnreadController::markUnreadFrom);
    connect(page_->form()->listMessages, &UiMessageView::markUnreadClicked, this, [this](const QModelIndex& index) {
        const QString channel = openChannelId();
        const QString message = index.data(UiMessageModel::MessageIdRole).toString();
        if (!channel.isEmpty() && isNumbered(message) && !index.data(UiMessageModel::DividerRole).toBool())
            unread_->markUnreadFrom(channel, message);
    });

    // Escape that ends no reply or edit, and Escape nothing else in the page took, marks read.
    connect(composer, &ComposerController::escapeUnused, this, [this](Qt::KeyboardModifiers modifiers) {
        markRead(modifiers.testFlag(Qt::ShiftModifier));
    });
    page_->installEventFilter(this);

    // The keys, anywhere in the chat; an overlay over it holds them, as it holds Ctrl+K.
    const struct {
        QKeySequence keys;
        std::function<void()> action;
    } bindings[] = {
        { QKeySequence(Qt::ALT | Qt::Key_Up),               [this] { step(-1); } },
        { QKeySequence(Qt::ALT | Qt::Key_Down),             [this] { step(1); } },
        { QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Up),   [this] { stepUnread(-1); } },
        { QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Down), [this] { stepUnread(1); } },
        { QKeySequence(Qt::CTRL | Qt::Key_Slash),           [this] { openShortcuts(); } },
    };
    for (const auto& binding : bindings) {
        auto* shortcut = new QShortcut(binding.keys, page_);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut, &QShortcut::activated, this, binding.action);
    }
}

void ReadingController::openShortcuts() {
    if (!page_->isVisible()) return;

    // One at a time: the keys again close nothing, and open no second one.
    if (page_->window()->findChild<ShortcutsSheet*>()) return;

    synapsys::ui::OverlayOptions options;
    options.scope = synapsys::ui::Scope::App;
    options.heading = false;  // It has its own, with the filter and a close button beside it.
    auto* sheet = new ShortcutsSheet;
    synapsys::ui::Overlay::open(sheet, page_->window(), options);
    sheet->setFocus();
}

void ReadingController::step(int direction) {
    if (!session_->isAuthenticated()) return;
    const QStringList order = channelOrder();
    if (order.isEmpty()) return;

    // From the open channel; from a conversation, the first or the last.
    const qsizetype at = order.indexOf(openChannelId());
    const qsizetype next = at < 0 ? (direction > 0 ? 0 : order.size() - 1) : at + direction;
    if (next < 0 || next >= order.size()) return;
    openChannel_(order.at(next));
}

void ReadingController::stepUnread(int direction) {
    if (!session_->isAuthenticated()) return;
    const QVector<Stop> order = stops();
    const qsizetype n = order.size();
    if (n == 0) return;

    qsizetype at = -1;
    const QString open = openChannelId();
    for (qsizetype i = 0; i < n && at < 0; ++i)
        if (order.at(i).id == open) at = i;

    // Around once from the open channel, or the whole way from one end with none open:
    // the first that names this account, or else the first with anything unread.
    const qsizetype start = at >= 0 ? at : (direction > 0 ? -1 : n);
    const qsizetype count = at >= 0 ? n - 1 : n;
    qsizetype unread = -1;
    for (qsizetype k = 1; k <= count; ++k) {
        const qsizetype i = ((start + direction * k) % n + n) % n;
        const Stop& stop = order.at(i);
        if (stop.mentions > 0) {
            openChannel_(stop.id);
            return;
        }
        if (stop.unread && unread < 0) unread = i;
    }

    if (unread >= 0) openChannel_(order.at(unread).id);
}

QStringList ReadingController::channelOrder() const {
    QStringList ids;
    for (const Stop& stop : stops()) ids << stop.id;
    return ids;
}

QVector<ReadingController::Stop> ReadingController::stops() const {
    QVector<Stop> order;
    QSet<QString> seen;
    const auto add = [&](const QModelIndex& index) {
        const QString id = idOf(index);
        if (!isNumbered(id) || seen.contains(id)) return;
        seen.insert(id);
        order.append({ id, index.data(UnreadBadge::ChannelUnreadRole).toBool(),
                       index.data(UnreadBadge::ChannelMentionCountRole).toInt() });
    };

    // Favourites first, as they are shown; each channel once.
    const QAbstractItemModel* favourites = page_->favouritesTree()->model();
    if (favourites && favourites->rowCount() > 0) {
        const QModelIndex section = favourites->index(0, 0);
        for (int row = 0; row < favourites->rowCount(section); ++row) add(favourites->index(row, 0, section));
    }

    // Then the list, without the channels of a folded category, unless it is the open one.
    const QString open = openChannelId();
    const QStandardItemModel* channels = ui_->getChannelModel();
    const ChannelTreeView* tree = page_->form()->channelTree;
    for (int cat = 0; cat < channels->rowCount(); ++cat) {
        const QModelIndex category = channels->index(cat, 0);
        const bool folded = !tree->isExpanded(category);
        for (int row = 0; row < channels->rowCount(category); ++row) {
            const QModelIndex channel = channels->index(row, 0, category);
            if (!folded || idOf(channel) == open) add(channel);
        }
    }

    return order;
}

bool ReadingController::eventFilter(QObject* watched, QEvent* event) {
    // Only what reached the page itself: a key some part of it used never gets here.
    if (watched == page_ && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers modifiers = key->modifiers() & ~Qt::KeypadModifier;
        if (key->key() == Qt::Key_Escape && (modifiers == Qt::NoModifier || modifiers == Qt::ShiftModifier)) {
            markRead(modifiers == Qt::ShiftModifier);
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

void ReadingController::fillChannelMenu(synapsys::ui::Menu& menu, const QModelIndex& index) {
    fillReadingEntries(menu, index);
    if (channelMenuTail_) channelMenuTail_(menu, index);
}

void ReadingController::fillReadingEntries(synapsys::ui::Menu& menu, const QModelIndex& index) {
    using synapsys::ui::menuIcon;
    const bool category = !index.parent().isValid();
    const QStringList channels = category ? channelsOf(index) : QStringList{ idOf(index) };

    // Read: what it holds, all at once; the hint only where Escape would do the same.
    bool anyUnread = false;
    if (category) {
        for (int row = 0; row < index.model()->rowCount(index) && !anyUnread; ++row)
            anyUnread = index.model()->index(row, 0, index).data(UnreadBadge::ChannelUnreadRole).toBool();
    } else {
        anyUnread = index.data(UnreadBadge::ChannelUnreadRole).toBool();
    }
    const QString hint = !category && channels.first() == openChannelId() ? text("hint.esc") : QString();
    QAction* read = menu.addAction(menuIcon(u"read"), synapsys::ui::withHint(text("menu.markRead"), hint),
                                   this, [this, channels] { unread_->markChannelsRead(channels); });
    read->setEnabled(anyUnread);

    // A favourite: on, or off again.
    if (category) return;
    auto& favourites = network::FavouriteChannels::instance();
    const QString id = channels.first();
    const bool favourite = favourites.contains(id);
    QAction* star = menu.addAction(menuIcon(u"star"), favourite ? text("menu.removeFavourite") : text("menu.addFavourite"), this,
                                   [id, favourite] {
        auto& list = network::FavouriteChannels::instance();
        if (favourite) list.remove(id);
        else           list.add(id);
    });
    star->setEnabled(favourites.isOpen() && isNumbered(id)
                     && (favourite || favourites.ids().size() < network::FavouriteChannels::kMaxEntries));
}

void ReadingController::showFavouritesMenu(const QPoint& pos) {
    ChannelTreeView* tree = page_->favouritesTree();
    const QModelIndex index = tree->indexAt(pos);
    if (!index.isValid() || !session_->isAuthenticated()) return;

    synapsys::ui::Menu menu;
    if (index.parent().isValid()) {
        fillChannelMenu(menu, index);
    } else {
        // The section: every favourite at once.
        QAction* read = menu.addAction(synapsys::ui::menuIcon(u"read"), text("menu.markRead"), this,
                                       [this, ids = favourites_->shown()] { unread_->markChannelsRead(ids); });
        bool any = false;
        for (int row = 0; row < tree->model()->rowCount(index) && !any; ++row)
            any = tree->model()->index(row, 0, index).data(UnreadBadge::ChannelUnreadRole).toBool();
        read->setEnabled(any);
    }
    menu.exec(tree->viewport()->mapToGlobal(pos));
}

void ReadingController::showServerMenu(const QPoint& pos) {
    if (!session_->isAuthenticated()) return;

    synapsys::ui::Menu menu;
    menu.addAction(synapsys::ui::menuIcon(u"read"), synapsys::ui::withHint(text("menu.markServerRead"), text("hint.shiftEsc")),
                   this, [this] { markRead(true); });
    menu.addAction(synapsys::ui::menuIcon(u"info"), text("menu.aboutServer"), this, [this] { emit aboutServerRequested(); });
    menu.exec(page_->serverHeader()->mapToGlobal(pos));
}

void ReadingController::markRead(bool server) {
    if (!session_->isAuthenticated()) return;

    if (server) {
        unread_->markChannelsRead(allChannels());
        return;
    }

    const QString open = openChannelId();
    if (!open.isEmpty()) unread_->markChannelsRead({ open });
}

QStringList ReadingController::allChannels() const {
    QStringList ids;
    const QStandardItemModel* channels = ui_->getChannelModel();
    for (int cat = 0; cat < channels->rowCount(); ++cat) ids << channelsOf(channels->index(cat, 0));
    return ids;
}

QStringList ReadingController::channelsOf(const QModelIndex& category) const {
    QStringList ids;
    const QAbstractItemModel* model = category.model();
    if (!model) return ids;
    for (int row = 0; row < model->rowCount(category); ++row) {
        const QString id = idOf(model->index(row, 0, category));
        if (isNumbered(id)) ids << id;
    }
    return ids;
}

QString ReadingController::openChannelId() const {
    if (!session_->currentDmPeerId().isEmpty() || session_->currentChannelId() == 0) return QString();
    return QString::number(session_->currentChannelId());
}

}
