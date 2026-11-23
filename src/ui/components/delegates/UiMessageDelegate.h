/**
 * @file UiMessageDelegate.h
 * @brief Paints one chat message: avatar, username, timestamp and wrapped content.
 * @author SashexSRB
 */

#pragma once

#include "src/model/ChannelType.h"

#include <functional>
#include <optional>
#include <QDateTime>

#include <QStyledItemDelegate>
#include <QPersistentModelIndex>
#include <QTextLayout>
#include <QPoint>
#include <QCache>
#include <QFont>
#include <QHash>
#include <QSet>
#include <QRegion>
#include <QVector>
#include <memory>

#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/content/MessageMarkup.h"

/**
 * @class UiMessageDelegate
 * @brief Draws messages in the message list, with hover actions and bulk-select.
 */
class UiMessageDelegate : public QStyledItemDelegate {
    Q_OBJECT

public:
    /**
     * @brief Constructs the delegate.
     * @param parent Its owner, usually the list it draws.
     */
    explicit UiMessageDelegate(QObject* parent = nullptr);

    /** @return What "Remind them" says: itself, or how long ago they were reminded. */
    QString remindText(const QModelIndex& index) const;

    /** @brief A linked server's person as the author of a message (17g-2b): their name, then their server's badge and name@alias. */
    struct RemoteAuthor {
        QString name;      ///< Their display name, else their username ("#<userId>" while not known), drawn bold.
        QString address;   ///< name@alias, drawn after the badge.
        QString server;    ///< Their server's alias, on the badge.
        QString pictureHash; ///< Their picture's hash (17g-3); empty for their initial.
        bool hub = false;    ///< A Plexus Hub author (17g-5): the badge in the hub palette (D11); no badge for this server's people.
        QByteArray serverKey; ///< Hub: their server's key, for the badge's color.
        QString iconHash;    ///< Hub: their server's icon; empty for the letter.
        QString tag;         ///< Hub: a word after the name, as "hub admin"; empty for none.
    };

    /** @brief Where a message's author is looked up as a linked server's person (by its model number); empty for none. */
    void setRemoteAuthor(std::function<std::optional<RemoteAuthor>(quint64)> lookup) { remoteAuthor_ = std::move(lookup); }

    /** @brief Which state line a send to a linked server's person shows (17g-2b, controller::plexusui::SendLine). */
    enum class SendLineKind { None, Waiting, NotSent };

    /** @brief A message's state line: which, the server it waits for, and why it was not sent. */
    struct SendLineView {
        SendLineKind kind = SendLineKind::None;
        QString alias;     ///< Waiting: the server.
        QString error;     ///< NotSent: why, in words, for the tooltip; empty when not known.
        bool retry = true; ///< NotSent: whether Retry is offered (never one that cannot work, 17g-3).
        QString text;      ///< The words instead of the usual ones (a hub's "Waiting for <host> · 14:31", 17g-5); empty for those.
    };

    /** @return Whether a row is a hub post's quiet row ("divider-hubquiet-<seq>", 17g-5). */
    static bool isHubQuietRow(const QModelIndex& index);

    /** @brief Where a message's state line comes from (asked only for a row with a SendStateRole); empty for none. */
    void setSendLine(std::function<SendLineView(const QModelIndex&)> line) { sendLine_ = std::move(line); }

    /**
     * @brief Paints one message row.
     * @param painter The painter to draw with.
     * @param option Style options for the row.
     * @param index The message being drawn.
     */
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    /**
     * @brief The height one message row needs once its content is wrapped.
     * @param option Style options for the row.
     * @param index The message being measured.
     * @return The suggested size.
     */
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    /**
     * @brief Records who is logged in, so edit appears only on own messages.
     * @param username The logged-in account's display name.
     */
    void setCurrentUsername(const QString& username) { currentUsername_ = username; }

    /**
     * @brief Records whether the logged-in account may manage messages where it is looking.
     *
     * Decided per channel by the server and sent with the tree; set on every
     * channel switch and whenever permissions change.
     *
     * @param can true if other people's messages may be deleted here.
     */
    void setCanManageMessages(bool can) {
        if (can == canManageMessages_) return;
        canManageMessages_ = can;
        ++settingsGeneration_;   // a form's buttons say whether its answers may be read
    }

    /** @brief Whether this account may press a button only these roles may; empty roles are for anyone. */
    void setReflexPressRule(std::function<bool(const QVector<quint64>&)> mayPress) {
        mayPress_ = std::move(mayPress);
        ++settingsGeneration_;
    }

    /** @brief The roles this account holds, for what a reflex's dropdown shows as picked. */
    void setReflexHeldRoles(std::function<QVector<quint64>()> held) {
        heldRoles_ = std::move(held);
        ++settingsGeneration_;
    }

    /** @brief Whose dropdown is open: it is drawn open; empty for none. */
    void setOpenReflexMenu(const QString& messageId) { openMenu_ = messageId; }

    /**
     * @brief Records whether the logged-in account may manage the channel's own kind of content: its posts.
     * @param can true if other people's posts here are this account's to delete.
     */
    void setCanManageItems(bool can) { canManageItems_ = can; }

    /**
     * @brief Records whether the logged-in account may pin messages in the channel shown.
     *
     * Ignored in a DM, where both people may always pin.
     *
     * @param can true if the channel allows this account to pin.
     */
    void setCanPinMessages(bool can) { canPinMessages_ = can; }

    /**
     * @brief Records whether threads start from messages in the list shown: a text channel's, to one who may write.
     *
     * A message that has a thread offers it either way.
     *
     * @param can true if the hover bar offers to start one.
     */
    void setCanStartThreads(bool can) { canStartThreads_ = can; }

    /**
     * @brief Draws a forum post's thread: its opening post under its tags and title,
     *        with how many replies under it, and the reply that solved it marked.
     */
    void setForumThread(bool forum) {
        if (forum == forumMode_) return;
        forumMode_ = forum;
        ++settingsGeneration_;   // its opening post is a message under a title, not a post's card
    }

    /**
     * @brief Lays messages out compactly: no pictures, the time in a column, the name beside the first line.
     *
     * Every message shows its time and name; nothing follows on from the one above.
     * Pictures, files, previews and cards stay under the line, lined up with the text.
     */
    void setCompact(bool compact) {
        if (compact == compact_) return;
        compact_ = compact;
        ++settingsGeneration_;
        m_layoutCache.clear();   // the first lines move aside for the names
    }

    /** @brief The reply that solved the forum post shown; empty while it is open. */
    void setForumSolution(const QString& messageId) { forumSolutionId_ = messageId; }

    /** @brief Where a forum's tags get their names, by id. */
    void setForumTagNames(std::function<QString(const QString&)> names) { forumTagName_ = std::move(names); }

    /**
     * @brief A question and answer forum's post: each reply an answer in a card of its own, its
     *        votes in a column beside it, the accepted one marked as such.
     */
    void setForumAnswers(bool on) {
        if (on == forumAnswers_) return;
        forumAnswers_ = on;
        ++settingsGeneration_;
        m_layoutCache.clear();   // answers are narrower by the votes' column
    }

    /** @brief Whether the post open has a menu of what may be done to it, behind a button in its head. */
    void setForumMenu(bool shown) { forumMenu_ = shown; }

    /** @brief How its answers are ordered, said at the end of the line under the post. */
    void setAnswerOrderText(const QString& words) { answerOrder_ = words; }

    /**
     * @brief Records which row the cursor is over.
     * @param index The row being hovered.
     */
    void setHoveredIndex(const QModelIndex& index) { hoveredIndex_ = index; }

    /**
     * @brief Tells the delegate where the pointer is, for per-button hover.
     * @param pos Cursor position in viewport coordinates.
     */
    void setHoveredPos(const QPoint& pos) { hoveredPos_ = pos; }

    /**
     * @return Whether @p pos is on the message itself, and not on the welcome or
     * the day's line drawn above it in the same row.
     * @param itemRect The row, in viewport coordinates.
     * @param index The row's message.
     * @param pos The pointer, in viewport coordinates.
     */
    bool isOnMessage(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const {
        return itemRect.contains(pos) && pos.y() >= itemRect.top() + bandsAboveHeight(index);
    }

    /**
     * @brief Tells the delegate whether it is drawing a DM or a channel.
     * @param isDm true when the view is showing a direct message conversation.
     */
    void setDmContext(bool isDm) { isDmContext_ = isDm; isNotesContext_ = false; }

    /**
     * @brief The list shows a Plexus Hub channel (17g-5): posts are reacted to, and one's own edited and deleted;
     *        no replies. A waiting post ("hubwait-<opId>") can only be deleted. Threads, pins and taking others'
     *        posts down are offered per row as setHubRules() says (17g-6a).
     */
    void setHubContext(bool hub) { hubContext_ = hub; }

    /** @brief The open hub's host's name, for a file that waits for it (17g-6b). */
    void setHubHost(const QString& host) { hubHost_ = host; }

    /** @brief What a hub row offers beyond 17g-5's (17g-6a): Reply in thread, Pin or Unpin, Remove (another's post). */
    struct HubRules {
        bool thread = false;   ///< A main post: Reply in thread.
        bool pin = false;      ///< A main post, to a moderator and up.
        bool remove = false;   ///< Another's post of a lower rank, to a moderator and up.
    };

    /** @brief Where a hub row's rules come from; none offers nothing beyond 17g-5's. */
    void setHubRules(std::function<HubRules(const QModelIndex&)> rules) { hubRules_ = std::move(rules); }

    /** @brief The list shows a personal notebook: notes are edited, pinned and deleted, never replied or reacted to. */
    void setNotesContext(bool notes) { isNotesContext_ = notes; if (notes) isDmContext_ = false; }

    /** @brief Whether a note's hover bar offers Forward: only while connected to a server to forward to. */
    void setNotesForwardable(bool can) { canForwardNotes_ = can; }

    /** @brief Whether a note's hover bar offers "Add to my calendar": while My calendar is open on this device. */
    void setNotesCalendarable(bool can) { canCalendarNotes_ = can; }
    bool isNotesContext() const { return isNotesContext_; }

    /** @brief What the chip under a message that started a thread says of it. */
    struct ThreadInfo {
        QString   name;          ///< The thread's name; empty while it is not known.
        int       messages = 0;  ///< How many messages it holds.
        QDateTime lastActivity;  ///< Its newest message.
        bool      hidden = false; ///< A private thread this account is not in: only that it is there.
        QString   note{};        ///< Said after the name instead of how many messages it holds (a hub's last reply time); empty for that.
    };

    /**
     * @brief Where the chip under a thread's first message learns what to say.
     * @param provider Given the thread's id; one it does not know comes back with no name.
     */
    void setThreadInfoProvider(std::function<ThreadInfo(const QString& threadId)> provider) {
        threadInfo_ = std::move(provider);
        ++settingsGeneration_;   // a post's foot says how many have commented
    }

    /** @brief What a forward's box says of where it came from, as the controller can tell. */
    struct ForwardSource {
        QString place;          ///< "#channel", "#channel › thread", "a direct message", or "a channel" for one not seen.
        QString author;         ///< Who wrote it.
        bool    opens = false;  ///< Whether "Go to the message" leads anywhere for this account.
    };

    /**
     * @brief Where a forward's box learns what to say.
     * @param describe Given a row's UiMessageModel::ForwardRole.
     */
    void setForwardDescriber(std::function<ForwardSource(const QVariantMap&)> describe) {
        forwardDescriber_ = std::move(describe);
    }

    /**
     * @brief Which messages this account saved, for the mark beside their time.
     * @param isSaved Given a row's message id.
     */
    void setSavedTest(std::function<bool(const QString& messageId)> isSaved) { isSaved_ = std::move(isSaved); }

    /**
     * @brief The welcome over the first message, once the channel's history starts there.
     * @param channelName The channel's name; empty for none, as while older messages are still to come.
     * @param line Which of the welcome's lines it shows, from 0 to kWelcomeLines - 1.
     * @param type The channel's kind, whose glyph is in its badge.
     */
    void setWelcome(const QString& channelName, int line,
                    synapsys::model::ChannelType type = synapsys::model::ChannelType::Text);

    /** @brief How many lines the welcome picks from. */
    static constexpr int kWelcomeLines = 10;

    /**
     * @brief The height of the welcome.
     * @param font The list's font.
     * @return The height, its space below included.
     */
    static int welcomeHeight(const QFont& font);

    /**
     * @brief Paints the welcome set with setWelcome(): a badge, the channel's name and a line under it.
     * @param painter The painter.
     * @param band Where it goes, welcomeHeight() high.
     * @param font The list's font.
     */
    void paintWelcome(QPainter* painter, const QRect& band, const QFont& font) const;

    /** @return Whether the view is showing a direct message conversation. */
    bool isDmContext() const { return isDmContext_; }

    /**
     * @brief Starts or ends choosing messages: a click picks a row, and picked rows are lit.
     * @param active true while choosing.
     */
    void setBulkModeActive(bool active) { bulkModeActive_ = active; }

    /**
     * @brief Points the delegate at the set of picked messages.
     * @param checkedIds The set, owned by the caller and outliving this delegate.
     */
    void setCheckedIds(const QSet<QString>* checkedIds) { checkedIds_ = checkedIds; }

    /**
     * @brief Makes room in a video's card for it playing there, or for none.
     * @param messageId The message; empty for none.
     * @param fileIndex Which of its files.
     */
    void setInlineVideo(const QString& messageId, int fileIndex) { inlineMessage_ = messageId; inlineFile_ = fileIndex; }

    /**
     * @brief Where the video playing in a message's card goes, on screen.
     * @param itemRect The row.
     * @param index The message.
     * @return Its picture and its controls; null if none plays there, or the row is not laid out.
     */
    QRect inlineVideoRect(const QRect& itemRect, const QModelIndex& index) const;

    /** @brief What moves on its own in a row: an animated avatar, or the server's emoji and stickers. */
    enum class Motion { Avatars, Emoji };

    /**
     * @brief Repaints, in @p view, only where this delegate last drew something of @p kind that moves.
     *
     * A frame of an avatar playing anywhere in the app ticks every list; a
     * list that shows none of them has nothing to repaint.
     */
    void repaintMoving(QAbstractItemView* view, Motion kind) const;

    /**
     * @brief Which of a row's parts that light up under the pointer it is over.
     * @param itemRect The row's rectangle.
     * @param index The message.
     * @param pos The pointer, in viewport coordinates.
     * @return A number that changes when the pointer moves onto or off any of them, so a move within one repaints nothing.
     */
    quint64 hoverKey(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const;

    /**
     * @brief Whether the pointer's move changed what a row draws under it; remembers it for the next move.
     * @param itemRect The row's rectangle.
     * @param index The row under the pointer.
     * @param pos The pointer, in viewport coordinates.
     * @return true when the row is to be repainted; see hoverKey().
     */
    bool hoverChanged(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const;

    /**
     * @brief The part of the list being repainted, so rows outside it are not drawn only to be clipped away.
     * @param exposed The paint event's region; empty outside a paint event, where every row is drawn.
     */
    void setExposed(const QRegion& exposed) { exposed_ = exposed; }

    /** @brief The words it draws are in another language now: what was laid out with them is laid out again. */
    void retranslate() { ++settingsGeneration_; }

    /** @brief Draws one reaction's emoji, written or the server's, into @p box. */
    static void paintReactionEmoji(QPainter* painter, const QRect& box, const QString& key, qreal ratio);

    /**
     * @brief An SVG recoloured to @p colour, cached per size and colour.
     * @param path Resource path of the SVG.
     * @param size Edge length in logical pixels.
     * @param colour Colour to paint it in.
     * @return The recoloured pixmap.
     */
    static QPixmap tintedIcon(const QString& path, int size, const QColor& colour);

    /**
     * @brief Briefly highlights one message, after a jump to it.
     * @param messageId The message to highlight, empty to stop.
     */
    void setFlashedMessageId(const QString& messageId) { flashedMessageId_ = messageId; }

    /**
     * @brief The row the cursor is over.
     * @return Its index, so callers can repaint just the old and new rows.
     */
    QModelIndex hoveredIndex() const {return hoveredIndex_;}

    /** @return How far the hover bar reaches above its message: half its height, so it sits on the message's top edge. */
    static int hoverBarReach();

    /**
     * @return Where the hover bar of the row at @p row lies, in viewport coordinates; empty unless
     *         that row is hovered and its bar shows. Part of it lies above the row.
     */
    QRect hoverBarRect(const QRect& row, const QModelIndex& index) const;

    /**
     * @brief Draws the hovered row's bar. The list calls it after drawing its rows, so the bar
     *        lies over the row above, which is drawn first.
     * @param row The row's option, its rect the row's in viewport coordinates.
     */
    void paintHoverBar(QPainter* painter, const QStyleOptionViewItem& row, const QModelIndex& index) const;

    /**
     * @brief Whether the pointer is over something in a message that reacts to a click.
     * @param itemRect The row's rectangle.
     * @param index The message.
     * @param pos The pointer, in viewport coordinates.
     * @return true over a link, a spoiler, or one of your own checkboxes.
     */
    bool isClickableAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const;

    /**
     * @brief The reaction whose chip is under the pointer, for its context menu.
     * @param itemRect The row's rectangle.
     * @param index The message.
     * @param pos The pointer, in viewport coordinates.
     * @return Its key; empty anywhere else.
     */
    QString reactionKeyAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const;

    /**
     * @brief Which of a message's images is under the pointer.
     * @param itemRect The row's rectangle.
     * @param index The message.
     * @param pos The pointer, in viewport coordinates.
     * @return The image's index in the message, -1 if there is none.
     */
    int imageAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const;

    signals:
    /**
     * @brief The edit button was clicked.
     * @param index The message to edit.
     */
    void editRequested(const QModelIndex& index);

    /**
     * @brief The delete button was clicked.
     * @param index The message to delete.
     * @param confirm False when Shift was held: delete without asking.
     */
    void deleteRequested(const QModelIndex& index, bool confirm);

    /**
     * @brief The reply button was clicked.
     * @param index The message to reply to.
     */
    void replyRequested(const QModelIndex& index);

    /**
     * @brief The thread button was clicked: the message's thread to open, or one to start from it.
     * @param index The message.
     */
    void threadRequested(const QModelIndex& index);

    /**
     * @brief The pin button was clicked.
     * @param index The message to pin, or to unpin if PinnedRole says it is pinned.
     */
    void pinRequested(const QModelIndex& index);

    /** @brief A note's Forward was clicked in its hover bar. */
    void forwardRequested(const QModelIndex& index);

    /** @brief A note's "Add to my calendar" was clicked in its hover bar. */
    void calendarRequested(const QModelIndex& index);

    /** @brief A note's More was clicked in its hover bar: its menu, opened at @p at on screen. */
    void moreRequested(const QModelIndex& index, const QPoint& at);

    /**
     * @brief A reply's preview of its parent was clicked.
     * @param index The reply, whose ReplyRefRole names the parent.
     */
    void replyPreviewClicked(const QModelIndex& index);

    /**
     * @brief A forward's "Go to the message" was clicked.
     * @param source Its UiMessageModel::ForwardRole.
     */
    void forwardSourceClicked(const QVariantMap& source);

    /**
     * @brief "Dismiss" on an answer only this user sees was clicked.
     * @param messageId Its local id.
     */
    void privateAnswerDismissed(const QString& messageId);

    /** @brief A button under a reflex's post was pressed. */
    void reflexButtonClicked(const QString& messageId, int button);

    /** @brief A reflex's dropdown of roles was clicked: @p menu as posted, @p anchor where it is on screen. */
    void reflexMenuClicked(const QString& messageId, const QJsonObject& menu, const QRect& anchor);

    /**
     * @brief The author's name or picture was clicked: their card should open.
     * @param index The message.
     * @param anchor What was clicked, in global coordinates.
     */
    void authorClicked(const QModelIndex& index, const QRect& anchor);

    /**
     * @brief A mention of a person was clicked: their card should open.
     * @param userId Whom it mentions.
     * @param anchor Where it was clicked, in global coordinates.
     */
    void userMentionClicked(quint64 userId, const QRect& anchor);

    /**
     * @brief The notice of a pin was clicked.
     * @param messageId The message it says was pinned.
     */
    /** @brief A missed DM call's line was clicked: call back. */
    void callBackRequested();

    /** @brief Retry under a message to a linked server's person that was not sent (17g-2b). */
    void retryRequested(const QString& messageId);

    /** @brief "Why?" on a hub post's quiet row, the one shown for a post that failed its signature check (17g-5). */
    void quietWhyRequested(const QString& messageId);

    void noticeClicked(const QString& messageId);

    /**
     * @brief Show or Hide on the placeholder of messages from someone blocked was clicked.
     * @param index A row of the run.
     */
    void blockedRunToggled(const QModelIndex& index);

    /**
     * @brief The chip of the thread a message started was clicked.
     * @param threadId The thread.
     */
    void threadChipClicked(const QString& threadId);

    /**
     * @brief A poll's option was clicked: picked, or taken back.
     * @param index The poll's message.
     * @param option The option, by its place.
     */
    void pollOptionClicked(const QModelIndex& index, int option);

    /** @brief A form's "Fill in" was clicked. */
    void formFillClicked(const QModelIndex& index);

    /** @brief A form's "Answers" was clicked, by its author or a moderator. */
    void formAnswersClicked(const QModelIndex& index);

    /** @brief A post's "Comment" was clicked, and it has no comments yet: its thread is to be started. */
    void postCommentClicked(const QModelIndex& index);

    /** @brief On a post that asks: Got it, who has not, or remind them. */
    void postAckClicked(const QModelIndex& index);
    void postSeeWhoClicked(const QModelIndex& index);
    void postRemindClicked(const QModelIndex& index);

    /**
     * @brief A reaction under a message was clicked: the account's own is added or taken back.
     * @param index The message.
     * @param key What with; see expressions::isReactionKey().
     */
    void reactionToggled(const QModelIndex& index, const QString& key);

    /**
     * @brief Something to react with is to be chosen, from the hover bar or the chip after the reactions.
     * @param index The message.
     * @param anchor Where it was asked from, in global coordinates.
     */
    void reactionPickerRequested(const QModelIndex& index, const QRect& anchor);

    /**
     * @brief The author clicked one of their own task list checkboxes.
     * @param index The message.
     * @param taskIndex Which task, in order, counting from 0.
     */
    void taskToggleRequested(const QModelIndex& index, int taskIndex);

    /**
     * @brief A link in a message was clicked.
     * @param href Where it goes.
     * @param text What it says, which for a masked link is something else.
     */
    void linkActivated(const QString& href, const QString& text);

    /**
     * @brief The star on a GIF in a message was clicked, to keep it or let it go.
     * @param index The message.
     * @param attachmentIndex Which of its images.
     */
    void gifStarToggled(const QModelIndex& index, int attachmentIndex);

    /**
     * @brief An image in a message was clicked.
     * @param index The message.
     * @param attachmentIndex Which of its images.
     */
    void imageActivated(const QModelIndex& index, int attachmentIndex);

    /**
     * @brief A file or video's Save As button was clicked.
     * @param index The message.
     * @param fileIndex Which of its files.
     */
    void fileSaveRequested(const QModelIndex& index, int fileIndex);

    /**
     * @brief The Show in Folder button of a file saved in this session was clicked.
     * @param index The message.
     * @param fileIndex Which of its files.
     */
    void fileShowRequested(const QModelIndex& index, int fileIndex);

    /**
     * @brief A video's poster or a sound's button was clicked, to play it.
     * @param index The message.
     * @param fileIndex Which of its files.
     */
    void playRequested(const QModelIndex& index, int fileIndex);

    /** @brief An answer's vote button was clicked. */
    void answerVoteClicked(const QModelIndex& index);

    /** @brief The menu button in a forum post's head was clicked; @p globalRect is the button. */
    void forumMenuRequested(const QRect& globalRect);

    /** @brief How the answers are ordered was clicked; @p globalRect is where it says so. */
    void answerOrderRequested(const QRect& globalRect);

    /**
     * @brief A row was clicked while choosing messages.
     * @param index The message picked, or let go.
     */
    void checkToggled(const QModelIndex& index);

protected:
    /**
     * @brief Shows where a link goes when the pointer rests on it.
     * @param event The help event.
     * @param view The view.
     * @param option Style options for the row.
     * @param index The message.
     * @return true if a tooltip was shown.
     */
    bool helpEvent(QHelpEvent* event, QAbstractItemView* view,
                   const QStyleOptionViewItem& option, const QModelIndex& index) override;

    /**
     * @brief Handles clicks on the hover buttons, and on rows while choosing messages.
     * @param event The event being delivered.
     * @param model The model behind the view.
     * @param option Style options for the row.
     * @param index The row the event landed on.
     * @return true if the event was consumed here.
     */
    bool editorEvent(QEvent* event, QAbstractItemModel* model,
                     const QStyleOptionViewItem& option,
                     const QModelIndex& index) override;

private:
    /** @brief Display name of the logged-in account. */
    QString     currentUsername_;

    /** @brief Role of the logged-in account, lowercase. */
    bool        canManageMessages_ = false;
    std::function<bool(const QVector<quint64>&)> mayPress_;
    std::function<QVector<quint64>()> heldRoles_;
    QString openMenu_;
    bool        canManageItems_ = false;

    /** @brief Whether the channel shown allows this account to pin. */
    bool        canPinMessages_ = false;
    bool        canStartThreads_ = false;

    /** @brief The row the cursor is over. */
    QModelIndex hoveredIndex_;

    /** @brief Cursor position in viewport coordinates, for per-button hover. */
    QPoint hoveredPos_;

    /**
     * @brief The text width available for content in a row.
     *
     * Shared by sizeHint() and paint() so the two cannot disagree.
     *
     * @param rect The row's rectangle.
     * @param index The row's message: a post's text runs across its card.
     * @return The usable width in pixels.
     */
    int availableContentWidth(const QRect& rect, const QModelIndex& index) const;

    /** @return Where a message's text starts across: after the picture, or in compact after the time. */
    int textColumnX(const QRect& rect) const;

    /** @return How wide compact's time column is, in the small font. */
    int compactTimeWidth() const;

    /** @return How far the first line starts after the name in compact: the name, its badge and marks. */
    int compactLead(const QModelIndex& index, const QFont& font) const;

    /** @return Whether a compact message's first block may start beside its name: a plain paragraph. */
    static bool leadsBesideName(const QTextDocument* doc, const QModelIndex& index);

    /** @return Whether a compact message's first line sits beside its name: a laid-out lead for it. */
    bool leadsInline(const QModelIndex& index) const;

    /** @return Where the name's baseline is, in cozy or compact. */
    int headerBaseline(const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /** @return The small font of times and marks, 10 pt beside the 12 pt text at any text size. */
    static QFont smallFontFor(const QFont& font);

    /**
     * @brief The font one row's content is drawn in.
     * @param option Style options for the row.
     * @param isDeleted Whether the message is a tombstone, drawn in italics.
     * @return The font to use.
     */
    QFont contentFontFor(const QStyleOptionViewItem& option, bool isDeleted) const;

    /** @brief One message's document and what it measured at each width; defined below. */
    struct CachedLayout;

    /** @brief One message laid out at one width; defined below. */
    struct Measure;

    /**
     * @brief The cached document for a row, building it only if what it is built from changed.
     *
     * Also wraps it to @p availableWidth and lays out its card or reflex's
     * part there, unless that was done already for the row as it is.
     *
     * @param index The message being laid out.
     * @param option Style options for the row, for fonts and colours.
     * @param availableWidth The width to wrap to.
     * @return The cached layout, owned by the cache, its document wrapped to @p availableWidth.
     */
    CachedLayout* ensureContentLayout(const QModelIndex& index, const QStyleOptionViewItem& option,
                                      int availableWidth) const;

    /**
     * @brief The size messageSizeHint() worked out before for the row, if nothing it came from has changed since.
     * @return It, or an invalid size to work it out again.
     */
    QSize knownSize(const QModelIndex& index, const QStyleOptionViewItem& option, int width) const;

    /** @return Whether @p layout's document was built from what the row shows now: words, names, emoji, font and colours. */
    bool documentStands(const CachedLayout* layout, const QModelIndex& index, const QStyleOptionViewItem& option,
                        const QString& body, bool deleted) const;

    /** @return The row's cached layout if its document is wrapped to @p width now; null otherwise. Builds nothing. */
    CachedLayout* layoutAt(const QModelIndex& index, int width) const;

    /** @return The measure of @p layout at @p width; null when there is none. */
    static Measure* measureAt(CachedLayout* layout, int width);

    /**
     * @brief The fonts and colours a message is drawn with, from the row's palette.
     * @param option Style options for the row.
     * @param isDeleted Whether the message is a tombstone.
     * @return The style.
     */
    MessageDocument::Style documentStyleFor(const QStyleOptionViewItem& option, bool isDeleted) const;

    /**
     * @brief Where a row's content starts.
     * @param option Style options for the row.
     * @param index The message.
     * @return The top-left corner of the content, in viewport coordinates.
     */
    QPoint contentOrigin(const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /**
     * @brief How far a message's name and text sit below the top padding.
     *
     * Its name is placed by its capitals and its last line ends in the
     * text's descent, and a short message is as tall as its picture: so as
     * much room shows over the name as under the last line, both move down
     * by half the difference. Worked out with the row's height, in
     * messageSizeHint(); 0 for one not measured at this width yet.
     */
    int headShift(const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /**
     * @brief Paints a message without its day separator.
     * @param painter The painter.
     * @param option Style options, with the rectangle below any separator.
     * @param index The message.
     */
    void paintMessage(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /**
     * @brief Paints a contact's device line: the device glyph, then who, when, and for an added one that
     *        the safety words stay.
     * @param painter The painter.
     * @param option Style options, with the row's rectangle.
     * @param index The line.
     * @param removed true for a device removed, false for one added.
     */
    void paintDeviceLine(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, bool removed) const;

    /**
     * @brief The size a message needs without its day separator.
     * @param option Style options for the row.
     * @param index The message.
     * @return The size.
     */
    QSize messageSizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /**
     * @brief The height of what is painted above a row's message: the welcome, the day separator, the new-messages line.
     * @param index The message.
     * @return The height, 0 if the row has none of them.
     */
    int bandsAboveHeight(const QModelIndex& index) const;

    /** @return How a row stands with blocked people, from UiMessageModel::BlockedRole. */
    static int blockedState(const QModelIndex& index);

    /** @return The height of the placeholder over a run of blocked messages; 0 for a row without one. */
    int blockedBandHeight(const QModelIndex& index) const;

    /** @return Where the placeholder of a run of blocked messages lies in the row at @p row; empty without one. */
    QRect blockedBandRect(const QRect& row, const QModelIndex& index) const;

    /** @return Where Show or Hide lies on the placeholder @p band. */
    QRect blockedButtonRect(const QRect& band) const;

    /** @brief Draws the placeholder: how many messages are hidden, and Show or Hide. */
    void paintBlockedBand(QPainter* painter, const QRect& band, const QModelIndex& index) const;

    /**
     * @brief Whether the welcome is painted above a row.
     * @param index The message.
     * @return true for the first row, while a welcome is set.
     */
    bool showsWelcome(const QModelIndex& index) const;

    /** @return The welcome's line under its heading, in the current language. */
    QString welcomeLine() const;

    /** @brief See setWelcome(). */
    QString welcomeChannel_;
    int welcomeLine_ = 0;
    synapsys::model::ChannelType welcomeType_ = synapsys::model::ChannelType::Text;

    /**
     * @brief Whether a message is shown under the one above it, without its name and picture.
     * @param index The message.
     * @return The model's UiMessageModel::ContinuationRole.
     */
    bool continues(const QModelIndex& index) const;

    /**
     * @brief The row's options with its rectangle shortened to below the separator.
     * @param option Style options for the whole row.
     * @param index The message.
     * @return The options for the message itself.
     */
    QStyleOptionViewItem bodyOption(const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /**
     * @brief Paints the "Today" / "Yesterday" / date rule above a day's first message.
     * @param painter The painter.
     * @param option Style options for the whole row.
     * @param label What the rule says.
     */
    void paintDaySeparator(QPainter* painter, const QStyleOptionViewItem& option, const QString& label) const;

    /**
     * @brief Paints the "new messages" rule above the first message that arrived unread.
     * @param painter The painter.
     * @param band Where the rule goes, below any day separator.
     */
    void paintNewMessagesLine(QPainter* painter, const QRect& band) const;

    /**
     * @struct ImageCell
     * @brief Where one image of a message goes.
     */
    struct ImageCell {
        QRect rect;      ///< Its box, relative to the top-left of the images.
        QSize drawSize;  ///< The picture's size; larger than the box when it is cropped to fill it.
    };

    /**
     * @brief Lays out a message's images: one at its own shape, several in a grid.
     * @param attachments The images.
     * @param available The width there is.
     * @param height Receives the height they take.
     * @return One cell per image.
     */
    static QVector<ImageCell> layoutImages(const QVector<synapsys::utils::MessageMarkup::Attachment>& attachments,
                                           int available, int* height);

    /**
     * @brief The height a row's text takes, none for a message that is only images.
     * @param layout The row's laid-out text.
     * @param index The message.
     * @return The height in pixels.
     */
    int textHeight(const CachedLayout* layout, const QModelIndex& index) const;

    /**
     * @brief Where a row's images start.
     * @param option Style options for the row, below any separator.
     * @param index The message.
     * @param layout The row's laid-out text.
     * @return The top-left corner, in viewport coordinates.
     */
    QPoint imagesOrigin(const QStyleOptionViewItem& option, const QModelIndex& index, const CachedLayout* layout) const;

    /**
     * @brief Where a row's images sit.
     * @param itemRect The row's rectangle.
     * @param index The message.
     * @return One box per image, in viewport coordinates; none if it has not been laid out.
     */
    QVector<QRect> imageBoxes(const QRect& itemRect, const QModelIndex& index) const;

    /**
     * @struct FileCard
     * @brief One file or video card, laid out at the origin.
     */
    struct FileCard {
        QRect card;    ///< The whole card.
        QRect poster;  ///< A video's picture or a sound's button, which plays it; null for a file.
        QRect action;  ///< The Save As or Show in Folder button; null while a sound plays in the card.
        QRect player;  ///< A video or a sound playing here: its picture and its controls, or its bar; null otherwise.
    };

    /**
     * @brief Lays out a message's file and video cards, one under another.
     * @param option The row's options, for its width.
     * @param index The message.
     * @param height Set to the height they take together.
     * @return One card per file, at the origin.
     */
    QVector<FileCard> fileCards(const QStyleOptionViewItem& option, const QModelIndex& index, int* height) const;

    /**
     * @brief Where a message's file cards start: under its images, or its text.
     * @param option The row's options.
     * @param index The message.
     * @param layout Its laid-out text.
     * @return The first card's top-left corner.
     */
    QPoint filesOrigin(const QStyleOptionViewItem& option, const QModelIndex& index, const CachedLayout* layout) const;

    /**
     * @brief A row's file cards, where they are on screen.
     * @param itemRect The row.
     * @param index The message.
     * @return The cards; none if it has not been laid out.
     */
    QVector<FileCard> fileCardsOnScreen(const QRect& itemRect, const QModelIndex& index) const;

    /** @brief Paints a message's file and video cards. */
    void paintFiles(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                    const CachedLayout* layout) const;

    /**
     * @struct PreviewCard
     * @brief A link preview card, laid out at the origin.
     */
    struct PreviewCard {
        QRect       card;         ///< The whole card; null for a message without one.
        QRect       thumb;        ///< Its picture, inside the card; null for none.
        QString     url;          ///< Where it goes.
        QString     titleText;    ///< The title as the sender gave it, for the "open link?" question.
        QString     site;         ///< The site line, elided.
        QStringList title;        ///< The title, at most two lines.
        QStringList description;  ///< The description, at most three lines.
    };

    /**
     * @brief Lays out a message's link preview card.
     * @param option The row's options, for its width and font.
     * @param index The message.
     * @return The card at the origin; a null card for none.
     */
    PreviewCard previewCard(const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /** @brief Lays out what previewCard() keeps, from the row's preview as it is. */
    PreviewCard layPreviewCard(const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /**
     * @brief Where a message's preview card starts: under its files, its images, or its text.
     * @param option The row's options.
     * @param index The message.
     * @param layout Its laid-out text.
     * @return The card's top-left corner.
     */
    QPoint previewOrigin(const QStyleOptionViewItem& option, const QModelIndex& index, const CachedLayout* layout) const;

    /**
     * @brief The preview card of a row, where it is on screen.
     * @param itemRect The row.
     * @param index The message.
     * @return The card; null for none.
     */
    QRect previewCardRect(const QRect& itemRect, const QModelIndex& index) const;

    /** @brief Paints a message's link preview card. */
    void paintPreviewCard(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                          const CachedLayout* layout) const;

    /**
     * @brief Where a GIF's star goes.
     * @param box The GIF's box.
     * @return The star's rectangle, in its top-right corner.
     */
    static QRect gifStarRect(const QRect& box);

    /**
     * @brief Whether an image gets a star: a GIF that is here, with room for it.
     * @param a The image.
     * @param box Its box.
     * @return true to offer it.
     */
    bool offersGifStar(const synapsys::utils::MessageMarkup::Attachment& a, const QRect& box) const;

    /**
     * @brief Whether a GIF in a message is among the favourites.
     * @param a The GIF.
     * @return true if it is starred.
     */
    bool isGifStarred(const synapsys::utils::MessageMarkup::Attachment& a) const;

    /**
     * @brief Which GIF's star is under the pointer.
     * @param itemRect The row's rectangle.
     * @param index The message.
     * @param pos The pointer, in viewport coordinates.
     * @return The image's index in the message, -1 if there is none.
     */
    int gifStarAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const;

    /** @brief Each GIF's file hash, which is what favourites know it by. */
    mutable QHash<QString, QString> gifHashes_;

    /**
     * @brief Paints a message's images, or their placeholders while they load.
     * @param painter The painter.
     * @param option Style options for the row, below any separator.
     * @param index The message.
     * @param layout The row's laid-out text.
     */
    void paintImages(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                     const CachedLayout* layout) const;

    /** @brief Revealed spoilers per message id, by index. */
    QHash<QString, QSet<int>> revealedSpoilers_;

    /** @brief The row font from the last paint, for hit tests that have no style option. */
    mutable QFont lastFont_;

    /**
     * @brief Where the edit button sits in a row.
     * @param itemRect The row's rectangle.
     * @return The button's rectangle.
     */
    QRect editButtonRect(const QRect& itemRect, const QModelIndex& index) const;

    /**
     * @brief Where the delete button sits in a row.
     * @param itemRect The row's rectangle.
     * @return The button's rectangle.
     */
    QRect deleteButtonRect(const QRect& itemRect, const QModelIndex& index) const;

    /**
     * @brief Where the reply button sits in a row.
     * @param itemRect The row's rectangle.
     * @param index The message it belongs to.
     * @return The button's rectangle.
     */
    QRect replyButtonRect(const QRect& itemRect, const QModelIndex& index) const;

    /**
     * @brief Where the pin button sits in a row.
     * @param itemRect The row's rectangle.
     * @param index The message it belongs to.
     * @return The button's rectangle, null if pinning is not offered.
     */
    QRect pinButtonRect(const QRect& itemRect, const QModelIndex& index) const;

    /**
     * @brief Where the react button sits in a row.
     * @return The button's rectangle, null if reacting is not offered.
     */
    QRect reactButtonRect(const QRect& itemRect, const QModelIndex& index) const;

    /** @return Where the thread button is in a row; null when it offers none. */
    QRect threadButtonRect(const QRect& itemRect, const QModelIndex& index) const;

    /** @return Whether the hover bar offers a message's thread: to open, or to start. */
    bool canThread(const QModelIndex& index) const;

    /** @brief One reaction under a message, or the chip that adds one. */
    struct ReactionChip {
        QRect   rect;           ///< Where it is drawn.
        QString key;            ///< What it is; empty for the chip that adds one.
        int     count = 0;      ///< How many chose it.
        bool    mine = false;   ///< Whether the logged-in account is one of them.
    };

    /**
     * @brief The reactions under a message, laid out in rows, and the chip that adds one.
     * @param option The row, below its bands.
     * @param height Receives the room they take, gap above included; 0 for none.
     */
    QVector<ReactionChip> reactionChips(const QStyleOptionViewItem& option, const QModelIndex& index,
                                        const CachedLayout* layout, int* height) const;

    /** @brief The chips as reactionChips() lays them out, in a row on screen. */
    QVector<ReactionChip> reactionChipsOnScreen(const QRect& itemRect, const QModelIndex& index) const;

    /**
     * @brief Lays out a message's reactions from @p left to @p right, starting at @p top.
     * @param bottom Receives where the last row ends; @p top for none.
     */
    QVector<ReactionChip> placeReactionChips(const QModelIndex& index, const QFont& font, int left, int top, int right,
                                             int* bottom) const;

    /** @brief Where the last of a message's content ends: text, pictures, files and preview, and a forward's box round them. */
    int contentBottom(const QStyleOptionViewItem& option, const QModelIndex& index, const CachedLayout* layout) const;

    /** @brief How much a forward's box adds over and under its copy; both 0 for any other message. */
    struct ForwardFrame { int head = 0; int foot = 0; };
    ForwardFrame forwardFrame(const QModelIndex& index, const QFont& font) const;

    /** @return Whether a row is drawn as a forward, in a box under where it came from. */
    static bool isForwardBox(const QModelIndex& index);

    /** @brief The box of a forward, on the row; null for any other message. */
    QRect forwardBox(const QStyleOptionViewItem& option, const QModelIndex& index, const CachedLayout* layout) const;

    /** @brief Where a forward's "Go to the message" is on screen; null when it has none or leads nowhere. */
    QRect forwardLinkOnScreen(const QRect& itemRect, const QModelIndex& index) const;

    /** @brief Paints a saved note's box's head: where it was saved from, its Jump, and who wrote it. */
    void paintSavedHead(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, const QRect& box,
                        const QVariantMap& source, const ForwardSource& from) const;

    /** @brief Paints a forward's box, the line saying where it came from, and its link. */
    void paintForwardBox(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                         const CachedLayout* layout) const;

    /** @brief The mark of a saved message: beside its time, or in the time's column of one that follows on. */
    void paintSavedMark(QPainter* painter, const QPoint& at, int size) const;

    std::function<ForwardSource(const QVariantMap&)> forwardDescriber_;
    std::function<bool(const QString&)> isSaved_;

    /** @brief Paints a message's reactions. */
    void paintReactions(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                        const CachedLayout* layout) const;

    /**
     * @brief Where the chip of the thread a message started sits, under its reactions.
     * @param option The row, below its bands.
     * @return The chip's rectangle, null for a message that started none.
     */
    QRect threadChipRect(const QStyleOptionViewItem& option, const QModelIndex& index, const CachedLayout* layout) const;

    /** @brief The chip as threadChipRect() places it, in a row on screen. */
    QRect threadChipOnScreen(const QRect& itemRect, const QModelIndex& index) const;

    /** @brief Paints the chip of the thread a message started. */
    void paintThreadChip(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                         const CachedLayout* layout) const;

    /** @brief See setThreadInfoProvider(). */
    std::function<ThreadInfo(const QString&)> threadInfo_;

    /** @return Whether a row is an announcement post. */
    static bool isPost(const QModelIndex& index);

    /** @return Whether a row is a post drawn as its card: one that is not deleted, nor a forum thread's opening post. */
    bool isPostCard(const QModelIndex& index) const;

    /** @return Whether a row is the opening post of the forum thread shown. */
    bool isForumOpening(const QModelIndex& index) const;

    /** @return Whether a row is the reply that solved the forum post shown. */
    bool isForumSolution(const QModelIndex& index) const;

    /** @return How tall a forum post's tags and title are, over it, at @p width across. */
    int forumHeadHeight(const QModelIndex& index, const QFont& font, int width) const;

    /** @brief Paints a forum post's tags, whether it is solved, and its title. */
    void paintForumHead(QPainter* painter, const QRect& band, const QModelIndex& index, const QFont& font) const;

    /** @return The bands under a row's message: how many replies, under a forum thread's opening post; a send's state line. */
    int bandsBelowHeight(const QModelIndex& index) const;

    /** @return A message's state line (17g-2b), from setSendLine(). */
    SendLineView sendLineOf(const QModelIndex& index) const;

    /** @return The height of a message's state line; 0 for none. */
    int sendLineHeight(const QModelIndex& index) const;

    /** @return Where Retry is on a row's state line; empty unless it is "Not sent". */
    QRect sendLineRetryRect(const QRect& row, const QModelIndex& index) const;

    /** @brief Paints a message's state line in @p band: the clock and "Waiting for …", or "Not sent" and Retry. */
    void paintSendLine(QPainter* painter, const QRect& band, const QModelIndex& index, const QFont& font) const;

    std::function<std::optional<RemoteAuthor>(quint64)> remoteAuthor_;
    bool hubContext_ = false;   ///< See setHubContext().
    QString hubHost_;           ///< See setHubHost().
    std::function<HubRules(const QModelIndex&)> hubRules_;   ///< See setHubRules().
    std::function<SendLineView(const QModelIndex&)> sendLine_;

    /** @brief The state line's icon, and what the line takes besides its words' height. */
    /** @return The quiet row's height. */
    static int hubQuietRowHeight(const QFont& font);

    /** @return The quiet row's dashed box within its row. */
    static QRect hubQuietBox(const QRect& row);

    /** @return Where the quiet row's "Why?" is. */
    QRect hubQuietWhyRect(const QRect& row, const QFont& font) const;

    /** @brief Paints a hub post's quiet row: the board's dashed box, the shield, its words and Why?. */
    void paintHubQuietRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;

    static constexpr int kSendLineIcon = 12;
    static constexpr int kSendLinePad = 4;

    /** @brief Paints the line under a forum thread's opening post that says how many replies it has. */
    void paintRepliesBand(QPainter* painter, const QRect& band, const QModelIndex& index, const QFont& font) const;

    /** @brief See setForumThread(), setForumSolution(), setForumTagNames(). */
    bool forumMode_ = false;
    QString forumSolutionId_;
    std::function<QString(const QString&)> forumTagName_;

    /** @brief See setForumAnswers(), setForumMenu(), setAnswerOrderText(). */
    bool forumAnswers_ = false;
    bool forumMenu_ = false;
    QString answerOrder_;

    /** @return Whether @p index is an answer of a question and answer post, drawn in a card with its votes. */
    bool isAnswer(const QModelIndex& index) const;

    /** @return A row as the message in it is laid out: an answer's beside its votes, inside its card; others as they are. */
    QStyleOptionViewItem answerOption(const QStyleOptionViewItem& row, const QModelIndex& index) const;

    /** @return An answer's card in its row; null for anything else. */
    QRect answerCardRect(const QRect& row, const QModelIndex& index) const;

    /** @return An answer's vote button in its row; null for anything else, or one's own. */
    QRect voteButtonRect(const QRect& row, const QModelIndex& index) const;

    /** @brief Paints an answer's card and its votes beside where the message goes. */
    void paintAnswerCard(QPainter* painter, const QRect& row, const QModelIndex& index, const QFont& font) const;

    /** @return The menu button in a forum post's head, in its row; null when it has none. */
    QRect forumMenuRect(const QRect& row, const QModelIndex& index) const;

    /** @return Where the line under a question says how its answers are ordered, in its row; null for none. */
    QRect answerOrderRect(const QRect& row, const QModelIndex& index) const;

    /** @brief The width the rows were last laid out at, for what wraps in the bands over a message. */
    mutable int lastRowWidth_ = 0;

    /** @return A post's card in its row, below its bands: inset from the list's sides, a gap above and below. */
    QRect postCard(const QRect& row) const;

    /** @brief Where everything on a post's card is, in the row. */
    struct PostGeometry {
        QRect card;              ///< The card itself.
        QRect avatar;            ///< Its author's picture.
        QPoint name;             ///< The start of the author's name, on its baseline.
        QPoint date;             ///< The start of when it was posted, on its baseline.
        QRect title;             ///< Its title; null for none.
        QRect cover;             ///< Its cover; null for none.
        QPoint body;             ///< Where its body starts.
        int bodyHeight = 0;      ///< How much of its body shows, up to its fold.
        QRect footer;            ///< Its reactions and links.
        QRect comments;          ///< "N comments", or "Comment".
        QRect readAll;           ///< "Read all"; null when it is not folded.
        QRect gotIt;             ///< A post that asks: its Got it button; null for any other.
        QRect ackBar;            ///< How many got it, as a bar.
        QRect ackText;           ///< "14 of 40 got it".
        QRect notYet;            ///< "26 haven't", for its author and managers; null for others.
        QRect seeWho;            ///< "See who".
        QRect remind;            ///< "Remind them", or when they were last.
        int reactionsRight = 0;  ///< How far its reactions may run before the links.
        int bottom = 0;          ///< Where its row ends.
    };

    /**
     * @brief Lays out a post's card in @p row.
     * @param layout Its body's layout; without one, only where the body starts is known.
     */
    PostGeometry postGeometry(const QRect& row, const QModelIndex& index, const QFont& font, const CachedLayout* layout) const;

    /** @return Where a post that asks has its parts on screen: Got it, "See who" and "Remind them"; nulls for none. */
    PostGeometry postAckOnScreen(const QRect& itemRect, const QModelIndex& index) const;

    /** @return How wide a post's words run in its card: all of it, or what a cover beside them leaves. */
    int postTextWidth(const QRect& row, const QModelIndex& index) const;

    /** @return What a post's comments link says: "Comment", or how many there are. */
    QString postCommentsText(const QModelIndex& index) const;

    /** @brief Paints a post as its card: author, title, cover, body, reactions, links. */
    void paintPost(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /** @brief Paints the tint of a row while choosing messages: brighter once it is picked. */
    void paintBulkMark(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /** @brief Paints the hover bar on the row or card being pointed at. */
    void paintActionBar(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /** @return Whether a post's body is shown cut short, with "Read all" at its card's foot. */
    bool isFolded(const QModelIndex& index, const CachedLayout* layout) const;

    /** @return Where a folded post's "Read all" is, in a row on screen; null when it is not folded. */
    QRect readAllOnScreen(const QRect& itemRect, const QModelIndex& index) const;

    /** @brief Posts opened past their fold, by id. */
    QSet<QString> unfolded_;

    /** @brief Where everything on a poll's or a form's card is, from its top left corner. */
    struct CardGeometry {
        int height = 0;
        int width = 0;
        QStringList title;             ///< The question, or the form's title, in lines.
        QStringList description;       ///< A form's description, in lines.
        int titleTop = 0, descriptionTop = 0;
        QVector<QRect> options;        ///< A poll's options.
        QRect footer;                  ///< The line of counts and times.
        QRect fill;                    ///< A form's "Fill in".
        QRect answers;                 ///< A form's "Answers", for those who may read them; null otherwise.
    };

    /** @return The card of a message laid out at @p width; height 0 for a message that is not one. */
    CardGeometry cardGeometry(const QModelIndex& index, const QFont& font, int width) const;

    /** @return Whether the account may read a form's answers: its author, or a moderator here. */
    bool mayReadAnswers(const QModelIndex& index) const;

    /** @brief Paints a poll's or a form's card where the text would be. */
    void paintCard(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /** @brief What on a card is at @p pos, in a row on screen. */
    struct CardHit { enum Kind { None, Option, Fill, Answers } kind = None; int option = -1; };
    CardHit cardHitAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const;

    /**
     * @brief A reflex's card, dropdown and buttons, laid out from where they start: where each is, and what it says.
     *
     * Worked out once for the row as it is; painting only draws it.
     */
    struct ReflexGeometry {
        int height = 0;
        QVector<QRect> buttons;
        QVector<bool> enabled;
        QRect menu;                 ///< A dropdown of roles, above the buttons; null for none.
        bool menuEnabled = false;   ///< Whether this account may pick from it.

        /** @brief One line of the card's words, where it goes in the card. */
        struct Line {
            QPoint  at;
            QString text;
            int     font = 0;       ///< 0 the list's, 1 the card's title's, 2 the card's small one.
            QString colour;         ///< The theme's name for its colour.
        };
        int boxWidth = 0;           ///< The card; 0 for none.
        int boxHeight = 0;
        QVector<Line> lines;
        QRect bar;                  ///< A bar for a number out of another; null for none.
        double share = 0;           ///< How much of it is filled.
        QString tone;               ///< The card's colour, as the reflex named it.
        QString menuText;           ///< What the dropdown says, cut to fit.
        bool menuPicked = false;    ///< Whether that is what this account holds, rather than what it says before.
        QString menuOnly;           ///< Who the dropdown is for, under it, when not for this account; cut to fit.
        int decidedTop = 0;         ///< Where the decision's lines start.
        QStringList decided;        ///< Who decided and how, where the buttons were.
        QStringList labels;         ///< Each button's label, cut to fit.
        QStringList styles;         ///< Each button's style.
        QString buttonsOnly;        ///< Who the buttons are for, under them, when not for this account; cut to fit.
        int buttonsBottom = 0;      ///< Where the buttons end.
    };

    /** @brief Lays out a reflex's card, dropdown, buttons and decision under its words, at @p width. */
    ReflexGeometry layReflexPost(const QModelIndex& index, const QFont& font, int width) const;

    /**
     * @brief Paints a reflex's part as layReflexPost() laid it out.
     * @param at Where it starts; @p hover the pointer, both in the painter's coordinates.
     * @param open Whether its dropdown is the one open.
     */
    void paintReflexPost(QPainter* painter, const ReflexGeometry& g, const QFont& font, int width, const QPoint& at,
                         const QPoint& hover, bool open) const;

    /** @return The reflex part of a row as it is laid out at the row's width; null when it has not been. */
    const ReflexGeometry* reflexAt(const QRect& itemRect, const QModelIndex& index) const;

    /** @return Where a reflex's part starts below its words, from the content's top. */
    int reflexTop(const CachedLayout* layout, const QModelIndex& index) const;

    /** @return The button of a reflex's post at @p pos, in a row on screen; -1 for none, or one this account may not press. */
    int reflexButtonAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const;

    /** @return Where a reflex's dropdown is on screen when @p pos is on it and this account may pick; else null. */
    QRect reflexMenuAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const;

    /** @brief Paints a sticker message: the sticker, or where it was. */
    void paintSticker(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /**
     * @brief Where a reply's preview of its parent sits.
     * @param itemRect The row's rectangle.
     * @param index The message.
     * @return The strip's rectangle, null if the message is not a reply.
     */
    QRect replyStripRect(const QRect& itemRect, const QModelIndex& index) const;

    /** @return Whether a strip runs above the header: a reply's preview, or who used what an answer answers. */
    static bool hasTopStrip(const QModelIndex& index);

    /** @brief Draws who used the command or action a reflex's answer answers, in the strip above it. */
    void paintInvocation(QPainter* painter, const QStyleOptionViewItem& option, const QRect& strip, const QVariantMap& invocation) const;

    /** @return Where "Dismiss" is on an answer only this user sees; null for anything else. */
    QRect privateDismissRect(const QStyleOptionViewItem& option, const QModelIndex& index) const;

    /**
     * @brief Where a message shows who wrote it: the name over its first line, and the picture beside it.
     * @param body The message's rectangle, without the bands above and below it; see bodyOption().
     * @param index The message.
     * @param font The view's font.
     * @param picture Set to where the picture is; may be null.
     * @return Where the name is; empty for a row that shows neither.
     */
    QRect authorNameRect(const QRect& body, const QModelIndex& index, const QFont& font, QRect* picture = nullptr) const;

    /**
     * @brief Paints a reply's preview of its parent.
     * @param painter The painter.
     * @param option Style options for the row.
     * @param strip Where the preview goes.
     * @param avatarCentreX The horizontal centre of the row's avatar, where the connector starts.
     * @param preview The parent, as UiMessageModel::ReplyPreviewRole gives it.
     */
    void paintReplyStrip(QPainter* painter, const QStyleOptionViewItem& option, const QRect& strip,
                         int avatarCentreX, const QVariantMap& preview) const;

    /**
     * @brief Whether a message can be replied to.
     * @param index The message.
     * @return false for tombstones and dividers.
     */
    bool canReply(const QModelIndex& index) const;

    /**
     * @brief Whether a message can be pinned or unpinned from here.
     * @param index The message.
     * @return false for tombstones, dividers, and channels that do not allow it.
     */
    bool canPin(const QModelIndex& index) const;

    /** @brief Whether a message can be reacted to: anything said, not a tombstone or a divider. */
    bool canReact(const QModelIndex& index) const;

    /**
     * @brief Which slot, counted from the right, an action takes in a row.
     * @param index The message.
     * @param action 0 reply, 1 react, 2 pin, 3 edit, 4 delete.
     * @return The slot, or -1 if the action is not offered.
     */
    int slotFor(const QModelIndex& index, int action) const;

    /** @return The hover bar's actions for a row, right to left. */
    QVector<int> barActions(const QModelIndex& index) const;

    /** @brief Where a note's Forward and More are in its hover bar; null when not offered. */
    QRect forwardButtonRect(const QRect& r, const QModelIndex& index) const;
    QRect moreButtonRect(const QRect& r, const QModelIndex& index) const;
    QRect calendarButtonRect(const QRect& r, const QModelIndex& index) const;

    /** @brief The message to highlight after a jump, empty for none. */
    QString flashedMessageId_;

    /**
     * @brief Where the pill holding the hover actions sits.
     * @param itemRect The row's rectangle.
     * @param index The message the actions belong to.
     * @return The pill's rectangle.
     */
    QRect actionBarRect(const QRect& itemRect, const QModelIndex& index) const;

    /** @return What the hover bar is placed against: a post's card's top corner, any other row's. */
    QRect barAnchor(const QRect& itemRect, const QModelIndex& index) const;

    /**
     * @brief One action button's slot, counted from the right-hand end.
     * @param itemRect The row's rectangle.
     * @param slotFromRight 0 for the rightmost button.
     * @return That slot's rectangle.
     */
    QRect actionSlotRect(const QRect& itemRect, int slotFromRight) const;

    /**
     * @brief Whether the logged-in account may edit a message.
     * @param index The message to check.
     * @return true only for their own messages.
     */
    bool canEdit(const QModelIndex& index) const;

    /**
     * @brief Whether the logged-in account may delete a message.
     * @param index The message to check.
     * @return true for their own messages, or any if they moderate.
     */
    bool canDelete(const QModelIndex& index) const;

    /** @brief True when the view is showing a direct message conversation. */
    bool isDmContext_ = false;
    bool isNotesContext_ = false;
    bool canForwardNotes_ = false;   ///< See setNotesForwardable().
    bool canCalendarNotes_ = false;  ///< See setNotesCalendarable().

    /** @brief True while messages are being chosen. */
    bool bulkModeActive_ = false;

    /** @brief The video playing in a message's card, if one is. */
    QString inlineMessage_;
    int inlineFile_ = -1;

    /** @brief The ticked messages, owned by UiController. */
    const QSet<QString>* checkedIds_ = nullptr;

    /** @brief How far in from the list's edge a message, and the welcome over them, starts. */
    static constexpr int kMessageInset = 12;

    /** @brief What a row's measures were worked out from, beyond its document; see Measure. */
    struct MeasureKey {
        quint64 row = 0;            ///< UiMessageModel::RevisionRole.
        quint64 names = 0;          ///< UiMessageModel::textGeneration(): a reflex's card names people and roles.
        quint64 account = 0;        ///< UiMessageModel::accountGeneration(): what this account may do with a card.
        QVector<quint64> held;      ///< The roles this account holds, for a reflex's buttons and dropdown.
        int     catalog = 0;        ///< ExpressionCatalog::generation(): which of the server's emoji there are.
        quint64 pictures = 0;       ///< picturesArrived_: a sticker is shaped as its picture is.
        quint64 settings = 0;       ///< settingsGeneration_.
        int     rowWidth = 0;       ///< The row's width, which a post's card runs across.
        int     playing = -1;       ///< The video playing in the row's card; -1 for none.
        bool    unfolded = false;   ///< A post opened past its fold.
        bool    continues = false;  ///< Whether the row follows on from the one above.
        bool    followed = false;   ///< Whether the one below follows on from it.
        QFont   font;               ///< The list's font.

        bool operator==(const MeasureKey& o) const {
            return row == o.row && names == o.names && account == o.account && held == o.held && catalog == o.catalog
                && pictures == o.pictures && settings == o.settings && rowWidth == o.rowWidth && playing == o.playing
                && unfolded == o.unfolded && continues == o.continues && followed == o.followed && font == o.font;
        }
    };

    /** @brief One message laid out at one width: its parts, and its size once sizeHint() asked for it. */
    struct Measure {
        int width = -1;             ///< The width its content wraps to.
        MeasureKey key;             ///< What it was worked out from.
        int textHeight = 0;         ///< The document's height at this width.
        CardGeometry card;          ///< A poll's or a form's card; height 0 for none.
        ReflexGeometry reflex;      ///< A reflex's part; height 0 for none.
        bool previewReady = false;  ///< Whether preview is laid out.
        PreviewCard preview;        ///< Its link preview's card; see previewCard().
        bool sized = false;         ///< Whether size and headShift are worked out.
        QSize size;                 ///< The message's size, the bands above and below aside.
        int headShift = 0;          ///< See headShift().
    };

    /**
     * @struct CachedLayout
     * @brief One message's document, built once for its words, and what it measured at each width.
     *
     * Kept per message for every row the list holds, so laying the whole
     * list out again, for one message arriving at its foot, builds no
     * document again and answers most rows' sizeHint() from a Measure. A new
     * width re-wraps the document without building it again.
     */
    struct CachedLayout {
        quint64 text = 0;               ///< UiMessageModel::TextRevisionRole it was built for.
        QString body;                   ///< The words, the very string, so no other row's can pass for them.
        bool deleted = false;
        bool everyone = false;          ///< MentionEveryoneRole.
        bool compact = false;           ///< Built for compact density.
        int lead = 0;                   ///< How far its first line starts after the name in compact; 0 when the name has a line of its own.
        quint64 names = 0;              ///< UiMessageModel::textGeneration(), for words that name anyone by id; else 0.
        int catalog = 0;                ///< ExpressionCatalog::generation(), for words with the server's emoji; else 0.
        quint64 settings = 0;           ///< settingsGeneration_, for a deleted message's label; else 0.
        QFont font;                     ///< The list's font.
        QRgb ink = 0, accent = 0, base = 0; ///< The palette's text, highlight and base.
        bool namesInWords = false;      ///< Whether the words name a person, a role or a channel by id.
        bool emojiInWords = false;      ///< Whether they hold any of the server's emoji.

        int docWidth = -1;              ///< The width the document is wrapped to now.
        QSize size;                     ///< Its measured size, at docWidth.
        int cardHeight = 0;             ///< A poll's or a form's card at docWidth; 0 for none.
        int reflexHeight = 0;           ///< A reflex's card and buttons under its words at docWidth; 0 for none.
        MessageDocument::Built built;   ///< The laid-out document.
        MessageDocument::Style style;   ///< What it was built and is painted with.
        QVector<Measure> measures;      ///< Most recent first, a few widths at most.
    };

    /** @brief Laid-out messages, by message id; as many as the list has rows, so a pass over all of them keeps them. */
    mutable QCache<QString, CachedLayout> m_layoutCache{300};

    /** @brief The layout of a row that cannot be cached under its id, rebuilt each time it is asked for. */
    mutable std::unique_ptr<CachedLayout> uncached_;

    /** @brief Changes with what every row's measures depend on that is set on the delegate. */
    quint64 settingsGeneration_ = 1;

    /** @brief Compact density, set by setCompact(). */
    bool compact_ = false;

    /** @brief Changes as the server's emoji and stickers get their pictures. */
    quint64 picturesArrived_ = 0;

    /** @return The measure key of a row as it is now. */
    MeasureKey measureKey(const QModelIndex& index, const QStyleOptionViewItem& option) const;

    /** @brief Set while sizeHint() runs: a size worked out there needs no relayout asked for. */
    mutable bool sizing_ = false;

    /** @brief Whether a relayout has been asked for and not yet run; see askRelayout(). */
    mutable bool relayoutAsked_ = false;

    /** @brief Asks the list, once and later, to lay out again: a row's height changed outside a layout. */
    void askRelayout(const QModelIndex& index) const;

    /** @brief See setExposed(). */
    QRegion exposed_;

    /** @brief Where each row drew an avatar that may move, from its top-left corner, by message id. */
    mutable QHash<QString, QVector<QRect>> movingAvatars_;

    /** @brief The rows that drew the server's emoji or a sticker, by message id. */
    mutable QSet<QString> movingEmoji_;

    /** @brief The row being painted, for noteAvatar(). */
    mutable QString paintingId_;
    mutable QPoint paintingOrigin_;

    /** @brief Records an avatar drawn at @p rect from @p base64, if it may be one that moves. */
    void noteAvatar(const QRect& rect, const QString& base64) const;

    /** @brief What the pointer was last over, for hoverChanged(). */
    mutable QPersistentModelIndex lastHoverIndex_;
    mutable quint64 lastHoverKey_ = 0;
};
