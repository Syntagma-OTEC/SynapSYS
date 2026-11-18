#include "MessageController.h"

#include <QApplication>

#include "src/network/LocalVault.h"
#include "src/network/BlockedUsers.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/controllers/dm/PlexusPeople.h"
#include "src/utils/AvatarStore.h"
#include "src/shared/NCCrypt.h"
#include "src/utils/TextSanitize.h"
#include "src/shared/UsernamePolicy.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/model/Forum.h"
#include "src/model/Post.h"
#include "src/model/ThreadFromServer.h"
#include <QJsonArray>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QListView>
#include <sodium.h>

using synapsys::model::RosterMember;

using synapsys::controller::MessageController;
using synapsys::utils::AvatarStore;

namespace {
    /**
     * @brief Whether a decoded key or signature is exactly the length libsodium will read.
     *
     * Everything here is handed to functions that read a fixed number of
     * bytes from wherever they are pointed, so a short buffer from the wire
     * would be read past its end. The check is one place, before any of it
     * is used.
     */
    bool sized(const QByteArray& bytes, int expected) { return bytes.size() == expected; }

    /**
     * @brief An account as the server sent it, made fit to show; false if its username is not one.
     *
     * The username is what the identity, request and safety-number questions
     * name a person by. One no server may accept (a line break, a letter
     * from another script, a name that is someone's account id) is a server
     * putting words in that question, so the whole entry goes. The names and
     * words people chose themselves are made one line and capped here, where
     * they come in, so every view shows the same thing.
     *
     * @param u The account; cleaned in place.
     * @return true if it may be kept.
     */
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

QString MessageController::getProfilePicture(const QString& username) const {
    return profilePictureCache.value(username, "");
}

void MessageController::cacheProfilePicture(const QString& username, const QString& profilePicture) {
    if (username.isEmpty() || profilePicture.isEmpty()) return;

    // As many names as the model keeps, and no more.
    if (!profilePictureCache.contains(username) && profilePictureCache.size() >= UiMessageModel::kMaxCachedAvatars) return;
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
    messageModel->setProfilePictureCache(profilePictureCache);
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

QString MessageController::openNote(const QString& channelId, const QString& sealed) const {
    if (sealed.isEmpty() || !hasChannelKey(channelId)) return {};
    try {
        return QString::fromStdString(NCCrypt(getChannelKey(channelId)).msgDecrypt(sealed.toStdString()));
    } catch (const std::exception&) {
        return {};
    }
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
        uint32_t key = getChannelKey(displayMsg.channelId());
        NCCrypt crypt(key);
        bool opened = true;
        try {
            displayMsg.setContent(QString::fromStdString(crypt.msgDecrypt(displayMsg.content().toStdString())));
        } catch (const std::exception&) {
            displayMsg.setContent(QApplication::translate("MessageController", "label.undecodableMessage"));
            opened = false;
        }

        // What someone gave a command is sealed like the answer: shown as words, or not at all.
        if (displayMsg.invokerId() != 0 && !displayMsg.invocationArgs().isEmpty()) {
            QString args;
            try {
                args = QString::fromStdString(crypt.msgDecrypt(displayMsg.invocationArgs().toStdString()));
            } catch (const std::exception&) {
                args.clear();
            }
            displayMsg.setInvocation(displayMsg.invokerId(), displayMsg.invocationKind(), displayMsg.invocationName(), args);
        }

        // A reflex's post with more than words: its words become the message, the rest its card, with how it was decided.
        // One that could not be opened says so, as any message does.
        if (opened && displayMsg.kind() == QLatin1String("rcard") && displayMsg.userId() == Message::kReflexAuthorId) {
            QJsonObject card = QJsonDocument::fromJson(displayMsg.content().toUtf8()).object();
            displayMsg.setContent(card.take(QStringLiteral("text")).toString());
            QJsonObject decided = msg.card().value("decided").toObject();
            if (decided.contains("note")) decided["note"] = openNote(displayMsg.channelId(), decided.value("note").toString());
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
            if (displayMsg.kind() == synapsys::model::forum::kForum) {
                synapsys::model::posts::PostText words = synapsys::model::posts::PostText::fromJson(
                    QJsonDocument::fromJson(displayMsg.content().toUtf8()).object());
                words.body = words.body.trimmed().isEmpty() ? said : words.body + QStringLiteral("\n\n") + said;
                displayMsg.setContent(QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)));
            } else if (displayMsg.kind().isEmpty()) {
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
    if (msg.content().isEmpty() && !msg.deleted() && msg.kind().isEmpty()) return;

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
        if (msg.content().isEmpty() && !msg.deleted() && msg.kind().isEmpty()) continue;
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
                && (!usernameFits || !synapsys::network::LocalVault::isAccountId(user.accountId()))) {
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
                messageModel->setAvatarScope(QString());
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

                // Calls with linked servers' people (17g-4): what this server offers for them; absent means nothing.
                const QJsonObject calls = obj.contains("calls") ? obj["calls"].toObject() : userObj["calls"].toObject();
                emit ownCallFlagsReceived(calls["host"].toBool(false), calls["relay"].toBool(false));

                // Requests from other servers (17g-2): linked unless the profile says off.
                const QString plexus = obj.contains("plexusRequests") ? obj["plexusRequests"].toString()
                                                                      : userObj["plexusRequests"].toString();
                emit plexusRequestsReceived(plexus == QLatin1String("off") ? QStringLiteral("off") : QStringLiteral("linked"));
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
                && (!usernameFits || !synapsys::network::LocalVault::isAccountId(givenId) || user.accountId() != givenId)) {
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

void MessageController::noteForHistoryCache(quint32 magic, const QJsonObject& obj) {
    if (historyCache_.isEmpty()) return;

    // A new tree: what is no longer in it is no longer this account's to read.
    if (magic == MAGIC_CHANNEL_STRUCTURE) {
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
    if ((magic & 0xF0000000u) != 0x20000000u) return;

    switch ((magic >> 16) & 0xFFu) {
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
            emit requestRefusedForNow(MAGIC_CHANNEL_UNREAD_RESPONSE, QString(), obj["retryAfterSeconds"].toInt());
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
    if (!pictures.isEmpty()) messageModel->setProfilePictureCache(pictures);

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

    if (names) messageModel->setUserNames(rosterNames_, rosterDisplayNames_);
    if (roles) messageModel->setUserRoles(rosterRoles_);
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
    QString userId  = obj["userId"].toString();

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
    const QString shown = userId != 0 && !messageModel->usernameForUserId(userId).isEmpty()
        ? messageModel->nameForUserId(userId) : username;

    // Someone blocked is not shown typing; a stop still goes through, for one blocked mid-sentence.
    if (isTyping && synapsys::network::BlockedUsers::instance().contains(QString::number(userId))) return;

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
    messageModel->setAvatarScope(QString());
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

    // A refusal of a frame to someone on a linked server (17g-2): about that frame, never an ending.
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

    // The list that left this device out carries its proof in the key log (17b-2): its head counts like any other.
    if (code == QLatin1String("DEVICE_REMOVED")) {
        const QJsonObject head = obj["list"].toObject()["log"].toObject()["sth"].toObject();
        if (!head.isEmpty()) emit keyLogHeadSeen(head);
        emit deviceRemovedReceived(obj["list"].toObject());
    }
    emit forcedDisconnectReceived(code);
}

void MessageController::handleUnhandledMagic(quint32 magic, const QJsonObject& obj) {
    // Logged and dropped: a payload is only ever read by the handler of its own magic.
    Q_UNUSED(obj);
    qWarning() << "Unhandled magic value:" << Qt::hex << magic;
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

    QString userId = obj["userId"].toString();
    QByteArray dhPublicKey      = QByteArray::fromHex(obj["dhPublicKey"].toString().toLatin1());
    QByteArray signPublicKey    = QByteArray::fromBase64(obj["signPublicKey"].toString().toLatin1());
    qint64 timestampMs          = obj["timestamp"].toString().toLongLong();
    QByteArray serverSignature  = QByteArray::fromBase64(obj["serverSignature"].toString().toLatin1());

    if (userId.isEmpty() || !sized(dhPublicKey, crypto_scalarmult_BYTES)
        || !sized(signPublicKey, crypto_sign_PUBLICKEYBYTES) || !sized(serverSignature, crypto_sign_BYTES)) {
        emit dmIdentityFailed(userId, "Identity response had malformed key material");
        return;
    }

    emit dmIdentityReceived(userId, dhPublicKey, signPublicKey, timestampMs, serverSignature, obj["log"].toObject());
}

void MessageController::handlePrekeyCountResponse(const QJsonObject& obj) {
    emit prekeyCountReceived(obj["count"].toInt());
}

void MessageController::handleDmIncoming(const QJsonObject& obj, quint32 magic) {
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

        // A remote send (17g-2): taken and queued for the link; its result comes as PLEXUS_DM_STATUS.
        if (obj["queued"].toBool(false) && dmwire::isSendId(obj["sendId"].toString())) emit dmSendQueued(obj["sendId"].toString());
        return;
    }
    if (obj["error"].toString() == QLatin1String("BLOCKED"))
        synapsys::network::BlockedUsers::instance().noteBlockedBy(obj["toUserId"].toString());

    // A remote send refused at home (17g-2): its state, by its send id.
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
    if (!dmwire::isPeer(fromUserId) || !dmwire::isDeviceId(fromDeviceId)) return;
    emit dmRequestAccepted(fromUserId, fromDeviceId);
}

void MessageController::handleDmRequestReject(const QJsonObject& obj) {
    const QString fromUserId = obj["fromUserId"].toString();
    const QString fromDeviceId = obj["fromDeviceId"].toString();
    if (!dmwire::isPeer(fromUserId) || !dmwire::isDeviceId(fromDeviceId)) return;
    emit dmRequestRejected(fromUserId, fromDeviceId,
                           obj["reason"].toString() == QLatin1String("KEYS") ? QStringLiteral("KEYS") : QString());
}

void MessageController::handleDmSessionEnd(const QJsonObject& obj) {
    const QString fromUserId = obj["fromUserId"].toString();
    if (!dmwire::isPeer(fromUserId)) return;

    // A linked server's person whose account is gone there, or whom this server's operator blocked (17g-3): no word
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

void MessageController::processMessage(const QByteArray& rawData, quint32 magic) {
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

    // A frame about someone on a linked server (17g-2): its ids become store keys, its proofs are checked, or it
    // waits for the linked servers' keys; anything off is dropped here, before any handler reads it.
    if (!takePlexusForm(rawData, magic, obj)) return;

    // The key log's head that comes with a key or a list: whatever the answer is for, the head counts (17b-2).
    // Never a linked server's head: that one is checked in takePlexusForm() against what is held for it.
    if ((magic == MAGIC_DM_IDENTITY_RESPONSE || magic == MAGIC_PREKEY_BUNDLE_RESPONSE || magic == MAGIC_DEVICE_LIST_FETCH_RESPONSE
         || magic == MAGIC_DEVICE_HELLO_RESPONSE) && isSuccessStatus(obj) && !dmwire::serverMarkOf(obj).remote) {
        const QJsonObject head = obj["log"].toObject()["sth"].toObject();
        if (!head.isEmpty()) emit keyLogHeadSeen(head);
        const QJsonObject listHead = obj["list"].toObject()["log"].toObject()["sth"].toObject();
        if (!listHead.isEmpty() && listHead != head) emit keyLogHeadSeen(listHead);
    }

    switch (magic) {
    case MAGIC_LOGIN_RESPONSE:              handleLoginResponse(obj); break;
    case MAGIC_REGISTER_RESPONSE:           handleRegisterResponse(obj); break;
    case MAGIC_UPDATE_RESPONSE:             handleUpdateResponse(obj); break;
    case MAGIC_BACKUP_RECOVERY_RESPONSE:
        if (isSuccessStatus(obj)) emit backupRecoveryAnswered(obj);
        handleRecoveryResponse(obj);
        break;
    case MAGIC_RECOVERY_RESPONSE:           handleRecoveryResponse(obj); break;
    case MAGIC_BACKUP_CODE_OPEN_RESPONSE:   emit backupCodeOpened(obj); break;
    case MAGIC_CODE_WRAPS_SET_RESPONSE:
    case MAGIC_KEYRING_SET_RESPONSE:        emit codeWrapsAnswered(magic, obj); break;
    case MAGIC_BACKUP_REGENERATE_RESPONSE:  handleBackupRegenerateResponse(obj); break;
    case MAGIC_ACCOUNT_DELETE_RESPONSE:     handleAccountDeleteResponse(obj); break;
    case MAGIC_BLOCK_SET_RESPONSE:
        emit blockSetAnswered(obj["userId"].toString(), isSuccessStatus(obj) ? QString() : obj["error"].toString(QStringLiteral("SERVER_ERROR")));
        break;
    case MAGIC_BLOCKS_CHANGED:
        synapsys::network::BlockedUsers::instance().apply(obj["userId"].toString(), obj["blocked"].toBool(),
                                                          obj["at"].toString().toLongLong());
        break;
    case MAGIC_RECOVERY_PROVISION_RESPONSE: handleRecoveryProvisionResponse(obj); break;
    case MAGIC_APOPTOSIS_SET_RESPONSE:
    case MAGIC_APOPTOSIS_REMOVE_RESPONSE: {
        const bool ok = isSuccessStatus(obj) && obj["apoptosis"].isObject();
        emit apoptosisAnswered(ok, ok ? obj["apoptosis"].toObject() : QJsonObject(),
                               ok ? QString() : appendRetryInfo(getErrorMessage(obj["error"].toString("SERVER_ERROR")),
                                                                obj["error"].toString("SERVER_ERROR"), obj));
        break;
    }
    case MAGIC_CHAT_MESSAGE:
    case MAGIC_CHAT_HISTORY:                handleChatMessage(obj); break;
    case MAGIC_MSG_EDIT_BROADCAST:          handleMessageEditBroadcast(obj); break;
    case MAGIC_MSG_DELETE_BROADCAST:        handleMessageDeleteBroadcast(obj); break;

    case MAGIC_PIN_SET_RESPONSE: {
        const bool ok = isSuccessStatus(obj);
        const QString error = ok ? QString() : getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED")));
        emit pinAnswered(obj["messageId"].toString(), ok, error);
        break;
    }

    case MAGIC_PIN_BROADCAST: {
        const bool pinned = obj["pinned"].toBool();
        emit pinChanged(obj["channelId"].toString(), obj["messageId"].toString(), pinned,
                        pinned ? obj["pinnedBy"].toString().toULongLong() : 0,
                        pinned ? QDateTime::fromString(obj["pinnedAt"].toString(), Qt::ISODate) : QDateTime());
        break;
    }

    case MAGIC_PIN_LIST_RESPONSE: {
        if (!isSuccessStatus(obj)) {
            if (obj["error"].toString() == QLatin1String("RATE_LIMITED"))
                emit requestRefusedForNow(magic, obj["channelId"].toString(), obj["retryAfterSeconds"].toInt());
            break;
        }
        QList<Message> pins;
        for (const QJsonValue& v : obj["messages"].toArray())
            pins.append(decryptForDisplay(Message::fromJsonObject(v.toObject())));
        emit pinsReceived(obj["channelId"].toString(), pins, obj["more"].toBool(false),
                          obj.contains("total") ? obj["total"].toInt() : -1, obj["first"].toBool(true));
        break;
    }

    case MAGIC_THREAD_CREATE_RESPONSE:
        if (isSuccessStatus(obj)) {
            const auto thread = synapsys::model::threadFromServer(obj["thread"].toObject());
            noteThreadParent(QString::number(thread.id), QString::number(thread.channelId));
            emit threadCreated(thread);
        } else {
            emit threadRefused(getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        }
        break;

    case MAGIC_THREAD_LIST_RESPONSE: {
        if (!isSuccessStatus(obj)) {
            if (obj["error"].toString() == QLatin1String("RATE_LIMITED"))
                emit requestRefusedForNow(magic, obj["channelId"].toString(), obj["retryAfterSeconds"].toInt());
            break;
        }
        QVector<synapsys::model::Thread> threads;
        for (const QJsonValue& v : obj["threads"].toArray()) {
            threads.append(synapsys::model::threadFromServer(v.toObject()));
            noteThreadParent(QString::number(threads.last().id), QString::number(threads.last().channelId));
        }
        // Asked for by id rather than a page: no place in the list.
        emit threadsListed(obj["channelId"].toString(), obj["byId"].toBool() ? -1 : obj["offset"].toInt(), threads, obj["more"].toBool());
        break;
    }

    case MAGIC_THREAD_TO_FORUM_RESPONSE:
        if (isSuccessStatus(obj)) {
            emit threadMovedToForum(obj["threadId"].toString(), obj["forumId"].toString(), obj["postId"].toString());
            break;
        }
        emit threadRefused(getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_THREAD_RENAME_RESPONSE:
    case MAGIC_THREAD_DELETE_RESPONSE:
    case MAGIC_THREAD_FOLLOW_RESPONSE:
    case MAGIC_THREAD_AUDIENCE_RESPONSE:
    case MAGIC_THREAD_LOCK_RESPONSE:
    case MAGIC_THREAD_ARCHIVE_RESPONSE:
        // What changed reaches everyone, this account too, as MAGIC_THREAD_UPDATE.
        if (!isSuccessStatus(obj))
            emit threadRefused(getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_THREAD_UPDATE:
        if (obj["op"].toString() == QLatin1String("deleted")) {
            emit threadDeleted(obj["threadId"].toString(), obj["channelId"].toString());
        } else if (obj["op"].toString() == QLatin1String("unreached")) {
            // Mentions in a private thread that reached nobody: at most a message's worth of ids.
            QVector<quint64> ids;
            for (const QJsonValue& v : obj["userIds"].toArray())
                if (const quint64 id = v.toString().toULongLong(); id != 0 && ids.size() < 20 && !ids.contains(id)) ids.append(id);
            if (!ids.isEmpty()) emit threadMentionsUnreached(obj["threadId"].toString(), ids);
        } else {
            const auto thread = synapsys::model::threadFromServer(obj["thread"].toObject());
            if (thread.id == 0 || thread.channelId == 0) break;
            noteThreadParent(QString::number(thread.id), QString::number(thread.channelId));
            emit threadChanged(thread, obj["op"].toString());
        }
        break;

    case MAGIC_RULES_GET_RESPONSE:
        if (isSuccessStatus(obj)) emit rulesReceived(obj);
        else emit rulesMissing();
        break;

    case MAGIC_RULES_SAVE_RESPONSE:
        emit rulesSaved(isSuccessStatus(obj), isSuccessStatus(obj) ? QString()
                        : getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_RULES_AGREE_RESPONSE:
        emit rulesAgreed(isSuccessStatus(obj), obj["version"].toInt(), isSuccessStatus(obj) ? QString()
                         : getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_RULES_UPDATE:
        emit rulesStateReceived(obj);
        break;

    case MAGIC_ROLEMENU_GET_RESPONSE:
        emit rolesPageReceived(isSuccessStatus(obj), obj);
        break;

    case MAGIC_ROLEMENU_SAVE_RESPONSE:
        emit rolesPageSaved(isSuccessStatus(obj), isSuccessStatus(obj) ? QString()
                            : getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_ROLEMENU_PICK_RESPONSE:
        emit rolePicked(isSuccessStatus(obj), obj, isSuccessStatus(obj) ? QString()
                        : getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_ROLEMENU_UPDATE:
        emit rolesPageChanged(obj);
        break;

    case MAGIC_POST_ARCHIVE_RESPONSE:
        if (isSuccessStatus(obj)) emit postArchiveReceived(obj["channelId"].toString(), obj["months"].toArray(), obj["posters"].toArray());
        break;

    case MAGIC_POST_SCHEDULE_RESPONSE:
    case MAGIC_POST_SCHEDULED_RESPONSE:
    case MAGIC_POST_SCHEDULE_CANCEL_RESPONSE:
    case MAGIC_POST_SCHEDULED_UPDATE:
    case MAGIC_POST_ACK_RESPONSE:
    case MAGIC_POST_ACKS_RESPONSE:
    case MAGIC_POST_REMIND_RESPONSE:
    case MAGIC_POST_ACK_UPDATE:
    case MAGIC_POST_REMINDER:
        emit postScheduleFrame(magic, obj);
        break;

    case MAGIC_FORUM_LIST_RESPONSE:
        if (isSuccessStatus(obj)) emit forumListReceived(obj);
        else emit forumListFailed(obj["channelId"].toString(), getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_FORUM_POST_RESPONSE:
        if (isSuccessStatus(obj)) emit forumPostReceived(obj);
        else emit forumPostFailed(obj["postId"].toString(), getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_FORUM_SOLVE_RESPONSE:
        emit forumSolveAnswered(isSuccessStatus(obj), isSuccessStatus(obj) ? QString()
                                : getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_FORUM_TAGS_RESPONSE:
        emit forumTagsAnswered(isSuccessStatus(obj), isSuccessStatus(obj) ? QString()
                               : getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_FORUM_SETTINGS_GET_RESPONSE:
        if (isSuccessStatus(obj)) emit forumSettingsReceived(obj);
        break;

    case MAGIC_FORUM_SETTINGS_SAVE_RESPONSE:
        emit forumSettingsSaved(isSuccessStatus(obj), isSuccessStatus(obj) ? QString()
                                : getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_FORUM_UPDATE:
        emit forumPostChanged(obj["channelId"].toString(), obj["postId"].toString(), obj["card"].toObject());
        break;

    case MAGIC_FORUM_SETTINGS_UPDATE:
        emit forumSettingsChanged(obj["channelId"].toString());
        break;

    case MAGIC_FORUM_VOTE_RESPONSE:
        emit forumVoteAnswered(obj["replyId"].toString(), isSuccessStatus(obj), std::max(0, obj["votes"].toInt()), obj["voted"].toBool(),
                               isSuccessStatus(obj) ? QString() : getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_FORUM_VOTES:
        emit forumVotesChanged(obj["channelId"].toString(), obj["postId"].toString(), obj["replyId"].toString(),
                               std::max(0, obj["votes"].toInt()));
        break;

    case MAGIC_FORUM_LOCK_RESPONSE:
    case MAGIC_FORUM_DUPLICATE_RESPONSE:
    case MAGIC_FORUM_MERGE_RESPONSE:
        emit forumModerationAnswered(magic, obj["postId"].toString(), isSuccessStatus(obj), isSuccessStatus(obj) ? QString()
                                     : getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_FORUM_SIMILAR_RESPONSE:
        // Nothing found, or the index still being built: no list, and nothing said.
        if (isSuccessStatus(obj)) emit forumSimilarReceived(obj);
        break;

    case MAGIC_DOCS_LIST_RESPONSE:
    case MAGIC_DOCS_PAGE_RESPONSE:
    case MAGIC_DOCS_CREATE_RESPONSE:
    case MAGIC_DOCS_SAVE_RESPONSE:
    case MAGIC_DOCS_LOCK_RESPONSE:
    case MAGIC_DOCS_MOVE_RESPONSE:
    case MAGIC_DOCS_HISTORY_RESPONSE:
    case MAGIC_DOCS_VERSION_RESPONSE:
    case MAGIC_DOCS_RESTORE_RESPONSE:
    case MAGIC_DOCS_DELETE_RESPONSE:
    case MAGIC_DOCS_ACCESS_RESPONSE:
    case MAGIC_DOCS_TEMPLATES_RESPONSE:
    case MAGIC_DOCS_TEMPLATE_SAVE_RESPONSE:
    case MAGIC_DOCS_TEMPLATE_DELETE_RESPONSE:
    case MAGIC_DOCS_COMMENTS_RESPONSE:
    case MAGIC_DOCS_COMMENT_ADD_RESPONSE:
    case MAGIC_DOCS_COMMENT_RESOLVE_RESPONSE:
    case MAGIC_DOCS_COMMENT_DELETE_RESPONSE:
    case MAGIC_DOCS_SUGGESTION_SETTLE_RESPONSE:
    case MAGIC_DOCS_UPDATE:
        emit docsFrame(magic, obj);
        break;

    case MAGIC_LIST_GET_RESPONSE:
    case MAGIC_LIST_ITEM_RESPONSE:
    case MAGIC_LIST_CREATE_RESPONSE:
    case MAGIC_LIST_EDIT_RESPONSE:
    case MAGIC_LIST_MOVE_RESPONSE:
    case MAGIC_LIST_CHECK_RESPONSE:
    case MAGIC_LIST_VOTE_RESPONSE:
    case MAGIC_LIST_DELETE_RESPONSE:
    case MAGIC_LIST_THREAD_RESPONSE:
    case MAGIC_LIST_SETTINGS_SAVE_RESPONSE:
    case MAGIC_LIST_TEMPLATES_RESPONSE:
    case MAGIC_LIST_TEMPLATE_SAVE_RESPONSE:
    case MAGIC_LIST_TEMPLATE_DELETE_RESPONSE:
    case MAGIC_LIST_TEMPLATE_APPLY_RESPONSE:
    case MAGIC_LIST_UPDATE:
        emit listFrame(magic, obj);
        break;

    case MAGIC_MEDIA_LIST_RESPONSE:
    case MAGIC_MEDIA_ALBUMS_RESPONSE:
    case MAGIC_MEDIA_ALBUM_RESPONSE:
    case MAGIC_MEDIA_ALBUM_EDIT_RESPONSE:
    case MAGIC_MEDIA_ALBUM_UPDATE:
        emit mediaFrame(magic, obj);
        break;

    case MAGIC_WATCH_START_RESPONSE:
    case MAGIC_WATCH_CONTROL_RESPONSE:
    case MAGIC_WATCH_SETTINGS_RESPONSE:
    case MAGIC_WATCH_STATUS_RESPONSE:
    case MAGIC_WATCH_STOP_RESPONSE:
    case MAGIC_WATCH_GET_RESPONSE:
    case MAGIC_WATCH_STATE:
        emit watchFrame(magic, obj);
        break;

    case MAGIC_CALL_TICKET_RESPONSE:
    case MAGIC_CALL_JOINED_RESPONSE:
    case MAGIC_CALL_LEAVE_RESPONSE:
    case MAGIC_CALL_SELF_RESPONSE:
    case MAGIC_CALL_MODERATE_RESPONSE:
    case MAGIC_CALL_LIST_RESPONSE:
    case MAGIC_CALL_UPDATE:
    case MAGIC_CALL_KEY:
    case MAGIC_CALL_ENDED:
    case MAGIC_CALL_ROOMS_RESPONSE:
    case MAGIC_CALL_ROOM_SAVE_RESPONSE:
    case MAGIC_CALL_ROOM_DELETE_RESPONSE:
    case MAGIC_CALL_MOVE_RESPONSE:
    case MAGIC_CALL_TALK_RESPONSE:
    case MAGIC_CALL_VOICE_SETTINGS_RESPONSE:
    case MAGIC_CALL_VOICE_RESPONSE:
    case MAGIC_CALL_STREAM_RESPONSE:
    case MAGIC_CALL_DM_TICKET_RESPONSE:
    case MAGIC_CALL_HAND_RESPONSE:
    case MAGIC_CALL_WATCH_RESPONSE:
    case MAGIC_CALL_ROOMS_UPDATE:
    case MAGIC_CALL_ROUTE:
    case MAGIC_PLEXUS_CALL_TUNNEL:   // 17g-4: a call hosted on a linked server, through the home server
    case MAGIC_PLEXUS_CALL_ENDED:
        emit callFrame(magic, obj);
        break;

    case MAGIC_EVENT_LIST_RESPONSE:
    case MAGIC_EVENT_GET_RESPONSE:
    case MAGIC_EVENT_CREATE_RESPONSE:
    case MAGIC_EVENT_EDIT_RESPONSE:
    case MAGIC_EVENT_DELETE_RESPONSE:
    case MAGIC_EVENT_RSVP_RESPONSE:
    case MAGIC_EVENT_ANSWERS_RESPONSE:
    case MAGIC_EVENT_THREAD_RESPONSE:
    case MAGIC_EVENT_UPDATE:
        emit eventFrame(magic, obj);
        break;

    case MAGIC_SCHED_GET_RESPONSE:
    case MAGIC_SCHED_CREATE_RESPONSE:
    case MAGIC_SCHED_ANSWER_RESPONSE:
    case MAGIC_SCHED_CLOSE_RESPONSE:
    case MAGIC_SCHED_REMIND_RESPONSE:
    case MAGIC_SCHED_UPDATE:
    case MAGIC_SCHED_REMINDED:
        emit schedulingFrame(magic, obj);
        break;

    case MAGIC_TEMPLATE_STATE_RESPONSE:
    case MAGIC_TEMPLATE_IMPORT_RESPONSE:
        emit templateFrame(magic, obj);
        break;

    case MAGIC_REFLEX_LIST_RESPONSE:
    case MAGIC_REFLEX_GET_RESPONSE:
    case MAGIC_REFLEX_SAVE_RESPONSE:
    case MAGIC_REFLEX_DELETE_RESPONSE:
    case MAGIC_REFLEX_ENABLE_RESPONSE:
    case MAGIC_REFLEX_PAUSE_ALL_RESPONSE:
    case MAGIC_REFLEX_CHANGED:
    case MAGIC_REFLEX_NOTICE:
    case MAGIC_REFLEX_COMMANDS_RESPONSE:
    case MAGIC_REFLEX_COMMAND_RESPONSE:
    case MAGIC_REFLEX_ACTIONS_RESPONSE:
    case MAGIC_REFLEX_ACTION_RESPONSE:
    case MAGIC_REFLEX_TEST_RESPONSE:
    case MAGIC_REFLEX_HISTORY_RESPONSE:
    case MAGIC_REFLEX_STOP_RUN_RESPONSE:
    case MAGIC_REFLEX_RUN_AGAIN_RESPONSE:
    case MAGIC_REFLEX_RUN_NOW_RESPONSE:
    case MAGIC_REFLEX_VERSIONS_RESPONSE:
    case MAGIC_REFLEX_VERSION_RESPONSE:
    case MAGIC_REFLEX_RESTORE_RESPONSE:
    case MAGIC_REFLEX_VALUES_RESPONSE:
    case MAGIC_REFLEX_EVENTS_RESPONSE:
    case MAGIC_REFLEX_VALUE_ENTRIES_RESPONSE:
    case MAGIC_REFLEX_VALUE_SAVE_RESPONSE:
    case MAGIC_REFLEX_VALUE_DELETE_RESPONSE:
    case MAGIC_REFLEX_VALUE_SET_RESPONSE:
    case MAGIC_REFLEX_EPHEMERAL:
    case MAGIC_REFLEX_BUTTON_RESPONSE:
    case MAGIC_REFLEX_PICK_RESPONSE:
    case MAGIC_REFLEX_CHANNEL_TAKEOVER_RESPONSE:
    case MAGIC_REFLEX_FORM_ANSWER_RESPONSE:
    case MAGIC_REFLEX_FORM_CANCEL_RESPONSE:
    case MAGIC_REFLEX_FORM:
        emit reflexFrame(magic, obj);
        break;

    case MAGIC_CARD_CREATE_RESPONSE:
        emit cardCreateAnswered(isSuccessStatus(obj),
                                isSuccessStatus(obj) ? QString() : getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_CARD_VOTE_RESPONSE:
    case MAGIC_CARD_SUBMIT_RESPONSE:
        if (isSuccessStatus(obj)) emit cardChanged(obj["channelId"].toString(), obj["messageId"].toString(), obj["card"].toObject());
        else emit cardRefused(obj["messageId"].toString(), getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_CARD_CLOSE_RESPONSE:
        // How it stands now reaches everyone, this account too, as MAGIC_CARD_UPDATE.
        if (!isSuccessStatus(obj))
            emit cardRefused(obj["messageId"].toString(), getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    // A reflex's post decided: shown so in every list that has it.
    case MAGIC_REFLEX_POST_UPDATE: {
        // The channel's page as kept is out of date now: asked for afresh when it is opened again.
        historyCache_.remove(obj["channelId"].toString());
        QJsonObject decided = obj["card"].toObject().value("decided").toObject();
        if (decided.contains("note")) decided["note"] = openNote(obj["channelId"].toString(), decided.value("note").toString());
        emit reflexPostDecided(obj["messageId"].toString(), decided);
        break;
    }

    case MAGIC_CARD_UPDATE:
        emit cardChanged(obj["channelId"].toString(), obj["messageId"].toString(), obj["card"].toObject());
        break;

    case MAGIC_CARD_MINE_RESPONSE:
        if (isSuccessStatus(obj)) emit cardMineReceived(obj["messageId"].toString(), obj["answers"]);
        else emit cardRefused(obj["messageId"].toString(), getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_CARD_ANSWERS_RESPONSE:
        if (isSuccessStatus(obj))
            emit cardAnswersReceived(obj["messageId"].toString(), obj["channelId"].toString(), obj["offset"].toInt(),
                                     obj["responses"].toArray(), obj["more"].toBool(), obj["total"].toInt());
        else emit cardRefused(obj["messageId"].toString(), getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_SEARCH_RESPONSE:
    case MAGIC_INBOX_RESPONSE: {
        // Results in threads are sealed under their channels' keys: known before they are opened.
        const QJsonObject threads = obj["threads"].toObject();
        for (auto it = threads.constBegin(); it != threads.constEnd(); ++it) {
            const QJsonObject t = it.value().toObject();
            if (t["id"].toString() == it.key()) noteThreadParent(it.key(), t["channelId"].toString());
        }
        if (magic == MAGIC_INBOX_RESPONSE) emit inboxAnswered(obj);
        else emit searchAnswered(obj);
        break;
    }

    case MAGIC_EXPRESSIONS_CHANGED:         emit expressionsReceived(obj["expressions"].toArray()); break;
    case MAGIC_EXPRESSION_ADD_RESPONSE:     emit expressionAnswered(QStringLiteral("add"), obj); break;
    case MAGIC_EXPRESSION_RENAME_RESPONSE:  emit expressionAnswered(QStringLiteral("rename"), obj); break;
    case MAGIC_EXPRESSION_DELETE_RESPONSE:  emit expressionAnswered(QStringLiteral("delete"), obj); break;

    case MAGIC_REACTION_BROADCAST:
        // One person's reaction, or one reaction taken off for everyone by a moderator.
        if (obj["cleared"].toBool())
            emit reactionCleared(obj["channelId"].toString(), obj["messageId"].toString(), obj["key"].toString());
        else
            emit reactionChanged(obj["channelId"].toString(), obj["messageId"].toString(), obj["key"].toString(),
                                 obj["userId"].toString().toULongLong(), obj["on"].toBool());
        break;

    case MAGIC_REACTION_SET_RESPONSE:
        if (!isSuccessStatus(obj)) emit reactionRefused(obj["error"].toString(), obj["max"].toInt());
        break;

    case MAGIC_SETTINGS_RESPONSE:
    case MAGIC_SETTINGS_UPDATE_RESPONSE:
        if (isSuccessStatus(obj)) emit serverSettingsReceived(obj["settings"].toObject());
        else emit serverSettingRefused(getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_SETTINGS_CHANGED:            emit limitsReceived(obj["limits"].toObject()); break;

    case MAGIC_SERVER_PROFILE_CHANGED:
        emit serverProfileChanged(obj["name"].toString(), obj["motd"].toString(), obj.contains("icon"), obj["icon"].toString(),
                                  obj["animated"].toString());
        break;

    case MAGIC_SERVER_PROFILE_UPDATE_RESPONSE:
        if (isSuccessStatus(obj)) emit serverProfileSaved();
        else emit serverProfileRefused(getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        break;

    case MAGIC_SERVER_PICTURE_RESPONSE:
        if (!obj.contains("error"))
            emit serverPictureReceived(obj["hash"].toString(), QByteArray::fromBase64(obj["gif"].toString().toLatin1()));
        break;
    case MAGIC_CHANNEL_HISTORY:             handleChannelHistory(obj); break;
    case MAGIC_CHANNEL_UNREAD_RESPONSE:     handleUnreadResponse(obj); break;
    case MAGIC_CHANNEL_STRUCTURE:           handleChannelStructure(obj); break;
    case MAGIC_MSG_LOOKUP_RESPONSE:         handleLookupResponse(obj); break;
    case MAGIC_USER_LIST_UPDATE:            handleUserListUpdate(obj); break;
    case MAGIC_USER_LIST_DELTA:             handleUserListDelta(obj); break;
    case MAGIC_AVATAR_RESPONSE:             handleAvatarResponse(obj); break;
    case MAGIC_CHANNEL_RESPONSE:            handleChannelResponse(obj); break;
    case MAGIC_USER_MGMT_ACTION_RESPONSE:   handleUserManagementActionResponse(obj); break;
    case MAGIC_TYPING_INDICATOR:            handleTypingIndicator(obj); break;
    case MAGIC_SYSTEM_MESSAGE:              handleSystemMessage(obj); break;
    case MAGIC_SERVER_BROADCAST:            handleServerBroadcast(obj); break;
    case MAGIC_LOGOUT:                      handleLogout(rawData); break;
    case MAGIC_ERROR_UNREACHABLE:           handleServerUnreachable(rawData); break;
    case MAGIC_ERROR:                       handleForcedDisconnect(obj); break;
    case MAGIC_PREKEY_BUNDLE_RESPONSE:      handlePrekeyBundleResponse(obj); break;
    case MAGIC_DM_IDENTITY_RESPONSE:        handleDmIdentityResponse(obj); break;
    case MAGIC_PREKEY_COUNT:                handlePrekeyCountResponse(obj); break;
    case MAGIC_DM_MESSAGE_RECEIVE:
    case MAGIC_DM_MESSAGE_EDIT_RECEIVE:
    case MAGIC_DM_MESSAGE_SENT_COPY:        handleDmIncoming(obj, magic); break;
    case MAGIC_DEVICE_HELLO_RESPONSE:
    case MAGIC_DEVICE_LIST_PUBLISH_RESPONSE:
    case MAGIC_DEVICE_LIST_FETCH_RESPONSE:
    case MAGIC_DEVICE_LIST_CHANGED:         emit deviceFrame(magic, obj); break;
    case MAGIC_KEYLOG_HEAD_RESPONSE:
    case MAGIC_KEYLOG_CONSISTENCY_RESPONSE: emit keyLogFrame(magic, obj); break;
    case MAGIC_LINK_WAIT_RESPONSE:
    case MAGIC_LINK_JOIN_RESPONSE:
    case MAGIC_LINK_PAIRED:
    case MAGIC_LINK_MSG:
    case MAGIC_LINK_END:                    emit linkFrame(magic, obj); break;
    case MAGIC_SYNC_APPEND_RESPONSE:
    case MAGIC_SYNC_APPENDED:
    case MAGIC_SYNC_READ_RESPONSE:
    case MAGIC_SYNC_COMPACT_BEGIN_RESPONSE:
    case MAGIC_SYNC_COMPACT_COMMIT_RESPONSE:
    case MAGIC_SYNC_SET_ENABLED_RESPONSE:
    case MAGIC_SYNC_PEER_OFFER_RESPONSE:
    case MAGIC_SYNC_PEER_PAIRED:
    case MAGIC_SYNC_PEER_MSG:
    case MAGIC_SYNC_PEER_END:               emit syncFrame(magic, obj); break;
    case MAGIC_DM_MESSAGE_SEND_RESPONSE:    handleDmMessageSendResponse(obj); break;
    case MAGIC_DM_REQUEST:                  handleDmRequest(obj); break;
    case MAGIC_DM_REQUEST_ACCEPT:           handleDmRequestAccept(obj); break;
    case MAGIC_DM_REQUEST_REJECT:           handleDmRequestReject(obj); break;
    case MAGIC_DM_SESSION_END:              handleDmSessionEnd(obj); break;
    case MAGIC_ATTACH_BEGIN_RESPONSE:
    case MAGIC_ATTACH_CHUNK_RESPONSE:
    case MAGIC_ATTACH_FETCH_RESPONSE:       emit attachmentFrameReceived(magic, obj); break;
    case MAGIC_GIF_SEARCH_RESPONSE:
    case MAGIC_GIF_MEDIA_RESPONSE:          emit gifFrameReceived(magic, obj); break;
    case MAGIC_MSG_BULK_DELETE_BROADCAST:
    case MAGIC_MSG_BULK_MOVE_BROADCAST:     handleBulkMessagesBroadcast(obj);  break;
    case MAGIC_ROLE_LIST:                   handleRoleList(obj); break;
    case MAGIC_CHANNEL_VIEWERS_RESPONSE:    emit channelViewersAnswered(obj["channelId"].toString(), obj); break;
    case MAGIC_ROLE_MANAGE_RESPONSE:        handleRoleManageResponse(obj); break;
    case MAGIC_INVITE_CREATE_RESPONSE:      handleInviteCreateResponse(obj); break;
    case MAGIC_INVITE_PAUSE_RESPONSE:
    case MAGIC_INVITE_PAUSE_GET_RESPONSE:
        if (isSuccessStatus(obj)) emit invitePauseReceived(obj);
        else emit invitePauseFailed(getErrorMessage(obj["error"].toString("ACTION_FAILED")));
        break;
    case MAGIC_INVITE_PAUSE_CHANGED:        emit invitePauseReceived(obj); break;
    case MAGIC_INVITE_LIST_RESPONSE:
        if (isSuccessStatus(obj)) emit invitesReceived(obj["invites"].toArray());
        break;
    case MAGIC_INVITES_CHANGED:             emit invitesReceived(obj["invites"].toArray()); break;
    case MAGIC_INVITE_REVOKE_RESPONSE:
        if (!isSuccessStatus(obj)) emit inviteRevokeFailed(getErrorMessage(obj["error"].toString("ACTION_FAILED")));
        break;
    case MAGIC_AUDIT_LOG_RESPONSE:          emit auditLogReceived(obj); break;
    case MAGIC_PLEXUS_LINKS_FETCH_RESPONSE:
    case MAGIC_PLEXUS_LINK_ADD_RESPONSE:
    case MAGIC_PLEXUS_LINK_REMOVE_RESPONSE:
    case MAGIC_PLEXUS_LINK_PAUSE_RESPONSE:
    case MAGIC_PLEXUS_LINK_APPROVE_RESPONSE:
    case MAGIC_PLEXUS_SERVER_BLOCK_RESPONSE:
    case MAGIC_PLEXUS_USER_BLOCK_RESPONSE:
    case MAGIC_PLEXUS_LINKS_CHANGED:        emit plexusFrame(magic, obj); break;
    case MAGIC_PLEXUS_PEERS_FETCH_RESPONSE: handlePlexusPeers(obj); break;
    case MAGIC_HUB_LIST_RESPONSE:
    case MAGIC_HUB_CHANGED:
    case MAGIC_HUB_JOIN_RESPONSE:
    case MAGIC_HUB_LEAVE_RESPONSE:
    case MAGIC_HUB_HISTORY_RESPONSE:
    case MAGIC_HUB_MEMBERS_RESPONSE:
    case MAGIC_HUB_OP_RESPONSE:
    case MAGIC_HUB_OP_STATE:
    case MAGIC_HUB_UNSEND_RESPONSE:
    case MAGIC_HUB_EVENT:
    case MAGIC_HUB_AVATAR_RESPONSE:
    case MAGIC_HUB_ADMIN_FETCH_RESPONSE:
    case MAGIC_HUB_ADMIN_CHANGED:
    case MAGIC_HUB_NEW_RESPONSE:
    case MAGIC_HUB_INVITE_RESPONSE:
    case MAGIC_HUB_ANSWER_RESPONSE:
    case MAGIC_HUB_WITHDRAW_RESPONSE:
    case MAGIC_HUB_REMOVE_SERVER_RESPONSE:
    case MAGIC_HUB_CLOSE_RESPONSE:
    case MAGIC_HUB_MAY_JOIN_RESPONSE:
    case MAGIC_HUB_CHANNEL_RESPONSE:
    case MAGIC_HUB_PINS_RESPONSE:          // protocol 65 (17g-6a)
    case MAGIC_HUB_THREADS_RESPONSE:
    case MAGIC_HUB_ROLES_RESPONSE:
    case MAGIC_HUB_OUT:
    case MAGIC_HUB_ADMIN_ROLE_RESPONSE:
    case MAGIC_HUB_SEARCH_RESPONSE:        // protocol 66 (17g-6b)
    case MAGIC_HUB_CALL_TICKET_RESPONSE:   // protocol 67 (17g-6c): VoiceController's
    case MAGIC_HUB_CALL_JOINED_RESPONSE:
    case MAGIC_HUB_CALL_LEAVE_RESPONSE:
    case MAGIC_HUB_CALL_SET_RESPONSE:
    case MAGIC_HUB_CALL_MODERATE_RESPONSE:
    case MAGIC_HUB_CALL_LIST_RESPONSE:
    case MAGIC_HUB_CALL_UPDATE:
    case MAGIC_HUB_CALL_KEY:
    case MAGIC_HUB_CALL_ENDED:
    case MAGIC_HUB_MOVED:                  // protocol 68 (17g-6d)
    case MAGIC_HUB_ADMIN_MOVE_RESPONSE:
    case MAGIC_HUB_ADMIN_MOVE_ANSWER_RESPONSE:
                                           emit hubFrame(magic, obj); break;
    case MAGIC_PLEXUS_PEERS_CHANGED:        emit plexusPeersChanged(); break;
    case MAGIC_PLEXUS_PROFILES_FETCH_RESPONSE:
    case MAGIC_PLEXUS_PROFILE_CHANGED:      handlePlexusProfiles(magic, obj); break;
    case MAGIC_PLEXUS_DM_LOOKUP_RESPONSE:   emit plexusLookupAnswered(obj); break;
    case MAGIC_PLEXUS_DM_STATUS:
        if (const auto status = dmwire::parseStatus(obj)) emit plexusDmStatus(*status);
        break;
    case MAGIC_PLEXUS_REQUESTS_SET_RESPONSE:
        emit plexusRequestsSetAnswered(isSuccessStatus(obj), obj["mode"].toString(), obj["error"].toString());
        break;
    case MAGIC_PRESENCE_CHOICE:             emit presenceChoiceReceived(obj["choice"].toString()); break;
    default:                                handleUnhandledMagic(magic, obj); break;
    }
}

// --- Linked servers (Plexus, 17g-2) ---

namespace {
    /** @brief The frames that may come in a remote form, or are about linked servers' people. */
    bool mayBeRemote(quint32 magic) {
        switch (magic) {
            case MAGIC_PREKEY_BUNDLE_RESPONSE:
            case MAGIC_DM_IDENTITY_RESPONSE:
            case MAGIC_DEVICE_LIST_FETCH_RESPONSE:
            case MAGIC_DEVICE_LIST_CHANGED:
            case MAGIC_DM_REQUEST:
            case MAGIC_DM_REQUEST_ACCEPT:
            case MAGIC_DM_REQUEST_REJECT:
            case MAGIC_DM_SESSION_END:
            case MAGIC_DM_MESSAGE_RECEIVE:
            case MAGIC_DM_MESSAGE_EDIT_RECEIVE:
            case MAGIC_DM_MESSAGE_SENT_COPY:
            case MAGIC_DM_MESSAGE_SEND_RESPONSE:
            case MAGIC_KEYLOG_HEAD_RESPONSE:
            case MAGIC_KEYLOG_CONSISTENCY_RESPONSE:
            case MAGIC_PLEXUS_DM_LOOKUP_RESPONSE:
            case MAGIC_PLEXUS_DM_STATUS:
            case MAGIC_ERROR:            // a remote frame's refusal: {error, toServer, toUserId}
            case MAGIC_BLOCK_SET_RESPONSE:          // 17g-3: {server, userId, ...} for a linked server's person
            case MAGIC_BLOCKS_CHANGED:
            case MAGIC_PLEXUS_PROFILES_FETCH_RESPONSE:
            case MAGIC_PLEXUS_PROFILE_CHANGED:
                return true;
            default:
                return false;
        }
    }

    /** @brief Answers whose keys or lists are proven under the linked server's head. */
    bool carriesProofs(quint32 magic) {
        return magic == MAGIC_PREKEY_BUNDLE_RESPONSE || magic == MAGIC_DM_IDENTITY_RESPONSE
            || magic == MAGIC_DEVICE_LIST_FETCH_RESPONSE || magic == MAGIC_PLEXUS_DM_LOOKUP_RESPONSE;
    }
}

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

bool MessageController::takePlexusForm(const QByteArray& rawData, quint32 magic, QJsonObject& obj) {
    if (!mayBeRemote(magic)) return true;

    const dmwire::ServerMark mark = dmwire::serverMarkOf(obj);
    if (mark.bad) {
        qWarning() << "Plexus: a frame names its server badly; dropped, magic" << Qt::hex << magic;
        return false;
    }

    // The lookup and the status are about a linked server whatever they carry; a local frame keeps plain ids.
    if (!mark.remote) {
        // Profiles are only ever a linked server's people's (17g-3): one that names no server is nobody's.
        if (magic == MAGIC_PLEXUS_PROFILES_FETCH_RESPONSE || magic == MAGIC_PLEXUS_PROFILE_CHANGED) return false;
        if (magic == MAGIC_PLEXUS_DM_LOOKUP_RESPONSE || magic == MAGIC_PLEXUS_DM_STATUS) {
            // A lookup refused before any server was named (NOT_LINKED for an alias it does not know) passes on.
            if (magic == MAGIC_PLEXUS_DM_STATUS) return false;
            return !obj.contains("userId");
        }
        // The answer to a remote send names it by its send id; a bare userId there is not this server's person
        // and would put the answers out of step: the send it answers is the oldest one waiting.
        if (magic == MAGIC_DM_MESSAGE_SEND_RESPONSE && obj.contains("sendId")) obj.remove("toUserId");

        if (!dmwire::normalize(obj, QString())) {
            qWarning() << "Plexus: a local frame carries a remote id; dropped, magic" << Qt::hex << magic;
            return false;
        }
        return true;
    }

    // A linked server's key log is not this server's: its answers are never read as this one's. A consistency answer
    // is KeyLogController's, under that server's key (asked for a head a conversation told, 17g-2b); a head is not asked.
    if (magic == MAGIC_KEYLOG_CONSISTENCY_RESPONSE) {
        if (const auto server = network::PlexusPeersStore::instance().byFingerprint(mark.fingerprint))
            emit remoteKeyLogAnswer(server->key, obj);
        return false;
    }
    if (magic == MAGIC_KEYLOG_HEAD_RESPONSE) return false;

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

    // Names as the remote server gave them: shown as name@alias (no profile cache before 17g-3).
    const QString name = obj.value("name").toString().isEmpty() ? obj.value("fromName").toString() : obj.value("name").toString();
    const QString who = obj.value("userId").toString().isEmpty() ? obj.value("fromUserId").toString() : obj.value("userId").toString();
    if (network::peer::isRemote(who) && utils::isValidUsername(name)) network::PlexusPeersStore::instance().noteName(who, name);

    // Keys and lists under that server's head: checked against what is held for it and the home server's view
    // (17g-2a decision 9). A failed check is refused like a wrong key: as an answer that did not verify.
    const bool found = magic == MAGIC_PLEXUS_DM_LOOKUP_RESPONSE
        ? dmwire::parseLookup(obj).status == dmwire::Lookup::Status::Found
        : isSuccessStatus(obj);
    if (carriesProofs(magic) && found) {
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

void MessageController::handlePlexusProfiles(quint32 magic, const QJsonObject& obj) {
    const auto server = network::PlexusPeersStore::instance().byFingerprint(dmwire::serverMarkOf(obj).fingerprint);
    if (!server) return;

    // One person pushed, or the answer's list; either way only well-formed ones, their names cleaned.
    QList<plexuspeople::Profile> profiles;
    if (magic == MAGIC_PLEXUS_PROFILE_CHANGED) {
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
    const bool pushed = magic == MAGIC_PLEXUS_PROFILE_CHANGED;
    profiles.erase(std::remove_if(profiles.begin(), profiles.end(),
                                  [this, pushed](const plexuspeople::Profile& p) { return !profileWanted_ || !profileWanted_(p.peer, pushed); }),
                   profiles.end());
    if (profiles.isEmpty()) return;

    QStringList peers;
    QStringList pictures;
    for (const plexuspeople::Profile& p : std::as_const(profiles)) {
        network::PlexusPeersStore::instance().noteProfile(p.peer, p.username, p.displayName, p.avatarHash);
        peers << p.peer;
        if (!p.avatarHash.isEmpty()) pictures << p.avatarHash;
    }

    // Their pictures as any member's: by hash, kept on disk by hash (the server rebuilt them, 17g-3 decision 6).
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

    // Their icons, fetched like avatars, for the badges (17g-3).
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
