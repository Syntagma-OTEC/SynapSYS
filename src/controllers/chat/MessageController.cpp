#include "MessageController.h"

#include <QApplication>

#include "src/vault/AccountFiles.h"
#include "src/store/BlockedUsers.h"
#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"
#include "src/controllers/plexus/PlexusPeople.h"
#include "src/store/AvatarStore.h"
#include "src/content/ChannelTextCodec.h"
#include "src/content/TextSanitize.h"
#include "src/shared/UsernamePolicy.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/ui/chat/UiMessageView.h"
#include "src/model/Post.h"
#include "src/model/ThreadFromServer.h"
#include <QJsonArray>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QListView>
#include <sodium.h>

using synapsys::model::RosterMember;

using synapsys::controller::Frame;
using synapsys::controller::MessageController;
using synapsys::utils::AvatarStore;

namespace {
    /** @brief Whether a decoded key or signature is exactly the length libsodium will read. */
    bool sized(const QByteArray& bytes, int expected) { return bytes.size() == expected; }

    /** @brief An account as the server sent it, made fit to show; false if its username is not one. @return true if it may be kept. */
    bool cleanAccount(QJsonObject& u) {
        if (!synapsys::utils::isValidUsername(u["username"].toString())) return false;

        if (u.contains("displayName"))
            u["displayName"] = synapsys::text::displayName(u["displayName"].toString(), synapsys::model::User::kDisplayNameMaxLength);
        if (u.contains("customStatus"))
            u["customStatus"] = synapsys::text::displayName(u["customStatus"].toString(), synapsys::model::User::kStatusMaxLength);
        if (u.contains("bio"))
            u["bio"] = synapsys::text::withoutControlsKeepingLines(u["bio"].toString(), synapsys::model::User::kBioMaxLength);
        return true;
    }

    /** @brief The accounts of a roster array that cleanAccount() keeps, cleaned. */
    QJsonArray cleanAccounts(const QJsonArray& accounts) {
        QJsonArray kept;
        for (const QJsonValue& v : accounts) {
            QJsonObject u = v.toObject();
            if (cleanAccount(u)) kept.append(u);
            else qWarning() << "Dropped a roster entry whose username no server may accept";
        }
        return kept;
    }

    // Appends a "(Ns)" retry hint when the server sent a TOO_MANY_ATTEMPTS error
    // with a retryAfterSeconds field.
    QString appendRetryInfo(QString message, const QString& code, const QJsonObject& obj) {
        if (code == "TOO_MANY_ATTEMPTS" && obj.contains("retryAfterSeconds")) {
            int wait = obj["retryAfterSeconds"].toInt();
            message += QString(" (%1s)").arg(wait);
        }
        return message;
    }

    // Checks a response's "status" field, case-insensitively, against a set of
    // accepted success values.
    bool isSuccessStatus(const QJsonObject& obj, std::initializer_list<const char*> okValues = {"success"}) {
        QString status = obj["status"].toString().toLower();
        for (const char* ok : okValues) {
            if (status == QLatin1String(ok)) return true;
        }
        return false;
    }

    // The words for a refused answer; empty when it succeeded.
    QString refusal(MessageController& c, const QJsonObject& obj) {
        return isSuccessStatus(obj) ? QString() : c.getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED")));
    }

    // Whether a list was refused; one refused for now says when to ask again.
    bool listRefused(MessageController& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) return false;
        if (f.obj["error"].toString() == QLatin1String("RATE_LIMITED"))
            emit c.requestRefusedForNow(f.magic, f.obj["channelId"].toString(), f.obj["retryAfterSeconds"].toInt());
        return true;
    }
}

MessageController::MessageController(
    UiMessageModel* messageModel,
    QListView* listMessages,
    QObject* parent
) :
    QObject(parent),
    messageModel(messageModel),
    listMessages(listMessages)
{
    // Pictures are not asked for while a password must be chosen; once it is, they are.
    connect(this, &MessageController::passwordChangeCompleted, this, [this] {
        if (rosterKnown_) askForRosterPictures(QVector<RosterMember>(roster_.cbegin(), roster_.cend()));
    });
}

void MessageController::cacheProfilePicture(const QString& username, const QString& profilePicture) {
    if (username.isEmpty() || profilePicture.isEmpty()) return;

    // As many names as the model keeps, and no more.
    if (!profilePictureCache.contains(username) && profilePictureCache.size() >= MessageContext::kMaxCachedAvatars) return;
    profilePictureCache[username] = profilePicture;
}

void MessageController::updateProfilePictureCache(const User& user) {
    const QString username = user.username();
    const QString profilePic = user.profilePicture();
    if (username.isEmpty() || profilePic.isEmpty()) return;

    // Own record, and the only one that still arrives with the image inline, which
    // is why nobody fetches their own avatar back out of the roster. Kept only
    // once the store has taken it: named by its hash, no larger than any avatar.
    if (!AvatarStore::instance().put(user.profilePictureHash(), profilePic)) return;

    cacheProfilePicture(username, profilePic);
    messageModel->context()->setProfilePictureCache(profilePictureCache);
}

void MessageController::loadChannelKeys(const QJsonArray& structure) {
    // Replaced, not merged: a deleted channel's key has no business lingering,
    // and neither does one from the last server logged into.
    channelKeys.clear();
    threadParents_.clear();

    for (const auto& val : structure) {
        for (const auto& chVal : val.toObject()["channels"].toArray()) {
            const QJsonObject chObj = chVal.toObject();
            const QString chId   = chObj["id"].toString();
            const QString keyStr = chObj["key"].toString();
            if (chId.isEmpty() || keyStr.isEmpty()) continue;
            bool ok = false;
            const uint32_t key = static_cast<uint32_t>(keyStr.toLongLong(&ok));
            if (ok) channelKeys[chId] = key;
        }
    }

    // Then the threads the tree carries, each under a channel it has a key for.
    for (const auto& val : structure)
        for (const auto& chVal : val.toObject()["channels"].toArray())
            for (const auto& t : chVal.toObject()["threads"].toArray())
                noteThreadParent(t.toObject()["id"].toString(), chVal.toObject()["id"].toString());
}

void MessageController::handleChannelStructure(const QJsonObject& obj) {
    if (!obj["channels"].isArray()) return;

    const QJsonArray structure = obj["channels"].toArray();
    loadChannelKeys(structure);
    emit channelsLoaded(structure);
}

QString MessageController::wrap(const QString& channelId, const QString& plain) const {
    return hasChannelKey(channelId) ? content::ChannelTextCodec(getChannelKey(channelId)).wrap(plain) : QString();
}

std::optional<QString> MessageController::unwrap(const QString& channelId, const QString& wrapped) const {
    if (wrapped.isEmpty()) return QString();
    if (!hasChannelKey(channelId)) return std::nullopt;
    return content::ChannelTextCodec(getChannelKey(channelId)).unwrap(wrapped);
}

Message MessageController::decryptForDisplay(const Message& msg) const {
    Message displayMsg = msg;
    // A notice carries no text, sealed or otherwise: what it says is written from who and which.
    // A card's words are sealed like any message's.
    if (displayMsg.isNotice()) {
        displayMsg.setContent(QString());
        return displayMsg;
    }

    if (!displayMsg.deleted() && !hasChannelKey(displayMsg.channelId())) {
        displayMsg.setContent(QApplication::translate("MessageController", "label.undecodableMessage"));
    } else if (!displayMsg.deleted()) {
        const std::optional<QString> words = unwrap(displayMsg.channelId(), displayMsg.content());
        const bool opened = words.has_value();
        displayMsg.setContent(words.value_or(QApplication::translate("MessageController", "label.undecodableMessage")));

        // What someone gave a command is sealed like the answer: shown as words, or not at all.
        if (displayMsg.invokerId() != 0 && !displayMsg.invocationArgs().isEmpty())
            displayMsg.setInvocation(displayMsg.invokerId(), displayMsg.invocationKind(), displayMsg.invocationName(),
                                     unwrap(displayMsg.channelId(), displayMsg.invocationArgs()).value_or(QString()));

        // A reflex's post with more than words: its words become the message, the rest its card, with how it was decided.
        // One that could not be opened says so, as any message does.
        if (opened && displayMsg.type() == synapsys::model::MessageKind::ReflexCard && displayMsg.userId() == Message::kReflexAuthorId) {
            QJsonObject card = QJsonDocument::fromJson(displayMsg.content().toUtf8()).object();
            displayMsg.setContent(card.take(QStringLiteral("text")).toString());
            QJsonObject decided = msg.card().value("decided").toObject();
            if (decided.contains("note")) decided["note"] = unwrap(displayMsg.channelId(), decided.value("note").toString()).value_or(QString());
            if (!decided.isEmpty()) card["decided"] = decided;
            displayMsg.setCard(card);
        }

        // A copy made when a thread became a forum post: where the post came from, and what stayed behind.
        const QJsonObject moved = displayMsg.moved();
        if (opened && !moved.isEmpty()) {
            QStringList notes;
            if (const quint64 from = moved["channelId"].toString().toULongLong(); from != 0) {
                const quint64 by = moved["by"].toString().toULongLong();
                // The mover as a mention, not by name: a name is theirs to choose, and would be read as markup here.
                notes << QApplication::translate("MessageController", "label.movedFromThread")
                             .arg(QStringLiteral("<#%1>").arg(from), by != 0 ? QStringLiteral("<@%1>").arg(by) : QString());
            }
            if (const int files = moved["files"].toInt(); files > 0)
                notes << (files == 1 ? QApplication::translate("MessageController", "label.movedOneFile")
                                     : QApplication::translate("MessageController", "label.movedFiles").arg(files));

            const QString said = notes.join(QStringLiteral("\n"));
            if (displayMsg.type() == synapsys::model::MessageKind::Forum) {
                synapsys::model::posts::PostText words = synapsys::model::posts::PostText::fromJson(
                    QJsonDocument::fromJson(displayMsg.content().toUtf8()).object());
                words.body = words.body.trimmed().isEmpty() ? said : words.body + QStringLiteral("\n\n") + said;
                displayMsg.setContent(QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)));
            } else if (displayMsg.type() == synapsys::model::MessageKind::Message) {
                const QString body = displayMsg.content();
                displayMsg.setContent(body.trimmed().isEmpty() ? said : body + QStringLiteral("\n\n") + said);
            }
        }
    }

    return displayMsg;
}

void MessageController::showLocalMessage(const Message& msg) {
    // Away in the past, it waits with what else came: it is merged in when the present is shown again.
    if (detached_) return;
    messageModel->addMessage(msg);
    listMessages->scrollToBottom();
}

void MessageController::dropLocalMessage(const QString& id) {
    messageModel->deleteMessage(id);
}

void MessageController::displayChatMessage(const Message& msg) {
    // A notice has no text of its own; anything else without text is nothing to show.
    if (msg.content().isEmpty() && !msg.deleted() && msg.type() == synapsys::model::MessageKind::Message) return;

    Message displayMsg = decryptForDisplay(msg);
    messageModel->addMessage(displayMsg);
    trimLoadedRows();
    QModelIndex lastIndex = messageModel->index(messageModel->rowCount() - 1, 0);
    listMessages->scrollTo(lastIndex);
}

void MessageController::trimLoadedRows() {
    if (messageModel->rowCount() <= kMaxLoadedRows) return;

    // Only while the view sits at the newest message: someone reading further up keeps what is there.
    auto* view = qobject_cast<UiMessageView*>(listMessages);
    if (!view || !view->followsNewest()) return;

    messageModel->trimToNewest(kTrimmedRows);

    // What is above is not known to be the start any more.
    view->historyStartUnknown();
}

void MessageController::displayChatHistory(const QString& channelId, const QVector<Message>& messages) {
    QList<Message> decrypted;
    decrypted.reserve(messages.size());
    QSet<QString> inPage;

    for (const auto& msg : messages) {
        // Only the page's own: each message is decrypted with its own channel's key.
        if (msg.channelId() != channelId) continue;
        if (msg.content().isEmpty() && !msg.deleted() && msg.type() == synapsys::model::MessageKind::Message) continue;
        decrypted.append(decryptForDisplay(msg));
        inPage.insert(msg.id());
    }

    // What arrived live while the page was on its way stays, after it,
    // unless the page has it already.
    for (const Message& live : messageModel->messages())
        if (!inPage.contains(live.id())) {
            decrypted.append(live);
            inPage.insert(live.id());
        }

    // Answers only this user sees, among the rest where they were given.
    if (localMessages_)
        for (const Message& local : localMessages_()) {
            if (inPage.contains(local.id())) continue;
            auto at = std::find_if(decrypted.begin(), decrypted.end(), [&](const Message& m) { return m.timestamp() > local.timestamp(); });
            decrypted.insert(at, local);
        }

    messageModel->setMessages(decrypted);
    listMessages->scrollToBottom();
}

QString MessageController::getErrorMessage(const QString& codeOrMsg) {
    static const QHash<QString, QString> kErrorKeys = {
        {"CREDENTIALS",        "messageBox.invalidCredentials.error"},
        {"BAD_ACCOUNT_ID",     "messageBox.badAccountId.error"},
        {"ACCOUNT_CHANGED",    "messageBox.accountChanged.error"},
        {"USER_NOT_FOUND",     "messageBox.userNotFound.error"},
        {"MISSING_FIELDS",     "messageBox.missingFields.error"},
        {"INVALID_JSON",       "messageBox.invalidJSON.error"},
        {"INVALID_FORMAT",     "messageBox.invalidJSON.error"},
        {"USER_EXISTS",        "messageBox.userExists.error"},
        {"INVITE_EXPIRED",     "messageBox.inviteExpired.error"},
        {"INVITE_ALREADY_USED","messageBox.inviteAlreadyUsed.error"},
        {"INVITE_INVALID",     "messageBox.inviteInvalid.error"},
        {"TOO_MANY_INVITES",   "messageBox.tooManyInvites.error"},
        {"TOO_MANY_ATTEMPTS",  "messageBox.tooManyAttempts.error"},
        {"ACTION_FAILED",      "messageBox.actionFailed.error"},
        {"READ_ONLY",          "messageBox.readOnly.error"},
        {"WRONG_PASSWORD",     "messageBox.invalidCredentials.error"},
        {"AVATAR_TOO_LARGE",   "messageBox.avatarTooLarge.error"},
        {"NOT_CONNECTED",      "messageBox.notLoggedIn.error"},
        {"SERVER_BUSY",        "messageBox.serverBusy.error"},
        // Asked for a proof of work twice over and still refused: as busy as that.
        {"POW_REQUIRED",       "messageBox.serverBusy.error"},
        {"SERVER_ERROR",       "messageBox.serverError.error"},
        {"INVALID_USERNAME",   "messageBox.invalidUsername.error"},
        {"ALREADY_LOGGED_IN",  "messageBox.alreadyLoggedIn.error"},
        {"MAILBOX_FULL",       "messageBox.mailboxFull.error"},
        {"AVATAR_INVALID",     "messageBox.avatarInvalid.error"},
        {"NAME_INVALID",       "messageBox.serverNameInvalid.error"},
        {"MOTD_TOO_LONG",      "messageBox.motdTooLong.error"},
        {"PICTURE_TOO_LARGE",  "messageBox.avatarTooLarge.error"},
        {"PICTURE_INVALID",    "messageBox.avatarInvalid.error"},
        {"MESSAGE_TOO_LONG",   "messageBox.messageTooLong.error"},
        {"CONTENT_INVALID",    "messageBox.contentInvalid.error"},
        {"ATTACHMENT_INVALID", "messageBox.attachmentInvalid.error"},
        {"PASSWORD_CHANGED",   "messageBox.passwordChanged.error"},
        {"RESUME_REFUSED",     "messageBox.resumeRefused.error"},
        {"SESSION_REVOKED",    "messageBox.sessionRevoked.error"},
        {"FORBIDDEN",          "messageBox.forbidden.error"},
        {"NO_DM_SESSION",      "messageBox.noDmSession.error"},
        {"PASSWORD_CHANGE_REQUIRED", "messageBox.passwordChangeRequired.error"},
        {"CODE_IS_PASSWORD",   "messageBox.codeIsPassword.error"},
        {"PASSWORD_IS_CODE",   "messageBox.passwordIsCode.error"},
        {"NOTHING_TO_REMOVE",  "messageBox.nothingToRemove.error"},
        {"RATE_LIMITED",       "messageBox.rateLimited.error"},
        {"CHANNEL_NOT_FOUND",  "messageBox.channelNotFound.error"},
        {"REFLEX_CHANNEL",     "messageBox.reflexChannel.error"},
        {"INSUFFICIENT_RANK",  "messageBox.insufficientRank.error"},
        {"BIO_TOO_LONG",       "messageBox.bioTooLong.error"},
        {"STATUS_TOO_LONG",    "messageBox.statusTooLong.error"},
        {"DISPLAY_NAME_TOO_LONG", "messageBox.displayNameTooLong.error"},
        {"DISPLAY_NAME_TAKEN", "messageBox.displayNameTaken.error"},
        {"DISPLAY_NAME_INVALID", "messageBox.displayNameInvalid.error"},
        {"BANNER_TOO_LARGE",   "messageBox.bannerTooLarge.error"},
        {"BANNER_INVALID",     "messageBox.bannerInvalid.error"},
        {"CANNOT_GRANT",       "messageBox.cannotGrant.error"},
        {"ROLE_NOT_FOUND",     "messageBox.roleNotFound.error"},
        {"NAME_TAKEN",         "messageBox.roleNameTaken.error"},
        {"INVALID_NAME",       "messageBox.roleNameInvalid.error"},
        {"INVALID_PERMISSIONS","messageBox.rolePermissionsInvalid.error"},
        {"BUILTIN",            "messageBox.roleBuiltin.error"},
        {"DIVIDER",            "messageBox.roleDivider.error"},
        {"HAS_PERMISSIONS",    "messageBox.roleHasPermissions.error"},
        {"CANNOT_TARGET_SELF", "messageBox.cannotTargetSelf.error"},
        {"OWNER_CANNOT_DELETE","messageBox.ownerCannotDelete.error"},
        {"UNKNOWN_ACTION",     "messageBox.actionFailed.error"},
        {"TOO_MANY_SESSIONS",  "messageBox.tooManySessions.error"},
        {"THREAD_EXISTS",      "messageBox.threadExists.error"},
        {"THREAD_LIMIT",       "messageBox.threadLimit.error"},
        {"THREAD_NOT_FOUND",   "messageBox.threadNotFound.error"},
        {"MESSAGE_NOT_FOUND",  "messageBox.messageNotFound.error"},
        {"CARD_CLOSED",        "messageBox.cardClosed.error"},
        {"RULES_NOT_AGREED",   "messageBox.rulesNotAgreed.error"},
        {"TIMED_OUT",          "messageBox.timedOut.error"},
        {"VOICE_UNAVAILABLE",  "messageBox.voiceUnavailable.error"},
        {"CALL_FULL",          "messageBox.callFull.error"},
        {"NO_TICKET",          "messageBox.noTicket.error"},
        {"NOT_IN_CALL",        "messageBox.notInCall.error"},
        {"NO_SESSION",         "messageBox.noWatchSession.error"},
        {"SESSION_EXISTS",     "messageBox.watchSessionExists.error"},
        {"ROOM_NOT_FOUND",     "messageBox.roomNotFound.error"},
        {"ROOM_FULL",          "messageBox.roomFull.error"},
        {"STREAMS_FULL",       "messageBox.streamsFull.error"},
        {"ROOM_SHARE_TAKEN",   "messageBox.roomShareTaken.error"},
        {"TOO_MANY_ROOMS",     "messageBox.tooManyRooms.error"},
        {"TEMPORARY_ROOMS_OFF","messageBox.temporaryRoomsOff.error"},
        {"INVALID_LIMIT",      "messageBox.invalidLimit.error"},
        {"INVALID_SETTINGS",   "messageBox.invalidSettings.error"},
        {"BLOCKED",            "messageBox.blocked.error"},
        {"BLOCKED_BY_YOU",     "messageBox.blockedByYou.error"},
        {"CANNOT_BLOCK_SELF",  "messageBox.cannotBlockSelf.error"},
        {"BLOCK_LIMIT",        "messageBox.blockLimit.error"},
        {"CHANNEL_LOCKED",     "messageBox.channelLocked.error"},
        {"SLOW_MODE",          "messageBox.slowMode.error"},
        {"FORWARD_INVALID",    "messageBox.forwardInvalid.error"},
        {"INVITES_PAUSED",     "messageBox.invitesPaused.error"},
        {"CANNOT_TIME_OUT_ADMIN", "messageBox.cannotTimeOutAdmin.error"},
        {"NOT_TIMED_OUT",      "messageBox.notTimedOut.error"},
        {"NOT_PAUSED",         "messageBox.notPaused.error"},
        {"INVALID_DURATION",   "messageBox.invalidDuration.error"},
        {"INVALID_REASON",     "messageBox.invalidReason.error"},
        {"INVALID_SLOW_MODE",  "messageBox.invalidSlowMode.error"},
        {"TOO_MANY_ROLES",     "messageBox.tooManyRoles.error"},
        {"RULES_CHANGED",      "messageBox.rulesChanged.error"},
        {"RULES_EXISTS",       "messageBox.rulesExists.error"},
        {"NO_RULES",           "messageBox.noRules.error"},
        {"NOT_SELF_ASSIGNABLE","messageBox.notSelfAssignable.error"},
        {"NOT_EVERYDAY",       "messageBox.notEveryday.error"},
        {"GROUP_FULL",         "messageBox.groupFull.error"},
        {"LOCK_EXEMPT",        "messageBox.lockExempt.error"},
        {"ALREADY_HELD",       "messageBox.alreadyHeld.error"},
        {"NOT_HELD",           "messageBox.notHeld.error"},
        {"ROLE_TWICE",         "messageBox.roleTwice.error"},
        {"ALBUM_NOT_FOUND",    "messageBox.albumNotFound.error"},
        {"ALBUM_LIMIT",        "messageBox.albumLimit.error"},
        {"ALBUM_FULL",         "messageBox.albumFull.error"},
        {"AUDIO_ONLY",         "messageBox.albumAudioOnly.error"},
        {"TOO_MANY_GROUPS",    "messageBox.tooManyGroups.error"},
        {"TOO_MANY_PAGE_ROLES","messageBox.tooManyPageRoles.error"},
        {"INVALID_GROUP_NAME", "messageBox.invalidGroupName.error"},
        {"INVALID_MODE",       "messageBox.invalidMode.error"},
        {"DESCRIPTION_TOO_LONG","messageBox.descriptionTooLong.error"},
        {"TITLE_TOO_LONG",     "messageBox.titleTooLong.error"},
        {"STAGE_FULL",         "messageBox.stageFull.error"},
        {"NOT_STAGE",          "messageBox.notStage.error"},
        {"NOT_ON_STAGE",       "messageBox.notOnStage.error"},
        {"ON_STAGE",           "messageBox.onStage.error"},
        {"HANDS_OFF",          "messageBox.handsOff.error"},
        {"CANNOT_SPEAK",       "messageBox.cannotSpeak.error"},
        {"INVALID_SPEAKERS",   "messageBox.invalidSpeakers.error"},
        {"ABOUT_TOO_LONG",     "messageBox.aboutTooLong.error"},
        {"TAGS_REQUIRED",      "messageBox.tagsRequired.error"},
        {"TAG_UNKNOWN",        "messageBox.tagUnknown.error"},
        {"POST_NOT_FOUND",     "messageBox.postNotFound.error"},
        {"POST_LOCKED",        "messageBox.postLocked.error"},
        {"THREAD_LOCKED",      "messageBox.threadLocked.error"},
        {"THREAD_ARCHIVED",    "messageBox.threadArchived.error"},
        {"ALREADY_MOVED",      "messageBox.alreadyMoved.error"},
        {"NOTHING_TO_MOVE",    "messageBox.nothingToMove.error"},
        {"PRIVATE_THREAD",     "messageBox.privateThread.error"},
        {"PRIVATE_THREAD_LIMIT", "messageBox.privateThreadLimit.error"},
        {"TOO_LONG",           "messageBox.threadTooLong.error"},
        {"NOT_QA",             "messageBox.notQa.error"},
        {"OWN_ANSWER",         "messageBox.ownAnswer.error"},
        {"DUPLICATE",          "messageBox.postDuplicate.error"},
        {"ORIGINAL_NOT_FOUND", "messageBox.originalNotFound.error"},
        {"ORIGINAL_DUPLICATE", "messageBox.originalDuplicate.error"},
        {"TARGET_NOT_FOUND",   "messageBox.mergeTargetNotFound.error"},
        {"TOO_LARGE",          "messageBox.mergeTooLarge.error"},
        {"PAGE_NOT_FOUND",     "messageBox.pageNotFound.error"},
        {"PARENT_NOT_FOUND",   "messageBox.pageParentNotFound.error"},
        {"TOO_DEEP",           "messageBox.pageTooDeep.error"},
        {"PAGE_LIMIT",         "messageBox.pageLimit.error"},
        {"TEMPLATE_LIMIT",     "messageBox.templateLimit.error"},
        {"TEMPLATE_NOT_FOUND", "messageBox.templateNotFound.error"},
        {"DUE_REQUIRED",       "messageBox.dueRequired.error"},
        {"INVALID_TIME",       "messageBox.invalidTime.error"},
        {"SCHEDULE_LIMIT",     "messageBox.scheduleLimit.error"},
        {"SCHEDULE_NOT_FOUND", "messageBox.scheduleNotFound.error"},
        {"NOT_ASKED",          "messageBox.notAsked.error"},
        {"COMMENT_NOT_FOUND",  "messageBox.commentNotFound.error"},
        {"COMMENT_LIMIT",      "messageBox.commentLimit.error"},
        {"REPLY_LIMIT",        "messageBox.replyLimit.error"},
        {"SUGGESTION_SETTLED", "messageBox.suggestionSettled.error"},
        {"NOT_LOCKED",         "messageBox.pageNotLocked.error"},
        {"LOCKED",             "messageBox.pageLocked.error"},
        {"HOLD_LIMIT",         "messageBox.pageHoldLimit.error"},
        {"ITEM_NOT_FOUND",     "messageBox.itemNotFound.error"},
        {"COLUMN_NOT_FOUND",   "messageBox.columnNotFound.error"},
        {"LABEL_NOT_FOUND",    "messageBox.labelNotFound.error"},
        {"ASSIGNEE_INVALID",   "messageBox.assigneeInvalid.error"},
        {"ITEM_LIMIT",         "messageBox.itemLimit.error"},
        {"EVENT_NOT_FOUND",    "messageBox.eventNotFound.error"},
        {"EVENT_LIMIT",        "messageBox.eventLimit.error"},
        {"PLACE_NOT_FOUND",    "messageBox.placeNotFound.error"},
        {"POLL_NOT_FOUND",     "messageBox.pollNotFound.error"},
        {"POLL_CLOSED",        "messageBox.pollClosed.error"},
        {"TOO_SOON",           "messageBox.tooSoon.error"},
        {"VERSION_CHANGED",    "messageBox.pageVersionChanged.error"},
        {"VERSION_NOT_FOUND",  "messageBox.pageVersionNotFound.error"},
        {"ANSWER_REQUIRED",    "messageBox.answerRequired.error"},
        {"ANSWER_TOO_LONG",    "messageBox.answerTooLong.error"},
        {"TOO_MANY_ANSWERS",   "messageBox.invalidJSON.error"},
        {"TOO_MANY_THREADS",   "messageBox.tooManyThreads.error"},
        {"ROLE_CHANGED",       "messageBox.roleChanged.error"},
        {"ACCOUNT_NOT_FOUND",  "messageBox.recoveryAccountNotFound.error"},
        {"MISSING_ACCOUNT_ID", "messageBox.missingFields.error"},
        {"INVALID_SIGNATURE",  "messageBox.recoveryInvalidSignature.error"},
        {"NO_PENDING_CHALLENGE", "messageBox.recoveryNoChallenge.error"},
        {"INVALID_CODE",       "messageBox.recoveryInvalidCode.error"},
        {"UPDATE_FAILED",      "messageBox.recoveryUpdateFailed.error"},
    };

    // A code this client does not know is the server's own words, and those
    // are not shown: they could say anything, in any voice. The log keeps
    // them, on one line, for whoever looks into it.
    auto it = kErrorKeys.find(codeOrMsg);
    if (it == kErrorKeys.end()) {
        qWarning() << "Unknown error code from the server:"
                   << synapsys::text::leftCodePoints(synapsys::text::withoutControls(codeOrMsg), 64);
        return QApplication::translate("MessageController", "messageBox.unknownError.error");
    }
    return QApplication::translate("MessageController", it->toUtf8().constData());
}

void MessageController::handleLoginResponse(const QJsonObject& obj) {
    if (isSuccessStatus(obj)) {
        if (obj.contains("user") && obj["user"].isObject()) {
            QJsonObject userObj = obj["user"].toObject();
            const bool usernameFits = cleanAccount(userObj);
            User user = User::fromJsonObject(userObj);

            // The account id names this device's files for the account; one
            // that is not shaped like an id is a server not to log in to.
            // Nor is one that names the account in a way no server may.
            if (!user.username().isEmpty()
                && (!usernameFits || !synapsys::network::AccountFiles::isAccountId(user.accountId()))) {
                emit loginFailed(getErrorMessage(QStringLiteral("BAD_ACCOUNT_ID")));
                return;
            }

            if (!user.username().isEmpty()) {
                // A reconnect is a fresh session: anything asked for on the
                // old socket was never answered and has to be askable again.
                requestedAvatars.clear();
                deferredAsks_.clear();
                roster_.clear();
                rosterKnown_ = false;
                // Pictures are known by username, and names are per server:
                // nothing learned on the last login carries into this one.
                profilePictureCache.clear();
                messageModel->context()->setAvatarScope(QString());
                // Nothing said while away reached the pages kept.
                historyCache_.clear();
                passwordChangeRequired_ = user.mustChangePassword();

                updateProfilePictureCache(user);
                // Whom this account blocked, before any message that would show them arrives.
                synapsys::network::BlockedUsers::instance().reset(obj["blocks"].toArray());
                // Absent means off.
                emit gifSearchAvailable(obj["gifSearch"].toBool(false));
                // Absent or zero: the composer keeps its default.
                emit attachmentLimitReceived(obj["attachmentMaxBytes"].toInteger(0));
                emit limitsReceived(obj["limits"].toObject());
                emit expressionsReceived(obj["expressions"].toArray());
                emit motdReceived(obj["motd"].toString());
                // Its animated picture only by hash: asked for by whoever shows it.
                emit serverPictureAnnounced(obj["serverPicture"].toObject().value("animated").toString());
                emit rulesStateReceived(obj["rules"].toObject());
                // Roles before the login itself: what the menus offer is decided
                // from them the moment the account is known.
                emit rolesReceived(obj["roles"].toArray());
                // Before the login itself too, so nothing shows the wrong presence first.
                emit presenceChoiceReceived(obj["presence"].toString());

                // Calls with linked servers' people: what this server offers for them; absent means nothing.
                const QJsonObject calls = obj.contains("calls") ? obj["calls"].toObject() : userObj["calls"].toObject();
                emit ownCallFlagsReceived(calls["host"].toBool(false), calls["relay"].toBool(false));

                // Requests from other servers: linked unless the profile says off; the profile shared unless it says nobody.
                const QJsonObject& own = obj.contains("plexusRequests") ? obj : userObj;
                emit plexusRequestsReceived(own["plexusRequests"].toString() == QLatin1String("off") ? QStringLiteral("off") : QStringLiteral("linked"),
                                            own["plexusProfile"].toString() != QLatin1String("nobody"));
                emit loginSuccessful(user);

                if (obj.contains("channels") && obj["channels"].isArray()) {
                    QJsonArray channelsArray = obj["channels"].toArray();
                    // Keys first: whatever reacts to the tree may decrypt.
                    loadChannelKeys(channelsArray);
                    emit channelsLoaded(channelsArray);
                } else {
                    qWarning() << "Login success but no channels array in payload";
                }
            } else {
                emit loginFailed("Invalid user data in response");
            }
        } else {
            emit loginFailed("Missing user object in success response");
        }
        return;
    }

    QString errorMsg = obj["error"].toString(obj["message"].toString("Login failed"));
    QString displayMsg = appendRetryInfo(getErrorMessage(errorMsg), errorMsg, obj);
    emit loginFailed(displayMsg);
}

void MessageController::handleRegisterResponse(const QJsonObject& obj) {
    if (isSuccessStatus(obj, {"success", "register_ok"})) {
        if (obj.contains("user") && obj["user"].isObject()) {
            QJsonObject userObj = obj["user"].toObject();
            const bool usernameFits = cleanAccount(userObj);
            User user = User::fromJsonObject(userObj);
            const QString givenId = obj["accountId"].toString();
            if (!user.username().isEmpty()
                && (!usernameFits || !synapsys::network::AccountFiles::isAccountId(givenId) || user.accountId() != givenId)) {
                emit registerFailed(getErrorMessage(QStringLiteral("BAD_ACCOUNT_ID")));
                return;
            }

            if (!user.username().isEmpty())
                emit registerSuccessful(user, givenId);
        }
        return;
    }

    QString errorMsg = obj["error"].toString("Registration failed");
    QString displayMsg = appendRetryInfo(getErrorMessage(errorMsg), errorMsg, obj);
    emit registerFailed(displayMsg);
}

void MessageController::handleUpdateResponse(const QJsonObject& obj) {
    if (isSuccessStatus(obj, {"success", "update_ok"})) {
        if (obj.contains("user")) {
            QJsonObject userObj = obj["user"].toObject();
            if (!cleanAccount(userObj)) return;

            User user = User::fromJsonObject(userObj);
            if (!user.username().isEmpty()) {
                updateProfilePictureCache(user);
                emit updateSuccessful(user);

                if (passwordChangeRequired_ && !user.mustChangePassword()) {
                    passwordChangeRequired_ = false;
                    emit passwordChangeCompleted();
                }
            }
        }
        return;
    }

    QString errorMsg = obj["error"].toString("Update failed");
    emit updateFailed(getErrorMessage(errorMsg));
}

void MessageController::handleRecoveryResponse(const QJsonObject& obj) {
    if (isSuccessStatus(obj)) {
        emit recoverySuccessful();
    } else {
        // The server's code, in this client's words: never its own.
        const QString code = obj["error"].toString(QStringLiteral("SERVER_ERROR"));
        emit recoveryFailed(appendRetryInfo(getErrorMessage(code), code, obj));
    }
}

void MessageController::handleBackupRegenerateResponse(const QJsonObject& obj) {
    if (isSuccessStatus(obj)) {
        emit backupCodeRegenerationAccepted();
        return;
    }

    const QString errorMsg = obj["error"].toString("Backup code regeneration failed");
    const QString text = getErrorMessage(errorMsg);
    emit backupCodeRegenerationFailed(text);
    emit backupCodeRegenerationRefused(obj["error"].toString(QStringLiteral("SERVER_ERROR")), text);
}

void MessageController::handleAccountDeleteResponse(const QJsonObject& obj) {
    if (isSuccessStatus(obj)) {
        emit accountDeleted();
        return;
    }

    const QString code = obj["error"].toString("SERVER_ERROR");
    emit accountDeletionFailed(appendRetryInfo(getErrorMessage(code), code, obj));
}

void MessageController::handleRecoveryProvisionResponse(const QJsonObject& obj) {
    if (isSuccessStatus(obj)) {
        emit recoveryProvisionAccepted();
        return;
    }

    const QString errorMsg = obj["error"].toString("Recovery setup failed");
    emit recoveryProvisionFailed(getErrorMessage(errorMsg));
}

void MessageController::handleChatMessage(const QJsonObject& obj) {
    if (obj.contains("message") && obj["message"].isObject()) {
        QJsonObject msgObj = obj["message"].toObject();
        Message msg = Message::fromJsonObject(msgObj);

        // A kept page grows with what is said in its channel, as it is said.
        if (auto kept = historyCache_.find(msg.channelId()); kept != historyCache_.end()) {
            const bool known = std::any_of(kept->messages.cbegin(), kept->messages.cend(),
                                           [&msg](const Message& m) { return m.id() == msg.id(); });
            if (!known) kept->messages.append(msg);
            if (kept->messages.size() > kCachedMessages) {
                kept->messages.removeFirst();
                kept->hasMore = true;
            }
        }

        if (!msg.channelId().isEmpty())
            emit channelMessageArrived(msg);

        // Only the open channel's reaches the view, which conversations share:
        // none without a channel, and none while no channel is open.
        const bool shown = !currentChannelId.isEmpty() && msg.channelId() == currentChannelId;
        if (shown && detached_) {
            // Shown once the view has caught up with the present, not under the past.
            held_.append(msg);
            if (held_.size() > kMaxHeld) {
                held_.removeFirst();
                heldGap_ = true;
            }
        } else if (shown) {
            emit chatMessageReceived(msg);
        }
    } else {
        qWarning() << "Invalid chat message payload";
    }
}

void MessageController::handleMessageEditBroadcast(const QJsonObject& obj) {
    QString messageId  = obj["messageId"].toString();
    QString newContent = obj["content"].toString();
    QString channelId  = obj["channelId"].toString();
    if (!messageId.isEmpty())
        emit messageEdited(messageId, newContent, channelId);
}

void MessageController::handleMessageDeleteBroadcast(const QJsonObject& obj) {
    QString messageId = obj["messageId"].toString();
    QString channelId = obj["channelId"].toString();
    bool hard         = obj["hard"].toBool(false);
    if (!messageId.isEmpty())
        emit messageDeleted(messageId, channelId, hard);
}

void MessageController::handleChannelHistory(const QJsonObject& obj) {
    if (obj.contains("error")) {
        qWarning() << "Channel history refused:" << obj["error"].toString();
        emit channelHistoryFailed(obj["channelId"].toString(), obj["error"].toString(), obj["retryAfterSeconds"].toInt());
        return;
    }

    if (!obj.contains("channelId") || !obj.contains("messages") || !obj["messages"].isArray()) {
        qWarning() << "Invalid channel history response";
        return;
    }

    QString channelId  = obj["channelId"].toString();
    bool    hasMore    = obj["hasMore"].toBool(false);
    // Every page says where it started; the first one starts nowhere.
    const bool isPagination = !obj["before"].toString().isEmpty();
    QJsonArray msgsArray = obj["messages"].toArray();

    QVector<Message> messages;
    messages.reserve(msgsArray.size());
    for (const auto& val : msgsArray) {
        if (!val.isObject()) continue;
        messages.append(Message::fromJsonObject(val.toObject()));
    }

    if (obj.contains("around"))
        emit aroundMessagesReceived(channelId, obj["around"].toString(), messages, hasMore, obj["hasNewer"].toBool());
    else if (obj.contains("after"))
        emit newerMessagesReceived(channelId, messages, obj["hasNewer"].toBool());
    else if (isPagination)
        emit olderMessagesReceived(channelId, messages, hasMore);
    else {
        cacheHistory(channelId, messages, hasMore);
        emit channelHistoryReceived(channelId, messages, hasMore);
    }
}

bool MessageController::replayCachedHistory(const QString& channelId) {
    auto it = historyCache_.find(channelId);
    if (it == historyCache_.end()) return false;

    it->used = ++historyUses_;
    const QVector<Message> messages = it->messages;
    const bool hasMore = it->hasMore;

    // Later, as an answer would come: whoever asked is still setting up.
    QMetaObject::invokeMethod(this, [this, channelId, messages, hasMore] {
        emit channelHistoryReceived(channelId, messages, hasMore);
    }, Qt::QueuedConnection);
    return true;
}

void MessageController::cacheHistory(const QString& channelId, const QVector<Message>& page, bool hasMore) {
    if (channelId.isEmpty()) return;

    if (!historyCache_.contains(channelId) && historyCache_.size() >= kCachedChannels) {
        auto oldest = historyCache_.begin();
        for (auto it = historyCache_.begin(); it != historyCache_.end(); ++it)
            if (it->used < oldest->used) oldest = it;
        historyCache_.erase(oldest);
    }

    CachedHistory& kept = historyCache_[channelId];
    kept.messages = page.size() > kCachedMessages ? page.mid(page.size() - kCachedMessages) : page;
    kept.hasMore = hasMore || page.size() > kCachedMessages;
    kept.used = ++historyUses_;
}

void MessageController::noteForHistoryCache(Magic magic, const QJsonObject& obj) {
    if (historyCache_.isEmpty()) return;

    // A new tree: what is no longer in it is no longer this account's to read.
    if (magic == Magic::ChannelStructure) {
        QSet<QString> shown;
        for (const QJsonValue& cat : obj["channels"].toArray())
            for (const QJsonValue& ch : cat.toObject()["channels"].toArray()) {
                shown.insert(ch.toObject()["id"].toString());
                for (const QJsonValue& t : ch.toObject()["threads"].toArray()) shown.insert(t.toObject()["id"].toString());
            }
        for (auto it = historyCache_.begin(); it != historyCache_.end();)
            it = shown.contains(it.key()) ? std::next(it) : historyCache_.erase(it);
        return;
    }

    // Only what the server says to everyone changes what others wrote.
    const auto bits = static_cast<quint32>(magic);
    if ((bits & 0xF0000000u) != 0x20000000u) return;

    switch ((bits >> 16) & 0xFFu) {
    case 0x0C: case 0x0D: case 0x10: case 0x12: case 0x13: case 0x15: case 0x16: case 0x18: case 0xEE:
        return;
    default:
        break;
    }

    QStringList named;
    for (const char* key : { "channelId", "sourceChannelId", "targetChannelId" })
        if (const QString id = obj[QLatin1String(key)].toString(); !id.isEmpty()) named << id;
    const QJsonObject thread = obj["thread"].toObject();
    for (const char* key : { "channelId", "id" })
        if (const QString id = thread[QLatin1String(key)].toString(); !id.isEmpty()) named << id;
    if (const QString id = obj["threadId"].toString(); !id.isEmpty()) named << id;

    if (named.isEmpty()) historyCache_.clear();
    for (const QString& id : named) historyCache_.remove(id);
}

void MessageController::handleUnreadResponse(const QJsonObject& obj) {
    if (obj.contains("error")) {
        qWarning() << "Unread query refused:" << obj["error"].toString();
        if (obj["error"].toString() == QLatin1String("RATE_LIMITED"))
            emit requestRefusedForNow(Magic::ChannelUnreadResponse, QString(), obj["retryAfterSeconds"].toInt());
        return;
    }

    emit unreadStateReceived(obj["channels"].toArray());
}

void MessageController::handleLookupResponse(const QJsonObject& obj) {
    if (obj.contains("error")) {
        qWarning() << "Message lookup refused:" << obj["error"].toString();
        return;
    }

    QVector<Message> messages;
    for (const auto& v : obj["messages"].toArray())
        if (v.isObject()) messages.append(Message::fromJsonObject(v.toObject()));

    QStringList missing;
    for (const auto& v : obj["missing"].toArray())
        missing << v.toString();

    emit messagesLookedUp(messages, missing);
}


void MessageController::handleUserListUpdate(const QJsonObject& obj) {
    // Read once, here, and kept by id: every change after this one is applied
    // in place, and only what it names goes any further.
    roster_.clear();
    for (const char* key : { "activeUsers", "inactiveUsers" }) {
        const bool connected = qstrcmp(key, "activeUsers") == 0;
        for (const QJsonValue& v : cleanAccounts(obj[QLatin1String(key)].toArray())) {
            const RosterMember m = RosterMember::fromJson(v.toObject(), connected);
            if (m.userId != 0) roster_.insert(m.userId, m);
        }
    }
    rosterKnown_ = true;

    const QVector<RosterMember> everyone(roster_.cbegin(), roster_.cend());
    noteRosterMembers(everyone, {}, true);
    askForRosterPictures(everyone);

    emit rosterReset(roster_);
    emit userListUpdated();
}

void MessageController::handleUserListDelta(const QJsonObject& obj) {
    if (!rosterKnown_) return;

    // Every account the change names leaves its old place first.
    QVector<quint64> removed;
    for (const QJsonValue& v : obj["removed"].toArray()) {
        const quint64 id = v.toString().toULongLong();
        if (id != 0 && roster_.remove(id)) removed.append(id);
    }

    // An entry that cannot be kept still takes the old one out of the list;
    // one that reads as it did changes nothing further down.
    QVector<RosterMember> changed;
    for (const QJsonValue& v : obj["changed"].toArray()) {
        QJsonObject entry = v.toObject();
        const quint64 id = entry["userId"].toString().toULongLong();
        if (id == 0) continue;

        if (!cleanAccount(entry)) {
            if (roster_.remove(id)) removed.append(id);
            continue;
        }

        const RosterMember m = RosterMember::fromJson(entry, entry["online"].toBool());
        const auto it = roster_.constFind(id);
        if (it != roster_.constEnd() && *it == m) continue;
        roster_.insert(id, m);
        changed.append(m);
    }
    if (changed.isEmpty() && removed.isEmpty()) return;

    noteRosterMembers(changed, removed, false);
    askForRosterPictures(changed);

    emit rosterChanged(changed, removed);
    emit userListUpdated();
}

void MessageController::noteRosterMembers(const QVector<RosterMember>& changed, const QVector<quint64>& removed, bool whole) {
    // Pictures first: an author's avatar is found through whatever name the
    // maps below yield, so the new picture has to be in place before them.
    // Only a picture the store holds under the hash the roster names.
    QMap<QString, QString> pictures;
    for (const RosterMember& m : changed) {
        if (m.avatarHash.isEmpty() || !AvatarStore::instance().holds(m.avatarHash)) continue;
        const QString image = AvatarStore::instance().get(m.avatarHash);
        if (image.isEmpty() || profilePictureCache.value(m.username) == image) continue;
        cacheProfilePicture(m.username, image);
        if (profilePictureCache.contains(m.username)) pictures.insert(m.username, image);
    }
    if (!pictures.isEmpty()) messageModel->context()->setProfilePictureCache(pictures);

    // Who is someone new, or holds other roles than before: what can change
    // who sees which channel. Someone leaving changes nothing there.
    bool names = whole, roles = whole, rolesMoved = false;
    if (whole) {
        QHash<quint64, QString> byId, shown;
        QHash<quint64, QVector<quint64>> held;
        for (const RosterMember& m : changed) {
            byId.insert(m.userId, m.username);
            if (!m.displayName.isEmpty()) shown.insert(m.userId, m.displayName);
            held.insert(m.userId, m.roles);

            const auto before = rosterRoles_.constFind(m.userId);
            rolesMoved = rolesMoved || before == rosterRoles_.constEnd() || *before != m.roles;
        }
        rosterNames_ = std::move(byId);
        rosterDisplayNames_ = std::move(shown);
        rosterRoles_ = std::move(held);
    } else {
        for (const quint64 id : removed) {
            names |= rosterNames_.remove(id) > 0;
            names |= rosterDisplayNames_.remove(id) > 0;
            roles |= rosterRoles_.remove(id) > 0;
        }

        for (const RosterMember& m : changed) {
            const auto name = rosterNames_.constFind(m.userId);
            if (name == rosterNames_.constEnd() || *name != m.username) {
                names = true;
                rosterNames_.insert(m.userId, m.username);
            }

            if (rosterDisplayNames_.value(m.userId) != m.displayName) {
                names = true;
                if (m.displayName.isEmpty()) rosterDisplayNames_.remove(m.userId);
                else rosterDisplayNames_.insert(m.userId, m.displayName);
            }

            const auto before = rosterRoles_.constFind(m.userId);
            if (before == rosterRoles_.constEnd() || *before != m.roles) {
                roles = rolesMoved = true;
                rosterRoles_.insert(m.userId, m.roles);
            }
        }
    }

    if (names) messageModel->context()->setUserNames(rosterNames_, rosterDisplayNames_);
    if (roles) messageModel->context()->setUserRoles(rosterRoles_);
    if (rolesMoved) emit memberRolesChanged();
}

void MessageController::askForRosterPictures(const QVector<RosterMember>& members) {
    // Refused until the password is set, and asked for once it is; a hash
    // asked for on this connection is not asked again. Whether one is held is
    // asked of the disk without reading it: a banner is read when a card opens.
    if (passwordChangeRequired_) return;

    QStringList toFetch;
    for (const RosterMember& m : members)
        for (const QString& hash : { m.avatarHash, m.bannerHash }) {
            if (hash.isEmpty() || requestedAvatars.contains(hash) || AvatarStore::instance().holds(hash)) continue;
            requestedAvatars.insert(hash);
            toFetch << hash;
        }

    if (!toFetch.isEmpty())
        emit avatarsNeeded(toFetch);
}

void MessageController::requestPictures(const QStringList& hashes) {
    QStringList wanted;
    for (const QString& hash : hashes) {
        if (requestedAvatars.contains(hash) || AvatarStore::instance().holds(hash)) continue;
        requestedAvatars.insert(hash);
        wanted << hash;
    }

    if (!wanted.isEmpty()) emit avatarsNeeded(wanted);
}

void MessageController::handleAvatarResponse(const QJsonObject& obj) {
    const QJsonObject avatars = obj["avatars"].toObject();
    if (avatars.isEmpty()) return;

    // Only pictures this client asked for: anything else is a server filling
    // the cache, and the disk under it, with pictures nobody will show.
    QSet<QString> stored;
    for (auto it = avatars.constBegin(); it != avatars.constEnd(); ++it) {
        if (!requestedAvatars.contains(it.key())) continue;
        if (AvatarStore::instance().put(it.key(), it.value().toString())) stored.insert(it.key());
    }

    // The members showing one of them, and only those, are told.
    if (!stored.isEmpty() && rosterKnown_) {
        QVector<RosterMember> showing;
        for (const RosterMember& m : std::as_const(roster_))
            if (stored.contains(m.avatarHash)) showing.append(m);
        if (!showing.isEmpty()) noteRosterMembers(showing, {}, false);
        emit rosterPicturesStored(stored);
    }
    if (!stored.isEmpty()) emit imagesStored();

    // Put off for the next request, and so asked for again.
    static constexpr int kMaxDeferredAsks = 3;
    QStringList again;
    for (const QJsonValue& v : obj["deferred"].toArray()) {
        const QString hash = v.toString();
        if (!requestedAvatars.contains(hash) || AvatarStore::instance().holds(hash)) continue;
        if (++deferredAsks_[hash] > kMaxDeferredAsks) continue;
        again << hash;
    }

    if (!again.isEmpty()) emit avatarsNeeded(again);
}

void MessageController::handleChannelResponse(const QJsonObject& obj) {
    // An early refusal (rate limit, no permission) carries an error and no "success":
    // it is a failure too, so the batch queue stays matched to the answers.
    const bool success = obj.contains("success") && obj["success"].toBool();
    if (!obj.contains("success")) qWarning() << "Channel response without success field, taken as refused";

    if (!success) {
        const QString error = obj["error"].toString("SERVER_ERROR");
        qWarning() << "Channel batch failed: " << error;
        emit channelBatchFailed();
        // As an error, so it is shown as a warning.
        emit systemMessageReceived(QStringLiteral("ERROR ")
                                   + QApplication::translate("MessageController", "label.channelUpdateFailed")
                                         .arg(getErrorMessage(error)));
        return;
    }

    // extract mappings
    QHash<QString, uint64_t> mappings;
    if (obj.contains("mappings") && obj["mappings"].isObject()) {
        QJsonObject mapObj = obj["mappings"].toObject();
        for (auto it = mapObj.constBegin(); it != mapObj.constEnd(); ++it) {
            QString tempId = it.key();
            QString realStr = it.value().toString();
            bool ok;
            uint64_t realId = realStr.toULongLong(&ok);
            if (ok) {
                mappings[tempId] = realId;
            } else {
                qWarning() << "Invalid real ID in mapping: " << realStr;
            }
        }
    }

    qDebug() << "Channel batch successful. Mappings count:" << mappings.size();
    emit channelMappingsReceived(mappings);
}

void MessageController::handleUserManagementActionResponse(const QJsonObject& obj) {
    QString action  = obj["action"].toString();
    const QString wireId = obj["userId"].toString();
    const quint64 userId = model::ids::isUserId(wireId) ? wireId.toULongLong() : 0;

    if (isSuccessStatus(obj)) {
        emit userManagementActionResult(true, action, userId, QString());
    } else {
        QString err = obj["error"].toString("Action failed");
        emit userManagementActionResult(false, action, userId, getErrorMessage(err));
    }
}

void MessageController::handleTypingIndicator(const QJsonObject& obj) {
    QString channelId = obj["channelId"].toString();
    QString username  = obj["username"].toString();
    bool isTyping     = obj["isTyping"].toBool();

    // Shown by the name they chose, when the roster knows them by their id.
    const quint64 userId = obj["userId"].toString().toULongLong();
    const QString shown = userId != 0 && !messageModel->context()->usernameForUserId(userId).isEmpty()
        ? messageModel->context()->nameForUserId(userId) : username;

    // Someone blocked is not shown typing; a stop still goes through, for one blocked mid-sentence.
    if (isTyping && synapsys::network::BlockedUsers::instance().isBlocked(userId)) return;

    if (!channelId.isEmpty() && synapsys::utils::isValidUsername(username))
        emit typingStatusChanged(channelId, username, shown, isTyping);
}

void MessageController::handleSystemMessage(const QJsonObject& obj) {
    // The server found its stored data changed outside it: said in the reader's own words, the English text
    // being for clients from before.
    if (obj["code"].toString() == QLatin1String("INTEGRITY_READ_ONLY")) {
        emit systemMessageReceived(QApplication::translate("MessageController", "label.integrityReadOnly"));
        return;
    }
    QString msg = obj["message"].toString();
    if (!msg.isEmpty()) {
        // Not logged: the words are the operator's, and the log is the user's journal.
        emit systemMessageReceived(msg);
    }
}

void MessageController::handleServerBroadcast(const QJsonObject& obj) {
    QString msg = obj["message"].toString();
    if (!msg.isEmpty()) {
        emit serverBroadcastReceived(msg);
    }
}

void MessageController::handleLogout(const QByteArray& rawData) {
    historyCache_.clear();
    profilePictureCache.clear();
    messageModel->context()->setAvatarScope(QString());
    QString reason = QString::fromUtf8(rawData);
    emit logoutReceived(reason.isEmpty() ? "Disconnected from server" : reason);
}

void MessageController::handleServerUnreachable(const QByteArray& rawData) {
    QString reason = QString::fromUtf8(rawData);
    emit serverUnreachable(reason);
}

void MessageController::handleForcedDisconnect(const QJsonObject& obj) {
    QString code = obj["error"].toString();

    // An accept that found no request left (protocol 62: canceled, or the requester gone): about that request, never an
    // ending. For a linked server's person takePlexusForm() made toUserId their store key.
    if (code == QLatin1String("NO_REQUEST")) {
        const QString peer = obj["toUserId"].toString();
        if (network::peer::isKey(peer)) emit dmRequestGone(peer);
        return;
    }

    // A conversation one of the two blocked: told where the conversation is, not in a box.
    if (code == QLatin1String("BLOCKED") || code == QLatin1String("BLOCKED_BY_YOU")) {
        if (code == QLatin1String("BLOCKED")) synapsys::network::BlockedUsers::instance().noteBlockedBy(obj["toUserId"].toString());
        emit dmMessageRejected(obj["toUserId"].toString(), code);
        return;
    }

    // Linked devices: refusals of what this device may do, never an ending.
    static const QStringList deviceCodes = {
        QStringLiteral("DEVICE_REQUIRED"), QStringLiteral("DEVICE_NOT_LINKED"), QStringLiteral("KEYS_EXIST"),
        QStringLiteral("DEVICES_CHANGED"), QStringLiteral("NO_DEVICES"), QStringLiteral("BAD_SIGNATURE"),
        QStringLiteral("LINK_BUSY"),
    };

    // A malformed device frame (0xEE category) is refused as well, not an ending.
    bool ok = false;
    const quint32 refused = obj["refused"].toString().toUInt(&ok, 16);
    const bool deviceFrameRefused = ok && ((refused >> 16) & 0xFFu) == 0xEEu && code == QLatin1String("INVALID_FORMAT");

    if (deviceCodes.contains(code) || deviceFrameRefused) {
        qInfo() << "Refused for this device:" << code << obj["refused"].toString();
        emit deviceRefusal(code, obj);
        return;
    }

    // A refusal of a frame to someone on a linked server: about that frame, never an ending.
    if (dmwire::serverMarkOf(obj).remote || network::peer::isRemote(obj["toUserId"].toString())) {
        qInfo() << "Plexus: a frame to a linked server was refused:" << code;
        if (dmwire::isSendId(obj["sendId"].toString())) emit dmSendRefused(obj["sendId"].toString(), code);
        else emit plexusRefused(obj["toUserId"].toString(), code);
        return;
    }

    // Waiting is shown where the message is written, not in a box to dismiss.
    if (code == QLatin1String("SLOW_MODE")) {
        emit slowModeRefused(std::clamp(obj["retryAfterSeconds"].toInt(), 1, 6 * 3600));
        return;
    }

    // The list that left this device out carries its proof in the key log: its head counts like any other.
    if (code == QLatin1String("DEVICE_REMOVED")) {
        const QJsonObject head = obj["list"].toObject()["log"].toObject()["sth"].toObject();
        if (!head.isEmpty()) emit keyLogHeadSeen(head);
        emit deviceRemovedReceived(obj["list"].toObject());
    }
    emit forcedDisconnectReceived(code);
}

void MessageController::handlePrekeyBundleResponse(const QJsonObject& obj) {
    if (!isSuccessStatus(obj)) {
        const QString error = obj["error"].toString(QStringLiteral("NO_PREKEY_BUNDLE"));
        if (error == QLatin1String("BLOCKED"))
            synapsys::network::BlockedUsers::instance().noteBlockedBy(obj["userId"].toString());
        emit prekeyBundleFailed(obj["userId"].toString(), error);
        return;
    }

    // Shapes here; every signature in it is DmHandshakeService::verifyBundle()'s.
    const std::optional<dmwire::Bundle> bundle = dmwire::parseBundle(obj);
    if (!bundle) {
        qWarning() << "Malformed prekey bundle received, ignoring";
        emit prekeyBundleFailed(obj["userId"].toString(), QStringLiteral("INVALID_FORMAT"));
        return;
    }
    emit prekeyBundleReceived(*bundle);
}

void MessageController::handleDmIdentityResponse(const QJsonObject& obj) {
    if (!isSuccessStatus(obj)) {
        QString errorMsg = obj["error"].toString("Failed to fetch identity keys");
        emit dmIdentityFailed(obj["userId"].toString(), getErrorMessage(errorMsg));
        return;
    }

    QString peerKey = obj["userId"].toString();
    QByteArray dhPublicKey      = QByteArray::fromHex(obj["dhPublicKey"].toString().toLatin1());
    QByteArray signPublicKey    = QByteArray::fromBase64(obj["signPublicKey"].toString().toLatin1());
    qint64 timestampMs          = obj["timestamp"].toString().toLongLong();
    QByteArray serverSignature  = QByteArray::fromBase64(obj["serverSignature"].toString().toLatin1());

    if (peerKey.isEmpty() || !sized(dhPublicKey, crypto_scalarmult_BYTES)
        || !sized(signPublicKey, crypto_sign_PUBLICKEYBYTES) || !sized(serverSignature, crypto_sign_BYTES)) {
        emit dmIdentityFailed(peerKey, "Identity response had malformed key material");
        return;
    }

    emit dmIdentityReceived(peerKey, dhPublicKey, signPublicKey, timestampMs, serverSignature, obj["log"].toObject());
}

void MessageController::handlePrekeyCountResponse(const QJsonObject& obj) {
    emit prekeyCountReceived(obj["count"].toInt());
}

void MessageController::handleDmIncoming(const QJsonObject& obj, Magic magic) {
    const std::optional<dmwire::Incoming> in = dmwire::parseIncoming(obj, magic);
    if (!in) {
        qWarning() << "Malformed DM message received, ignoring";
        return;
    }

    // A message from them means whatever block stood between the two is gone.
    if (!in->sentCopy) synapsys::network::BlockedUsers::instance().forgetBlockedBy(in->fromUserId);
    emit dmMessageReceived(*in);
}

void MessageController::handleDmMessageSendResponse(const QJsonObject& obj) {
    // Every answer, success or not, for matching it to its send (first in, first out).
    if (isSuccessStatus(obj)) {
        emit dmSendAnswered(obj["toUserId"].toString(), QString());

        // A remote send: taken and queued for the link; its result comes as PLEXUS_DM_STATUS.
        if (obj["queued"].toBool(false) && dmwire::isSendId(obj["sendId"].toString())) emit dmSendQueued(obj["sendId"].toString());
        return;
    }
    if (obj["error"].toString() == QLatin1String("BLOCKED"))
        synapsys::network::BlockedUsers::instance().noteBlockedBy(obj["toUserId"].toString());

    // A remote send refused at home: its state, by its send id.
    if (dmwire::isSendId(obj["sendId"].toString()))
        emit dmSendRefused(obj["sendId"].toString(), obj["error"].toString(QStringLiteral("SERVER_ERROR")));
    emit dmSendAnswered(obj["toUserId"].toString(), obj["error"].toString("Message could not be delivered"));
}

void MessageController::handleDmRequest(const QJsonObject& obj) {
    const std::optional<dmwire::Request> request = dmwire::parseRequest(obj);
    if (!request) {
        qWarning() << "Malformed DM request received, ignoring";
        return;
    }
    emit dmRequestReceived(*request);
}

void MessageController::handleDmRequestAccept(const QJsonObject& obj) {
    const QString fromUserId = obj["fromUserId"].toString();
    const QString fromDeviceId = obj["fromDeviceId"].toString();
    if (!dmwire::isPeer(fromUserId) || !model::ids::isDeviceId(fromDeviceId)) return;
    emit dmRequestAccepted(fromUserId, fromDeviceId);
}

void MessageController::handleDmRequestReject(const QJsonObject& obj) {
    const QString fromUserId = obj["fromUserId"].toString();
    const QString fromDeviceId = obj["fromDeviceId"].toString();
    if (!dmwire::isPeer(fromUserId) || !model::ids::isDeviceId(fromDeviceId)) return;
    emit dmRequestRejected(fromUserId, fromDeviceId,
                           obj["reason"].toString() == QLatin1String("KEYS") ? QStringLiteral("KEYS") : QString());
}

void MessageController::handleDmSessionEnd(const QJsonObject& obj) {
    const QString fromUserId = obj["fromUserId"].toString();
    if (!dmwire::isPeer(fromUserId)) return;

    // A linked server's person whose account is gone there, or whom this server's operator blocked: no word
    // of theirs will close it, so the server's does.
    const plexuspeople::EndKind kind = plexuspeople::endKindOf(obj);
    if (kind != plexuspeople::EndKind::Person) {
        emit dmClosedByServer(fromUserId, kind == plexuspeople::EndKind::Forgotten);
        return;
    }

    const QString toUserId = obj["toUserId"].toString();
    emit dmSessionEnded(fromUserId, dmwire::isPeer(toUserId) ? toUserId : QString());
}

void MessageController::handleRoleList(const QJsonObject& obj) {
    if (obj["roles"].isArray()) emit rolesReceived(obj["roles"].toArray());
}

void MessageController::handleRoleManageResponse(const QJsonObject& obj) {
    const QString action = obj["action"].toString();
    if (isSuccessStatus(obj)) {
        emit roleManageResult(true, action, obj["roleId"].toString(), QString());
        return;
    }

    const QString err = obj["error"].toString("ACTION_FAILED");
    emit roleManageResult(false, action, QString(), getErrorMessage(err));
}

void MessageController::handleInviteCreateResponse(const QJsonObject& obj) {
    if (isSuccessStatus(obj) && !obj["code"].toString().isEmpty()) {
        emit inviteCreated(obj["code"].toString(), obj["expiresAt"].toString());
        return;
    }

    emit inviteCreateFailed(getErrorMessage(obj["error"].toString("ACTION_FAILED")));
}

void MessageController::handleBulkMessagesBroadcast(const QJsonObject& obj) {
    if (obj.contains("channelId"))       emit bulkMessagesChanged(obj["channelId"].toString());
    if (obj.contains("sourceChannelId")) emit bulkMessagesChanged(obj["sourceChannelId"].toString());
    if (obj.contains("targetChannelId")) emit bulkMessagesChanged(obj["targetChannelId"].toString());
}

void MessageController::processMessage(const QByteArray& rawData, Magic magic) {
    static const FrameTable frames = [] { FrameTable t; route(t); return t; }();

    if (rawData.isEmpty()) {
        qDebug() << "Empty message received";
        return;
    }

    QJsonDocument doc = QJsonDocument::fromJson(rawData);
    if (!doc.isNull() && !doc.isObject()) {
        qWarning() << "Received JSON payload that is not an object for magic:" << Qt::hex << magic;
    }

    QJsonObject obj = doc.object();
    noteForHistoryCache(magic, obj);
    const FrameTable::Row row = frames.rows.value(magic);

    // A frame about someone on a linked server: its ids become store keys, its proofs are checked, or it
    // waits for the linked servers' keys; anything off is dropped here, before any handler reads it.
    if (row.flags.testFlag(FrameTable::Flag::Remote) && !takePlexusForm(rawData, magic, obj, row.flags.testFlag(FrameTable::Flag::Proofs))) return;

    // The key log's head that comes with a key or a list: whatever the answer is for, the head counts.
    // Never a linked server's head: that one is checked in takePlexusForm() against what is held for it.
    if (row.flags.testFlag(FrameTable::Flag::KeyHead) && isSuccessStatus(obj) && !dmwire::serverMarkOf(obj).remote) {
        const QJsonObject head = obj["log"].toObject()["sth"].toObject();
        if (!head.isEmpty()) emit keyLogHeadSeen(head);
        const QJsonObject listHead = obj["list"].toObject()["log"].toObject()["sth"].toObject();
        if (!listHead.isEmpty() && listHead != head) emit keyLogHeadSeen(listHead);
    }

    // Logged and dropped: a payload is only ever read by the reader of its own magic.
    if (row.run) row.run(*this, {magic, obj, rawData});
    else qWarning() << "Unhandled magic value:" << Qt::hex << magic;
}

void MessageController::route(FrameTable& t) {
    using M = MessageController;
    using F = FrameTable::Flag;

    t.on<&M::handleLoginResponse>({Magic::LoginResponse});
    t.on<&M::handleRegisterResponse>({Magic::RegisterResponse});
    t.on<&M::handleUpdateResponse>({Magic::UpdateResponse});
    t.on({Magic::BackupRecoveryResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) emit c.backupRecoveryAnswered(f.obj);
        c.handleRecoveryResponse(f.obj);
    });
    t.on<&M::handleRecoveryResponse>({Magic::RecoveryResponse});
    t.on<&M::backupCodeOpened>({Magic::BackupCodeOpenResponse});
    t.on<&M::codeWrapsAnswered>({Magic::CodeWrapsSetResponse, Magic::KeyringSetResponse});
    t.on<&M::handleBackupRegenerateResponse>({Magic::BackupRegenerateResponse});
    t.on<&M::handleAccountDeleteResponse>({Magic::AccountDeleteResponse});
    t.on<&M::handleRecoveryProvisionResponse>({Magic::RecoveryProvisionResponse});
    t.on({Magic::ApoptosisSetResponse, Magic::ApoptosisRemoveResponse}, [](M& c, const Frame& f) {
        const bool ok = isSuccessStatus(f.obj) && f.obj["apoptosis"].isObject();
        emit c.apoptosisAnswered(ok, ok ? f.obj["apoptosis"].toObject() : QJsonObject(),
                                 ok ? QString() : appendRetryInfo(c.getErrorMessage(f.obj["error"].toString("SERVER_ERROR")),
                                                                  f.obj["error"].toString("SERVER_ERROR"), f.obj));
    });
    t.on({Magic::DataExportResponse}, [](M& c, const Frame& f) {
        const bool ok = isSuccessStatus(f.obj);
        const QString code = f.obj["error"].toString("SERVER_ERROR");
        emit c.dataExportAnswered(ok, f.obj, ok ? QString() : appendRetryInfo(c.getErrorMessage(code), code, f.obj));
    });
    t.on({Magic::DataExportNotice}, [](M& c, const Frame& f) { emit c.dataExportNotice(f.obj); });
    t.on<&M::handleChatMessage>({Magic::ChatMessage, Magic::ChatHistory});
    t.on<&M::handleMessageEditBroadcast>({Magic::MsgEditBroadcast});
    t.on<&M::handleMessageDeleteBroadcast>({Magic::MsgDeleteBroadcast});

    t.on({Magic::PinSetResponse}, [](M& c, const Frame& f) { emit c.pinAnswered(f.obj["messageId"].toString(), isSuccessStatus(f.obj), refusal(c, f.obj)); });
    t.on({Magic::PinBroadcast}, [](M& c, const Frame& f) {
        const bool pinned = f.obj["pinned"].toBool();
        emit c.pinChanged(f.obj["channelId"].toString(), f.obj["messageId"].toString(), pinned,
                          pinned ? f.obj["pinnedBy"].toString().toULongLong() : 0,
                          pinned ? QDateTime::fromString(f.obj["pinnedAt"].toString(), Qt::ISODate) : QDateTime());
    });
    t.on({Magic::PinListResponse}, [](M& c, const Frame& f) {
        if (listRefused(c, f)) return;
        QList<Message> pins;
        for (const QJsonValue& v : f.obj["messages"].toArray())
            pins.append(c.decryptForDisplay(Message::fromJsonObject(v.toObject())));
        emit c.pinsReceived(f.obj["channelId"].toString(), pins, f.obj["more"].toBool(false),
                            f.obj.contains("total") ? f.obj["total"].toInt() : -1, f.obj["first"].toBool(true));
    });

    t.on({Magic::ThreadCreateResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) {
            const auto thread = synapsys::model::threadFromServer(f.obj["thread"].toObject());
            c.noteThreadParent(QString::number(thread.id), QString::number(thread.channelId));
            emit c.threadCreated(thread);
        } else {
            emit c.threadRefused(refusal(c, f.obj));
        }
    });
    t.on({Magic::ThreadListResponse}, [](M& c, const Frame& f) {
        if (listRefused(c, f)) return;
        QVector<synapsys::model::Thread> threads;
        for (const QJsonValue& v : f.obj["threads"].toArray()) {
            threads.append(synapsys::model::threadFromServer(v.toObject()));
            c.noteThreadParent(QString::number(threads.last().id), QString::number(threads.last().channelId));
        }
        // Asked for by id rather than a page: no place in the list.
        emit c.threadsListed(f.obj["channelId"].toString(), f.obj["byId"].toBool() ? -1 : f.obj["offset"].toInt(), threads, f.obj["more"].toBool());
    });
    t.on({Magic::ThreadToForumResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) emit c.threadMovedToForum(f.obj["threadId"].toString(), f.obj["forumId"].toString(), f.obj["postId"].toString());
        else emit c.threadRefused(refusal(c, f.obj));
    });
    // What changed reaches everyone, this account too, as Magic::ThreadUpdate.
    t.on({Magic::ThreadRenameResponse, Magic::ThreadDeleteResponse, Magic::ThreadFollowResponse, Magic::ThreadAudienceResponse,
          Magic::ThreadLockResponse, Magic::ThreadArchiveResponse}, [](M& c, const Frame& f) {
        if (!isSuccessStatus(f.obj)) emit c.threadRefused(refusal(c, f.obj));
    });
    t.on({Magic::ThreadUpdate}, [](M& c, const Frame& f) {
        if (f.obj["op"].toString() == QLatin1String("deleted")) {
            emit c.threadDeleted(f.obj["threadId"].toString(), f.obj["channelId"].toString());
        } else if (f.obj["op"].toString() == QLatin1String("unreached")) {
            // Mentions in a private thread that reached nobody: at most a message's worth of ids.
            QVector<quint64> ids;
            for (const QJsonValue& v : f.obj["userIds"].toArray())
                if (const quint64 id = v.toString().toULongLong(); id != 0 && ids.size() < 20 && !ids.contains(id)) ids.append(id);
            if (!ids.isEmpty()) emit c.threadMentionsUnreached(f.obj["threadId"].toString(), ids);
        } else {
            const auto thread = synapsys::model::threadFromServer(f.obj["thread"].toObject());
            if (thread.id == 0 || thread.channelId == 0) return;
            c.noteThreadParent(QString::number(thread.id), QString::number(thread.channelId));
            emit c.threadChanged(thread, f.obj["op"].toString());
        }
    });

    t.on({Magic::RulesGetResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) emit c.rulesReceived(f.obj);
        else emit c.rulesMissing();
    });
    t.on({Magic::RulesSaveResponse}, [](M& c, const Frame& f) { emit c.rulesSaved(isSuccessStatus(f.obj), refusal(c, f.obj)); });
    t.on({Magic::RulesAgreeResponse}, [](M& c, const Frame& f) {
        emit c.rulesAgreed(isSuccessStatus(f.obj), f.obj["version"].toInt(), refusal(c, f.obj));
    });
    t.on<&M::rulesStateReceived>({Magic::RulesUpdate});
    t.on({Magic::RolemenuGetResponse}, [](M& c, const Frame& f) { emit c.rolesPageReceived(isSuccessStatus(f.obj), f.obj); });
    t.on({Magic::RolemenuSaveResponse}, [](M& c, const Frame& f) { emit c.rolesPageSaved(isSuccessStatus(f.obj), refusal(c, f.obj)); });
    t.on({Magic::RolemenuPickResponse}, [](M& c, const Frame& f) { emit c.rolePicked(isSuccessStatus(f.obj), f.obj, refusal(c, f.obj)); });
    t.on<&M::rolesPageChanged>({Magic::RolemenuUpdate});
    t.on({Magic::PostArchiveResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) emit c.postArchiveReceived(f.obj["channelId"].toString(), f.obj["months"].toArray(), f.obj["posters"].toArray());
    });
    t.on<&M::postScheduleFrame>({Magic::PostScheduleResponse, Magic::PostScheduledResponse, Magic::PostScheduleCancelResponse,
                                 Magic::PostScheduledUpdate, Magic::PostAckResponse, Magic::PostAcksResponse, Magic::PostRemindResponse,
                                 Magic::PostAckUpdate, Magic::PostReminder});

    t.on({Magic::ForumListResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) emit c.forumListReceived(f.obj);
        else emit c.forumListFailed(f.obj["channelId"].toString(), refusal(c, f.obj));
    });
    t.on({Magic::ForumPostResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) emit c.forumPostReceived(f.obj);
        else emit c.forumPostFailed(f.obj["postId"].toString(), refusal(c, f.obj));
    });
    t.on({Magic::ForumSolveResponse}, [](M& c, const Frame& f) { emit c.forumSolveAnswered(isSuccessStatus(f.obj), refusal(c, f.obj)); });
    t.on({Magic::ForumTagsResponse}, [](M& c, const Frame& f) { emit c.forumTagsAnswered(isSuccessStatus(f.obj), refusal(c, f.obj)); });
    t.on({Magic::ForumSettingsGetResponse}, [](M& c, const Frame& f) { if (isSuccessStatus(f.obj)) emit c.forumSettingsReceived(f.obj); });
    t.on({Magic::ForumSettingsSaveResponse}, [](M& c, const Frame& f) { emit c.forumSettingsSaved(isSuccessStatus(f.obj), refusal(c, f.obj)); });
    t.on({Magic::ForumUpdate}, [](M& c, const Frame& f) {
        emit c.forumPostChanged(f.obj["channelId"].toString(), f.obj["postId"].toString(), f.obj["card"].toObject());
    });
    t.on({Magic::ForumSettingsUpdate}, [](M& c, const Frame& f) { emit c.forumSettingsChanged(f.obj["channelId"].toString()); });
    t.on({Magic::ForumVoteResponse}, [](M& c, const Frame& f) {
        emit c.forumVoteAnswered(f.obj["replyId"].toString(), isSuccessStatus(f.obj), std::max(0, f.obj["votes"].toInt()), f.obj["voted"].toBool(),
                                 refusal(c, f.obj));
    });
    t.on({Magic::ForumVotes}, [](M& c, const Frame& f) {
        emit c.forumVotesChanged(f.obj["channelId"].toString(), f.obj["postId"].toString(), f.obj["replyId"].toString(),
                                 std::max(0, f.obj["votes"].toInt()));
    });
    t.on({Magic::ForumLockResponse, Magic::ForumDuplicateResponse, Magic::ForumMergeResponse}, [](M& c, const Frame& f) {
        emit c.forumModerationAnswered(f.magic, f.obj["postId"].toString(), isSuccessStatus(f.obj), refusal(c, f.obj));
    });
    // Nothing found, or the index still being built: no list, and nothing said.
    t.on({Magic::ForumSimilarResponse}, [](M& c, const Frame& f) { if (isSuccessStatus(f.obj)) emit c.forumSimilarReceived(f.obj); });

    t.on<&M::docsFrame>({Magic::DocsListResponse, Magic::DocsPageResponse, Magic::DocsCreateResponse, Magic::DocsSaveResponse,
                         Magic::DocsLockResponse, Magic::DocsMoveResponse, Magic::DocsHistoryResponse, Magic::DocsVersionResponse,
                         Magic::DocsRestoreResponse, Magic::DocsDeleteResponse, Magic::DocsAccessResponse, Magic::DocsTemplatesResponse,
                         Magic::DocsTemplateSaveResponse, Magic::DocsTemplateDeleteResponse, Magic::DocsCommentsResponse,
                         Magic::DocsCommentAddResponse, Magic::DocsCommentResolveResponse, Magic::DocsCommentDeleteResponse,
                         Magic::DocsSuggestionSettleResponse, Magic::DocsUpdate});
    t.on<&M::listFrame>({Magic::ListGetResponse, Magic::ListItemResponse, Magic::ListCreateResponse, Magic::ListEditResponse,
                         Magic::ListMoveResponse, Magic::ListCheckResponse, Magic::ListVoteResponse, Magic::ListDeleteResponse,
                         Magic::ListThreadResponse, Magic::ListSettingsSaveResponse, Magic::ListTemplatesResponse,
                         Magic::ListTemplateSaveResponse, Magic::ListTemplateDeleteResponse, Magic::ListTemplateApplyResponse,
                         Magic::ListUpdate});
    t.on<&M::mediaFrame>({Magic::MediaListResponse, Magic::MediaAlbumsResponse, Magic::MediaAlbumResponse, Magic::MediaAlbumEditResponse,
                          Magic::MediaAlbumUpdate});
    t.on<&M::watchFrame>({Magic::WatchStartResponse, Magic::WatchControlResponse, Magic::WatchSettingsResponse, Magic::WatchStatusResponse,
                          Magic::WatchStopResponse, Magic::WatchGetResponse, Magic::WatchState});
    t.on<&M::callFrame>({Magic::CallTicketResponse, Magic::CallJoinedResponse, Magic::CallLeaveResponse, Magic::CallSelfResponse,
                         Magic::CallModerateResponse, Magic::CallListResponse, Magic::CallUpdate, Magic::CallKey, Magic::CallEnded,
                         Magic::CallRoomsResponse, Magic::CallRoomSaveResponse, Magic::CallRoomDeleteResponse, Magic::CallMoveResponse,
                         Magic::CallTalkResponse, Magic::CallVoiceSettingsResponse, Magic::CallVoiceResponse, Magic::CallStreamResponse,
                         Magic::CallDmTicketResponse, Magic::CallHandResponse, Magic::CallWatchResponse, Magic::CallRoomsUpdate,
                         Magic::CallRoute, Magic::PlexusCallTunnel, Magic::PlexusCallEnded});  // the tunnel: a call on a linked server
    t.on<&M::eventFrame>({Magic::EventListResponse, Magic::EventGetResponse, Magic::EventCreateResponse, Magic::EventEditResponse,
                          Magic::EventDeleteResponse, Magic::EventRsvpResponse, Magic::EventAnswersResponse, Magic::EventThreadResponse,
                          Magic::EventUpdate});
    t.on<&M::schedulingFrame>({Magic::SchedGetResponse, Magic::SchedCreateResponse, Magic::SchedAnswerResponse, Magic::SchedCloseResponse,
                               Magic::SchedRemindResponse, Magic::SchedUpdate, Magic::SchedReminded});
    t.on<&M::templateFrame>({Magic::TemplateStateResponse, Magic::TemplateImportResponse});
    t.on<&M::reflexFrame>({Magic::ReflexListResponse, Magic::ReflexGetResponse, Magic::ReflexSaveResponse, Magic::ReflexDeleteResponse,
                           Magic::ReflexEnableResponse, Magic::ReflexPauseAllResponse, Magic::ReflexChanged, Magic::ReflexNotice,
                           Magic::ReflexCommandsResponse, Magic::ReflexCommandResponse, Magic::ReflexActionsResponse,
                           Magic::ReflexActionResponse, Magic::ReflexTestResponse, Magic::ReflexHistoryResponse,
                           Magic::ReflexStopRunResponse, Magic::ReflexRunAgainResponse, Magic::ReflexRunNowResponse,
                           Magic::ReflexVersionsResponse, Magic::ReflexVersionResponse, Magic::ReflexRestoreResponse,
                           Magic::ReflexValuesResponse, Magic::ReflexEventsResponse, Magic::ReflexValueEntriesResponse,
                           Magic::ReflexValueSaveResponse, Magic::ReflexValueDeleteResponse, Magic::ReflexValueSetResponse,
                           Magic::ReflexEphemeral, Magic::ReflexButtonResponse, Magic::ReflexPickResponse,
                           Magic::ReflexChannelTakeoverResponse, Magic::ReflexFormAnswerResponse, Magic::ReflexFormCancelResponse,
                           Magic::ReflexForm});

    t.on({Magic::CardCreateResponse}, [](M& c, const Frame& f) { emit c.cardCreateAnswered(isSuccessStatus(f.obj), refusal(c, f.obj)); });
    t.on({Magic::CardVoteResponse, Magic::CardSubmitResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) emit c.cardChanged(f.obj["channelId"].toString(), f.obj["messageId"].toString(), f.obj["card"].toObject());
        else emit c.cardRefused(f.obj["messageId"].toString(), refusal(c, f.obj));
    });
    // How it stands now reaches everyone, this account too, as Magic::CardUpdate.
    t.on({Magic::CardCloseResponse}, [](M& c, const Frame& f) {
        if (!isSuccessStatus(f.obj)) emit c.cardRefused(f.obj["messageId"].toString(), refusal(c, f.obj));
    });
    // A reflex's post decided: shown so in every list that has it.
    t.on({Magic::ReflexPostUpdate}, [](M& c, const Frame& f) {
        // The channel's page as kept is out of date now: asked for afresh when it is opened again.
        c.historyCache_.remove(f.obj["channelId"].toString());
        QJsonObject decided = f.obj["card"].toObject().value("decided").toObject();
        if (decided.contains("note")) decided["note"] = c.unwrap(f.obj["channelId"].toString(), decided.value("note").toString()).value_or(QString());
        emit c.reflexPostDecided(f.obj["messageId"].toString(), decided);
    });
    t.on({Magic::CardUpdate}, [](M& c, const Frame& f) {
        emit c.cardChanged(f.obj["channelId"].toString(), f.obj["messageId"].toString(), f.obj["card"].toObject());
    });
    t.on({Magic::CardMineResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) emit c.cardMineReceived(f.obj["messageId"].toString(), f.obj["answers"]);
        else emit c.cardRefused(f.obj["messageId"].toString(), refusal(c, f.obj));
    });
    t.on({Magic::CardAnswersResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj))
            emit c.cardAnswersReceived(f.obj["messageId"].toString(), f.obj["channelId"].toString(), f.obj["offset"].toInt(),
                                       f.obj["responses"].toArray(), f.obj["more"].toBool(), f.obj["total"].toInt());
        else emit c.cardRefused(f.obj["messageId"].toString(), refusal(c, f.obj));
    });

    t.on({Magic::SearchResponse, Magic::InboxResponse}, [](M& c, const Frame& f) {
        // Results in threads are sealed under their channels' keys: known before they are opened.
        const QJsonObject threads = f.obj["threads"].toObject();
        for (auto it = threads.constBegin(); it != threads.constEnd(); ++it) {
            const QJsonObject thread = it.value().toObject();
            if (thread["id"].toString() == it.key()) c.noteThreadParent(it.key(), thread["channelId"].toString());
        }
        if (f.magic == Magic::InboxResponse) emit c.inboxAnswered(f.obj);
        else emit c.searchAnswered(f.obj);
    });
    t.on({Magic::ExpressionsChanged}, [](M& c, const Frame& f) { emit c.expressionsReceived(f.obj["expressions"].toArray()); });
    t.on({Magic::ExpressionAddResponse}, [](M& c, const Frame& f) { emit c.expressionAnswered(QStringLiteral("add"), f.obj); });
    t.on({Magic::ExpressionRenameResponse}, [](M& c, const Frame& f) { emit c.expressionAnswered(QStringLiteral("rename"), f.obj); });
    t.on({Magic::ExpressionDeleteResponse}, [](M& c, const Frame& f) { emit c.expressionAnswered(QStringLiteral("delete"), f.obj); });
    // One person's reaction, or one reaction taken off for everyone by a moderator.
    t.on({Magic::ReactionBroadcast}, [](M& c, const Frame& f) {
        if (f.obj["cleared"].toBool())
            emit c.reactionCleared(f.obj["channelId"].toString(), f.obj["messageId"].toString(), f.obj["key"].toString());
        else
            emit c.reactionChanged(f.obj["channelId"].toString(), f.obj["messageId"].toString(), f.obj["key"].toString(),
                                   f.obj["userId"].toString().toULongLong(), f.obj["on"].toBool());
    });
    t.on({Magic::ReactionSetResponse}, [](M& c, const Frame& f) {
        if (!isSuccessStatus(f.obj)) emit c.reactionRefused(f.obj["error"].toString(), f.obj["max"].toInt());
    });

    t.on({Magic::SettingsResponse, Magic::SettingsUpdateResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) emit c.serverSettingsReceived(f.obj["settings"].toObject());
        else emit c.serverSettingRefused(refusal(c, f.obj));
    });
    t.on({Magic::SettingsChanged}, [](M& c, const Frame& f) { emit c.limitsReceived(f.obj["limits"].toObject()); });
    t.on({Magic::ServerProfileChanged}, [](M& c, const Frame& f) {
        emit c.serverProfileChanged(f.obj["name"].toString(), f.obj["motd"].toString(), f.obj.contains("icon"), f.obj["icon"].toString(),
                                    f.obj["animated"].toString());
    });
    t.on({Magic::ServerProfileUpdateResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) emit c.serverProfileSaved();
        else emit c.serverProfileRefused(refusal(c, f.obj));
    });
    t.on({Magic::ServerPictureResponse}, [](M& c, const Frame& f) {
        if (!f.obj.contains("error")) emit c.serverPictureReceived(f.obj["hash"].toString(), QByteArray::fromBase64(f.obj["gif"].toString().toLatin1()));
    });

    t.on<&M::handleChannelHistory>({Magic::ChannelHistory});
    t.on<&M::handleUnreadResponse>({Magic::ChannelUnreadResponse});
    t.on<&M::handleChannelStructure>({Magic::ChannelStructure});
    t.on<&M::handleLookupResponse>({Magic::MsgLookupResponse});
    t.on<&M::handleUserListUpdate>({Magic::UserListUpdate});
    t.on<&M::handleUserListDelta>({Magic::UserListDelta});
    t.on<&M::handleAvatarResponse>({Magic::AvatarResponse});
    t.on<&M::handleChannelResponse>({Magic::ChannelResponse});
    t.on<&M::handleUserManagementActionResponse>({Magic::UserMgmtActionResponse});
    t.on<&M::handleTypingIndicator>({Magic::TypingIndicator});
    t.on<&M::handleSystemMessage>({Magic::SystemMessage});
    t.on<&M::handleServerBroadcast>({Magic::ServerBroadcast});
    t.on<&M::handleLogout>({Magic::Logout});
    t.on<&M::handleServerUnreachable>({Magic::ErrorUnreachable});
    t.on<&M::handlePrekeyCountResponse>({Magic::PrekeyCount});
    t.on<&M::linkFrame>({Magic::LinkWaitResponse, Magic::LinkJoinResponse, Magic::LinkPaired, Magic::LinkMsg, Magic::LinkEnd});
    t.on<&M::syncFrame>({Magic::SyncAppendResponse, Magic::SyncAppended, Magic::SyncReadResponse, Magic::SyncCompactBeginResponse,
                         Magic::SyncCompactCommitResponse, Magic::SyncSetEnabledResponse, Magic::SyncPeerOfferResponse,
                         Magic::SyncPeerPaired, Magic::SyncPeerMsg, Magic::SyncPeerEnd});
    t.on<&M::attachmentFrameReceived>({Magic::AttachBeginResponse, Magic::AttachChunkResponse, Magic::AttachFetchResponse});
    t.on<&M::gifFrameReceived>({Magic::GifSearchResponse, Magic::GifMediaResponse});
    t.on<&M::handleBulkMessagesBroadcast>({Magic::MsgBulkDeleteBroadcast, Magic::MsgBulkMoveBroadcast});
    t.on<&M::handleRoleList>({Magic::RoleList});
    t.on({Magic::ChannelViewersResponse}, [](M& c, const Frame& f) { emit c.channelViewersAnswered(f.obj["channelId"].toString(), f.obj); });
    t.on<&M::handleRoleManageResponse>({Magic::RoleManageResponse});
    t.on<&M::handleInviteCreateResponse>({Magic::InviteCreateResponse});
    t.on({Magic::InvitePauseResponse, Magic::InvitePauseGetResponse}, [](M& c, const Frame& f) {
        if (isSuccessStatus(f.obj)) emit c.invitePauseReceived(f.obj);
        else emit c.invitePauseFailed(refusal(c, f.obj));
    });
    t.on<&M::invitePauseReceived>({Magic::InvitePauseChanged});
    t.on({Magic::InviteListResponse}, [](M& c, const Frame& f) { if (isSuccessStatus(f.obj)) emit c.invitesReceived(f.obj["invites"].toArray()); });
    t.on({Magic::InvitesChanged}, [](M& c, const Frame& f) { emit c.invitesReceived(f.obj["invites"].toArray()); });
    t.on({Magic::InviteRevokeResponse}, [](M& c, const Frame& f) { if (!isSuccessStatus(f.obj)) emit c.inviteRevokeFailed(refusal(c, f.obj)); });
    t.on<&M::auditLogReceived>({Magic::AuditLogResponse});

    t.on<&M::plexusFrame>({Magic::PlexusLinksFetchResponse, Magic::PlexusLinkAddResponse, Magic::PlexusLinkRemoveResponse,
                           Magic::PlexusLinkPauseResponse, Magic::PlexusLinkApproveResponse, Magic::PlexusServerBlockResponse,
                           Magic::PlexusUserBlockResponse, Magic::PlexusLinksChanged});
    t.on<&M::handlePlexusPeers>({Magic::PlexusPeersFetchResponse});
    t.on<&M::hubFrame>({Magic::HubListResponse, Magic::HubChanged, Magic::HubJoinResponse, Magic::HubLeaveResponse, Magic::HubHistoryResponse,
                        Magic::HubMembersResponse, Magic::HubOpResponse, Magic::HubOpState, Magic::HubUnsendResponse, Magic::HubEvent,
                        Magic::HubAvatarResponse, Magic::HubAdminFetchResponse, Magic::HubAdminChanged, Magic::HubNewResponse,
                        Magic::HubInviteResponse, Magic::HubAnswerResponse, Magic::HubWithdrawResponse, Magic::HubRemoveServerResponse,
                        Magic::HubCloseResponse, Magic::HubMayJoinResponse, Magic::HubChannelResponse, Magic::HubPinsResponse,
                        Magic::HubThreadsResponse, Magic::HubRolesResponse, Magic::HubOut, Magic::HubAdminRoleResponse,
                        Magic::HubSearchResponse, Magic::HubCallTicketResponse, Magic::HubCallJoinedResponse,
                        Magic::HubCallLeaveResponse, Magic::HubCallSetResponse, Magic::HubCallModerateResponse,
                        Magic::HubCallListResponse, Magic::HubCallUpdate, Magic::HubCallKey, Magic::HubCallEnded, Magic::HubMoved,
                        Magic::HubAdminMoveResponse, Magic::HubAdminMoveAnswerResponse});
    t.on({Magic::PlexusPeersChanged}, [](M& c, const Frame&) { emit c.plexusPeersChanged(); });
    t.on({Magic::PlexusRequestsSetResponse}, [](M& c, const Frame& f) {
        emit c.plexusRequestsSetAnswered(isSuccessStatus(f.obj), f.obj["mode"].toString(), f.obj["profile"].toString() != QLatin1String("nobody"));
    });
    t.on({Magic::PresenceChoice}, [](M& c, const Frame& f) { emit c.presenceChoiceReceived(f.obj["choice"].toString()); });

    t.on<&M::handlePrekeyBundleResponse>({Magic::PrekeyBundleResponse}, F::Remote | F::Proofs | F::KeyHead);
    t.on<&M::handleDmIdentityResponse>({Magic::DmIdentityResponse}, F::Remote | F::Proofs | F::KeyHead);
    t.on<&M::deviceFrame>({Magic::DeviceListFetchResponse}, F::Remote | F::Proofs | F::KeyHead);
    t.on<&M::deviceFrame>({Magic::DeviceListChanged}, F::Remote);
    t.on<&M::deviceFrame>({Magic::DeviceHelloResponse}, F::KeyHead);
    t.on<&M::deviceFrame>({Magic::DeviceListPublishResponse});
    t.on<&M::plexusLookupAnswered>({Magic::PlexusDmLookupResponse}, F::Remote | F::Proofs);
    t.on<&M::handleDmIncoming>({Magic::DmMessageReceive, Magic::DmMessageEditReceive, Magic::DmMessageSentCopy}, F::Remote);
    t.on<&M::handleDmMessageSendResponse>({Magic::DmMessageSendResponse}, F::Remote);
    t.on<&M::handleDmRequest>({Magic::DmRequest}, F::Remote);
    t.on<&M::handleDmRequestAccept>({Magic::DmRequestAccept}, F::Remote);
    t.on<&M::handleDmRequestReject>({Magic::DmRequestReject}, F::Remote);
    t.on<&M::handleDmSessionEnd>({Magic::DmSessionEnd}, F::Remote);
    t.on<&M::keyLogFrame>({Magic::KeylogHeadResponse, Magic::KeylogConsistencyResponse}, F::Remote);
    t.on<&M::handlePlexusProfiles>({Magic::PlexusProfilesFetchResponse, Magic::PlexusProfileChanged}, F::Remote);
    t.on({Magic::PlexusDmStatus}, [](M& c, const Frame& f) { if (const auto status = dmwire::parseStatus(f.obj)) emit c.plexusDmStatus(*status); }, F::Remote);
    t.on<&M::handleForcedDisconnect>({Magic::Error}, F::Remote);   // a remote frame's refusal: {error, toServer, toUserId}
    t.on({Magic::BlockSetResponse}, [](M& c, const Frame& f) {   // {server, userId, ...} for a linked server's person
        emit c.blockSetAnswered(f.obj["userId"].toString(), isSuccessStatus(f.obj) ? QString() : f.obj["error"].toString(QStringLiteral("SERVER_ERROR")));
    }, F::Remote);
    t.on({Magic::BlocksChanged}, [](M&, const Frame& f) {
        synapsys::network::BlockedUsers::instance().apply(f.obj["userId"].toString(), f.obj["blocked"].toBool(), f.obj["at"].toString().toLongLong());
    }, F::Remote);
}

// --- Linked servers (Plexus) ---

void MessageController::setPlexusHooks(std::function<quint64()> hold, std::function<void(quint64)> release,
                                       std::function<void()> askPeers,
                                       std::function<bool(const QByteArray&, const QJsonObject&)> checkProofs,
                                       std::function<bool(quint64, const std::function<void()>&)> replay) {
    replay_ = std::move(replay);
    holdFrame_ = std::move(hold);
    releaseFrame_ = std::move(release);
    askPeers_ = std::move(askPeers);
    checkProofs_ = std::move(checkProofs);
}

void MessageController::clearPlexusParked() {
    for (const Parked& p : std::as_const(parked_))
        if (releaseFrame_) releaseFrame_(p.token);
    parked_.clear();
    peersAsked_ = false;
}

bool MessageController::takePlexusForm(const QByteArray& rawData, Magic magic, QJsonObject& obj, bool proofs) {
    const dmwire::ServerMark mark = dmwire::serverMarkOf(obj);
    if (mark.bad) {
        qWarning() << "Plexus: a frame names its server badly; dropped, magic" << Qt::hex << magic;
        return false;
    }

    // The lookup and the status are about a linked server whatever they carry; a local frame keeps plain ids.
    if (!mark.remote) {
        // Profiles are only ever a linked server's people's: one that names no server is nobody's.
        if (magic == Magic::PlexusProfilesFetchResponse || magic == Magic::PlexusProfileChanged) return false;
        if (magic == Magic::PlexusDmLookupResponse || magic == Magic::PlexusDmStatus) {
            // A lookup refused before any server was named (NOT_LINKED for an alias it does not know) passes on.
            if (magic == Magic::PlexusDmStatus) return false;
            return !obj.contains("userId");
        }
        // The answer to a remote send names it by its send id; a bare userId there is not this server's person
        // and would put the answers out of step: the send it answers is the oldest one waiting.
        if (magic == Magic::DmMessageSendResponse && obj.contains("sendId")) obj.remove("toUserId");

        if (!dmwire::normalize(obj, QString())) {
            qWarning() << "Plexus: a local frame carries a remote id; dropped, magic" << Qt::hex << magic;
            return false;
        }
        return true;
    }

    // A linked server's key log is not this server's: its answers are never read as this one's. A consistency answer
    // is KeyLogController's, under that server's key (asked for a head a conversation told); a head is not asked.
    if (magic == Magic::KeylogConsistencyResponse) {
        if (const auto server = network::PlexusPeersStore::instance().byFingerprint(mark.fingerprint))
            emit remoteKeyLogAnswer(server->key, obj);
        return false;
    }
    if (magic == Magic::KeylogHeadResponse) return false;

    const auto server = network::PlexusPeersStore::instance().byFingerprint(mark.fingerprint);
    if (!server) {
        // Not known yet: kept until the linked servers are fetched, then read again; dropped if still unknown.
        if (network::PlexusPeersStore::instance().fetched() && peersAsked_) {
            qWarning() << "Plexus: a frame from a server not linked; dropped, magic" << Qt::hex << magic;
            return false;
        }
        if (parked_.size() >= kMaxParked) {
            qWarning() << "Plexus: too many frames wait for the linked servers; dropped, magic" << Qt::hex << magic;
            return false;
        }
        parked_.append({ rawData, magic, holdFrame_ ? holdFrame_() : 0 });
        if (!peersAsked_ && askPeers_) {
            peersAsked_ = true;
            askPeers_();
        }
        return false;
    }

    if (!dmwire::normalize(obj, server->tag, mark.userField)) {
        qWarning() << "Plexus: a remote frame with a malformed id; dropped, magic" << Qt::hex << magic;
        return false;
    }

    // Names as the remote server gave them: shown as name@alias.
    const QString name = obj.value("name").toString().isEmpty() ? obj.value("fromName").toString() : obj.value("name").toString();
    const QString who = obj.value("userId").toString().isEmpty() ? obj.value("fromUserId").toString() : obj.value("userId").toString();
    if (network::peer::isRemote(who) && utils::isValidUsername(name)) network::PlexusPeersStore::instance().noteName(who, name);

    // Keys and lists under that server's head: checked against what is held for it and the home server's view
    // A failed check is refused like a wrong key: as an answer that did not verify.
    const bool found = magic == Magic::PlexusDmLookupResponse
        ? dmwire::parseLookup(obj).status == dmwire::Lookup::Status::Found
        : isSuccessStatus(obj);
    if (proofs && found) {
        if (!checkProofs_ || !checkProofs_(server->key, obj)) {
            qWarning() << "Plexus: an answer from" << server->alias << "did not prove its keys; refused";
            obj["status"] = QStringLiteral("error");
            obj["error"] = QStringLiteral("UNTRUSTED");
            obj.remove("result");
            obj.remove("log");
            obj.remove("list");
        }
    }
    return true;
}

void MessageController::handlePlexusProfiles(Magic magic, const QJsonObject& obj) {
    const auto server = network::PlexusPeersStore::instance().byFingerprint(dmwire::serverMarkOf(obj).fingerprint);
    if (!server) return;

    // One person pushed, or the answer's list; either way only well-formed ones, their names cleaned.
    QList<plexuspeople::Profile> profiles;
    if (magic == Magic::PlexusProfileChanged) {
        // takePlexusForm() made the userId a store key; read as the list's entries are.
        QJsonObject one = obj;
        one["userId"] = network::peer::userIdOf(obj.value("userId").toString());
        if (network::peer::tagOf(obj.value("userId").toString()) != server->tag) return;
        if (const auto p = plexuspeople::parseProfile(one, server->tag)) profiles << *p;
    } else {
        if (!isSuccessStatus(obj)) {
            qWarning() << "Plexus: profiles from" << server->alias << "were refused:" << obj["error"].toString();
            emit plexusProfilesRefused(server->tag, obj["error"].toString());
            return;
        }
        profiles = plexuspeople::parseProfiles(obj.value("profiles").toArray(), server->tag);
    }
    // Only people this device asked about or has a conversation with; a push only for those with a row.
    const bool pushed = magic == Magic::PlexusProfileChanged;
    profiles.erase(std::remove_if(profiles.begin(), profiles.end(),
                                  [this, pushed](const plexuspeople::Profile& p) { return !profileWanted_ || !profileWanted_(p.peer, pushed); }),
                   profiles.end());
    if (profiles.isEmpty()) return;

    QStringList peers;
    QStringList pictures;
    for (const plexuspeople::Profile& p : std::as_const(profiles)) {
        network::PlexusPeersStore::instance().noteProfile(p.peer, p.username, { p.displayName, p.avatarHash, p.bio, p.customStatus, p.bannerHash });
        peers << p.peer;
        for (const QString& hash : { p.avatarHash, p.bannerHash })
            if (!hash.isEmpty()) pictures << hash;
    }

    // Their pictures as any member's: by hash, kept on disk by hash (the server rebuilt them).
    if (!pictures.isEmpty()) requestPictures(pictures);
    emit plexusProfilesTaken(peers);
}

void MessageController::handlePlexusPeers(const QJsonObject& obj) {
    if (!isSuccessStatus(obj)) {
        qWarning() << "Plexus: the linked servers could not be fetched:" << obj["error"].toString();
        clearPlexusParked();
        return;
    }
    network::PlexusPeersStore::instance().applyPeers(network::PlexusPeersStore::parsePeers(obj["servers"].toArray()));

    // Their icons, fetched like avatars, for the badges.
    QStringList icons;
    for (const network::PlexusPeersStore::Server& s : network::PlexusPeersStore::instance().linked())
        if (!s.iconHash.isEmpty()) icons << s.iconHash;
    if (!icons.isEmpty()) requestPictures(icons);
    emit plexusPeersAnswered();

    // What waited for them is read again now, in the order it came, each under its own mailbox mark; still
    // unknown, it is dropped. One a handler held stays held by it (it lets it go), never acknowledged here.
    const QList<Parked> waiting = std::exchange(parked_, {});
    for (const Parked& p : waiting) {
        const auto read = [this, &p] { processMessage(p.raw, p.magic); };
        const bool held = replay_ ? replay_(p.token, read) : (read(), false);
        if (!held && releaseFrame_) releaseFrame_(p.token);
    }

    // A server linked later is asked about again when its frames come.
    peersAsked_ = false;
}
