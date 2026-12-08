/**
 * @file MessageController.h
 * @brief Turns incoming server frames into application events.
 * @author SashexSRB
 */

#pragma once

#include "src/model/User.h"
#include "src/model/Message.h"
#include "src/model/Thread.h"
#include "src/model/RosterMember.h"
#include "src/crypto/DmRatchet.h"
#include "src/shared/SecureProtocol.h"
#include <QObject>

#include <optional>
#include <functional>
#include <QJsonArray>
#include <QJsonObject>
#include <QHash>
#include <QMap>
#include <QSet>
#include <QStringList>

#include "src/network/wire/DmWire.h"
#include "src/controllers/chat/FrameTable.h"

using synapsys::model::User;
using synapsys::model::Message;

class UiMessageModel;
class QListView;
class QStandardItem;

namespace synapsys::controller {
    /** @brief Processes incoming server messages and dispatches application events. */
    class MessageController : public QObject {
        Q_OBJECT
    public:
        /** @brief Builds the controller around the message view. */
        explicit MessageController(
            UiMessageModel* messageModel,
            QListView* listMessages,
            QObject* parent = nullptr
        );

        /** @brief Everyone in the roster, as of the last roster and every change since. */
        const synapsys::model::Roster& roster() const { return roster_; }

        /** @brief Sets the channel incoming messages are filtered against. */
        void setCurrentChannelId(const QString& id) { currentChannelId = id; detached_ = false; held_.clear(); heldGap_ = false; }

        /** @brief Whether the open channel shows a stretch of the past rather than its newest messages. */
        void setDetached(bool detached) { detached_ = detached; if (!detached) { held_.clear(); heldGap_ = false; } }

        /** @return Whether the open channel shows a stretch of the past. */
        bool isDetached() const { return detached_; }

        /** @return What arrived live while detached, in order, and forgets it. */
        QVector<Message> takeHeld(bool* gap = nullptr) {
            if (gap) *gap = heldGap_;
            heldGap_ = false;
            QVector<Message> out;
            out.swap(held_);
            return out;
        }

        /**
         * @brief Most rows the open channel keeps loaded while its view follows the newest message.
         *
         * A channel left open for days would otherwise hold, and lay out,
         * every message it ever saw. Older ones are paged in again as
         * they are scrolled to.
         */
        static constexpr int kMaxLoadedRows = 2000;

        /** @brief How many rows are left when the cap is reached, so it is not met again by the next message. */
        static constexpr int kTrimmedRows = 1900;

        /** @brief Whether this login has to choose a password before anything else. */
        bool passwordChangeRequired() const { return passwordChangeRequired_; }

        /** @brief The obfuscation key for one channel. @return Its key, or 0 if none was received. */
        uint32_t getChannelKey(const QString& channelId) const {
            // A thread's messages are sealed under its channel's key.
            if (const auto it = channelKeys.constFind(channelId); it != channelKeys.constEnd()) return *it;
            return channelKeys.value(threadParents_.value(channelId), 0);
        }

        /** @brief Records which channel a thread belongs to, for its messages to be sealed and opened with that channel's key. */
        void noteThreadParent(const QString& threadId, const QString& channelId) {
            // Only under a channel whose key is here, and never in a channel's place.
            if (!threadId.isEmpty() && threadId != channelId && channelKeys.contains(channelId) && !channelKeys.contains(threadId))
                threadParents_.insert(threadId, channelId);
        }

        /**
         * @brief Whether the key for a channel is known.
         *
         * Checked before anything is encrypted: falling back to key 0 wrote
         * text that no one could read once the real key arrived.
         *
         * @param channelId The channel to look up.
         * @return true if it arrived with the channel tree.
         */
        /** @brief Hands out a recently opened channel's newest page from memory, as if the server had sent it. */
        bool replayCachedHistory(const QString& channelId);

        bool hasChannelKey(const QString& channelId) const {
            return channelKeys.contains(channelId) || channelKeys.contains(threadParents_.value(channelId));
        }

        /** @brief Decrypts and displays one message, scrolling the view to it. */
        void displayChatMessage(const Message& msg);

        /** @brief Shows an answer only this user sees, under the open channel's messages. */
        void showLocalMessage(const Message& msg);

        /** @brief Takes one off the view again. */
        void dropLocalMessage(const QString& id);

        /** @brief Where a channel's history finds the answers only this user sees, for the open channel. */
        void setLocalMessages(std::function<QVector<Message>()> provider) { localMessages_ = std::move(provider); }

        /**
         * @brief Decrypts and displays a full page of history in one update.
         *
         * Replaces the model contents once rather than inserting and scrolling
         * per message.
         *
         * Only the messages that say they are of @p channelId are taken: the
         * view is shared with conversations, and a page may not put another
         * channel's text, readable with its key, among them.
         *
         * @param channelId The channel the page is of.
         * @param messages The page to display, oldest first.
         */
        void displayChatHistory(const QString& channelId, const QVector<Message>& messages);

        /** @brief Caches one user's profile picture. */
        void updateProfilePictureCache(const User& user);

        /** @brief Turns a server error code into something readable. @return Text suitable for showing the user. */
        QString getErrorMessage(const QString& codeOrMsg);

        /** @brief The decrypt step every display path shares. @return The same message with its content decrypted. */
        Message decryptForDisplay(const Message& msg) const;

        /** @return @p plain as it travels in @p channelId (ChannelTextCodec); empty when its key is not known. */
        QString wrap(const QString& channelId, const QString& plain) const;

        /** @return @p wrapped from @p channelId as words; nullopt when its key is not known or it does not open. */
        std::optional<QString> unwrap(const QString& channelId, const QString& wrapped) const;

        /** @brief Fetches pictures by hash that are not held yet, as avatars are. */
        void requestPictures(const QStringList& hashes);

        /**
         * @brief What frames from linked servers need, set by whoever owns the socket and the key log.
         * @param hold Holds the mailbox frame being handled (MailboxAcks::hold), for one that waits.
         * @param release Lets it go (MailboxAcks::release).
         * @param askPeers Asks for the linked servers (Magic::PlexusPeersFetch).
         * @param checkProofs Checks an answer's proofs under a linked server's key (KeyLogController::takeRemote).
         * @param replay Reads a kept frame again under its own mailbox mark; whether a handler held it (MailboxAcks::replay).
         */
        void setPlexusHooks(std::function<quint64()> hold, std::function<void(quint64)> release,
                            std::function<void()> askPeers,
                            std::function<bool(const QByteArray&, const QJsonObject&)> checkProofs,
                            std::function<bool(quint64, const std::function<void()>&)> replay);

        /** @brief Lets every frame waiting for the linked servers go (connection ended, sign-out). */
        void clearPlexusParked();

    public slots:
        /** @brief Parses one incoming frame and emits the signal for it. */
        void processMessage(const QByteArray& rawData, Magic magic);

    public:
        /** @brief Fills @p t with a row for every frame processMessage() reads. */
        static void route(FrameTable& t);

    signals:
        /** @brief An answer to an attachment transfer arrived. */
        void attachmentFrameReceived(Magic magic, const QJsonObject& obj);

        /** @brief An answer to a GIF search or GIF file request arrived. */
        void gifFrameReceived(Magic magic, const QJsonObject& obj);

        /** @brief Authentication succeeded. */
        void loginSuccessful(const User& user);

        /** @brief The server said which presence the account chose: at login, or after any session changed it. */
        void presenceChoiceReceived(const QString& choice);

        /** @brief Whether the server just logged into searches GIFs. */
        void gifSearchAvailable(bool available);

        /** @brief The server said at login how large a file it takes. @p bytes: The limit. */
        void attachmentLimitReceived(qint64 bytes);

        /** @brief Pictures fetched by hash were stored; whatever shows one by hash can re-read it. */
        void imagesStored();

        /** @brief The server sent its role list, at login or because it changed. */
        void rolesReceived(const QJsonArray& roles);

        /** @brief The server answered a role change. */
        void roleManageResult(bool success, const QString& action, const QString& roleId, const QString& error);

        /** @brief The server minted an invite code. */
        void inviteCreated(const QString& code, const QString& expiresAt);

        /** @brief The server refused to mint an invite code. */
        void inviteCreateFailed(const QString& error);

        /** @brief The invite codes still waiting, as the server last said: asked, or after any change. */
        void invitesReceived(const QJsonArray& invites);

        /** @brief Withdrawing an invite was refused. */
        void inviteRevokeFailed(const QString& error);

        /** @brief Whether invites are paused, as the server last said: asked, changed or told. */
        void invitePauseReceived(const QJsonObject& state);

        /** @brief A pause or a resume was refused. */
        void invitePauseFailed(const QString& error);

        /** @brief A page of the audit log, or a refusal, arrived. */
        void auditLogReceived(const QJsonObject& response);

        /** @brief The server answered a pin or an unpin this client asked for. @p error: What went wrong, translated; empty when ok. */
        void pinAnswered(const QString& messageId, bool ok, const QString& error);

        /** @brief A message was pinned or unpinned, by anyone, in a channel this account sees. @p by: Who pinned it; 0 for an unpin. */
        void pinChanged(const QString& channelId, const QString& messageId, bool pinned, quint64 by, const QDateTime& at);

        /** @brief A page of a channel's pinned messages arrived. */
        void pinsReceived(const QString& channelId, const QList<Message>& messages, bool more, int total, bool first);

        /** @brief A thread was started, by this account. */
        void threadCreated(const synapsys::model::Thread& thread);

        /** @brief A page of a channel's threads arrived; @p offset is -1 for threads asked for by id. */
        void threadsListed(const QString& channelId, int offset, const QVector<synapsys::model::Thread>& threads, bool more);

        /** @brief A thread as it stands now: @p op is "created", "updated" or "renamed". */
        void threadChanged(const synapsys::model::Thread& thread, const QString& op);

        /** @brief A thread is gone, with everything said in it. */
        void threadDeleted(const QString& threadId, const QString& channelId);

        /** @brief A message this account sent in private thread @p threadId mentioned these people, who are not in it. */
        void threadMentionsUnreached(const QString& threadId, const QVector<quint64>& userIds);

        /** @brief A thread request was refused; @p error says why, translated. */
        void threadRefused(const QString& error);

        /** @brief A thread became forum post @p postId of forum @p forumId. */
        void threadMovedToForum(const QString& threadId, const QString& forumId, const QString& postId);

        /** @brief The server answered a poll or form this account made; @p error says why not, translated. */
        void cardCreateAnswered(bool ok, const QString& error);

        /** @brief How a card stands now: with this account's own vote or answer after it gave one, without in a broadcast. */
        void cardChanged(const QString& channelId, const QString& messageId, const QJsonObject& state);

        /** @brief A reflex's post was decided: {by, button, at, note}, the note in words. */
        void reflexPostDecided(const QString& messageId, const QJsonObject& decided);

        /** @brief A vote, an answer, a close or a read was refused; @p error says why, translated. */
        void cardRefused(const QString& messageId, const QString& error);

        /** @brief What this account answered on a form; null when it has not. */
        void cardMineReceived(const QString& messageId, const QJsonValue& answers);

        /** @brief A page of a form's responses, for its author or a moderator. */
        void cardAnswersReceived(const QString& messageId, const QString& channelId, int offset,
                                 const QJsonArray& responses, bool more, int total);

        /** @brief The server's settings arrived, for an administrator to change. @p settings: Name to {value, min, max, default}. */
        void serverSettingsReceived(const QJsonObject& settings);

        /** @brief Changing a server setting was refused. */
        void serverSettingRefused(const QString& error);

        /**
         * @brief The owner saved the server's profile; everyone is told.
         * @param name Its name, as sent: shown through the untrusted-text helpers.
         * @param motd Its message of the day, likewise.
         * @param iconSent Whether the picture came with it: it does only when it changed.
         * @param iconBase64 Its still picture, a PNG; empty for none. Only when @p iconSent.
         * @param animatedHash The hash of its animated picture, hex; empty for none.
         */
        void serverProfileChanged(const QString& name, const QString& motd, bool iconSent, const QString& iconBase64,
                                  const QString& animatedHash);

        /** @brief At login: the hash of the server's animated picture, hex; empty for none. */
        void serverPictureAnnounced(const QString& animatedHash);

        /** @brief The server's animated picture arrived, as asked for by @p hash. */
        void serverPictureReceived(const QString& hash, const QByteArray& gif);

        /** @brief Saving the server's profile went through. */
        void serverProfileSaved();

        /** @brief Saving the server's profile was refused. */
        void serverProfileRefused(const QString& error);

        /** @brief The server said what its limits are: at login, and when one changes. */
        void limitsReceived(const QJsonObject& limits);

        /** @brief The server said what its emoji and stickers are: at login, and on every change. */
        void expressionsReceived(const QJsonArray& expressions);

        /** @brief The server's message of the day, with the login; empty for none. */
        void motdReceived(const QString& motd);

        /**
         * @brief Where the rules stand: with the login {channelId, version, requiredVersion, agreedVersion, mustAgree},
         *        or as they changed {channelId, version, requiredVersion}.
         */
        void rulesStateReceived(const QJsonObject& state);

        /** @brief The rules, as Magic::RulesGetResponse has them. */
        void rulesReceived(const QJsonObject& rules);

        /** @brief There are no rules this account can read. */
        void rulesMissing();

        /** @brief A save of the rules was answered; @p error says why not, translated. */
        void rulesSaved(bool ok, const QString& error);

        /** @brief Agreeing to the rules was answered; @p error says why not, translated. */
        void rulesAgreed(bool ok, int version, const QString& error);

        /** @brief A Roles channel's page, as Magic::RolemenuGetResponse has it; not @p ok when it can't be read. */
        void rolesPageReceived(bool ok, const QJsonObject& page);

        /** @brief A save of a Roles channel's page was answered; @p error says why not, translated. */
        void rolesPageSaved(bool ok, const QString& error);

        /** @brief A pick or a drop was answered: {channelId, roleId, on, dropped}; @p error says why not, translated. */
        void rolePicked(bool ok, const QJsonObject& answer, const QString& error);

        /** @brief A Roles channel's page changed: {channelId, counts?}; without counts, ask for it again. */
        void rolesPageChanged(const QJsonObject& change);

        /** @brief An announcements channel's posts per month, and who may post there. */
        void postArchiveReceived(const QString& channelId, const QJsonArray& months, const QJsonArray& posters);

        /** @brief A frame about posts waiting to go out or asking to be confirmed: Magic::PostSchedule*, Magic::PostAck*, Magic::PostRemind*. */
        void postScheduleFrame(Magic magic, const QJsonObject& obj);

        /** @brief A page of a forum's posts: the whole answer, its posts as messages with their state. */
        void forumListReceived(const QJsonObject& page);

        /** @brief A forum's list could not be had. */
        void forumListFailed(const QString& channelId, const QString& error);

        /** @brief One forum post: its message, its thread, who wrote in it. */
        void forumPostReceived(const QJsonObject& answer);

        /** @brief A forum post could not be had; it is gone, or hidden. */
        void forumPostFailed(const QString& postId, const QString& error);

        /** @brief How marking a solution, or reopening, went. */
        void forumSolveAnswered(bool ok, const QString& error);

        /** @brief How changing a post's tags went. */
        void forumTagsAnswered(bool ok, const QString& error);

        /** @brief A forum's guidelines and tags, sealed, and how many posts it has. */
        void forumSettingsReceived(const QJsonObject& settings);

        /** @brief How saving a forum's guidelines and tags went. */
        void forumSettingsSaved(bool ok, const QString& error);

        /** @brief How a forum post now stands. */
        void forumPostChanged(const QString& channelId, const QString& postId, const QJsonObject& state);

        /** @brief A forum's guidelines or tags changed: ask again. */
        void forumSettingsChanged(const QString& channelId);

        /** @brief How voting on a reply went: its votes after, and whether this account's is among them. */
        void forumVoteAnswered(const QString& replyId, bool ok, int votes, bool voted, const QString& error);

        /** @brief A reply of a question and answer post has this many votes now. */
        void forumVotesChanged(const QString& channelId, const QString& postId, const QString& replyId, int votes);

        /** @brief How locking, closing as a duplicate or merging a post went: @p magic says which. */
        void forumModerationAnswered(Magic magic, const QString& postId, bool ok, const QString& error);

        /** @brief The posts like a title being typed: the whole answer, its posts as messages. */
        void forumSimilarReceived(const QJsonObject& answer);

        /** @brief Anything about docs channels: an answer or a change, as the server sent it (Magic::Docs*). */
        void docsFrame(Magic magic, const QJsonObject& obj);

        /** @brief Anything about lists: an answer or a change, as the server sent it (Magic::List*). */
        void listFrame(Magic magic, const QJsonObject& obj);

        /** @brief A media channel's gallery, as the server sent a page of it (Magic::Media*). */
        void mediaFrame(Magic magic, const QJsonObject& obj);

        /** @brief A Watch together answer or change (Magic::Watch*). */
        void watchFrame(Magic magic, const QJsonObject& obj);

        /** @brief A call, as the server answered or told (Magic::Call*). */
        void callFrame(Magic magic, const QJsonObject& obj);

        /** @brief Anything about calendars: an answer or a change, as the server sent it (Magic::Event*). */
        void eventFrame(Magic magic, const QJsonObject& obj);

        /** @brief Anything about scheduling channels: an answer, a change or a reminder, as the server sent it (Magic::Sched*). */
        void schedulingFrame(Magic magic, const QJsonObject& obj);

        /** @brief An answer about importing a server template, as the server sent it (Magic::Template*). */
        void templateFrame(Magic magic, const QJsonObject& obj);

        /** @brief An answer or notice about the server's reflexes, as the server sent it (Magic::Reflex*). */
        void reflexFrame(Magic magic, const QJsonObject& obj);

        /** @brief Someone reacted to a channel message, or took a reaction back. */
        void reactionChanged(const QString& channelId, const QString& messageId, const QString& key, quint64 userId, bool on);

        /** @brief A moderator took one reaction off a message, everyone's at once. */
        void reactionCleared(const QString& channelId, const QString& messageId, const QString& key);

        /** @brief The server would not take a reaction. */
        void reactionRefused(const QString& error, int max);

        /** @brief The server answered a change to its emoji and stickers. */
        void expressionAnswered(const QString& op, const QJsonObject& answer);

        /** @brief Authentication failed. */
        void loginFailed(const QString& error);

        /** @brief Registration succeeded. */
        void registerSuccessful(const User& user, const QString& accountId);

        /** @brief Registration failed. */
        void registerFailed(const QString& error);

        /** @brief A profile update was accepted. */
        void updateSuccessful(const User& user);

        /** @brief The password this login had to choose was accepted; the rest of the session may begin. */
        void passwordChangeCompleted();

        /** @brief A profile update was refused. */
        void updateFailed(const QString& error);

        /** @brief The session ended, by logout or by the server cutting it off. */
        void logoutReceived(const QString& message);

        /** @brief The server could not be reached. */
        void serverUnreachable(const QString& message);

        /** @brief A channel message arrived. */
        void chatMessageReceived(const Message& message);

        /** @brief A channel message arrived, in whichever channel. */
        void channelMessageArrived(const Message& message);

        /** @brief What arrived in each channel after the positions the client sent. */
        void unreadStateReceived(const QJsonArray& channels);

        /** @brief Messages fetched by id, for reply previews. */
        void messagesLookedUp(const QVector<Message>& messages, const QStringList& missing);

        /** @brief A page of channel history arrived. */
        void channelHistoryReceived(const QString &channelId, const QVector<Message> &messages, bool hasMore);

        /**
         * @brief The server refused a channel's history.
         * @param channelId The channel asked for.
         * @param error The refusal's code, such as RATE_LIMITED.
         * @param retryAfterSeconds When a request may be made again, for a refusal that passes; 0 otherwise.
         */
        void channelHistoryFailed(const QString& channelId, const QString& error, int retryAfterSeconds);

        /** @brief A request was refused for the moment only: asked too often. @p channelId: The channel the request named, or empty. */
        void requestRefusedForNow(Magic responseMagic, const QString& channelId, int retryAfterSeconds);

        /** @brief The roster changed, whole or in part; see roster(). */
        void userListUpdated();

        /** @brief A whole roster arrived: the first of a connection. */
        void rosterReset(const synapsys::model::Roster& roster);

        /** @brief Part of the roster changed; everyone else is as before. */
        void rosterChanged(const QVector<synapsys::model::RosterMember>& changed, const QVector<quint64>& removed);

        /** @brief Pictures the roster names arrived and are in the store. */
        void rosterPicturesStored(const QSet<QString>& hashes);

        /** @brief Someone new is in the roster, or someone was given or lost a role. */
        void memberRolesChanged();

        /** @brief The server said who can see a channel. */
        void channelViewersAnswered(const QString& channelId, const QJsonObject& answer);

        /** @brief The roster names avatars this client does not hold. */
        void avatarsNeeded(const QStringList& hashes);


        /** @brief A system notice arrived. */
        void systemMessageReceived(const QString& message);

        /** @brief A server-wide announcement arrived. */
        void serverBroadcastReceived(const QString& message);

        /** @brief The server assigned real ids to newly created channels. */
        void channelMappingsReceived(const QHash<QString, uint64_t>& mappings);

        /** @brief The server refused a batch of channel changes. */
        void channelBatchFailed();

        /** @brief The channel structure arrived. */
        void channelsLoaded(const QJsonArray &channelsArray);

        /** @brief An account recovery was accepted. */
        void recoverySuccessful();

        /** @brief A backup-code recovery was accepted (said before recoverySuccessful()), with what its code opened. */
        void backupRecoveryAnswered(const QJsonObject& answer);

        /** @brief The answer to BACKUP_CODE_OPEN. */
        void backupCodeOpened(const QJsonObject& answer);

        /** @brief The answer to CODE_WRAPS_SET or KEYRING_SET. */
        void codeWrapsAnswered(Magic magic, const QJsonObject& answer);

        /** @brief An account recovery was refused. */
        void recoveryFailed(const QString& error);

        /**
         * @brief The server took the verifiers of a fresh set of backup codes.
         *
         * The codes themselves were made on this device and never sent;
         * AccountSecurity::backupCodesIssued() hands them on.
         */
        void backupCodeRegenerationAccepted();

        /** @brief Regeneration was refused; the old codes are still valid. */
        void backupCodeRegenerationFailed(const QString& error);

        /** @brief The same refusal with the server's code, for what tells a wrong password from the rest. */
        void backupCodeRegenerationRefused(const QString& code, const QString& error);

        /** @brief The server deleted this account; the session is over. */
        void accountDeleted();

        /** @brief The account was not deleted. */
        void accountDeletionFailed(const QString& error);

        /** @brief The server stored a new recovery key and the verifiers of fresh backup codes. */
        void recoveryProvisionAccepted();

        /** @brief Recovery provisioning was refused; nothing changed. */
        void recoveryProvisionFailed(const QString& error);

        /** @brief A request about the account's Apoptosis Code was answered. @p error: What the server said, translated; empty when ok. */
        void apoptosisAnswered(bool ok, const QJsonObject& state, const QString& error);

        /** @brief A request for the account's data was answered: building, or ready in @p answer. @p error: translated; empty when ok. */
        void dataExportAnswered(bool ok, const QJsonObject& answer, const QString& error);

        /** @brief The account's data export started, is ready or failed, whichever device asked for it. */
        void dataExportNotice(const QJsonObject& notice);

        /** @brief A channel message was edited. */
        void messageEdited(const QString& messageId, const QString& newContent, const QString& channelId);

        /**
         * @brief A channel message was deleted.
         * @param messageId The message that was deleted.
         * @param channelId The channel it was in.
         * @param hard true if it was removed rather than tombstoned.
         */
        void messageDeleted(const QString& messageId, const QString& channelId, bool hard);

        /** @brief An older page of history arrived. */
        void olderMessagesReceived(const QString& channelId, const QVector<Message>& messages, bool hasMore);

        /** @brief The page around one message arrived, to show that stretch of the past. */
        void aroundMessagesReceived(const QString& channelId, const QString& aroundId, const QVector<Message>& messages,
                                    bool hasOlder, bool hasNewer);

        /** @brief A newer page of a stretch of the past arrived. */
        void newerMessagesReceived(const QString& channelId, const QVector<Message>& messages, bool hasNewer);

        /**
         * @brief The server answered a search.
         * @param answer The response as it came: requestId, and either total, more and messages
         *               (still sealed) or error and, while the index is built, progress.
         */
        void searchAnswered(const QJsonObject& answer);

        /** @brief The inbox answered: as searchAnswered(), for the messages that ping this account. */
        void inboxAnswered(const QJsonObject& answer);

        /** @brief A moderation action was carried out, or refused. */
        void userManagementActionResult(bool success, const QString& action, quint64 userId, const QString& error);

        /** @brief The server cut the session off. */
        void forcedDisconnectReceived(const QString& reasonCode);

        /** @brief This device was removed from the account: told just before forcedDisconnectReceived. */
        void deviceRemovedReceived(const QJsonObject& list);

        /** @brief A message was refused under the channel's slow mode. */
        void slowModeRefused(int seconds);

        /** @brief Another user started or stopped typing. */
        void typingStatusChanged(const QString& channelId, const QString& username, const QString& shownName, bool isTyping);

        /** @brief A prekey bundle arrived (protocol 54: the list and one part per reachable device). */
        void prekeyBundleReceived(const synapsys::controller::dmwire::Bundle& bundle);

        /** @brief A prekey bundle was refused. */
        void prekeyBundleFailed(const QString& peerKey, const QString& error);

        /** @brief A user's DM identity keys arrived. */
        void dmIdentityReceived(const QString& peerKey, const QByteArray& dhPublicKey,
                                 const QByteArray& signPublicKey, qint64 timestampMs,
                                 const QByteArray& serverSignature, const QJsonObject& log);

        /** @brief A DM identity was refused. */
        void dmIdentityFailed(const QString& peerKey, const QString& error);

        /** @brief The server reported how many one-time prekeys are left. */
        void prekeyCountReceived(int count);

        /** @brief A direct message, an edit, or a copy of one's own arrived for this device. */
        void dmMessageReceived(const synapsys::controller::dmwire::Incoming& message);

        /** @brief A direct message was not delivered. */
        void dmMessageRejected(const QString& toUserId, const QString& reason);

        /**
         * @brief The server answered a direct message or edit this client sent (Magic::DmMessageSendResponse).
         * @param toUserId Whom the answer names.
         * @param error Empty for a success; why it was refused otherwise.
         */
        void dmSendAnswered(const QString& toUserId, const QString& error);

        /** @brief The server answered a block or an unblock. */
        void blockSetAnswered(const QString& peerKey, const QString& error);

        /** @brief A device asked this one to open a DM session. */
        void dmRequestReceived(const synapsys::controller::dmwire::Request& request);

        /** @brief A peer accepted our DM request. */
        void dmRequestAccepted(const QString& fromUserId, const QString& fromDeviceId);

        /** @brief A peer refused our DM request. @p reason: "KEYS" when their device could not answer it; empty when they declined. */
        void dmRequestRejected(const QString& fromUserId, const QString& fromDeviceId, const QString& reason);

        /**
         * @brief A peer ended a DM session, or another of one's own devices did.
         * @param fromUserId The peer who ended it (oneself for an own device).
         * @param toUserId For one's own device's ending: the conversation's peer; empty otherwise.
         */
        void dmSessionEnded(const QString& fromUserId, const QString& toUserId);

        /**
         * @brief The home server closed a conversation with a linked server's person: their account is gone
         *        there (END forgotten) or this server's operator blocked them (END by "server").
         * @param peerUserId Their store key.
         * @param forgotten Gone there; else blocked by this server.
         */
        void dmClosedByServer(const QString& peerUserId, bool forgotten);

        // --- Linked devices (protocol 54) ------------------------------------------

        /**
         * @brief A device-list frame: Magic::DeviceHelloResponse, _LIST_PUBLISH_RESPONSE,
         *        _LIST_FETCH_RESPONSE or the Magic::DeviceListChanged push.
         * @param magic Which.
         * @param obj Its payload, status included.
         */
        void deviceFrame(Magic magic, const QJsonObject& obj);

        // --- The key log (protocol 58) --------------------------------------------

        /** @brief A key log answer: Magic::KeylogHeadResponse or Magic::KeylogConsistencyResponse. */
        void keyLogFrame(Magic magic, const QJsonObject& obj);

        /** @brief A linked server's KEYLOG_CONSISTENCY answer (with `server`), under that server's key. */
        void remoteKeyLogAnswer(const QByteArray& serverKey, const QJsonObject& obj);

        /** @brief A head of the key log came with a key or a list (identity, bundle, list, HELLO answers). */
        void keyLogHeadSeen(const QJsonObject& sth);

        /** @brief A link frame: Magic::LinkWaitResponse, _JOIN_RESPONSE, _PAIRED, _MSG or _END. */
        void linkFrame(Magic magic, const QJsonObject& obj);

        /**
         * @brief A sync log frame: the answers to Magic::SyncAppend, _READ, _COMPACT_BEGIN,
         *        _COMPACT_COMMIT, _SET_ENABLED, _PEER_OFFER, the pushes _APPENDED and _PEER_PAIRED,
         *        and the relayed _PEER_MSG and _PEER_END.
         * @param magic Which.
         * @param obj Its payload; a refusal carries error.
         */
        void syncFrame(Magic magic, const QJsonObject& obj);

        /**
         * @brief A Plexus frame for Server Settings › Plexus: the answers to Magic::PlexusLinksFetch,
         *        _LINK_ADD, _LINK_REMOVE, _LINK_PAUSE, _LINK_APPROVE and _SERVER_BLOCK, and the push _LINKS_CHANGED.
         * @param magic Which.
         * @param obj Its payload; a refusal carries error.
         */
        void plexusFrame(Magic magic, const QJsonObject& obj);

        /**
         * @brief A Plexus Hub frame (0x1D, protocol 64): every answer and push of the hubs and of
         *        Settings › Plexus › Hubs, as the server sent it; HubController and the settings page read it.
         * @param magic Which.
         * @param obj Its payload; a refusal carries error.
         */
        void hubFrame(Magic magic, const QJsonObject& obj);

        /** @brief The linked servers were fetched and PlexusPeersStore holds them. */
        void plexusPeersAnswered();

        /** @brief The linked servers changed (Magic::PlexusPeersChanged): fetch them again. */
        void plexusPeersChanged();

        /**
         * @brief Linked servers' people's profiles were taken into PlexusPeersStore (PROFILES_FETCH answers and
         * PROFILE_CHANGED); their pictures are asked for already.
         * @param peers Their store keys.
         */
        void plexusProfilesTaken(const QStringList& peers);

        /** @brief A PROFILES_FETCH to the server tagged @p tag was refused: {server, error}. */
        void plexusProfilesRefused(const QString& tag, const QString& error);

        /**
         * @brief Magic::PlexusDmLookupResponse, its userId a store key, its proofs checked (status error
         *        UNTRUSTED when they failed); read with dmwire::parseLookup().
         */
        void plexusLookupAnswered(const QJsonObject& obj);

        /** @brief Magic::PlexusDmStatus: where a remote send stands now. */
        void plexusDmStatus(const synapsys::controller::dmwire::Status& status);

        /** @brief The answer to Magic::PlexusRequestsSet; profileShared: banner, bio and status go to other servers. */
        void plexusRequestsSetAnswered(bool ok, const QString& mode, bool profileShared);

        /** @brief The login profile's "Requests from other servers" ("linked" or "off") and whether the profile is shared. */
        void plexusRequestsReceived(const QString& mode, bool profileShared);

        /** @brief The login profile's calls: whether this server can host a call with a linked server's person, and relay one. */
        void ownCallFlagsReceived(bool host, bool relay);

        /** @brief An accept of @p peerKey's request found no request left (Magic::Error NO_REQUEST, protocol 62). */
        void dmRequestGone(const QString& peerKey);

        /**
         * @brief Magic::Error refusing a frame to someone on a linked server that names no send (a request, an
         *        answer, an ending: TIMED_OUT, NOT_LINKED, NO_DM_SESSION, RATE_LIMITED, ...): never an ending.
         * @param peerUserId Their store key, when the refusal names them.
         * @param code The error.
         */
        void plexusRefused(const QString& peerUserId, const QString& code);

        /** @brief A refusal (SEND_RESPONSE or Magic::Error) naming a remote send by its send id: that send is refused. */
        void dmSendRefused(const QString& sendId, const QString& error);

        /** @brief A remote send was taken and queued by the home server (SEND_RESPONSE {queued, sendId}). */
        void dmSendQueued(const QString& sendId);

        /**
         * @brief Magic::Error with a linked-devices code: DEVICE_REQUIRED, DEVICE_NOT_LINKED,
         *        KEYS_EXIST, DEVICES_CHANGED or NO_DEVICES. Never a disconnect.
         * @param code The code.
         * @param obj The whole payload (toUserId, refused, ...).
         */
        void deviceRefusal(const QString& code, const QJsonObject& obj);

        /** @brief Several messages in a channel were deleted or moved at once. */
        void bulkMessagesChanged(const QString& channelId);

    private:
        /** @brief See setLocalMessages(). */
        std::function<QVector<Message>()> localMessages_;

        /** @brief A frame from a server not known yet, kept until the linked servers are fetched. */
        struct Parked {
            QByteArray raw;
            Magic magic{};
            quint64 token = 0;   ///< Its mailbox hold, let go once it is read again.
        };

        /** @brief The most frames kept waiting for the linked servers. */
        static constexpr int kMaxParked = 256;

        QList<Parked> parked_;
        bool peersAsked_ = false;
        std::function<quint64()> holdFrame_;
        std::function<void(quint64)> releaseFrame_;
        std::function<void()> askPeers_;
        std::function<bool(const QByteArray&, const QJsonObject&)> checkProofs_;
        std::function<bool(quint64, const std::function<void()>&)> replay_;

        /** @brief Reads a frame that may be about a linked server's people: ids made store keys, its proofs checked when @p proofs, or kept until the server is known. @return false when it is dropped or kept: no handler reads it now. */
        bool takePlexusForm(const QByteArray& rawData, Magic magic, QJsonObject& obj, bool proofs);

        /** @brief Magic::PlexusPeersFetchResponse: into PlexusPeersStore, then what waited is read again. */
        void handlePlexusPeers(const QJsonObject& obj);

        /** @brief PROFILES_FETCH_RESPONSE and PROFILE_CHANGED: into PlexusPeersStore; their pictures asked for. */
        void handlePlexusProfiles(Magic magic, const QJsonObject& obj);

    public:
        /**
         * @brief Which profiles are taken: @p pushed for PROFILE_CHANGED (only people with a conversation row),
         *        else a fetch's answer (only people asked about or with a row). Without it none is taken.
         */
        void setPlexusProfileFilter(std::function<bool(const QString& peer, bool pushed)> wanted) { profileWanted_ = std::move(wanted); }

    private:
        std::function<bool(const QString&, bool)> profileWanted_;

        /** @brief Caches one username and picture, if both are usable. */
        void cacheProfilePicture(const QString& username, const QString& profilePicture);

        // Readers of single frames, routed in route().

        /** @brief Reads a login result and emits success or failure. */
        void handleLoginResponse(const QJsonObject& obj);

        /** @brief Reads a registration result and emits success or failure. */
        void handleRegisterResponse(const QJsonObject& obj);

        /** @brief Reads a profile update result and emits success or failure. */
        void handleUpdateResponse(const QJsonObject& obj);

        /** @brief Reads a recovery result and emits success or failure. */
        void handleRecoveryResponse(const QJsonObject& obj);

        /** @brief Reads a backup-code regeneration result. */
        void handleBackupRegenerateResponse(const QJsonObject& obj);

        /** @brief Reads the answer to an account deletion. */
        void handleAccountDeleteResponse(const QJsonObject& obj);

        /** @brief Handles the recovery provisioning response. */
        void handleRecoveryProvisionResponse(const QJsonObject& obj);

        /** @brief Reads one incoming channel message. */
        void handleChatMessage(const QJsonObject& obj);

        /** @brief Reads an edit made to a channel message. */
        void handleMessageEditBroadcast(const QJsonObject& obj);

        /** @brief Reads a deletion of a channel message. */
        void handleMessageDeleteBroadcast(const QJsonObject& obj);

        /** @brief Reads a page of channel history, new or older. */
        void handleChannelHistory(const QJsonObject& obj);

        /** @brief Replaces the channel keys with the ones in a channel tree. */
        void loadChannelKeys(const QJsonArray& structure);

        /** @brief Reads the channel tree the server sends after it changed. */
        void handleChannelStructure(const QJsonObject& obj);

        /** @brief Reads the answer to an unread query. */
        void handleUnreadResponse(const QJsonObject& obj);

        /** @brief Reads the answer to a message lookup. */
        void handleLookupResponse(const QJsonObject& obj);


        /** @brief Reads a full roster and asks for any avatars it names. */
        void handleUserListUpdate(const QJsonObject& obj);

        /** @brief Applies what changed in the roster since the last one. */
        void handleUserListDelta(const QJsonObject& obj);

        /** @brief Stores the avatar images the server sent back. */
        void handleAvatarResponse(const QJsonObject& obj);


        /** @brief Follows members into what the message list knows of them. */
        void noteRosterMembers(const QVector<synapsys::model::RosterMember>& changed,
                               const QVector<quint64>& removed, bool whole);

        /** @brief Asks for the pictures and banners of these members that are not held. */
        void askForRosterPictures(const QVector<synapsys::model::RosterMember>& members);

        /** @brief Reads the channel structure, or the ids assigned to new channels. */
        void handleChannelResponse(const QJsonObject& obj);

        /** @brief Reads the outcome of a moderation action. */
        void handleUserManagementActionResponse(const QJsonObject& obj);

        /** @brief Reads another user's typing state. */
        void handleTypingIndicator(const QJsonObject& obj);

        /** @brief Reads a system notice. */
        void handleSystemMessage(const QJsonObject& obj);

        /** @brief Reads a server-wide announcement. */
        void handleServerBroadcast(const QJsonObject& obj);

        /** @brief Reads a logout notice, which is plain text rather than JSON. */
        void handleLogout(const QByteArray& rawData);

        /** @brief Reads an unreachable-server notice, which is plain text. */
        void handleServerUnreachable(const QByteArray& rawData);

        /** @brief Reads the reason the server cut the session off. */
        void handleForcedDisconnect(const QJsonObject& obj);

        /** @brief Reads a peer's prekey bundle, or the refusal. */
        void handlePrekeyBundleResponse(const QJsonObject& obj);

        /** @brief Reads a peer's DM identity keys, or the refusal. */
        void handleDmIdentityResponse(const QJsonObject& obj);

        /** @brief Reads how many one-time prekeys the server has left. */
        void handlePrekeyCountResponse(const QJsonObject& obj);

        /** @brief Reads the delivery acknowledgement for a direct message. */
        void handleDmMessageSendResponse(const QJsonObject& obj);

        /** @brief Reads an incoming request to open a DM session. */
        void handleDmRequest(const QJsonObject& obj);

        /** @brief Reads a peer's acceptance of our DM request. */
        void handleDmRequestAccept(const QJsonObject& obj);

        /** @brief Reads a peer's refusal of our DM request. */
        void handleDmRequestReject(const QJsonObject& obj);

        /** @brief Reads a peer closing a DM session. */
        void handleDmSessionEnd(const QJsonObject& obj);

        /** @brief Reads an incoming message, an edit, or a copy of one's own (protocol 54). */
        void handleDmIncoming(const QJsonObject& obj, Magic magic);

        /** @brief Reads a bulk delete or move of channel messages. */
        void handleBulkMessagesBroadcast(const QJsonObject& obj);

        /** @brief Magic::RoleList: the whole role list. */
        void handleRoleList(const QJsonObject& obj);

        /** @brief Magic::RoleManageResponse: whether a role change was applied. */
        void handleRoleManageResponse(const QJsonObject& obj);

        /** @brief Magic::InviteCreateResponse: a fresh invite code, or a refusal. */
        void handleInviteCreateResponse(const QJsonObject& obj);


        /** @brief Model storing chat messages displayed in the UI. */
        UiMessageModel* messageModel;

        /** @brief View displaying the message model. */
        QListView* listMessages;

        /** @brief Cache mapping usernames to profile picture identifiers. */
        QMap<QString, QString> profilePictureCache;

        /** @brief Identifier of the currently active channel. */
        QString currentChannelId;

        /** @brief Whether the open channel shows a stretch of the past; see setDetached(). */
        bool detached_ = false;

        /** @brief A recently opened channel's newest page as the server sent it, and what came since. */
        struct CachedHistory {
            QVector<Message> messages;
            bool    hasMore = false;
            quint64 used = 0;          ///< When it was last stored or handed out, as a count of uses.
        };

        /** @brief Recently opened channels' newest pages; see replayCachedHistory(). In memory only. */
        QHash<QString, CachedHistory> historyCache_;

        /** @brief Counts stores and hand-outs, to know which channel was used longest ago. */
        quint64 historyUses_ = 0;

        /** @brief Most channels kept, and most messages kept for each. */
        static constexpr int kCachedChannels = 8;
        static constexpr int kCachedMessages = 200;

        /** @brief Keeps a channel's newest page, making room by forgetting the one used longest ago. */
        void cacheHistory(const QString& channelId, const QVector<Message>& page, bool hasMore);

        /**
         * @brief Drops what a frame from the server may have made stale.
         *
         * A chat message joins its channel's page in handleChatMessage().
         * Anything else said to everyone may change messages a page holds
         * (an edit, a deletion, a reaction, a pin, a thread, a card, a move):
         * the channel it names is dropped, and every channel when it names
         * none. Only the kinds that never touch messages, settings, emoji,
         * rules, docs, lists, calendars, scheduling and announcements from
         * the server, are let pass. A new tree drops the channels it lost.
         */
        void noteForHistoryCache(Magic magic, const QJsonObject& obj);

        /** @brief What arrived live for the open channel while detached; at most kMaxHeld. */
        QVector<Message> held_;

        /** @brief Most kept in held_: a view left in the past for long does not hold the present in memory. */
        static constexpr int kMaxHeld = 500;

        /** @brief Whether held_ lost its oldest messages to kMaxHeld. */
        bool heldGap_ = false;

        /** @brief Drops the oldest rows once the open channel holds more than kMaxLoadedRows and its view follows the newest. */
        void trimLoadedRows();

        /** @brief Per-channel obfuscation keys, received at login. */
        QHash<QString, uint32_t> channelKeys;

        /** @brief The channel of each thread known; see noteThreadParent(). */
        QHash<QString, QString> threadParents_;

        /** @brief Everyone in the roster, by user id, with every change applied in place. */
        synapsys::model::Roster roster_;

        /** @brief Whether this connection's first roster has arrived; changes before it are dropped. */
        bool rosterKnown_ = false;

        /** @brief Usernames, display names and roles by user id, as the message list was last told. */
        QHash<quint64, QString> rosterNames_;
        QHash<quint64, QString> rosterDisplayNames_;
        QHash<quint64, QVector<quint64>> rosterRoles_;

        /** @brief Avatar hashes already asked for on this connection. */
        QSet<QString> requestedAvatars;

        /** @brief See passwordChangeRequired(). */
        bool passwordChangeRequired_ = false;

        /** @brief How often each picture the server put off has been asked for again. */
        QHash<QString, int> deferredAsks_;
    };

}