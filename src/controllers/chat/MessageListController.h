/**
 * @file MessageListController.h
 * @brief Every bound list of messages: its rows, hover, menu, attachments and the requests made from it.
 * @author SashexSRB
 */
#pragma once

#include <QObject>
#include <QSet>
#include <QVector>
#include <functional>
#include <memory>

#include "src/content/MessageMarkup.h"
#include "src/controllers/sources/MessageMenuRules.h"

class ChatPage;
class DynQTextEdit;
class QMainWindow;
class QMenu;
class UiMessageDelegate;
class UiMessageModel;
class UiMessageView;

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

class HomeMenuRules;
class InlineVideo;
class UiController;

/** @brief Makes lists of messages behave alike: drawn, hovered, clicked and right-clicked the same way. */
class MessageListController : public QObject {
    Q_OBJECT
    friend class HomeMenuRules;
public:
    MessageListController(UiController* ui, ChatPage* page, QMainWindow* window);

    /** @brief The session, for permissions and the place open. */
    void setSession(session::ClientSession* session) { session_ = session; }

    /** @brief Records the logged-in account's display name. */
    void setCurrentUsername(const QString& u) { currentUsername_ = u; }

    /** @brief Makes a list of messages behave as the channel's does: drawn, hovered, clicked and right-clicked the same way. */
    void bindMessageList(UiMessageView* view, UiMessageModel* model, DynQTextEdit* composer,
                         std::function<quint64()> channel, bool main = false);

    /** Another model for a bound list (a hub channel's posts on the channel's list), or the model of a list not bound yet (a hub thread's replies): drawn, hovered and its files handled as the channel's list; its cards, links, threads, pins and menu are its place's own. */
    UiMessageDelegate* addListModel(UiMessageView* view, UiMessageModel* model, std::shared_ptr<MessageMenuRules> rules);

    /** @brief Shows @p model (bindMessageList()'s or addListModel()'s) in @p view, with its delegate; nullptr for its own. */
    void showListModel(UiMessageView* view, UiMessageModel* model);

    /** @brief Lets something else add to a bound list's message menu. */
    void setMessageMenuExtension(UiMessageView* view, std::function<void(QMenu&, const QModelIndex&)> extend);

    /** @brief Which messages may be forwarded, as ForwardController decides; none until it says. */
    void setForwardTest(std::function<bool(const QModelIndex&)> mayForward) { mayForward_ = std::move(mayForward); }

    /** @brief Turns the message view's multi-select mode on or off. */
    void setBulkSelectModeActive(bool active);

    /** @brief A reflex's picture, now here, in every list that shows its posts. */
    void refreshPictures();

signals:
    /** @brief Pictures by hash that a list shows and has not got: reflexes' pictures. */
    void picturesNeeded(const QStringList& hashes);

    /** @brief The user asked to edit a message. */
    void editMessageRequested(const QModelIndex& index);

    /** @brief The user asked to reply to a message. */
    void replyMessageRequested(const QModelIndex& index);

    /** @brief A thread is to start from a channel's message. */
    void threadCreateRequested(const QModelIndex& index);

    /** @brief A thread is to be opened, by its id. */
    void threadOpenRequested(const QString& threadId);

    /** @brief "Close poll" or "Close form" was chosen on a card. */
    void cardCloseRequested(const QModelIndex& index);

    /** @brief "View answers" was chosen on a form. */
    void cardAnswersRequested(const QModelIndex& index);

    /** @brief "Edit post" was chosen on a post of this account's. */
    void postEditRequested(const QModelIndex& index);

    /** @brief The user asked to delete a message. */
    void deleteMessageRequested(const QModelIndex& index, bool confirm = true);

    /** @brief The user asked to pin or unpin a message. */
    void pinMessageRequested(const QString& messageId, bool pin);

    /** @brief "Save message" or "Remove from saved" was picked on a message. */
    void saveMessageRequested(const QModelIndex& index);

    /** @brief A message is to be copied into a personal notebook; an empty @p notebookId is a new one, named first. */
    void saveToNotesRequested(const QModelIndex& index, const QString& notebookId);

    /** @brief A note is to be made into an event of My calendar. */
    void noteToCalendarRequested(const QString& notebookId, const QString& noteId);

    /** @brief A note is to be moved to another notebook. */
    void moveNoteRequested(const QString& noteId, const QString& notebookId);

    /** @brief "Forward" was picked on a message. */
    void forwardMessageRequested(const QModelIndex& index);

    /** @brief A channel message is to become an item of the list @p listId: its words, and where it is, to go back to. */
    void addToListRequested(quint64 listId, const QString& channelId, const QString& messageId, const QString& words);

    /** @brief Something to react to a message with is to be chosen, from its context menu. */
    void reactionPickerRequested(const QModelIndex& index, const QRect& anchor);

    /** @brief A reaction chip of another place's list clicked: on or off. */
    void reactionToggleRequested(const QModelIndex& index, const QString& key);

    /** @brief A reaction is to be taken off a message for everyone, from its chip's context menu. */
    void reactionClearRequested(const QString& messageId, const QString& key);

    /** @brief A channel is to be unread again from a message on, from its context menu. */
    void markUnreadRequested(const QString& channelId, const QString& messageId);

    /** @brief The user asked to delete several messages at once. */
    void bulkDeleteMessagesRequested(const QStringList& messageIds);

    /** @brief The user asked to move several messages at once. */
    void bulkMoveMessagesRequested(const QStringList& messageIds, const QString& targetChannelId);

protected:
    /** @brief Watches the message views for hover and clicks on the hover bar. @return true if the event was handled here. */
    bool eventFilter(QObject* obj, QEvent* event) override;

private:
    struct MessageList {
        UiMessageView*           view = nullptr;
        UiMessageModel*          model = nullptr;
        DynQTextEdit*            composer = nullptr;
        std::function<quint64()> channel;
        bool                     main = false;
        /** @brief What else its menu offers for a message, as a forum post's replies offer "Mark as solution". */
        std::function<void(QMenu&, const QModelIndex&)> extendMenu;
        UiMessageDelegate*       delegate = nullptr;
        /** @brief What its rows' menu offers: this server's (HomeMenuRules), or another place's (addListModel()). */
        std::shared_ptr<MessageMenuRules> rules;
    };

    /** @brief A message's menu. @p shownAt: Where on screen it opens; null for at @p pos. */
    void onMessageContextMenu(UiMessageView* view, const QPoint& pos, const QModelIndex& row = {}, const QPoint& shownAt = {});

    /** @return A delegate for @p model's rows in @p view, wired as every list's; @p homeActions adds this server's cards, threads, pins and links. */
    UiMessageDelegate* wireRows(UiMessageView* view, UiMessageModel* model, bool homeActions, bool main);

    /** @brief What every bound list does whatever model it shows: hover, menu, repaints. Once per list. */
    void bindView(UiMessageView* view);

    /** @return The list whose view or model @p viewOrModel is; null for none. */
    const MessageList* listFor(const QObject* viewOrModel) const;

    /** @brief The row's thread opened, or one started from it. */
    void openThreadOf(const QModelIndex& index);

    /** @brief Stars a GIF from a message, or unstars it if it already is. */
    void toggleGifFavorite(const synapsys::utils::MessageMarkup::Attachment& gif);

    /** @brief Asks where to save a file from a message, then saves it there. */
    void saveFileAttachment(const QModelIndex& index, int fileIndex);

    /** @brief Plays a video or a sound from a message in its card, fetching it first if need be. */
    void playFileAttachment(const QModelIndex& index, int fileIndex);

    /** @brief Adds or removes one message from the multi-select set. */
    void onBulkCheckToggled(const QModelIndex& index);

    /** @brief Asks which channel to move the selected messages to. */
    void askForTargetChannel(std::function<void(const QString&)> onChosen);

    UiController* ui_;
    ChatPage* page_;
    QMainWindow* window_;
    session::ClientSession* session_ = nullptr;
    QString currentUsername_;   ///< The logged-in account's display name, for which messages are its own.
    std::function<bool(const QModelIndex&)> mayForward_;

    /** @brief Every list of messages bound, the channel's first. */
    QVector<MessageList> lists_;

    /** @brief A video playing in its message's card, in whichever list. */
    InlineVideo* inlineVideo_ = nullptr;

    /** @brief True while messages are being chosen in the message view. */
    bool bulkModeActive_ = false;

    /** @brief Messages picked while choosing messages. */
    QSet<QString> bulkSelectedIds_;
};

}
