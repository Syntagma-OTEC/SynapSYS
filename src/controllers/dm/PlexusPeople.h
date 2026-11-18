/**
 * @file PlexusPeople.h
 * @brief The decisions behind files, profiles, blocks and endings with people on linked servers (17g-3a), kept
 *        apart from the controllers so they can be tested.
 *
 * Which files a composer may take for a conversation and how large, which files a send names for its server to push,
 * what a message from a linked server's person names once its ids are the ones this server parked its files under,
 * how a profile answer is read, which profiles to ask for in which batches, and what kind of ending a conversation's
 * END is.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Expressions.h"
#include "src/model/Forward.h"
#include "src/model/User.h"
#include "src/network/PeerRef.h"
#include "src/utils/DmControl.h"
#include "src/utils/MessageMarkup.h"
#include "src/utils/TextSanitize.h"
#include "src/shared/UsernamePolicy.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QVector>

#include <algorithm>
#include <optional>

namespace synapsys::controller::plexuspeople {

    // --- Files ------------------------------------------------------------------------------

    /** @brief A megabyte as servers count MAX_ATTACHMENT_MB. */
    inline constexpr qint64 kMiB = 1024 * 1024;

    /** @brief Most files one remote send names (the header's cap). */
    inline constexpr int kMaxFilesPerSend = 10;

    /** @brief Most a linked server may say it takes, in MB; anything larger is read as this. */
    inline constexpr int kMaxPeerFileMb = 100000;

    /**
     * @brief How large a file the composer takes for a conversation; 0 for none at all.
     *
     * Someone here: what this server takes. Someone on a linked server: only once the conversation is open both ways
     * (a request's first message carries words only) and while their server says it takes files (PEERS maxFileMb > 0),
     * the smaller of this server's limit and theirs.
     *
     * @param homeBytes This server's limit, from the login (attachmentMaxBytes).
     * @param remote Whether the conversation is with a linked server's person.
     * @param peerMaxFileMb Their server's maxFileMb from PEERS (0 = no files: no dm/v2, link down or blocked).
     * @param accepted Whether the conversation is accepted both ways (no request outstanding, not an unanswered address).
     */
    inline qint64 fileCapBytes(qint64 homeBytes, bool remote, int peerMaxFileMb, bool accepted) {
        if (homeBytes <= 0) return 0;
        if (!remote) return homeBytes;
        if (!accepted || peerMaxFileMb <= 0) return 0;
        return std::min<qint64>(homeBytes, qint64(std::min(peerMaxFileMb, kMaxPeerFileMb)) * kMiB);
    }

    /**
     * @brief The composer's line for a linked server's person (17g-3b, board PlexusDM): "Files up to N MB".
     * @param capBytes fileCapBytes() for them now.
     * @param remote Whether the open conversation is with a linked server's person.
     * @return N, whole MB (at least 1); 0 for no line (someone here, or no files possible).
     */
    inline int capLineMb(qint64 capBytes, bool remote) {
        if (!remote || capBytes <= 0) return 0;
        return int(std::max<qint64>(1, capBytes / kMiB));
    }

    /**
     * @brief The files a send to a linked server's person names, for its server to push before it (protocol 61).
     *
     * The ids its tokens name, in order, at most kMaxFilesPerSend: a preview's picture past the cap is left behind
     * (the card shows without it there).
     */
    inline QStringList filesOf(const QString& markup) {
        QStringList ids = utils::MessageMarkup::attachmentIds(markup);
        if (ids.size() > kMaxFilesPerSend) ids = ids.mid(0, kMaxFilesPerSend);
        return ids;
    }

    /**
     * @brief Whether a forward may go to a conversation (17g-3): never to one the home server closed; to a linked
     *        server's person with files only while they take files and every one fits their cap (fileCapBytes()).
     * @param closed The home server closed it.
     * @param remote It is a linked server's person.
     * @param capBytes fileCapBytes() for them now.
     * @param fileSizes The forward's files and pictures; empty for words alone.
     */
    inline bool mayForwardTo(bool closed, bool remote, qint64 capBytes, const QVector<qint64>& fileSizes) {
        if (closed) return false;
        if (!remote || fileSizes.isEmpty()) return true;
        if (capBytes <= 0) return false;
        return std::all_of(fileSizes.cbegin(), fileSizes.cend(), [capBytes](qint64 size) { return size >= 0 && size <= capBytes; });
    }

    /**
     * @brief A message from a linked server's person with its ids turned into the ones this server parked its files
     *        under (peer::parkedFileId): no id it names reaches this server as it came.
     * @param markup The opened message.
     * @param fingerprint Their server's fingerprint; when it is not known every id becomes zeros.
     */
    inline QString parkIncoming(const QString& markup, const QString& fingerprint) {
        return utils::MessageMarkup::rewriteAttachmentIds(markup, [&fingerprint](const QString& id) {
            return network::peer::parkedFileId(fingerprint, id);
        });
    }

    /** @brief Why a send to a linked server's person was not sent, as its tooltip says it (17g-3 adds the file reasons). */
    enum class NotSent {
        Refused,       ///< Their server refused it (the code in brackets).
        FileMissing,   ///< FILE_MISSING: a file did not arrive whole there; Retry pushes it again.
        FileTooLarge,  ///< FILE_TOO_LARGE: a file is larger than their server takes.
        FilesFull,     ///< MAILBOX_FULL: their server holds too many files from here for now.
        FileInvalid,   ///< ATTACHMENT_INVALID: this server could not push a file the message names.
        Busy           ///< PEER_UNREACHABLE / SERVER_BUSY at the send: this server's queue for them is full for now.
    };

    /** @return The reason for a refusal's error word (STATUS refused, or the send's own answer). */
    inline NotSent notSentOf(const QString& error) {
        if (error == QLatin1String("FILE_MISSING")) return NotSent::FileMissing;
        if (error == QLatin1String("FILE_TOO_LARGE")) return NotSent::FileTooLarge;
        if (error == QLatin1String("MAILBOX_FULL")) return NotSent::FilesFull;
        if (error == QLatin1String("ATTACHMENT_INVALID")) return NotSent::FileInvalid;
        if (error == QLatin1String("PEER_UNREACHABLE") || error == QLatin1String("SERVER_BUSY")) return NotSent::Busy;
        return NotSent::Refused;
    }

    /**
     * @struct NeutralWords
     * @brief What a linked server's person's tokens that would name something of this server become (17g-3).
     */
    struct NeutralWords {
        QString sticker;   ///< For <sticker:id:name>: "[sticker]".
        QString someone;   ///< For <@id>: "@someone" (the token carries no name).
        QString channel;   ///< For <#id>: "#channel".
        QString role;      ///< For <@&id>: "@role".
    };

    /**
     * @brief A linked server's person's words with nothing left that resolves against this server.
     *
     * Their ids name their server's catalog, members and channels, never this one's: a sticker becomes words.sticker,
     * an emoji its shortcode (":name:", carried in the token), a mention words.someone, a channel words.channel, a role
     * words.role, @everyone / @here plain text (no one is notified), and a forward from a channel there (<fwd:c:…>)
     * a forward from a conversation under the name it carries (<fwd:d:…>), so no channel, message or author of this
     * server is looked up. Attachment tokens are left to parkIncoming().
     */
    inline QString neutralizeRemote(const QString& markup, const NeutralWords& words) {
        QString out = markup;

        // A channel forward's header: kept as a conversation's forward, its time and name, nothing looked up here.
        int headerLength = 0;
        if (const auto header = model::forward::header(out, &headerLength); header && !header->dm) {
            model::forward::Header plain;
            plain.dm = true;
            plain.sentMs = header->sentMs;
            plain.name = header->name;
            out.replace(0, headerLength, model::forward::token(plain));
        }

        static const QRegularExpression sticker(QStringLiteral("<sticker:[0-9]{1,20}:[A-Za-z0-9_]{2,32}>"));
        static const QRegularExpression emoji(QStringLiteral("<emoji:[0-9]{1,20}:([A-Za-z0-9_]{2,32})>"));
        static const QRegularExpression user(QStringLiteral("<@([0-9]{1,20})>"));
        static const QRegularExpression broad(QStringLiteral("<@(everyone|here)>"));
        static const QRegularExpression role(QStringLiteral("<@&[0-9]{1,20}>"));
        static const QRegularExpression channel(QStringLiteral("<#[0-9]{1,20}>"));
        out.replace(sticker, words.sticker);
        out.replace(emoji, QStringLiteral(":\\1:"));
        out.replace(user, words.someone);
        out.replace(broad, QStringLiteral("@\\1"));
        out.replace(role, words.role);
        out.replace(channel, words.channel);
        return out;
    }

    /**
     * @brief What a linked server's person sent, as this side keeps it: its attachment ids parked, its tokens
     *        neutral; an Edit marker's new text the same way (17g-3). Every other marker is left as it is (none
     *        carries a message's text).
     */
    inline QString takeIncoming(const QString& body, const QString& fingerprint, const NeutralWords& words) {
        if (utils::DmControl::isMarker(body)) {
            QString id, text;
            if (!utils::DmControl::parseEdit(body, id, text)) return body;
            return utils::DmControl::encodeEdit(id, neutralizeRemote(parkIncoming(text, fingerprint), words));
        }
        return neutralizeRemote(parkIncoming(body, fingerprint), words);
    }

    /** @return Whether a remote send refused DEVICES_CHANGED is sent once more by itself: only if it was not already. */
    inline bool resendOnce(bool resentAlready) { return !resentAlready; }

    /** @return Whether a Retry can mend a refusal with this error word: not for a file this server cannot push or one too large there. */
    inline bool retryHelps(const QString& error) {
        const NotSent why = notSentOf(error);
        return why != NotSent::FileInvalid && why != NotSent::FileTooLarge;
    }

    // --- Profiles ---------------------------------------------------------------------------

    /** @brief Most people one PROFILES_FETCH asks about (the header's cap). */
    inline constexpr int kMaxProfilesPerFetch = 100;

    /**
     * @struct Profile
     * @brief A linked server's person as their profile says, as their server rebuilt and this server passed it on.
     */
    struct Profile {
        QString peer;         ///< Their store key.
        QString username;     ///< utils::isValidUsername().
        QString displayName;  ///< Cleaned (one line, nothing invisible) and capped; empty for none.
        QString avatarHash;   ///< 64 lower-case hex digits; empty for none.
    };

    /** @return Whether @p hash is a picture's hash as servers give them: 64 lower-case hex digits. */
    inline bool isPictureHash(const QString& hash) {
        if (hash.size() != 64) return false;
        for (const QChar c : hash)
            if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f'))))
                return false;
        return true;
    }

    /**
     * @brief Reads one profile of a person on the server tagged @p tag.
     * @param o {userId, username, displayName, avatarHash}.
     * @return It; nothing when the id or the name is off. A bad hash is read as none; a display name is cleaned.
     */
    inline std::optional<Profile> parseProfile(const QJsonObject& o, const QString& tag) {
        const QString userId = o.value("userId").toString();
        if (!network::peer::isUserId(userId) || userId.toULongLong() >= (quint64(1) << 63)) return std::nullopt;

        Profile p;
        p.peer = network::peer::remoteKey(tag, userId);
        p.username = o.value("username").toString();
        if (p.peer.isEmpty() || !utils::isValidUsername(p.username)) return std::nullopt;

        p.displayName = text::displayName(o.value("displayName").toString().left(4 * model::User::kDisplayNameMaxLength),
                                          model::User::kDisplayNameMaxLength);
        const QString hash = o.value("avatarHash").toString();
        p.avatarHash = isPictureHash(hash) ? hash : QString();
        return p;
    }

    /** @return The profiles of a PROFILES_FETCH answer, at most kMaxProfilesPerFetch, each person once. */
    inline QList<Profile> parseProfiles(const QJsonArray& profiles, const QString& tag) {
        QList<Profile> out;
        QStringList seen;
        for (const QJsonValue& v : profiles) {
            if (out.size() >= kMaxProfilesPerFetch) break;
            const auto p = parseProfile(v.toObject(), tag);
            if (!p || seen.contains(p->peer)) continue;
            seen << p->peer;
            out << *p;
        }
        return out;
    }

    /**
     * @brief Whom to ask about, server by server: remote people only (never an address nobody was found at), each
     *        once, at most kMaxProfilesPerFetch to a batch.
     * @param peers Store keys, any kind.
     * @return (server tag, userIds) per batch, servers in the order they first appear.
     */
    inline QList<QPair<QString, QStringList>> profileBatches(const QStringList& peers) {
        QStringList order;
        QHash<QString, QStringList> byTag;
        for (const QString& peer : peers) {
            if (!network::peer::isRemote(peer) || network::peer::isUnanswered(peer)) continue;
            const QString tag = network::peer::tagOf(peer);
            const QString userId = network::peer::userIdOf(peer);
            QStringList& ids = byTag[tag];
            if (ids.contains(userId)) continue;
            if (!order.contains(tag)) order << tag;
            ids << userId;
        }

        QList<QPair<QString, QStringList>> out;
        for (const QString& tag : order) {
            const QStringList ids = byTag.value(tag);
            for (int i = 0; i < ids.size(); i += kMaxProfilesPerFetch) out.append({ tag, ids.mid(i, kMaxProfilesPerFetch) });
        }
        return out;
    }

    // --- Requests, device sessions and answers on one's other devices ------------------------

    /** @brief What a held request's decline leaves of its row (17g-3 E2E). */
    enum class AfterDecline {
        RemoveRow,     ///< No conversation here: the row goes.
        BackToActive   ///< A conversation here still: its row is Active again, never hidden by a forged or repeated request.
    };

    /** @return It, given whether a conversation with them exists here. */
    inline AfterDecline afterDecline(bool conversationHere) {
        return conversationHere ? AfterDecline::BackToActive : AfterDecline::RemoveRow;
    }

    /** @brief What a linked server's person's device-session request (DM_REQUEST device) becomes on this device. */
    enum class DeviceRequestStep {
        Complete,  ///< A conversation here: the session is completed silently.
        Park,      ///< This account's request to them is out (another own device sent it): kept until their accept.
        Hold       ///< Neither: held as a request, as any (17g-2a fix 8).
    };

    /**
     * @param conversationHere A conversation with them exists on this device.
     * @param requestOutHere This account's request with its first message is out to them, as this device holds it
     *        (its own, or another own device's through peer-pending).
     * @param closedHere The home server closed the conversation here and nothing reopened it yet.
     */
    inline DeviceRequestStep deviceRequestStep(bool conversationHere, bool requestOutHere, bool closedHere) {
        if (conversationHere) return DeviceRequestStep::Complete;
        if (requestOutHere || closedHere) return DeviceRequestStep::Park;
        return DeviceRequestStep::Hold;
    }

    /** @brief What an ACCEPT from a linked server's person does on a device that holds no request to them. */
    enum class AcceptStep {
        Ignore,  ///< Nothing to do: a conversation with sessions here already, or no request of this account can be meant.
        Adopt    ///< Another own device's request was accepted (the home server relays an accept only for this
                 ///< account's own request): the conversation starts here as for a first acceptance.
    };

    /**
     * @param remote The accept is from a linked server's person (local accepts keep their old path).
     * @param unanswered Their key is an address nobody was found at (never accepted by anyone).
     * @param conversationHere A conversation (agreement) with them exists here already (the sync log may make one).
     * @param sessionsHere This device holds a device session with any device of theirs.
     * @param requestHere This device holds the request (the old path takes it).
     */
    inline AcceptStep acceptWithoutRequestHere(bool remote, bool unanswered, bool conversationHere, bool sessionsHere,
                                               bool requestHere) {
        if (!remote || unanswered || requestHere || (conversationHere && sessionsHere)) return AcceptStep::Ignore;
        return AcceptStep::Adopt;
    }

    // --- Endings ----------------------------------------------------------------------------

    /** @brief What a conversation's END from the home server is. */
    enum class EndKind {
        Person,        ///< The person ended it (or someone here): their own word inside the conversation ends it.
        Forgotten,     ///< A linked server's person whose account is gone there: closed here, nothing more will come.
        ServerBlocked  ///< This server's operator blocked that person: closed here.
    };

    /**
     * @brief Reads an END delivery (its ids already store keys, MessageController::takePlexusForm).
     *
     * Only a linked server's person's END may say forgotten or by:"server"; anyone else's is the person's own, whatever
     * it carries. Forgotten wins when both are said: the account is gone either way.
     */
    inline EndKind endKindOf(const QJsonObject& end) {
        if (!network::peer::isRemote(end.value("fromUserId").toString()) || end.contains("toUserId")) return EndKind::Person;
        if (end.value("forgotten").toBool(false)) return EndKind::Forgotten;
        if (end.value("by").toString() == QLatin1String("server")) return EndKind::ServerBlocked;
        return EndKind::Person;
    }
}
