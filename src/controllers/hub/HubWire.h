/**
 * @file HubWire.h
 * @brief Plexus Hub (17g-5, protocol 64; 17g-6a, protocol 65; 17g-6b, protocol 66; 17g-6c, protocol 67; 17g-6d, protocol 68):
 *        the frames as the client reads them, the signed acts it makes and checks, hub ranks and what each may do, files on
 *        posts and searches, voice and streaming calls (who is in them, the sealed call key), a hub's moves to other hosts
 *        (the former hosts' chain its old posts and cards verify through), and the small decisions behind the screens, kept
 *        apart from the widgets so they can be tested.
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
    inline constexpr int kPinsMax = 50;              ///< Pins in one channel (E7).
    inline constexpr int kRoleHoldersMax = 50;       ///< Admins and moderators of one hub (E1).
    inline constexpr int kThreadsPage = 50;          ///< Threads asked for at a time (E8).
    inline constexpr int kRepliesKept = 2000;        ///< Replies one open thread keeps in memory.
    inline constexpr int kBansShown = 1000;          ///< Bans one Hub roles pop-up lists.
    inline constexpr int kFilesMax = 10;             ///< Files one post names (F5).
    inline constexpr int kSearchPage = 25;           ///< Search results asked for at a time (F6).
    inline constexpr int kSearchKept = 500;          ///< Search results one open search keeps.
    inline constexpr int kSearchReach = 500;         ///< The host's results reach no further (offset + limit <= 500).
    inline constexpr int kSearchTextMax = 300;       ///< A search's words, in code points.
    inline constexpr qint64 kQueueLifeMs = 7LL * 24 * 60 * 60 * 1000;   ///< How long an act waits on a link (D7).
    inline constexpr int kFormerHostsMax = 16;       ///< Former hosts one chain may name (protocol 68).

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

    /** @brief What a hub channel is (protocol 67 adds the calls). */
    enum class ChannelKind { Text, Announcement, Voice, Streaming };

    /** @return The word of a kind, as frames and the channel act carry it. */
    QString kindWord(ChannelKind kind);

    /** @return A kind from its word; nullopt for anything else. */
    std::optional<ChannelKind> kindOf(const QString& word);

    /** @brief One channel of a hub. */
    struct Channel {
        QString id;
        QString name;
        bool announcement = false;   ///< Only the owner and hub admins post there (E2).
        ChannelKind kind = ChannelKind::Text;
        int maxStreams = 0;          ///< Streaming: most people live at once (1-16; 4 when not said); 0 for the others.
        int position = 0;
        qint64 last = 0;             ///< The newest post's seq; 0 for none.

        /** @return Whether it is a call channel (voice or streaming): a call on the host's LiveKit over its posts. */
        bool isCall() const { return kind == ChannelKind::Voice || kind == ChannelKind::Streaming; }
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
        int maxFileMb = -1;          ///< The largest hub file from here, MB (HUB_LIST maxFileMb, protocol 66); 0 = none now, -1 not said.
        bool joined = false;
        bool joining = false;        ///< A join went to the host and is not answered yet.
        bool mayJoin = true;         ///< This server lets its members join.
        bool up = true;              ///< The host answers (always true for a hub hosted here).
        qint64 since = 0;            ///< When the host went down or came back; 0 when not known.
        QVector<Channel> channels;   ///< Joined hubs only, in position order.

        /** @brief A move to another host on its way (protocol 68): the hub is read-only until it is done or fails. */
        struct Moving {
            QString to;              ///< The new host's fingerprint (64 hex, as the wire writes it).
            QString alias;           ///< Its alias as the frame names it; may be empty.
            QString state;           ///< asked, copying or switching.
            qint64 done = 0;         ///< Items copied (files counted by chunks); 0 while not said.
            qint64 total = 0;        ///< Of how many; 0 while not known.
            bool leaving = false;    ///< This server has no link to the new host: its members leave at the switch (17g-6d).
        };
        std::optional<Moving> moving;

        QString key() const { return hubKey(hostFp, hub); }
    };

    /** @brief One file a post names (protocol 66): the id the host keeps it under and the hash of its sealed blob. */
    struct FileRef {
        QString id;                  ///< 32 lower-case hex digits: the host's id (a parked id for a file from another server).
        QString hash;                ///< BLAKE2b-256 of the sealed blob as uploaded, 64 lower-case hex digits.
        qint64 size = 0;             ///< The blob's size as the host says it; 0 when not said (an act this client signs).

        bool operator==(const FileRef& o) const { return id == o.id && hash == o.hash; }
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
        QString thread;              ///< A reply: its root's postId (E6); empty for a main channel post.
        int replies = 0;             ///< A root: how many replies its thread holds.
        qint64 repliesLast = 0;      ///< A root: when its newest reply came (ms); 0 for none.
        bool pinned = false;         ///< Pinned in its channel (E7).
        bool removed = false;        ///< Taken down by a moderator or with a ban (E4): shown as a deleted post is (gone).
        QVector<FileRef> files;      ///< The files as posted, signed with the post (a dropped one stays named here).
        QVector<FileRef> editFiles;  ///< The files the latest edit kept, signed with the edit (none when it kept none).
        QString host;                ///< Protocol 68: the fingerprint of the former host its signature binds; empty for the current host.
        QString editHost;            ///< The same for its edit (edit.host); empty: the current host's, or the post's.
        QString delHost;             ///< The same for its delete (del.host).
        QString removedHost;         ///< The same for a moderator's removal (removed.host); kept, never checked (see parsePost).

        /** @return The words shown: the edit's, or the post's. */
        QString shownText() const { return edited ? editText : text; }

        /** @return The files shown: the edit's, or the post's. */
        const QVector<FileRef>& shownFiles() const { return edited ? editFiles : files; }

        /** @return Whether it is a reply in a thread. */
        bool isReply() const { return !thread.isEmpty(); }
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
        QString host;                ///< Protocol 68: the fingerprint of the former host it was issued for; empty for the current host.
        QByteArray serverKey;        ///< 17g-6d: their home server's key, sent once that server left the hub; 32 bytes or empty.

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

    /** @brief A member's rank in a hub (E1): one acts only on a member of a strictly lower rank. */
    enum class Rank { Member = 0, Moderator = 1, Admin = 2, Owner = 3 };

    /** @return A rank from its word (owner, admin, moderator, member); nullopt for anything else. */
    std::optional<Rank> rankOf(const QString& word);

    /** @return The word of a rank, as frames and signed payloads carry it. */
    QString rankWord(Rank rank);

    /** @brief A page of a hub's members. */
    struct Members {
        int total = 0;
        QStringList admins;              ///< memberKey()s.
        QHash<QString, Rank> roles;      ///< memberKey() -> owner, admin or moderator (protocol 65); members are not listed.
        QVector<ServerEntry> servers;
        QVector<Card> members;
    };

    /** @brief One ban of a hub (HUB_ROLES). */
    struct Ban {
        QString fp;                  ///< The banned member's server, as the frame says (64 hex).
        QString userId;
        QString byFp;                ///< Who banned them; empty when not said (the host's operator).
        QString byId;
        qint64 at = 0;
    };

    /** @brief A hub's role holders and bans (HUB_ROLES_RESPONSE). */
    struct Roles {
        QHash<QString, Rank> roles;  ///< memberKey() (fp as the frame says) -> rank.
        QVector<Ban> bans;           ///< Newest first, at most kBansShown.
        int bansTotal = 0;           ///< How many there are in all (bansTotal; the host lists at most 400).
        QVector<Card> cards;         ///< Their cards, for names.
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
        struct Hosted {
            QString hub, name, description;
            int members = 0;
            QVector<Channel> channels;
            QVector<HostedServer> servers;
            qint64 posts = 0;            ///< Protocol 68: its posts, for a move's estimate.
            qint64 bytes = 0;            ///< And its files' bytes.
        };
        /** @brief A hub hosted here on its way to another host (protocol 68). */
        struct MoveOut {
            QString hub, name;
            QString to, alias;           ///< The target's fingerprint and alias here.
            QString state;               ///< asked, copying or switching.
            qint64 done = 0, total = 0;
            QString by;                  ///< owner or operator.
            QStringList unlinked;        ///< Servers of the hub with no link to the target: they leave it at the switch.
        };
        /** @brief A hub another server asks this one to host (protocol 68). */
        struct MoveIn {
            QString hostFp, hostAlias, hub, name;
            int members = 0;
            qint64 posts = 0, bytes = 0;
            int servers = 0;
            QString state;               ///< asked (Accept / Decline), copying or switching.
            qint64 done = 0, total = 0;
            QStringList unlinked;        ///< Servers of the hub with no link to this one: they leave it at the switch.
        };
        QVector<Invite> invites;
        QVector<Taking> taking;
        QVector<Hosted> hosted;
        QVector<MoveOut> outgoing;
        QVector<MoveIn> incoming;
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
    /** @return Role holders by memberKey() (fp as written), each once, at most kRoleHoldersMax + 1 (the owner). */
    QHash<QString, Rank> parseRoleList(const QJsonArray& list);
    Roles parseRoles(const QJsonObject& obj);
    Admin parseAdmin(const QJsonObject& obj);

    /** @return A post's files as a frame carries them: at most kFilesMax, each id once; nullopt when any is malformed. */
    std::optional<QVector<FileRef>> parseFiles(const QJsonValue& value);

    /** @return An error word as a frame carries it: A-Z, 0-9 and _, at most 32; empty for anything else. */
    QString errorWord(const QJsonValue& value);

    /**
     * @return A refusal's word with a failed move's reason (protocol 68): MOVE_FAILED with reason refused, cancelled, stalled,
     *         limits, invalid or collision reads MOVE_FAILED_<REASON>; anything else as errorWord() of its error.
     */
    QString moveErrorWord(const QJsonObject& obj);

    // --- Moves (protocol 68, 17g-6d) --------------------------------------------------------------------------

    /** @brief One former host of a hub: it signed the hub over to the next (the last one's next is the current host). */
    struct FormerHost {
        QString fp;                  ///< fingerprint(key), 64 hex.
        QByteArray key;              ///< Its identity key, 32 bytes.
        QString next;                ///< The fingerprint of the host it handed the hub to.
        qint64 time = 0;             ///< When (ms).
        QByteArray sig;              ///< Its signature over hubMovedMessage(key, hub, key of next, time).
    };

    /**
     * @return A page's hosts:[...] as read, oldest first: none when absent; nullopt when it is not a list, holds more than
     *         kFormerHostsMax or any entry is malformed (then nothing of it is believed).
     */
    std::optional<QVector<FormerHost>> parseHosts(const QJsonValue& value);

    /**
     * @brief Checks a hub's former hosts' chain (decision M8): each fp is the fingerprint of its key, each sig is that
     *        key's over hubMovedMessage(key, hub, next key, time), each next names the following host's key and the last
     *        one the current host's.
     * @param hub The hub (32 hex).
     * @param hosts The chain, oldest first.
     * @param currentKey The current host's key: this server's own for a hub hosted here, else its PEERS key.
     * @return The former hosts' keys by fingerprint (none for an empty chain); nullopt when any link fails.
     */
    std::optional<QHash<QString, QByteArray>> verifyHostChain(const QString& hub, const QVector<FormerHost>& hosts,
                                                              const QByteArray& currentKey);

    /** @brief The host keys a hub's posts and cards may bind: the current host's and the former ones a chain vouched for. */
    struct HostKeys {
        QByteArray current;                  ///< The current host's key.
        QString currentFp;                   ///< Its fingerprint as the wire writes it.
        QHash<QString, QByteArray> former;   ///< Former hosts' keys by fingerprint (a verified chain only).

        /** @return The key of the host @p fp names (empty or the current one: the current key); empty when not vouched for. */
        QByteArray of(const QString& fp) const { return fp.isEmpty() || fp == currentFp ? current : former.value(fp); }
    };

    // --- Ranks and rights (E1, E2) -------------------------------------------------------------------------

    /** @return Whether one of rank @p me pins and unpins main channel posts: moderators and up. */
    inline bool mayPin(Rank me) { return me >= Rank::Moderator; }

    /** @return Whether one of rank @p me takes down a post of an author of rank @p author: moderators and up, lower ranks only. */
    inline bool mayRemovePost(Rank me, Rank author) { return me >= Rank::Moderator && author < me; }

    /** @return Whether one of rank @p me removes ("kicks") a member of rank @p target from the hub. */
    inline bool mayKick(Rank me, Rank target) { return me >= Rank::Moderator && target < me; }

    /** @return Whether one of rank @p me bans or unbans a member of rank @p target: admins and up, lower ranks only. */
    inline bool mayBan(Rank me, Rank target) { return me >= Rank::Admin && target < me; }

    /**
     * @return Whether one of rank @p me gives a member of rank @p target the rank @p to: admins make and unmake
     *         moderators, the owner admins too; never the owner's rank, never on an equal or higher rank.
     */
    inline bool maySetRank(Rank me, Rank target, Rank to) {
        return me >= Rank::Admin && target < me && to < me && to != target && to != Rank::Owner;
    }

    /** @return Whether one of rank @p me posts in announcement channels and keeps the channels: admins and up. */
    inline bool mayAdminister(Rank me) { return me >= Rank::Admin; }

    // --- Signed acts (hubMemberMessage, hubPostMessage) ---------------------------------------------------

    /** @return BLAKE2b-256 of @p payload, no key: what an act signs of its words. */
    QByteArray payloadHash(const QByteArray& payload);

    /** @return The payload of an act: the text (post, edit), the emoji (react, unreact), nothing (delete, remove, pin, unpin). */
    QByteArray payloadOf(const QString& op, const QString& text, const QString& emoji);

    /**
     * @return What a post's, reply's or edit's files add to its payload (protocol 66): nothing for none, else one 0x00
     *         byte and "<id>:<hash>\n" for each file in order.
     */
    QByteArray filesSection(const QVector<FileRef>& files);

    // --- Files (protocol 66) ----------------------------------------------------------------------------

    /**
     * @return The id a file uploaded here is named by in a hub's post: the upload's own id on a hub hosted here
     *         (@p hostFp empty), else the id the host parks it under, parkedFileId(this server's fp, @p attachmentId).
     *         Empty when either is malformed.
     */
    QString hostFileId(const QString& hostFp, const QString& homeFp, const QString& attachmentId);

    /**
     * @return The id this client keeps a hub's file under (its cache, its fetches): hex(BLAKE2b-128 of the hub, the host's
     *         id and the blob's hash), so a file is only ever the one blob its post signed, whatever another hub names.
     */
    QString localFileId(const QString& hubKey, const QString& id, const QString& hash);

    /**
     * @return A post's words as the client shows them: every file token's id swapped for its localFileId(); a token
     *         naming a file the post does not list gets zeros (never fetched).
     */
    QString viewText(const QString& hubKey, const QString& text, const QVector<FileRef>& files);

    // --- Mentions in posts (17h-fix) ----------------------------------------------------------------

    /**
     * @return A mention of a hub member as a post carries it: "<@hub:<fp>/<userId>>", their home server's fingerprint as the
     *         wire writes it (never empty), so every member's client finds the same person; empty when either is not one.
     */
    QString personToken(const QString& wireFp, const QString& userId);

    /** @return A mention of one of the hub's channels as a post carries it: "<#hub:<channelId>>"; empty for a bad id. */
    QString channelToken(const QString& channelId);

    /**
     * @return @p typed with each "@name" of @p people and "#name" of @p channels (name -> token, as personToken() and
     *         channelToken() make them) turned into its token: the longest name first, ignoring case, only at a word's start
     *         and end, never inside a token.
     */
    QString encodeMentions(const QString& typed, const QVector<QPair<QString, QString>>& people,
                           const QVector<QPair<QString, QString>>& channels);

    /**
     * @return @p text with every hub mention token replaced by what @p person (wire fingerprint, user id) or @p channel
     *         (channel id) returns for it; anything not a well-formed token is left as it is.
     */
    QString mapMentions(const QString& text, const std::function<QString(const QString&, const QString&)>& person,
                        const std::function<QString(const QString&)>& channel);

    /** @return Whether @p hash is a blob hash as a post names it: 64 lower-case hex digits. */
    bool isBlobHash(const QString& hash);

    /** @return The hash a post names for a sealed blob: BLAKE2b-256, 64 lower-case hex digits. */
    QString blobHash(const QByteArray& blob);

    // --- Search (protocol 66, F6) -----------------------------------------------------------------------

    /** @brief What a search asks for: at least one of text, author, has. */
    struct SearchRequest {
        QString text;                ///< The words; empty for none.
        QString channel;             ///< One channel of the hub; empty for all.
        QString authorFp;            ///< An author's server as the wire writes it (64 hex); empty for anyone.
        QString authorId;
        QString has;                 ///< file, image or link; empty for none.
        qint64 before = 0;           ///< Posts stored before this (ms); 0 for none.
        qint64 after = 0;            ///< Posts stored after this (ms); 0 for none.

        /** @return Whether it asks for anything: words, an author or a kind. */
        bool valid() const { return !text.trimmed().isEmpty() || !authorId.isEmpty() || !has.isEmpty(); }

        bool operator==(const SearchRequest& o) const {
            return text == o.text && channel == o.channel && authorFp == o.authorFp && authorId == o.authorId && has == o.has
                && before == o.before && after == o.after;
        }
    };

    // --- Calls (protocol 67, 17g-6c) ------------------------------------------------------------------------

    inline constexpr int kCallMembersMax = 100;      ///< People one call lists that are taken in (the host's cap is 25 by default).
    inline constexpr int kCallTitleMax = 64;         ///< A stream's title, in code points.
    inline constexpr int kCallKeyBytes = 32;         ///< A call key.
    inline constexpr int kSealedCallKeyBytes = 80;   ///< crypto_box_seal of a call key: 32 + 48.
    inline constexpr int kStreamsDefault = 4;        ///< A streaming channel's maxStreams when the host did not set it.
    inline constexpr int kStreamsMax = 16;
    inline constexpr int kCallKeyRing = 16;          ///< Key indexes move round a ring of 16 (as a channel call's).

    /** @brief One person in a hub call, as the host lists them (fields only when not their default). */
    struct CallMember {
        QString fp;                  ///< Their home server, as the wire writes it (64 hex; the host's own for its people).
        QString userId;
        bool muted = false;          ///< By themselves.
        bool deafened = false;
        bool serverMuted = false;    ///< By a hub moderator.
        bool voice = true;           ///< Talking along; false: only watching a streaming channel.
        bool screen = false;
        bool camera = false;
        QString title;               ///< Their stream's title; may be empty.
        qint64 liveSince = 0;        ///< When they went live; 0 while not.
        bool watching = false;       ///< In a voice channel: watching the one screen shared there.

        bool live() const { return screen || camera; }
        QString key() const { return memberKey(fp, userId); }
        bool operator==(const CallMember& o) const {
            return fp == o.fp && userId == o.userId && muted == o.muted && deafened == o.deafened && serverMuted == o.serverMuted
                && voice == o.voice && screen == o.screen && camera == o.camera && title == o.title && liveSince == o.liveSince
                && watching == o.watching;
        }
    };

    /** @return One participant as a frame carries it; nullopt when its fp or userId is not one. */
    std::optional<CallMember> parseCallMember(const QJsonObject& obj);

    /** @return A call's participants, each once (by fp and userId), at most kCallMembersMax; malformed ones left out. */
    QVector<CallMember> parseCallMembers(const QJsonArray& list);

    /** @return HUB_CALL_LIST_RESPONSE's calls by channel id: only channels named by a hex id, each once, at most kChannelsMax. */
    QHash<QString, QVector<CallMember>> parseCallList(const QJsonArray& calls);

    /**
     * @brief Opens a call key the host sealed to this account's card key (crypto_box_seal to the X25519 form of signPub).
     * @param sealed The sealed key as it came (kSealedCallKeyBytes).
     * @param signPub The account's identity signing key, Ed25519 public (32 bytes).
     * @param signPriv Its private half (64 bytes).
     * @return The 32-byte key; nullopt when anything is off (a key sealed to another, a wrong size, a forged box).
     */
    std::optional<QByteArray> openCallKey(const QByteArray& sealed, const QByteArray& signPub, const QByteArray& signPriv);

    /**
     * @return Whether @p keySig is the host's signature over a sealed call key (hubCallKeyMessage(hostKey, hub, channel, callId,
     *         keyIndex, BLAKE2b-256(sealed))): the key is the host's, for this session, and not swapped on the way.
     */
    bool verifyCallKey(const QByteArray& hostKey, const QString& hub, const QString& channel, const QString& callId, int keyIndex,
                       const QByteArray& sealed, const QByteArray& keySig);

    /**
     * @return Whether a call key of index @p incoming replaces the one of index @p held (-1 for none): indexes move round a
     *         ring of kCallKeyRing, one step per new key, so a newer one is up to half the ring ahead; the same index, or
     *         one behind, is a late copy and changes nothing.
     */
    inline bool takeCallKey(int held, int incoming) {
        if (incoming < 0 || incoming >= kCallKeyRing) return false;
        if (held < 0) return true;
        const int ahead = (incoming - held + kCallKeyRing) % kCallKeyRing;
        return ahead >= 1 && ahead <= kCallKeyRing / 2;
    }

    /**
     * @return The number a hub call participant goes by in the engine and the call views: this server's own people by
     *         their account id; anyone else by peer::numericId() of r<tag>-<id>, tag = peer::tagOfServerKey() of their
     *         server's key, exactly as the engine reads their LiveKit identity (u<id> of a host elsewhere, r<tag>-<id>.<slot>).
     *         0 when their server's key is not known.
     * @param fp Their server as the wire writes it; @p ownFp is this server's.
     * @param serverKey Their server's identity key (32 bytes); unused for this server's people.
     */
    quint64 callNumber(const QString& fp, const QString& userId, const QString& ownFp, const QByteArray& serverKey);

    /** @return HUB_CALL_TICKET_RESPONSE's way in: a direct ticket (url, token) of the host's member, or the tunnel's. */
    enum class CallWay { None, Direct, Tunnel };

    /** @return Which way a ticket answer is shaped as; None for anything else (both, or neither). */
    CallWay callWayOf(const QJsonObject& ticket);

    /** @return HUB_CALL_TICKET_RESPONSE's callId: 32 lower-case hex digits; empty for anything else. */
    QString callIdOf(const QJsonObject& ticket);

    /** @return HUB_SEARCH's body for a page from @p offset; empty when the request is not one. */
    QJsonObject searchBody(const QString& hostFp, const QString& hub, const SearchRequest& request, int offset);

    /** @brief One post found, with the channel it is in. */
    struct Found {
        Post post;
        QString channel;
    };

    /** @brief A page of search results as read. */
    struct SearchPage {
        int offset = 0;
        int total = 0;
        bool more = false;
        int taken = 0;               ///< Posts of the page read (at most kSearchPage): the next page starts that far on.
        QVector<Found> found;        ///< Newest first, at most kSearchPage; deleted and removed posts left out.
        QVector<Card> cards;
    };

    /**
     * @return A HUB_SEARCH_RESPONSE as read: each post's channel from its own `channel`, else @p askedChannel (a search of
     *         one channel); a post with neither is left out (its signature names its channel).
     */
    SearchPage parseSearch(const QJsonObject& obj, const QString& askedChannel);

    /** @return Whether @p op is an act a client signs (17g-5's and protocol 65's). */
    bool isOp(const QString& op);

    /** @return Whether @p op is a member act on the whole hub: channel = hub, postId = opId (role, kick, ban, unban, channel;
     *          protocol 68: move, movecancel). */
    bool isHubAct(const QString& op);

    /** @brief What one act is about. */
    struct Act {
        QByteArray hostKey;
        QString hub;
        QString channel;
        QByteArray authorServerKey;
        QString authorUserId;        ///< Decimal.
        QString op;                  ///< post, edit, delete, react, unreact; reply, remove, pin, unpin, role, kick, ban, unban, channel.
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

    /** @return Whether @p serverKey is the 32-byte key whose BLAKE2b-256 is the fingerprint @p fp. */
    bool keyMatches(const QByteArray& serverKey, const QString& fp);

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
     * @brief Checks a post: its author's card, then its post (a reply's: op reply over root + text), edit or delete act (D5).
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
     * @brief As above for a hub that may have moved (protocol 68): the post's act under the key of the host it names
     *        (host?), each card under its own, an edit or a delete under the one it names itself (edit.host, del.host), or
     *        naming none under the current host's or the post's. A post naming a host no verified chain vouches for fails
     *        (BadSignature).
     */
    Verdict verifyPost(const Post& post, const HostKeys& hosts, const QString& hub, const QString& channel,
                       const QVector<Card>& cards, const ServerKey& authorKey);

    /**
     * @brief As above with the author's signing keys from cards already checked (17g-7, review E-M1: a card is verified
     *        once, not again for every post it signed).
     * @param signKeys The signPubs of the author's cards that verify under @p authorKey, each under the host key it names.
     */
    Verdict verifyPostKeys(const Post& post, const HostKeys& hosts, const QString& hub, const QString& channel,
                           const QVector<QByteArray>& signKeys, const ServerKey& authorKey);

    /**
     * @return What a verdict of verifyPostKeys() depends on, as one BLAKE2b-256 digest: every signed field of the post and
     *         its edit and delete, their signatures, the hub and channel, the author's server key, @p signKeys in the order
     *         given and the host keys the post, edit and delete may bind. The same digest is the same verdict.
     */
    QByteArray verdictKey(const Post& post, const HostKeys& hosts, const QString& hub, const QString& channel,
                          const QVector<QByteArray>& signKeys, const ServerKey& authorKey);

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
        // Protocol 65:
        QString thread;              ///< reply: the root's postId.
        QString targetFp;            ///< role, kick, ban, unban: the member's server as the wire names it (64 hex).
        QString targetId;            ///< And their account there.
        QString role;                ///< role: admin, moderator or member.
        bool removePosts = false;    ///< ban: their posts in the hub go too.
        QString sub;                 ///< channel: add, rename, remove or move.
        QString targetChannel;       ///< channel: the channel renamed, removed or moved.
        QString name;                ///< channel: add and rename.
        QString type;                ///< channel: add (text or announcement).
        int position = -1;           ///< channel: move (and optionally add); -1 for none.
        // Protocol 68: move keeps the target server's fingerprint in targetFp.
        // Protocol 66:
        QVector<FileRef> files;      ///< post, reply, edit: the files it names (an edit keeps or drops the post's, never adds).

        QString hubKey() const { return hubwire::hubKey(hostFp, hub); }

        /** @return Whether the list shows it as a waiting row: a post or a reply. */
        bool shown() const { return op == QLatin1String("post") || op == QLatin1String("reply"); }
    };

    /** @return The payload @p op signs (header block of protocol 65; post, edit, react as in 17g-5). */
    QByteArray payloadFor(const WaitingOp& op);

    /** @return The frame body of HUB_OP for @p op (the fields of the wire table in 17G6A-VECTORS.md). */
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
