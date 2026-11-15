/**
 * @file HubWire.h
 * @brief Plexus Hub (17g-5, protocol 64): the frames as the client reads them, the signed acts it makes and checks,
 *        and the small decisions behind the screens, kept apart from the widgets so they can be tested.
 *
 * Everything a server says about a hub is read here first: ids by their shape, names cleaned and capped, lists
 * bounded. A post is shown only when its author's card verifies under the author's server key (this server's, a
 * linked server's from PEERS, or the key the host reports for a server this one does not know) and its act verifies
 * under the card's signing key (decision D5).
 * @author SashexSRB
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>
#include <QVector>

#include <algorithm>
#include <functional>
#include <optional>

namespace synapsys::controller::hubwire {

    // --- Limits (decision D9; the server holds the same) -------------------------------------------

    inline constexpr int kNameMax = 64;              ///< A hub's name, in code points.
    inline constexpr int kDescriptionMax = 300;      ///< A hub's description.
    inline constexpr int kChannelNameMax = 32;       ///< A hub channel's name.
    inline constexpr int kTextMax = 4000;            ///< A post's text, in code points.
    inline constexpr int kEmojiBytesMax = 32;        ///< One reaction's emoji, UTF-8 bytes.
    inline constexpr int kDistinctEmojiMax = 20;     ///< Kinds of reaction on one post.
    inline constexpr int kChannelsMax = 50;          ///< Channels in one hub.
    inline constexpr int kHubsMax = 64;              ///< Hubs one list may hold (8 hosted + 32 taken part in, with room).
    inline constexpr int kServersMax = 32;           ///< Servers in one hub, the host included.
    inline constexpr int kMembersMax = 5000;         ///< Members of one hub.
    inline constexpr int kMembersPage = 200;         ///< Members asked for at a time.
    inline constexpr int kHistoryPage = 50;          ///< Posts asked for at a time.
    inline constexpr int kPostsKept = 2000;          ///< Posts one open channel keeps in memory.
    inline constexpr int kWaitingMax = 500;          ///< Acts waiting to send, all hubs together.
    inline constexpr int kReadsMax = 2000;           ///< Channels whose read position is kept.
    inline constexpr qint64 kQueueLifeMs = 7LL * 24 * 60 * 60 * 1000;   ///< How long an act waits on a link (D7).

    // --- Shapes -------------------------------------------------------------------------------------

    /** @return Whether @p id is 32 lower-case hex digits: a hub, channel, post or op id. */
    bool isHexId(const QString& id);

    /** @return Whether @p fp is a server fingerprint: 64 lower-case hex digits. */
    bool isFingerprint(const QString& fp);

    /** @return Whether @p fp names a hub's host: a fingerprint, or empty for this server. */
    inline bool isHostFp(const QString& fp) { return fp.isEmpty() || isFingerprint(fp); }

    /** @return Whether @p id is an account id: 1-20 decimal digits, not 0. */
    bool isUserId(const QString& id);

    /** @return An account id as a frame carries it (a string, or a whole number); empty when it is not one. */
    QString userIdOf(const QJsonValue& value);

    /** @return A name from a server, on one line, without controls, at most @p max code points. */
    QString cleanName(const QString& text, int max);

    /** @return A hub's key in maps: "<hostFp>/<hub>" (hostFp empty for this server). */
    inline QString hubKey(const QString& hostFp, const QString& hub) { return hostFp + QLatin1Char('/') + hub; }

    /** @return A hub channel's key in maps and the read positions: "<hostFp>/<hub>/<channel>". */
    inline QString channelKey(const QString& hostFp, const QString& hub, const QString& channel) {
        return hubKey(hostFp, hub) + QLatin1Char('/') + channel;
    }

    /** @return A member's key: "<fp>/<userId>" (fp empty for this server). */
    inline QString memberKey(const QString& fp, const QString& userId) { return fp + QLatin1Char('/') + userId; }

    /** @return Whether @p emoji may be a hub reaction: an emoji (no server emoji), at most kEmojiBytesMax bytes. */
    bool isEmoji(const QString& emoji);

    /** @return A fresh id: 32 lower-case hex digits from the system's randomness. */
    QString newId();

    // --- What the server says -------------------------------------------------------------------------

    /** @brief One channel of a hub. */
    struct Channel {
        QString id;
        QString name;
        bool announcement = false;   ///< Only hub admins post there (17g-5: the creator).
        int position = 0;
        qint64 last = 0;             ///< The newest post's seq; 0 for none.
    };

    /** @brief One hub as a member sees it (HUB_LIST). */
    struct Hub {
        QString hostFp;              ///< Empty: hosted here.
        QString hub;
        QString hostAlias;           ///< The host's alias here (this server's name for a hub hosted here: filled by the caller).
        QString name;
        QString description;
        int servers = 0;
        int members = 0;
        int channelCount = -1;       ///< How many channels it has (HUB_LIST channelCount); -1 when not said.
        bool joined = false;
        bool joining = false;        ///< A join went to the host and is not answered yet.
        bool mayJoin = true;         ///< This server lets its members join.
        bool up = true;              ///< The host answers (always true for a hub hosted here).
        qint64 since = 0;            ///< When the host went down or came back; 0 when not known.
        QVector<Channel> channels;   ///< Joined hubs only, in position order.

        QString key() const { return hubKey(hostFp, hub); }
    };

    /** @brief A reaction's count, as the host keeps it (D6: host-trusted, not signed). */
    struct Reaction {
        QString emoji;
        int count = 0;
        bool mine = false;
    };

    /** @brief One post, as the host keeps it. */
    struct Post {
        qint64 seq = 0;
        QString postId;
        QString authorFp;            ///< The author's home server; empty for this server.
        QString authorId;            ///< Their account there.
        qint64 time = 0;             ///< The author's clock when posting.
        qint64 stored = 0;           ///< The host's clock when storing.
        QString text;
        QByteArray sig;
        bool edited = false;
        qint64 editTime = 0;
        QString editText;
        QByteArray editSig;
        bool deleted = false;
        qint64 delTime = 0;
        QByteArray delSig;
        QVector<Reaction> reactions;

        /** @return The words shown: the edit's, or the post's. */
        QString shownText() const { return edited ? editText : text; }
    };

    /** @brief A member's card: their home server says this account joined with this signing key. */
    struct Card {
        QString fp;                  ///< Their home server; empty for this server.
        QString userId;
        QString username;
        QString displayName;         ///< As signed (already clean on one line, ≤64 code points: else the card is refused).
        QString avatarHash;          ///< 64 lower-case hex digits; empty for none. Signed too.
        QByteArray signPub;          ///< Ed25519, 32 bytes.
        qint64 issuedAt = 0;
        QByteArray cardSig;

        QString key() const { return memberKey(fp, userId); }
    };

    /** @brief A server in a hub, as the host reports it (HUB_MEMBERS). */
    struct ServerEntry {
        QString fp;                  ///< Empty for this server.
        QString alias;               ///< The host's alias for it (this server's own name for the host).
        QByteArray serverKey;        ///< Its identity key, 32 bytes; may be empty.
        QString name;
        QString iconHash;
        int members = 0;
        bool host = false;
        bool viaHost = false;        ///< This server does not know it: the host vouches for its key.
    };

    /** @brief A page of a hub's members. */
    struct Members {
        int total = 0;
        QStringList admins;              ///< memberKey()s.
        QVector<ServerEntry> servers;
        QVector<Card> members;
    };

    /** @brief A server's row in Settings › Plexus › Hubs, under a hub hosted here. */
    struct HostedServer {
        QString fp;
        QString alias;
        QString state;               ///< host, invited or member.
        int members = 0;
        qint64 since = 0;
    };

    /** @brief Settings › Plexus › Hubs (HUB_ADMIN_FETCH). */
    struct Admin {
        int maxHosted = 8;
        int maxMembers = 5000;
        int maxServers = 32;
        struct Invite { QString hostFp, hostAlias, hub, name; int servers = 0; qint64 invitedAt = 0; };
        struct Taking { QString hostFp, hostAlias, hub, name; int servers = 0; int localMembers = 0; bool mayJoin = true; bool up = true; };
        struct Hosted { QString hub, name, description; int members = 0; QVector<Channel> channels; QVector<HostedServer> servers; };
        QVector<Invite> invites;
        QVector<Taking> taking;
        QVector<Hosted> hosted;
    };

    std::optional<Channel> parseChannel(const QJsonObject& obj);
    /** @return Channels by position, at most kChannelsMax; malformed ones and repeated ids left out. */
    QVector<Channel> parseChannels(const QJsonArray& list);
    std::optional<Hub> parseHub(const QJsonObject& obj);
    /** @return Hubs, at most kHubsMax, each once; malformed ones left out. */
    QVector<Hub> parseHubList(const QJsonArray& list);
    std::optional<Post> parsePost(const QJsonObject& obj);
    std::optional<Card> parseCard(const QJsonObject& obj);
    std::optional<ServerEntry> parseServer(const QJsonObject& obj);
    Members parseMembers(const QJsonObject& obj);
    Admin parseAdmin(const QJsonObject& obj);

    /** @return An error word as a frame carries it: A-Z, 0-9 and _, at most 32; empty for anything else. */
    QString errorWord(const QJsonValue& value);

    // --- Signed acts (hubMemberMessage, hubPostMessage) ---------------------------------------------------

    /** @return BLAKE2b-256 of @p payload, no key: what an act signs of its words. */
    QByteArray payloadHash(const QByteArray& payload);

    /** @return The payload of an act: the text (post, edit), the emoji (react, unreact), nothing (delete). */
    QByteArray payloadOf(const QString& op, const QString& text, const QString& emoji);

    /** @brief What one act is about. */
    struct Act {
        QByteArray hostKey;
        QString hub;
        QString channel;
        QByteArray authorServerKey;
        QString authorUserId;        ///< Decimal.
        QString op;                  ///< post, edit, delete, react, unreact.
        QString postId;
        qint64 timeMs = 0;
        QByteArray payload;          ///< See payloadOf().
    };

    /** @return The bytes an act's signature covers; empty when a field is malformed. */
    QByteArray actMessage(const Act& act);

    /** @return The act signed with the account's identity signing key (64 bytes); empty when anything is malformed. */
    QByteArray signAct(const QByteArray& signPrivateKey, const Act& act);

    /** @return Whether @p sig is the act signed by @p signPub. */
    bool verifyAct(const QByteArray& signPub, const Act& act, const QByteArray& sig);

    /** @return Whether the card's signature verifies under its home server's key for this hub. */
    bool verifyCard(const QByteArray& serverKey, const QByteArray& hostKey, const QString& hub, const Card& card);

    /** @brief Where a server's key came from (D5). */
    enum class KeySource { Own, Linked, ViaHost, Unknown };

    /** @brief A member's server key, as this client may trust it. */
    struct ServerKey {
        QByteArray key;
        KeySource source = KeySource::Unknown;
    };

    /**
     * @brief The key a member's card is checked against (D5).
     *
     * This server's own key for its own members; a linked server's key from PEERS whatever the host says; else the
     * key the host reports for a server marked viaHost (the host vouches for one this server does not know); else
     * none, and the card cannot be checked.
     * @param fp The member's server; empty, or @p ownFp, for this server.
     * @param ownFp This server's fingerprint.
     * @param ownKey This server's identity key.
     * @param linkedKey A linked server's key by fingerprint (PlexusPeersStore); empty for none.
     * @param reported The servers the host reports for the hub.
     */
    ServerKey keyForServer(const QString& fp, const QString& ownFp, const QByteArray& ownKey,
                           const std::function<QByteArray(const QString&)>& linkedKey, const QVector<ServerEntry>& reported);

    /** @return Whether the card verifies under @p key (verifyCard), as a short-hand for the checks below. */
    inline bool cardVerifies(const ServerKey& key, const QByteArray& hostKey, const QString& hub, const Card& card) {
        return key.source != KeySource::Unknown && verifyCard(key.key, hostKey, hub, card);
    }

    /** @brief How a post stands with its signatures. */
    enum class Check {
        Valid,          ///< Card and act verify.
        NoCard,         ///< No card for the author is held (yet).
        NoKey,          ///< The author's server key is not known.
        BadCard,        ///< The card does not verify under the server key.
        BadSignature    ///< The act does not verify under the card's key.
    };

    /**
     * @brief Checks a post: its author's card, then its post, edit or delete act (D5).
     * @param post The post.
     * @param hostKey The hub's host key.
     * @param hub The hub.
     * @param channel The channel it is in.
     * @param card The author's card; nullptr while none is held.
     * @param authorKey The author's server key (keyForServer()).
     */
    Check checkPost(const Post& post, const QByteArray& hostKey, const QString& hub, const QString& channel,
                    const Card* card, const ServerKey& authorKey);

    /** @brief A post's parts as far as they verify (finding 10: a forged edit or delete is not applied). */
    struct Verdict {
        Check check = Check::NoCard;  ///< The post's own act (or, for a deleted post, its delete).
        bool editValid = false;       ///< Its edit verifies (only with an edit).
        bool deleteValid = false;     ///< Its delete verifies (only when deleted).
    };

    /**
     * @brief Checks a post against every card held for its author (one per signing key the server kept): the post's
     *        act, its edit and its delete each against any card of the author that verifies under @p authorKey.
     */
    Verdict verifyPost(const Post& post, const QByteArray& hostKey, const QString& hub, const QString& channel,
                       const QVector<Card>& cards, const ServerKey& authorKey);

    /**
     * @brief A post as it may be shown, given the one held before (finding 10): a delete or edit that does not verify
     *        is not applied; the last verified words stay.
     * @param held The post held, with its verdict; nullopt for none.
     * @param fresh The post as it came, with its verdict.
     * @return The post to hold and its check; nullopt to drop it (a deleted post whose delete verifies, or a deleted one
     *         with nothing verified held).
     */
    std::optional<std::pair<Post, Check>> merge(const std::optional<std::pair<Post, Check>>& held, const Post& fresh, const Verdict& verdict);

    /**
     * @return How a server is named in a hub when only the host vouches for it (finding 5): its alias, with the short form
     *         of its fingerprint after it when the alias is one this client already uses for another server.
     * @param alias The host's alias for it.
     * @param fp Its fingerprint.
     * @param taken Names this client uses: its own server's, its links' aliases.
     */
    QString vouchedName(const QString& alias, const QString& fp, const QStringList& taken);

    /** @return Whether a post's text is within kTextMax as the server counts it (UTF-16 units). */
    inline bool textFits(const QString& text) { return !text.isEmpty() && text.size() <= kTextMax; }

    // --- Small decisions -----------------------------------------------------------------------------------

    /** @return Which of the eight badge colors a server's badge takes: from BLAKE2b of its key, the same on every client (D11). */
    int badgePaletteIndex(const QByteArray& serverKey);

    /** @return How many posts in a channel are unread: its newest seq past the last one read, never below 0 (D10). */
    inline int unreadCount(qint64 last, qint64 read) {
        return last > read ? static_cast<int>(std::min<qint64>(last - read, 9999)) : 0;
    }

    /** @return The members panel's groups in order: this server first, then the host, then the rest by alias. */
    QVector<ServerEntry> groupOrder(const QVector<ServerEntry>& servers, const QString& ownFp);

    // --- Acts waiting to send (D12) ----------------------------------------------------------------------

    /** @brief One act the client made and has not seen stored. */
    struct WaitingOp {
        enum class State {
            Sending,     ///< On its way; no answer yet.
            Queued,      ///< In the home server's link queue (the host is down or far).
            Expired,     ///< Waited kQueueLifeMs: "Not sent · waited 7 days", Retry.
            Refused      ///< The host refused it: "Not sent", Retry.
        };
        QString hostFp;
        QString hub;
        QString channel;
        QString opId;
        QString op;
        QString postId;
        qint64 timeMs = 0;           ///< The act's own time, signed.
        QString text;
        QString emoji;
        QByteArray sig;
        State state = State::Sending;
        QString error;               ///< errorWord() of a refusal.
        qint64 queuedMs = 0;         ///< When it was first sent; for expiry shown here.
        bool retried = false;        ///< Sent again by Retry: a NOT_ALLOWED then means its postId is taken (stored before).

        QString hubKey() const { return hubwire::hubKey(hostFp, hub); }
    };

    /** @return The frame body of HUB_OP for @p op. */
    QJsonObject opBody(const WaitingOp& op);

    /** @return Waiting acts as the store keeps them. */
    QJsonArray waitingToJson(const QVector<WaitingOp>& ops);

    /** @return Waiting acts read back; anything malformed left out, at most kWaitingMax. */
    QVector<WaitingOp> waitingFromJson(const QJsonArray& list);

    /** @return Read positions as the store keeps them: {channelKey: seq}. */
    QJsonObject readsToJson(const QHash<QString, qint64>& reads);

    /** @return Read positions read back; malformed keys left out, at most kReadsMax. */
    QHash<QString, qint64> readsFromJson(const QJsonObject& obj);
}
