/**
 * @file UiMessageModel.h
 * @brief Model for storing and managing chat messages, including profile pictures.
 * @author SashexSRB
 */

#pragma once

#include <optional>
#include <QAbstractListModel>

#include <functional>
#include <QFile>
#include <QDir>
#include <QTimer>
#include <QSet>
#include <QPair>
#include <QVariantList>
#include <vector>
#include "src/model/Message.h"
#include "src/model/Role.h"
#include <QColor>
#include <QDate>
#include <QJsonObject>
#include "src/content/MessageMarkup.h"

using synapsys::model::Message;

/**
 * @class UiMessageModel
 * @brief Holds the messages on screen and the avatars they are painted with.
 */
class UiMessageModel : public QAbstractListModel {
    Q_OBJECT

public:
    /**
     * @brief Constructs the message model.
     * @param parent Optional parent QObject.
     */
    explicit UiMessageModel(QObject *parent = nullptr);

    /** @brief Flushes any pending avatar-cache write before going away. */
    ~UiMessageModel() override;

    /**
     * @enum Roles
     * @brief Roles for accessing message data.
     */
    enum Roles {
        UsernameRole = Qt::UserRole + 1,    ///< The sender's username, as it is now: what they are known by, never shown in their place.
        ContentRole,                        ///< The message text.
        TimestampRole,                      ///< When it was sent, formatted.
        ProfilePictureRole,                 ///< The sender's avatar as base64.
        MessageIdRole,                      ///< The message's snowflake id.
        EditedRole,                         ///< Whether it has been edited.
        DeletedRole,                        ///< Whether it is a tombstone.
        AuthorRoleRole,                     ///< The sender's role name.
        MentionEveryoneRole,                ///< Whether the sender could ping everyone when it was sent.
        MentionRolesRole,                   ///< The roles it may ping, as a QVector<quint64>; see Message::mentionRoles().
        LinkPreviewRole,                    ///< Its link preview as a QVariantMap (url, site, title, description); empty for none.
        LinkPreviewImageRole,               ///< The preview's picture, as a QVariant of Attachment; invalid for none.
        AuthorColorRole,                    ///< The sender's top role colour as a QColor, invalid for none.
        UserIdRole,                         ///< The sender's user id.
        BodyRole,                           ///< The Markdown as typed, reply header removed.
        MentionsMeRole,                     ///< Whether the message mentions the logged-in account.
        ReplyRefRole,                       ///< The parent's id, empty if this is not a reply.
        ReplyPreviewRole,                   ///< The parent as a reply preview shows it, as a QVariantMap.
        DaySeparatorRole,                   ///< The label above the first message of a day, empty for the rest.
        AttachmentsRole,                    ///< The images it carries, as a QVector<MessageMarkup::Attachment>.
        FilesRole,                          ///< The files and videos it carries, as a QVector<MessageMarkup::FileAttachment>.
        PostersRole,                        ///< Each file's poster, as a QVector<MessageMarkup::Attachment>, an empty id for none.
        ContinuationRole,                   ///< Whether it follows on from the message above; see continuesPrevious().
        ShortTimeRole,                      ///< The time of day it was sent, as the time format writes it.
        NewMessagesRole,                    ///< Whether the "new messages" line runs above it; see setNewMessagesLine().
        DividerRole,                        ///< Whether the row is a line across the conversation rather than a message: an event, or a notice.
        PinnedRole,                         ///< Whether it is pinned.
        NoticeTargetRole,                   ///< For the notice of a pin, the message pinned; empty otherwise.
        CallOutcomeRole,                    ///< For a DM call's line, how it went ("ended:<s>", "missed", …); empty otherwise.
        DeviceChangeRole,                   ///< For a DM's device line, "added" or "removed"; empty otherwise.
        ReactionsRole,                      ///< Its reactions, as a QVector<model::Reaction>.
        StickerRole,                        ///< The server sticker it is, as its id; 0 for any other message.
        ThreadIdRole,                       ///< The thread started from it; empty for none.
        ThreadChipRole,                     ///< Changes when what its thread's chip says does: for repainting, no data of its own.
        CardRole,                           ///< A poll or a form, as a QJsonObject {kind, words, state}; empty for any other message.
        PostTitleRole,                      ///< A post's title; invalid for any other message. Its body is BodyRole.
        PostCoverRole,                      ///< A post's cover picture, as a QVariant of Attachment; invalid for none.
        PostLayoutRole,                     ///< Where a post's cover goes, as an int of model::posts::Layout; invalid for anything else.
        PostConfirmRole,                    ///< Whether a post asks its readers to press Got it.
        PostAcksRole,                       ///< How many got it, as the server last said: {count, total, mine, missing?, remindedAt?}; empty before.
        ForumStateRole,                     ///< A forum post's state as the server keeps it (model::forum::PostState), as a QJsonObject; invalid for anything else.
        AnswerVotesRole,                    ///< In answers mode, a reply's votes as an int; -1 for anything that is no answer. See setAnswers().
        AnswerVotedRole,                    ///< In answers mode, whether this account voted for the reply.
        ShownNameRole,                      ///< What the sender is shown as: their display name, or their username without one.
        ReflexRole,                         ///< The reflex that posted it; empty for anything a person wrote.
        InvocationRole,                     ///< For a reflex's answer, who used what: a QVariantMap {name, used, args}; empty for none.
        PrivateRole,                        ///< Whether only this user sees it: a reflex's answer the server never kept.
        ReflexCardRole,                     ///< A reflex's post with more than words: {style, title, fields, footer, color, progress, buttons, decided}; invalid otherwise.
        RevisionRole,                       ///< A quint64 that changes whenever anything the row shows of the message changes: for what is worked out from it once.
        TextRevisionRole,                   ///< A quint64 that changes when its words do: an edit, or the message loaded again.
        BlockedRole,                        ///< How a row stands with blocked people, as an int of Blocked.
        BlockedCountRole,                   ///< For the first row of a run of blocked messages, how many the run holds; 0 otherwise.
        ForwardRole,                        ///< A forward's source as a QVariantMap {dm, channelId, messageId, authorId, sentMs, name}; invalid for anything else.
        SendStateRole                       ///< A message to a linked server's person (17g-2): an int of dmwire::SendState; 0 (none) otherwise.
    };

    /**
     * @enum Blocked
     * @brief How a row by someone the logged-in account blocked is shown.
     *
     * Blocked messages next to each other make one run. With the placeholder
     * on, the run's first row stands for all of it until Show opens it; the
     * rest take no room. With it off, every one of them takes no room.
     */
    enum class Blocked {
        None,       ///< Not by someone blocked.
        Gone,       ///< Takes no room; only the bands above it, such as its day, stay.
        Folded,     ///< The run's first row, drawn as the placeholder alone.
        ShownHead,  ///< The run's first row, opened: the placeholder with Hide, then the message, faded.
        Shown       ///< Another row of an opened run: the message, faded.
    };

    /**
     * @brief Opens a folded run of blocked messages, or folds an opened one.
     *
     * Kept until the list is filled anew, as when the channel is left.
     * @param row Any row of the run.
     */
    void toggleBlockedRun(int row);

    /**
     * @brief Who counts as blocked in this list, by its numbers, instead of BlockedUsers by user id: a Plexus Hub's
     *        authors are numbers of their own (17g-6a, E5); empty for BlockedUsers.
     */
    void setBlockedTest(std::function<bool(quint64)> test) {
        blockedTest_ = std::move(test);
        blockedDirty_ = true;
    }

    /**
     * @brief Whether a message is shown as a line across the conversation rather than as a message.
     * @param msg The message.
     * @return true for a conversation's events and for a channel's notices, such as of a pin.
     */
    static bool isDivider(const Message& msg) {
        return msg.id().startsWith(QStringLiteral("divider-")) || msg.isNotice();
    }

    /** @return Whether a message is an answer only this user sees, kept on this device until dismissed. */
    static bool isPrivateAnswer(const Message& msg) {
        return msg.id().startsWith(QStringLiteral("local-"));
    }

    /** @brief How long after the one above a message from the same sender still follows on from it. */
    static constexpr qint64 kContinuationSeconds = 7 * 60;

    /**
     * @brief How many messages the model holds.
     * @param parent Unused; the model is flat.
     * @return The row count.
     */
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;

    /**
     * @brief The avatar cache as it currently stands.
     * @return Username to base64 avatar.
     */
    QMap<QString, QString> profilePictureCacheMap() const;

    /**
     * @brief Where one server's avatar cache lives, under the app data directory.
     * @param serverTag The server's LocalVault::serverTag().
     * @return The file, or empty for a tag that is not one.
     */
    static QString profilePictureCachePath(const QString& serverTag);

    /**
     * @brief Adds to the avatar cache.
     *
     * Usernames that are not one, pictures larger than any avatar, and new
     * names past kMaxCachedAvatars are left out.
     *
     * @param cache Username to base64 avatar.
     */
    void setProfilePictureCache(const QMap<QString, QString>& cache);

    /**
     * @brief Which server's avatars are cached, read and saved.
     *
     * The same username on two servers is two people, so each server has a
     * cache of its own. Changing it writes out the one in use and reads the
     * other; empty is none, held in memory only, and what it holds is kept
     * when a server is chosen after it, being that login's own.
     *
     * @param serverTag The server's LocalVault::serverTag(), or empty.
     */
    void setAvatarScope(const QString& serverTag);

    /** @brief Most usernames the avatar cache holds. */
    static constexpr int kMaxCachedAvatars = 2000;


    /**
     * @brief Supplies the current username, and display name, for each user id.
     *
     * Messages store the name their author had when they sent them, so
     * resolving through the user id is what makes a rename update the whole
     * loaded history at once, avatars included.
     *
     * @param namesByUserId Current username per user id.
     * @param displayNamesByUserId Display name per user id, for those who chose one.
     */
    void setUserNames(const QHash<quint64, QString>& namesByUserId, const QHash<quint64, QString>& displayNamesByUserId = {});

    /**
     * @brief Records which roles each user holds, from the roster, for the author colour.
     * @param rolesByUserId Role ids per user id.
     */
    void setUserRoles(const QHash<quint64, QVector<quint64>>& rolesByUserId);

    /**
     * @brief Records the role list, for the author colour.
     * @param roles Every role, highest first.
     */
    void setRoles(const QVector<synapsys::model::RoleDef>& roles);

    /**
     * @brief The colour of a user's highest coloured role.
     * @param userId The user.
     * @return The colour, invalid if none of their roles has one.
     */
    QColor authorColor(quint64 userId) const;

    /**
     * @brief Supplies channel names, for a reply whose parent now lives in another channel.
     * @param namesById Channel name per channel id.
     */
    void setChannelNames(const QHash<QString, QString>& namesById);

    /**
     * @brief Records who is logged in, so a mention of them can be told apart.
     * @param userId The logged-in account's user id, 0 when logged out.
     */
    void setOwnUserId(quint64 userId);

    /** @return The logged-in account; see setOwnUserId(). */
    quint64 ownUserId() const { return ownUserId_; }

    /**
     * @brief Records the roles the logged-in account holds, so a mention of one of them counts.
     * @param roles Role ids.
     */
    void setOwnRoles(const QVector<quint64>& roles);

    /**
     * @brief Takes who is who from @p source, now and whenever it changes there.
     *
     * Names, roles, avatars, channel names and the logged-in account: what a
     * second list of messages, such as a thread's, needs to show them as the
     * channel's list does. The avatars it takes are not saved again.
     */
    void followContextOf(UiMessageModel* source);

    /**
     * @brief The name to show for an account: in a mention, a list, a notification.
     * @param userId The account.
     * @return Its display name, else its username, or a placeholder if it is unknown.
     */
    QString nameForUserId(quint64 userId) const;

    /** @return A number that changes whenever the names, roles or channels that messages' words show by id do. */
    quint64 textGeneration() const { return textGeneration_; }

    /** @return A number that changes whenever who this account is does: its id, its roles, or what the roles allow. */
    quint64 accountGeneration() const { return accountGeneration_; }

    /**
     * @brief A reflex's card cut to what the server ever sends: so many fields, buttons and roles, each so long.
     *
     * The server holds a reflex to these when it is saved; a card that comes
     * with more is not one it made, and is not laid out at any size it asks.
     *
     * @param card The card as it was opened.
     * @return The card within the server's own limits.
     */
    static QJsonObject boundedReflexCard(const QJsonObject& card);

    /** @return The picture of whoever goes by @p name now, as base64; empty when there is none. */
    QString avatarForName(const QString& name) const { return profilePictureCache.value(name); }

    /**
     * @brief The name a channel link shows.
     * @param channelId The channel.
     * @return Its current name, or a placeholder for a channel that is gone.
     */
    QString nameForChannelId(quint64 channelId) const;

    /** @return Every account's current username, by id, as the roster gave them. */
    const QHash<quint64, QString>& userNames() const { return currentNameByUserId_; }

    /**
     * @brief The username of an account, for what has to name it exactly.
     * @param userId The account.
     * @return Its username, or empty for one the roster does not hold.
     */
    QString usernameForUserId(quint64 userId) const { return currentNameByUserId_.value(userId); }

    /** @return Every channel's name, by id, as the tree gave them. */
    const QHash<QString, QString>& channelNames() const { return channelNames_; }

    /**
     * @brief The name a role mention shows.
     * @param roleId The role.
     * @return Its current name, or a placeholder for a role that is gone.
     */
    QString nameForRoleId(quint64 roleId) const;

    /**
     * @brief The colour a role mention is drawn in.
     * @param roleId The role.
     * @return Its colour, invalid for a role without one or one that is gone.
     */
    QColor colorForRoleId(quint64 roleId) const;

    /** @return Every channel's name and id, for turning typed "#name" into links. */
    QVector<QPair<QString, quint64>> channelList() const;

    /**
     * @brief Says whether every reply parent that exists is already loaded.
     *
     * True for a DM, whose whole history is local: a parent that is not
     * there is gone, not waiting to be fetched.
     *
     * @param local true in a DM, false in a channel.
     */
    void setRepliesResolveLocally(bool local);

    /**
     * @brief Supplies reply parents that are not among the loaded messages.
     * @param messages The parents, already decrypted.
     */
    void addReferencedMessages(const QList<Message>& messages);

    /**
     * @brief Which channel a supplied reply parent is in.
     * @param messageId The parent.
     * @return Its channel, empty if it was not supplied.
     */
    QString referencedChannelId(const QString& messageId) const;

    /**
     * @brief Records reply parents that no longer exist.
     * @param ids Their ids.
     */
    void markReferencesMissing(const QStringList& ids);

    /**
     * @brief Reply parents that are neither loaded, supplied nor known to be gone.
     * @param first The first row to look at.
     * @param last The last row to look at; -1 for the end. Rows just inserted are all a new message needs looked at.
     * @return Their ids, once each.
     */
    QStringList unresolvedReplyRefs(int first = 0, int last = -1) const;

    /**
     * @brief Where a message sits in the model.
     * @param messageId The message.
     * @return Its row, or -1 if it is not loaded.
     */
    int rowForMessageId(const QString& messageId) const;

    /**
     * @brief The newest real message loaded, for read tracking.
     * @return Its id, empty if there is none.
     */
    QString newestMessageId() const;

    /**
     * @brief The data for one message and role.
     * @param index The message wanted.
     * @param role The data role wanted.
     * @return The value, or an invalid variant.
     */
    QVariant data(const QModelIndex &index, int role) const override;

    /**
     * @brief Appends one message.
     * @param msg The message to add.
     */
    void addMessage(const Message &msg);

    /**
     * @brief Puts a message in place of the one with its id, all it shows worked out again (a Plexus Hub's post after an
     *        edit or a reaction, 17g-5).
     * @return false when no row has that id.
     */
    bool replaceMessage(const Message& msg);

    /**
     * @brief Replaces the whole message list in one operation.
     *
     * Used for history loads, where inserting row by row is far slower.
     *
     * @param messages The messages to show, oldest first.
     */
    void setMessages(const QList<Message>& messages);

    /** @return The messages shown, oldest first. */
    const QList<Message>& messages() const { return m_messages; }

    /** @brief Removes every message from the model. */
    void clear();

    /** @brief Reads the avatar cache of the server in scope from disk. */
    void loadProfilePictureCache();

    /** @brief Writes the avatar cache to disk. */
    void saveProfilePictureCache();

    /** @brief Tells the views to repaint with the current avatars. */
    void refreshProfilePictures();

    /**
     * @brief Prepends an older page of history.
     * @param messages The messages to add, oldest first.
     */
    void prependMessages(const QList<Message>& messages);

    /**
     * @brief Rewrites one message's text and marks it edited.
     * @param messageId The message to change.
     * @param newContent Its new text.
     */
    void editMessage(const QString& messageId, const QString& newContent);

    /**
     * @brief Takes a deleted message off the view.
     *
     * Whether the server keeps a tombstone or not, nobody reading sees one:
     * the message is gone. A reply to it says its original
     * was deleted.
     *
     * @param messageId The message to remove.
     */
    void deleteMessage(const QString& messageId);

    /**
     * @brief The oldest message currently loaded, for pagination.
     * @return Its id, empty if the model has no messages.
     */
    QString oldestMessageId() const;

    /**
     * @brief Adds messages after the newest, leaving out any already here.
     * @param messages Oldest first, all newer than what is loaded.
     */
    void appendMessages(const QList<Message>& messages);

    /**
     * @brief Drops the oldest rows so that @p keep remain.
     *
     * For a channel left open while it fills, which would otherwise hold
     * every message it ever saw. A "new messages" line whose row goes is
     * left as one above what is loaded; replies whose parent went are
     * looked up again, as the parents of any reply not loaded are.
     *
     * @param keep How many of the newest rows to keep; at least 1.
     */
    void trimToNewest(int keep);

    /**
     * @brief Draws the "new messages" line above one message: the first that arrived unread.
     *
     * Kept by id, so a page of older history loading above it leaves it
     * where it is. clear() takes it away with the messages.
     *
     * @param messageId The first unread message; it need not be loaded yet.
     */
    void setNewMessagesLine(const QString& messageId);

    /**
     * @brief Says the first unread message is older than anything loaded, so the line has no place yet.
     * @param above true until older history brings it in.
     */
    void setNewMessagesAbove(bool above);

    /** @brief Takes the line away. */
    void clearNewMessagesLine();

    /**
     * @brief Pins or unpins a loaded message.
     * @param messageId The message.
     * @param at When it was pinned; invalid to unpin.
     * @param by Who pinned it.
     */
    void setPinned(const QString& messageId, const QDateTime& at, quint64 by);

    /** @brief How many got a post that asks, as the server says: its card's row grows by who has not, for those who see that. */
    void setPostAcks(const QString& messageId, const QJsonObject& acks);

    /** @brief Where a message to someone on a linked server stands (17g-2): queued, delivered, expired or refused. */
    void setSendState(const QString& messageId, int state);

    /** @brief Every row with a send state is told it changed: its server's link went up or down (17g-2b). */
    void refreshSendStates();

    /** @brief Marks a message as where a thread started, or as starting none; and its row grows or shrinks by the chip. */
    void setThreadOf(const QString& messageId, const QString& threadId);

    /** @brief Redraws the rows of the messages threads started from: a thread's name, count or activity changed. */
    void refreshThreadChips();

    /**
     * @brief Adds or takes back one person's reaction to a loaded message.
     * @return Whether anything changed.
     */
    bool setReaction(const QString& messageId, const QString& key, quint64 userId, bool on);

    /**
     * @brief Takes one reaction off a loaded message, everyone's who chose it.
     * @return Whether anything changed.
     */
    bool clearReaction(const QString& messageId, const QString& key);

    /**
     * @brief Sets how a card stands, as the server last said.
     *
     * A state sent to everyone carries nobody's own vote or answer; the one
     * this account had is kept then.
     *
     * @param messageId The card's message.
     * @param state Its state; see docs/PROTOCOL.md.
     * @return Whether the card is in the model.
     */
    bool setCard(const QString& messageId, const QJsonObject& state);

    /**
     * @brief A reflex's post decided: its buttons go, who decided and how shows in their place; or undecided, and back they come.
     * @param messageId The post.
     * @param decided {by, button, at, note}, the note already in words; empty when the decision was taken back.
     * @return Whether it was there to change.
     */
    bool setReflexDecided(const QString& messageId, const QJsonObject& decided);

    /**
     * @brief Gives a forum post its state as it stands now: its tags, replies, solution.
     * @return Whether the post is here.
     */
    bool setForumState(const QString& messageId, const QJsonObject& state);

    /**
     * @brief Answers mode, for a question and answer forum's post: every reply is an answer that
     *        stands on its own, under no day, and says its votes (AnswerVotesRole).
     */
    void setAnswers(bool on);

    /** @return Whether it is in answers mode. */
    bool answers() const { return answers_; }

    /**
     * @brief A reply's votes as they stand now, and, when known, whether this account's is among them.
     * @return Whether the reply is here.
     */
    bool setAnswerVotes(const QString& messageId, int votes, std::optional<bool> voted);

    /** @return The message the line runs above, empty for none or none loaded yet. */
    QString newMessagesLineId() const { return newMessagesId_; }

    /** @return Whether the first unread message is older than anything loaded. */
    bool newMessagesAbove() const { return newMessagesAbove_; }

    /** @return Whether there is a line, placed or still above what is loaded. */
    bool hasNewMessages() const { return newMessagesAbove_ || !newMessagesId_.isEmpty(); }

    /** @return The row the line runs above, or -1 while it has none. */
    int newMessagesRow() const { return rowForMessageId(newMessagesId_); }

signals:
    /** @brief The "new messages" line was placed, moved or taken away. */
    void newMessagesLineChanged();

    /** @brief Who is who changed: names, roles, avatars, channel names or the logged-in account. */
    void contextChanged();

    /** @brief Reflexes' pictures it shows and has not got, by hash: to be asked for. */
    void picturesNeeded(const QStringList& hashes);


private:
    /** @brief The messages on screen, oldest first. */
    QList<Message> m_messages;

    /** @brief Avatar per username, as base64. */
    QHash<QString, QString> profilePictureCache;

    /** @brief The server whose avatars these are; see setAvatarScope(). */
    QString avatarScope_;

    /** @brief Roles held per user id; see setUserRoles(). */
    QHash<quint64, QVector<quint64>> rolesByUserId_;

    /** @brief The role list; see setRoles(). */
    QVector<synapsys::model::RoleDef> roles_;

    /** @brief Current username per user id; see setUserNames(). */
    QHash<quint64, QString> currentNameByUserId_;

    /** @brief Current display name per user id, for those who chose one; see setUserNames(). */
    QHash<quint64, QString> displayNameByUserId_;

    /** @brief The logged-in account; see setOwnUserId(). */
    quint64 ownUserId_ = 0;

    /** @return Whether @p msg was written by someone the logged-in account blocked. */
    bool byBlocked(const Message& msg) const;

    /** @return How row @p row is shown, as far as blocks go. */
    Blocked blockedAt(int row) const;

    /** @brief Works out the runs of blocked messages again, if anything changed since. */
    void ensureBlockedRuns() const;

    /** @brief The blocks or how they show changed: every row asks again. */
    void blocksChanged();

    /** @brief For each row, the first row of its run of blocked messages; -1 for a row not blocked. */
    mutable std::vector<int> blockedHead_;

    /** @brief For a run's first row, how many rows the run holds. */
    mutable std::vector<int> blockedLength_;

    /** @brief For a run's first row, whether Show opened it. */
    mutable std::vector<bool> blockedOpen_;

    /** @brief Whether the runs need working out again: rows came, went or moved, or the blocks changed. */
    mutable bool blockedDirty_ = true;

    /** @brief Ids of blocked messages opened with Show, until the list is filled anew. */
    QSet<QString> blockedOpened_;

    /** @brief See setBlockedTest(). */
    std::function<bool(quint64)> blockedTest_;

    /** @brief The roles the logged-in account holds; see setOwnRoles(). */
    QVector<quint64> ownRoles_;

    /**
     * @struct Markup
     * @brief One message's markup, worked out once and reused by every role.
     */
    struct Markup {
        QString replyRef;           ///< The parent's id, empty if not a reply.
        QString body;               ///< The text after the reply header and images.
        bool    mentionsMe = false; ///< Whether it mentions ownUserId_.
        QVector<synapsys::utils::MessageMarkup::Attachment> attachments; ///< Its images, the preview's picture and posters left out.
        QVector<synapsys::utils::MessageMarkup::FileAttachment> files;   ///< Its files and videos.
        QVector<synapsys::utils::MessageMarkup::Attachment> posters;     ///< The poster of each of files, an empty id for none.
        synapsys::utils::MessageMarkup::LinkPreview preview;             ///< Its link preview; invalid for none.
        synapsys::utils::MessageMarkup::Attachment previewImage;         ///< The preview's picture; empty id for none.
        QString postTitle;          ///< A post's or a forum post's title.
        int     postLayout = 0;     ///< A post's model::posts::Layout.
        bool    postConfirm = false;   ///< A post asks its readers to press Got it.
        QJsonObject cardWords;      ///< A poll's or a form's words.
        quint64 stickerId = 0;      ///< The server sticker it is; 0 for any other message.
        QVariantMap forward;        ///< See ForwardRole; empty for none.
    };

    /** @brief See ForwardRole: the header of @p text, if it can be believed; @p dm says whether the server could not check it. */
    static QVariantMap forwardOf(const Message& msg, const QString& text, bool dm);

    /**
     * @struct Stamp
     * @brief What is kept beside one row: when it last changed, and what is worked out from it once.
     *
     * Row for row with m_messages, so a message loaded twice is two rows that never share one.
     */
    struct Stamp {
        quint64 text = 0;       ///< See TextRevisionRole.
        quint64 row = 0;        ///< See RevisionRole.
        QDate   day;            ///< The local day it was sent on; null until asked for.
        bool    marked = false; ///< Whether markup has been worked out for its words as they are.
        Markup  markup;         ///< See markupAt().
    };

    /** @brief One Stamp per row of m_messages. */
    mutable QList<Stamp> stamps_;

    /** @return A revision no row of any list has had. */
    static quint64 nextRevision();

    /** @return A fresh Stamp for a message entering the list. */
    static Stamp freshStamp();

    /**
     * @brief Records that a row changed.
     * @param row The row.
     * @param words Whether its words did, which its markup is worked out from.
     */
    void touch(int row, bool words = false);

    /** @brief Forgets every row's markup, for what it depends on beyond the words: who is logged in. */
    void forgetMarkup();

    /**
     * @brief The markup of one row, worked out once for its words as they are.
     * @param row A row of m_messages.
     * @return Its markup.
     */
    const Markup& markupAt(int row) const;

    /** @return The local day row @p row was sent on, worked out once. */
    QDate localDayAt(int row) const;

    /** @brief Puts a message entering the list within what it may hold; see boundedReflexCard(). */
    static Message admitted(const Message& msg);

    /** @brief See textGeneration() and accountGeneration(). */
    quint64 textGeneration_ = 0;
    quint64 accountGeneration_ = 0;

    /** @brief Author colour per user id, worked out once per roster and role list; see authorColor(). */
    mutable QHash<quint64, QColor> authorColours_;

    /** @brief Reply parents supplied from outside the loaded page, by id. */
    QHash<QString, Message> referenced_;

    /**
     * @brief What a reply's strip says of its parent, kept per parent id.
     *
     * The excerpt takes a document and a markdown parse of the parent's whole
     * text, and the strip is painted again at every scroll step and mouse
     * move. Valid while the parent's words, the names they mention and the
     * language are the ones it was made from, so an edit or a rename redoes it.
     */
    struct Excerpt {
        bool    made = false;     ///< Whether text was worked out.
        QString source;           ///< The words it was made from.
        quint64 generation = 0;   ///< textGeneration() it was made at.
        QString language;         ///< The locale it was made in.
        QString text;             ///< The excerpt.
    };
    mutable QHash<QString, Excerpt> excerpts_;

    /** @brief Most excerpts kept: a list holds a few thousand rows, and only the replies' parents are among them. */
    static constexpr int kMaxCachedExcerpts = 1000;

    /** @brief Reply parents known not to exist any more. */
    QSet<QString> missingRefs_;

    /** @brief See setRepliesResolveLocally(). */
    bool repliesResolveLocally_ = false;

    /** @brief Row per message id; rebuilt when rowIndexDirty_ is set, added to as rows are appended. */
    mutable QHash<QString, int> rowById_;

    /** @brief Set whenever rows are removed, put in front or replaced. */
    mutable bool rowIndexDirty_ = true;

    /** @brief Adds rows appended from @p first on to rowById_, unless it is to be rebuilt anyway. */
    void indexAppended(int first);

    /**
     * @brief The preview of a reply's parent.
     * @param ref The parent's id.
     * @param replyChannelId The channel the reply itself is in.
     * @return Keys: state ("ready", "deleted" or "pending"), author, excerpt, avatar,
     *         and channel when the parent is somewhere other than the reply.
     */
    QVariantMap replyPreviewFor(const QString& ref, const QString& replyChannelId) const;

    /** @brief Channel name per id; see setChannelNames(). */
    QHash<QString, QString> channelNames_;
    QHash<QString, QJsonObject> postAcks_;   ///< By message: see PostAcksRole.
    QHash<QString, int> sendStates_;         ///< By message: see SendStateRole.

    /** @brief Tells the views every reply preview may have changed. */
    void notifyReplyPreviewsChanged();

    /**
     * @brief The username behind one message, for avatars and for knowing whose it is.
     * @param msg The message to name the author of.
     * @return The author's current username, the stored one if the member list
     *         has not arrived yet, or "Deleted User".
     */
    QString usernameFor(const Message& msg) const;

    /**
     * @brief The name one message is shown under.
     * @param msg The message to name the author of.
     * @return The author's display name, else as usernameFor().
     */
    QString shownNameFor(const Message& msg) const;

    /**
     * @brief Whether a message follows on from the one above it, shown without its name and picture again.
     *
     * The same sender, on the same day, at most kContinuationSeconds after
     * it. A reply never does: it shows what it answers above its name.
     *
     * @param row The message's row.
     * @return false for the first row and for dividers.
     */
    bool continuesPrevious(int row) const;

    /**
     * @brief Whether a message's author no longer has an account.
     *
     * Kept without its author, it carries User::kDeletedUserId. Kept under
     * the author's id, that id is missing from the member list, which lists
     * every account there is, banned ones too.
     */
    bool isFromDeletedAccount(const Message& msg) const;

    /** @return Whether a reflex posted it: the author no account has, and a reflex named. */
    static bool isReflexPost(const Message& msg);

    /** @brief The picture a reflex without one of its own is shown with, base64. */
    static const QString& reflexAvatar();

    /** @brief Asks once for the reflexes' pictures among these messages that are not stored yet. */
    void askForReflexPictures(const QList<Message>& messages);

    /** @brief Pictures already asked for, so each is asked for once. */
    QSet<QString> askedPictures_;

    /** @brief Whether a member list has arrived, so an id missing from it is a deleted account. */
    bool rosterKnown_ = false;

    /** @brief Whether avatars it learns are saved; not for one that follows another, which saves them. */
    bool savesAvatars_ = true;

    /** @brief See setNewMessagesLine(). */
    QString newMessagesId_;
    bool answers_ = false;

    /** @brief See setNewMessagesAbove(). */
    bool newMessagesAbove_ = false;

    /**
     * @brief Tells the views the line's row changed, both what it carries and how it is grouped.
     * @param messageId The message the line runs, or ran, above.
     */
    void notifyNewMessagesRow(const QString& messageId);

    /** @brief Debounces disk writes, so a burst of roster updates costs one. */
    QTimer* m_saveTimer;

    /** @brief Restarts the debounce timer, deferring the next cache write. */
    void scheduleProfilePictureCacheSave();
};

Q_DECLARE_METATYPE(QVector<synapsys::utils::MessageMarkup::Attachment>)
Q_DECLARE_METATYPE(QVector<synapsys::model::Reaction>)
Q_DECLARE_METATYPE(synapsys::utils::MessageMarkup::Attachment)
Q_DECLARE_METATYPE(QVector<synapsys::utils::MessageMarkup::FileAttachment>)
