#include "MessageListController.h"

#include <algorithm>

#include <QApplication>
#include <QClipboard>
#include <QListView>
#include <QCursor>
#include <QMenu>
#include <QMouseEvent>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QTimer>

#include "src/controllers/core/UiController.h"
#include "src/media/AvatarCache.h"
#include "src/media/ExpressionCatalog.h"
#include "src/media/InlineVideo.h"
#include "src/media/PictureMovie.h"
#include "src/model/Card.h"
#include "src/model/PeerRef.h"
#include "src/platform/RevealInFolder.h"
#include "src/session/ClientSession.h"
#include "src/store/AttachmentFiles.h"
#include "src/store/AttachmentImages.h"
#include "src/store/GifFavorites.h"
#include "src/store/PersonalCalendar.h"
#include "src/store/PersonalNotes.h"
#include "src/store/SavedMessages.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/Menu.h"
#include "src/ui/chat/UiMessageDelegate.h"
#include "src/ui/chat/kinds/HubQuietRow.h"
#include "src/ui/chat/UiMessageView.h"
#include "src/ui/chat/attachments/SaveAttachment.h"
#include "src/ui/media/ImageViewerDialog.h"
#include "src/ui/pages/chat/ChatPage.h"
#include "src/ui/people/friends/FriendMenu.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/shell/OverlayMessages.h"

namespace synapsys::controller {

/** This server's rules for a bound list's message menu: what its channel's permissions, the conversation or the thread allow, and the entries' actions as the lists' requests. */
class HomeMenuRules : public MessageMenuRules {
public:
    HomeMenuRules(MessageListController* owner, DynQTextEdit* composer, std::function<quint64()> channel, bool main);

    Offers offers(const QModelIndex& index) const override;
    void addFriendEntry(QMenu& menu, const QModelIndex& index) const override;

private:
    /** @return Whether the row is this account's own message. */
    bool own(const QModelIndex& index) const;

    MessageListController* owner_;
    DynQTextEdit* composer_;            ///< Where the list's replies are written; whether one may reply.
    std::function<quint64()> channel_;  ///< Whose permissions hold in the list.
    bool main_;                         ///< The channel's own list (conversations and notebooks too).
};

}

namespace {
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

    /** @brief Points the list's hover at the message under @p pos: none over the welcome or a day's line, which share the message's row. */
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
}

namespace synapsys::controller {

MessageListController::MessageListController(UiController* ui, ChatPage* page, QMainWindow* window)
    : QObject(ui), ui_(ui), page_(page), window_(window) {}

void MessageListController::refreshPictures() {
    for (const MessageList& list : lists_)
        if (list.model) list.model->refreshProfilePictures();
}

void MessageListController::bindMessageList(UiMessageView* view, UiMessageModel* model, DynQTextEdit* composer,
                                   std::function<quint64()> channel, bool main) {
    lists_.append({ view, model, composer, channel, main, {}, nullptr,
                    std::make_shared<HomeMenuRules>(this, composer, channel, main) });
    connect(model, &UiMessageModel::picturesNeeded, this, &MessageListController::picturesNeeded);
    UiMessageDelegate* msgDelegate = wireRows(view, model, true, main);
    lists_.last().delegate = msgDelegate;

    view->setModel(model);
    view->setItemDelegate(msgDelegate);
    view->setOwnDelegate(msgDelegate);

    // The channel's composer opens the emoji picker from UiController::setupUiComponents(); any other from here.
    if (!main && composer) connect(composer, &DynQTextEdit::emojiButtonClicked, ui_, &UiController::handleEmojiButton);

    bindView(view);
}

void MessageListController::bindView(UiMessageView* view) {
    // AvatarCache decodes off the paint thread: a changed avatar repaints when it is ready.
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

    // Images arrive and animations advance off the paint path: one repaint per frame at most.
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

UiMessageDelegate* MessageListController::addListModel(UiMessageView* view, UiMessageModel* model,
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

void MessageListController::showListModel(UiMessageView* view, UiMessageModel* model) {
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

UiMessageDelegate* MessageListController::wireRows(UiMessageView* view, UiMessageModel* model, bool homeActions, bool main) {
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
        synapsys::ui::Overlay::open(new ImageViewerDialog(images, image), window_, options);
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

    // A file's card: saved where the user says, shown in its folder, never opened; a video plays in its card.
    connect(msgDelegate, &UiMessageDelegate::fileSaveRequested, this, &MessageListController::saveFileAttachment);
    connect(msgDelegate, &UiMessageDelegate::fileShowRequested, this, [msgDelegate](const QModelIndex& index, int i) {
        const auto files = index.data(UiMessageModel::FilesRole).value<QVector<synapsys::utils::MessageMarkup::FileAttachment>>();
        if (i < 0 || i >= files.size()) return;

        const QString path = synapsys::utils::AttachmentFiles::instance().statusFor(files[i], msgDelegate->isDmContext()).savedPath;
        if (!path.isEmpty()) synapsys::utils::revealInFolder(path);
    });
    connect(msgDelegate, &UiMessageDelegate::playRequested, this, &MessageListController::playFileAttachment);

    // The hover bar's thread button and Pin, as its menu has them.
    connect(msgDelegate, &UiMessageDelegate::threadRequested, this, &MessageListController::openThreadOf);
    connect(msgDelegate, &UiMessageDelegate::pinRequested, this, [this](const QModelIndex& index) {
        emit pinMessageRequested(index.data(UiMessageModel::MessageIdRole).toString(), !index.data(UiMessageModel::PinnedRole).toBool());
    });

    // Another place's rows (a hub's): edits, deletes, reactions and threads as this list's requests; its people and links are its source's.
    if (!homeActions) {
        connect(msgDelegate, &UiMessageDelegate::threadChipClicked, this, &MessageListController::threadOpenRequested);
        connect(msgDelegate, &UiMessageDelegate::editRequested, this, &MessageListController::editMessageRequested);
        connect(msgDelegate, &UiMessageDelegate::deleteRequested, this, &MessageListController::deleteMessageRequested);
        connect(msgDelegate, &UiMessageDelegate::reactionToggled, this, &MessageListController::reactionToggleRequested);
        connect(msgDelegate, &UiMessageDelegate::reactionPickerRequested, this, &MessageListController::reactionPickerRequested);
        return msgDelegate;
    }

    // An author's name or picture opens their card beside it, and so does a mention of someone.
    connect(msgDelegate, &UiMessageDelegate::authorClicked, this, [this](const QModelIndex& index, const QRect& anchor) {
        ui_->memberCards()->showMemberCard(index.data(UiMessageModel::UserIdRole).toString().toULongLong(), anchor);
    });
    connect(msgDelegate, &UiMessageDelegate::userMentionClicked, this, [this](quint64 id, const QRect& at) { ui_->memberCards()->showMemberCard(id, at); });

    // Choosing messages to delete or move together is the channel's list's alone.
    if (main) connect(msgDelegate, &UiMessageDelegate::checkToggled, this, &MessageListController::onBulkCheckToggled);

    connect(msgDelegate, &UiMessageDelegate::linkActivated, ui_, &UiController::openMessageLink);

    // A note's hover bar: Forward, and Add to calendar.
    connect(msgDelegate, &UiMessageDelegate::forwardRequested, this, [this](const QModelIndex& index) { emit forwardMessageRequested(index); });
    connect(msgDelegate, &UiMessageDelegate::calendarRequested, this, [this](const QModelIndex& index) {
        if (session_) emit noteToCalendarRequested(session_->currentNotebookId(), index.data(UiMessageModel::MessageIdRole).toString());
    });
    return msgDelegate;
}

void MessageListController::openThreadOf(const QModelIndex& index) {
    const QString thread = index.data(UiMessageModel::ThreadIdRole).toString();
    if (!thread.isEmpty()) emit threadOpenRequested(thread);
    else emit threadCreateRequested(index);
}

const MessageListController::MessageList* MessageListController::listFor(const QObject* viewOrModel) const {
    for (const MessageList& list : lists_)
        if (list.view == viewOrModel || list.model == viewOrModel) return &list;
    return nullptr;
}

void MessageListController::toggleGifFavorite(const synapsys::utils::MessageMarkup::Attachment& gif) {
    const QByteArray file = synapsys::utils::AttachmentImages::instance().fileFor(gif);
    if (file.isEmpty()) return;

    auto& favorites = synapsys::network::GifFavorites::instance();
    const QString hash = synapsys::network::GifFavorites::hashOf(file);
    if (favorites.contains(hash)) favorites.remove(hash);
    // Only one the picker may play: a canvas within its limit.
    else if (PictureMovie::decodable(file, synapsys::network::GifFavorites::kMaxCanvas))
        favorites.add(file, gif.name, QSize(gif.width, gif.height));
}

void MessageListController::setMessageMenuExtension(UiMessageView* view, std::function<void(QMenu&, const QModelIndex&)> extend) {
    for (MessageList& list : lists_)
        if (list.view == view) list.extendMenu = std::move(extend);
}

void MessageListController::onMessageContextMenu(UiMessageView* view, const QPoint& pos, const QModelIndex& row, const QPoint& shownAt) {
    const MessageList* list = listFor(view->model());
    if (!list) list = listFor(view);
    if (!list) return;

    using synapsys::ui::menuIcon;
    const auto words = [](const char* key) { return QCoreApplication::translate("UiController", key); };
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
        // The list changes under the menu's own event loop: a persistent index follows its message, or goes invalid.
        const QPersistentModelIndex held(index);
        const QString heldId = index.data(UiMessageModel::MessageIdRole).toString();

        // A note in a personal notebook: changed, pinned, copied, passed on, moved or deleted, and nothing else.
        if (list->main && session_ && !session_->currentNotebookId().isEmpty()) {
            if (index.data(UiMessageModel::DividerRole).toBool()) return;
            const bool pinned = index.data(UiMessageModel::PinnedRole).toBool();
            const QString body = index.data(UiMessageModel::BodyRole).toString();
            const QString here = session_->currentNotebookId();
            menu.addAction(menuIcon(u"edit"), words("contextAction.editNote.text"), [=]{ emit editMessageRequested(QModelIndex(held)); });
            menu.addAction(menuIcon(u"pin"), words(pinned ? "contextAction.unpinNote.text" : "contextAction.pinNote.text"),
                           [=]{ emit pinMessageRequested(heldId, !pinned); });
            if (!body.isEmpty())
                menu.addAction(menuIcon(u"copy"), words("contextAction.copyText.text"), [body]{ QApplication::clipboard()->setText(body); });
            if (mayForward_ && mayForward_(index))
                menu.addAction(menuIcon(u"fwd"), words("contextAction.forwardNote.text"), [=]{ emit forwardMessageRequested(QModelIndex(held)); });
            if (synapsys::network::PersonalCalendar::instance().isOpen())
                menu.addAction(menuIcon(u"calendar"), words("contextAction.noteToCalendar.text"), [=]{ emit noteToCalendarRequested(here, heldId); });

            // Into any other notebook.
            QVector<QPair<QString, QString>> others;
            for (const auto& n : synapsys::network::PersonalNotes::instance().notebooks())
                if (n.id != here) others.append({ n.name, n.id });
            if (!others.isEmpty()) {
                QMenu* into = menu.addMenu(menuIcon(u"move"), words("contextAction.moveNote.text"));
                for (const auto& [name, id] : std::as_const(others))
                    into->addAction(menuIcon(u"notebook"), synapsys::ui::Menu::fitted(*into, name), [=] { emit moveNoteRequested(heldId, id); });
            }

            menu.addSeparator();
            synapsys::ui::Menu::markDanger(menu.addAction(words("contextAction.deleteNote.text"), [=]{ emit deleteMessageRequested(QModelIndex(held)); }), u"del");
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
                into->addAction(synapsys::ui::Menu::fitted(*into, name), [=, id = id] { emit addToListRequested(id, where, heldId, item); });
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

        // On a reaction's chip, those who manage the channel's messages may take it off for everyone; the server checks.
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
                [this, attachment] { ImageViewerDialog::saveAs(attachment, window_); });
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
        menu.addAction(menuIcon(bulkModeActive_ ? u"close" : u"select"),
                       words(bulkModeActive_ ? "contextAction.exitSelectMode.text" : "contextAction.selectMessages.text"),
                       [this]{ setBulkSelectModeActive(!bulkModeActive_); });

        if (bulkModeActive_ && !bulkSelectedIds_.isEmpty()) {
            menu.addAction(menuIcon(u"move"), words("contextAction.moveSelected.text"), [this]{
                // The messages as selected now, whatever happens while the channel is chosen.
                const QStringList ids = bulkSelectedIds_.values();
                askForTargetChannel([this, ids](const QString& target) {
                    emit bulkMoveMessagesRequested(ids, target);
                    setBulkSelectModeActive(false);
                });
            });
            dangerous << synapsys::ui::Menu::markDanger(menu.addAction(words("contextAction.deleteSelected.text"), [this]{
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

void MessageListController::saveFileAttachment(const QModelIndex& index, int fileIndex) {
    const auto files = index.data(UiMessageModel::FilesRole).value<QVector<synapsys::utils::MessageMarkup::FileAttachment>>();
    if (fileIndex < 0 || fileIndex >= files.size()) return;

    const MessageList* list = listFor(index.model());
    if (!list) return;

    auto* delegate = static_cast<UiMessageDelegate*>(list->view->itemDelegate());
    SaveAttachment::ask(window_, files[fileIndex], delegate->isDmContext());
}

void MessageListController::playFileAttachment(const QModelIndex& index, int fileIndex) {
    const auto files = index.data(UiMessageModel::FilesRole).value<QVector<synapsys::utils::MessageMarkup::FileAttachment>>();
    const auto posters = index.data(UiMessageModel::PostersRole).value<QVector<synapsys::utils::MessageMarkup::Attachment>>();
    if (fileIndex < 0 || fileIndex >= files.size()) return;

    const MessageList* list = listFor(index.model());
    if (!list) return;

    auto* delegate = static_cast<UiMessageDelegate*>(list->view->itemDelegate());

    // Right where it is, in its card; one at a time.
    if (!inlineVideo_) {
        inlineVideo_ = new InlineVideo(window_, page_->sounds(), this);
        connect(inlineVideo_, &InlineVideo::cardShowsSound, page_, &ChatPage::setSoundInCard);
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

void MessageListController::setBulkSelectModeActive(bool active) {
    bulkModeActive_ = active;

    // Choosing messages is no time for a video in a card.
    if (active && inlineVideo_) inlineVideo_->stop();

    bulkSelectedIds_.clear();

    // The channel's list, bound first.
    const MessageList& channel = lists_.first();
    channel.delegate->setBulkModeActive(active);
    channel.delegate->setCheckedIds(&bulkSelectedIds_);
    channel.view->doItemsLayout();
    channel.view->viewport()->update();
}

bool MessageListController::eventFilter(QObject* obj, QEvent* event) {
    UiMessageView* view = nullptr;
    for (const MessageList& list : std::as_const(lists_))
        if (list.view && obj == list.view->viewport()) view = list.view;

    if (view) {
        auto* delegate = static_cast<UiMessageDelegate*>(view->itemDelegate());

        // The hovered message's bar stands partly over the row above: a click or a tooltip there is the bar's.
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

        // The hover actions light up one by one: they need the pointer's position, not just its row.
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
            if (under.isValid() && HubQuietRow::is(under)) view->viewport()->update(view->visualRect(under));
        }

        if (event->type() == QEvent::Leave) {
            const QModelIndex prev = delegate->hoveredIndex();

            // Otherwise the action bar stays drawn on the row the pointer left from.
            delegate->setHoveredIndex(QModelIndex());
            delegate->setHoveredPos(QPoint(-1, -1));

            // Just the row that lost hover, not every visible row.
            if (prev.isValid())
                view->viewport()->update(hoverArea(view, prev));
        }
    }
    return QObject::eventFilter(obj, event);
}

void MessageListController::onBulkCheckToggled(const QModelIndex& index) {
    QString msgId = index.data(UiMessageModel::MessageIdRole).toString();
    if (msgId.isEmpty()) return;

    if (bulkSelectedIds_.contains(msgId)) bulkSelectedIds_.remove(msgId);
    else bulkSelectedIds_.insert(msgId);
    lists_.first().view->viewport()->update(lists_.first().view->visualRect(index));
}

void MessageListController::askForTargetChannel(std::function<void(const QString&)> onChosen) {
    // Kept by place, not by name: two categories can hold a channel of the
    // same name, and the messages must go to the one that was picked.
    QStringList names;
    QStringList ids;
    QSet<QString> taken;

    const QStandardItemModel* channels = ui_->getChannelModel();
    for (int cat = 0; cat < channels->rowCount(); ++cat) {
        QStandardItem* category = channels->item(cat);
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

    synapsys::ui::askForItem(window_,
        QCoreApplication::translate("UiController", "label.moveToChannelTitle"),
        QCoreApplication::translate("UiController", "label.moveToChannelPrompt"),
        names, [ids, onChosen = std::move(onChosen)](int index) {
            if (index >= 0 && index < ids.size()) onChosen(ids[index]);
        });
}

// --- This server's menu rules -----------------------------------------------------------------------------------

HomeMenuRules::HomeMenuRules(MessageListController* owner, DynQTextEdit* composer, std::function<quint64()> channel, bool main)
    : owner_(owner), composer_(composer), channel_(std::move(channel)), main_(main) {}

bool HomeMenuRules::own(const QModelIndex& index) const {
    return index.data(UiMessageModel::UsernameRole).toString() == owner_->currentUsername_;
}

MessageMenuRules::Offers HomeMenuRules::offers(const QModelIndex& index) const {
    Offers o;
    const session::ClientSession* session = owner_->session_;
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

    o.forward = shown && !notice && !event && owner_->mayForward_ && owner_->mayForward_(index);

    // Into a list as an item: from a channel, never a conversation, and only lists this account adds items to.
    const QString words = index.data(UiMessageModel::ContentRole).toString();
    if (main_ && !inDm && shown && !notice && !event && channel != 0 && session && !words.trimmed().isEmpty()) {
        for (quint64 id : session->channelIds())
            if (session->channelType(id) == model::ChannelType::List && session->threadParent(id) == 0
                && session->canIn(id, model::ViewChannel) && session->canIn(id, model::CreateListItems))
                o.lists.append({ owner_->ui_->getMessageModel()->context()->nameForChannelId(id), id });
        std::sort(o.lists.begin(), o.lists.end(), [](const auto& a, const auto& b) { return a.name.localeAwareCompare(b.name) < 0; });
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
    const QString dmPeer = owner_->session_ ? owner_->session_->currentDmPeerId() : QString();
    const bool inDm = main_ && !dmPeer.isEmpty();
    if (author != 0 && author < (quint64(1) << 63))
        ui::friends::addEntry(menu, QString(), QString::number(author), index.data(UiMessageModel::UsernameRole).toString(), QString());
    else if (inDm && network::peer::isRemote(dmPeer) && network::peer::numericId(dmPeer) == author)
        ui::friends::addEntryForPeer(menu, dmPeer, QString());
}

}
