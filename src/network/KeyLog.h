/**
 * @file KeyLog.h
 * @brief The server's key log as the client checks it (17b-2): signed heads, inclusion, gossip.
 * @author SashexSRB
 *
 * Every DM identity and device list the server hands out comes with a proof
 * that it sits in the server's public, append-only key log, under a head the
 * server signed with its identity key. The client accepts no key and no list
 * without it: a key the server shows only to some people would have to be in
 * the one log everyone sees, or in a second log, and two logs are caught.
 *
 * Caught how: each device keeps the latest head it has verified and asks the
 * server to prove every larger one grows out of it (KEYLOG_CONSISTENCY), and
 * verified conversations swap their heads (the DM control "log-head:"). Two
 * heads of the same size with different roots, or a proof refused, are signed
 * evidence of a split server.
 *
 * Pure, header-only: the frames' JSON in, checked values out; KeyLogMath.h does
 * the hashing. KeyLogStore keeps what is learned; KeyLogController asks.
 */

#pragma once

#include "DeviceList.h"
#include "KeyLogMath.h"
#include "src/shared/SecureProtocol.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>

#include <algorithm>
#include <optional>
#include <sodium.h>
#include <utility>

namespace synapsys::network::keylog {

    /** @brief The most hashes a proof may hold: 2 per level of a tree of 2^32 leaves, with room. */
    inline constexpr int kMaxProofHashes = 72;

    /** @brief The longest "log-head:" payload taken in, in characters (a head's is about 270). */
    inline constexpr int kMaxGossipChars = 640;

    /** @brief How often a conversation is told one's head, at most. */
    inline constexpr qint64 kGossipIntervalMs = 24LL * 60 * 60 * 1000;

    /** @brief The wait after a head's first failed consistency check; it doubles with each further one. */
    inline constexpr qint64 kRetryFirstMs = 60LL * 1000;

    /** @brief The longest wait between two checks of a head that is not proven. */
    inline constexpr qint64 kRetryLongestMs = 60LL * 60 * 1000;

    /** @brief The longest RATE_LIMITED wait taken from the server. */
    inline constexpr qint64 kRateLimitLongestMs = 10LL * 60 * 1000;

    /** @brief How long a consistency answer is waited for before the check counts as failed. */
    inline constexpr int kAnswerTimeoutMs = 30 * 1000;

    /** @brief A head not proven for this long means the log cannot be verified. */
    inline constexpr qint64 kUnprovenTooLongMs = 24LL * 60 * 60 * 1000;

    /** @brief A head this many failed checks old means the log cannot be verified. */
    inline constexpr int kUnprovenTooManyFailures = 12;

    namespace detail {
        /** @return The bytes of a strict base64 string, or empty. */
        inline QByteArray base64Of(const QJsonValue& v) {
            const QByteArray text = v.toString().toLatin1();
            if (text.isEmpty() || text.size() > 256) return {};
            const auto decoded = QByteArray::fromBase64Encoding(text, QByteArray::AbortOnBase64DecodingErrors);
            return decoded ? *decoded : QByteArray();
        }

        /** @return A count or index carried as a JSON integer, or nothing. */
        inline std::optional<quint64> integerOf(const QJsonValue& v) {
            if (!v.isDouble()) return std::nullopt;
            const double d = v.toDouble();
            if (d < 0 || d > 9007199254740991.0 || d != static_cast<double>(static_cast<quint64>(d))) return std::nullopt;
            return static_cast<quint64>(d);
        }

        /** @return Milliseconds carried as a decimal string (1..19 digits), or nothing. */
        inline std::optional<qint64> msOf(const QJsonValue& v) {
            const QString s = v.toString();
            if (s.isEmpty() || s.size() > 18) return std::nullopt;
            for (const QChar c : s)
                if (c < QLatin1Char('0') || c > QLatin1Char('9')) return std::nullopt;
            return s.toLongLong();
        }
    }

    /**
     * @struct SignedHead
     * @brief A signed tree head: how many leaves, their root, when, and the server's signature.
     */
    struct SignedHead {
        quint64 size = 0;         ///< Leaves in the log, at least 1.
        QByteArray root;          ///< The Merkle root, 32 bytes.
        qint64 timestampMs = 0;   ///< When the server signed it.
        QByteArray signature;     ///< Ed25519 over network::keyLogHeadMessage(), 64 bytes.

        /** @return Whether every field has its shape. */
        bool isValid() const {
            return size >= 1 && root.size() == kHashBytes && timestampMs >= 0
                && signature.size() == int(crypto_sign_BYTES);
        }

        /** @return The same head exactly: size, root, time and signature. */
        bool operator==(const SignedHead& o) const {
            return size == o.size && root == o.root && timestampMs == o.timestampMs && signature == o.signature;
        }
        bool operator!=(const SignedHead& o) const { return !(*this == o); }

        /** @return As the wire carries it: {size, root, timestamp, signature}. */
        QJsonObject toJson() const {
            return QJsonObject{ { "size", static_cast<double>(size) },
                                { "root", QString::fromLatin1(root.toBase64()) },
                                { "timestamp", QString::number(timestampMs) },
                                { "signature", QString::fromLatin1(signature.toBase64()) } };
        }

        /** @return The head of a wire `sth`, every field checked for shape; nothing when one is off. */
        static std::optional<SignedHead> fromJson(const QJsonValue& v) {
            if (!v.isObject()) return std::nullopt;
            const QJsonObject o = v.toObject();
            SignedHead h;
            const auto size = detail::integerOf(o.value("size"));
            const auto ts = detail::msOf(o.value("timestamp"));
            h.root = detail::base64Of(o.value("root"));
            h.signature = detail::base64Of(o.value("signature"));
            if (!size || !ts) return std::nullopt;
            h.size = *size;
            h.timestampMs = *ts;
            if (!h.isValid()) return std::nullopt;
            return h;
        }

        /** @return Whether the server whose identity key is @p serverKey signed it. */
        bool verify(const QByteArray& serverKey) const {
            if (!isValid() || serverKey.size() != int(crypto_sign_PUBLICKEYBYTES)) return false;
            const QByteArray message = keyLogHeadMessage(serverKey, size, root, timestampMs);
            return crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(signature.constData()),
                                               reinterpret_cast<const unsigned char*>(message.constData()),
                                               static_cast<unsigned long long>(message.size()),
                                               reinterpret_cast<const unsigned char*>(serverKey.constData())) == 0;
        }
    };

    /**
     * @struct LogProof
     * @brief A frame's `log`: where its leaf is, when it was logged, under which head, and the path.
     */
    struct LogProof {
        quint64 index = 0;             ///< The leaf's place, from 0; below head.size.
        qint64 leafTimestampMs = 0;    ///< The leaf's own time, part of its bytes.
        SignedHead head;               ///< The head the path leads to.
        QList<QByteArray> path;        ///< Inclusion hashes, the leaf's sibling first.

        /** @return The proof of a wire `log`, shapes checked; nothing when a field is off. */
        static std::optional<LogProof> fromJson(const QJsonValue& v) {
            if (!v.isObject()) return std::nullopt;
            const QJsonObject o = v.toObject();
            LogProof p;
            const auto index = detail::integerOf(o.value("index"));
            const auto ts = detail::msOf(o.value("leafTimestamp"));
            const auto head = SignedHead::fromJson(o.value("sth"));
            const QJsonValue path = o.value("proof");
            if (!index || !ts || !head || !path.isArray() || path.toArray().size() > kMaxProofHashes) return std::nullopt;
            p.index = *index;
            p.leafTimestampMs = *ts;
            p.head = *head;
            if (p.index >= p.head.size) return std::nullopt;
            for (const QJsonValue& h : path.toArray()) {
                const QByteArray hash = detail::base64Of(h);
                if (hash.size() != kHashBytes) return std::nullopt;
                p.path << hash;
            }
            return p;
        }
    };

    /** @return A decimal user id as the log frames it, or nothing when it is not one. */
    inline std::optional<uint64_t> userIdOf(const QString& userId) {
        if (userId.isEmpty() || userId.size() > 20) return std::nullopt;
        for (const QChar c : userId)
            if (c < QLatin1Char('0') || c > QLatin1Char('9')) return std::nullopt;
        bool ok = false;
        const qulonglong id = userId.toULongLong(&ok);
        if (!ok || id == 0) return std::nullopt;
        return static_cast<uint64_t>(id);
    }

    /**
     * @brief Checks a `log` against the leaf the served data makes.
     * @param log The frame's `log`.
     * @param leafBytes Makes the leaf's bytes from its time.
     * @param serverKey The pinned identity key of the server.
     * @return The head it proves the leaf under, when the head is the server's and the path leads to it.
     */
    /**
     * @brief Asked once a key or list is proven under a head: whether that head can be followed until it is
     *        proven to grow out of (or into) the one held.
     *
     * KeyLogController sets it; a head it cannot keep (too many waiting) makes the key or list refused
     * like one without a proof. Not set (tests, tools): every proven head is taken.
     */
    using HeadAdmission = bool (*)(const SignedHead& head, const QByteArray& serverKey);

    /** @return The one HeadAdmission, or none. */
    inline HeadAdmission& headAdmission() {
        static HeadAdmission admit = nullptr;
        return admit;
    }

    template <typename LeafBytes>
    inline std::optional<SignedHead> verifyLeaf(const QJsonValue& log, const LeafBytes& leafBytes, const QByteArray& serverKey) {
        const std::optional<LogProof> proof = LogProof::fromJson(log);
        if (!proof || !proof->head.verify(serverKey)) return std::nullopt;

        const QByteArray leaf = leafHash(leafBytes(proof->leafTimestampMs));
        if (!verifyInclusion(proof->index, proof->head.size, leaf, proof->path, proof->head.root)) return std::nullopt;

        // Followed until proven, or not taken at all: a head nobody checks later proves nothing.
        if (const HeadAdmission admit = headAdmission(); admit && !admit(proof->head, serverKey)) return std::nullopt;
        return proof->head;
    }

    /** @return The head under which @p log proves the identity {userId, dhPub, signPub}; nothing when it does not. */
    inline std::optional<SignedHead> verifyIdentity(const QJsonValue& log, const QString& userId, const QByteArray& dhPublicKey,
                                                    const QByteArray& signPublicKey, const QByteArray& serverKey) {
        const std::optional<uint64_t> id = userIdOf(userId);
        if (!id || dhPublicKey.size() != int(crypto_scalarmult_BYTES) || signPublicKey.size() != int(crypto_sign_PUBLICKEYBYTES))
            return std::nullopt;
        return verifyLeaf(log, [&](qint64 ts) { return identityLeaf(*id, dhPublicKey, signPublicKey, ts); }, serverKey);
    }

    /** @return The head under which @p log proves @p list of @p userId; nothing when it does not. */
    inline std::optional<SignedHead> verifyDeviceList(const QJsonValue& log, const QString& userId, const DeviceList& list,
                                                      const QByteArray& serverKey) {
        const std::optional<uint64_t> id = userIdOf(userId);
        if (!id || list.version == 0 || list.ids.isEmpty() || list.signature.size() != int(crypto_sign_BYTES)) return std::nullopt;
        return verifyLeaf(log, [&](qint64 ts) { return deviceListLeaf(*id, list.version, list.ids, list.signature, ts); }, serverKey);
    }

    // --- Two heads ---------------------------------------------------------------------

    /** @brief How two heads of one server relate. */
    enum class Relation {
        Same,       ///< One tree: the same size and root.
        Fork,       ///< The same size, two roots: two logs, both signed.
        NeedProof,  ///< Different sizes: only a consistency proof can say.
    };

    /** @return How @p a and @p b relate (both already verified as the server's). */
    inline Relation relate(const SignedHead& a, const SignedHead& b) {
        if (a.size != b.size) return Relation::NeedProof;
        return a.root == b.root ? Relation::Same : Relation::Fork;
    }

    /**
     * @brief Whether a consistency proof shows @p older is the start of @p newer.
     * @param older The smaller head.
     * @param newer The larger head.
     * @param proof As the server sent it (KEYLOG_CONSISTENCY), base64 hashes.
     */
    inline bool consistent(const SignedHead& older, const SignedHead& newer, const QJsonValue& proof) {
        if (!proof.isArray() || proof.toArray().size() > kMaxProofHashes || older.size >= newer.size) return false;
        QList<QByteArray> hashes;
        for (const QJsonValue& h : proof.toArray()) {
            const QByteArray hash = detail::base64Of(h);
            if (hash.size() != kHashBytes) return false;
            hashes << hash;
        }
        return verifyConsistency(older.size, newer.size, older.root, newer.root, hashes);
    }

    // --- A linked server's answers (Plexus, 17g-2a decision 9) ------------------------------

    /**
     * @struct RemoteCheck
     * @brief What checkRemote() found in an answer about someone on a linked server.
     */
    struct RemoteCheck {
        enum class Result {
            Ok,        ///< The head is that server's, grows out of the one held and out of the home server's view.
            Refused,   ///< Not shaped right, not signed, or older than what is held: refused like a wrong key.
            Fork,      ///< Two roots for one size, both signed: kept as evidence.
            BadProof,  ///< A consistency proof that does not verify: kept as evidence.
        };

        Result result = Result::Refused;
        SignedHead head;                 ///< The head the answer's proofs are under, once it verified (Ok: to be held).
        SignedHead against;              ///< Fork / BadProof: the head it disagrees with.
        QList<QByteArray> proof;         ///< BadProof: the hashes refused.
        bool viaWitness = false;         ///< Fork / BadProof: found against the home server's view, not the held head.
    };

    /** @return The hashes of a proof array, or nothing when one is off. */
    inline std::optional<QList<QByteArray>> proofHashes(const QJsonValue& proof) {
        if (!proof.isArray() || proof.toArray().size() > kMaxProofHashes) return std::nullopt;
        QList<QByteArray> out;
        for (const QJsonValue& h : proof.toArray()) {
            const QByteArray hash = detail::base64Of(h);
            if (hash.size() != kHashBytes) return std::nullopt;
            out << hash;
        }
        return out;
    }

    /**
     * @brief Checks the heads of an answer from a linked server, with no round trip of its own.
     *
     * The answer (a lookup, a bundle, an identity or a list fetched through the home server) proves its keys
     * under that server's head H (`log.sth`, `list.log.sth`: one head, the same in both). It also carries
     * `consistency` {from, to, proof} from the size this device holds for that server (it asked with
     * knownSize), and `witness` {sth}: that server's latest head as the home server verified it, with
     * `witnessConsistency` {proof} from it to H when that server proved from it. Checked: H and the witness signed
     * by @p serverKey; H not older than the head held or the witness; the held head the start of H (proof
     * required); the witness the start of H when its proof came (same size: same root). A missing witness, or a
     * witness without its proof, is taken (the home server may hold none, or asked before it had it); a missing
     * consistency proof from the held head, or any bad proof, is not.
     *
     * @param serverKey The linked server's identity key (pinned by its fingerprint at home).
     * @param answer The answer's JSON.
     * @param held The head this device holds for that server, if any.
     */
    inline RemoteCheck checkRemote(const QByteArray& serverKey, const QJsonObject& answer, const QList<SignedHead>& recent) {
        RemoteCheck out;

        // One head for the whole answer.
        const QJsonValue identityHead = answer.value("log").toObject().value("sth");
        const QJsonValue listHead = answer.value("list").toObject().value("log").toObject().value("sth");
        const std::optional<SignedHead> a = identityHead.isUndefined() ? std::nullopt : SignedHead::fromJson(identityHead);
        const std::optional<SignedHead> b = listHead.isUndefined() ? std::nullopt : SignedHead::fromJson(listHead);
        if ((!identityHead.isUndefined() && !a) || (!listHead.isUndefined() && !b) || (!a && !b)) return out;
        if (a && b && *a != *b) return out;
        const SignedHead head = a ? *a : *b;
        if (!head.verify(serverKey)) return out;
        out.head = head;

        // Against the heads held for that server (the last few proven: answers to fetches asked at once may each
        // prove from the size held when they went). One of the same size must have the same root; otherwise the
        // consistency proof must start at one of them, smaller than H.
        const auto same = std::find_if(recent.cbegin(), recent.cend(), [&](const SignedHead& h) { return h.size == head.size; });
        if (same != recent.cend()) {
            if (same->root != head.root) {
                out.result = RemoteCheck::Result::Fork;
                out.against = *same;
                return out;
            }
        } else if (!recent.isEmpty()) {
            const QJsonObject c = answer.value("consistency").toObject();
            const auto from = detail::integerOf(c.value("from"));
            const auto to = detail::integerOf(c.value("to"));
            const auto hashes = proofHashes(c.value("proof"));
            const auto start = std::find_if(recent.cbegin(), recent.cend(),
                                            [&](const SignedHead& h) { return from && h.size == *from && h.size < head.size; });
            if (!from || !to || *to != head.size || !hashes || start == recent.cend()) return out;
            if (!verifyConsistency(start->size, head.size, start->root, head.root, *hashes)) {
                out.result = RemoteCheck::Result::BadProof;
                out.against = *start;
                out.proof = *hashes;
                return out;
            }
        }

        // Against the home server's view of that server.
        const QJsonValue witnessValue = answer.value("witness").toObject().value("sth");
        if (!witnessValue.isUndefined()) {
            const std::optional<SignedHead> witness = SignedHead::fromJson(witnessValue);
            if (!witness || !witness->verify(serverKey) || witness->size > head.size) return out;
            if (witness->size == head.size) {
                if (witness->root != head.root) {
                    out.result = RemoteCheck::Result::Fork;
                    out.against = *witness;
                    out.viaWitness = true;
                    return out;
                }
            } else if (answer.contains("witnessConsistency")) {
                // Given only when that server proved from the very witness shown; without it the home server's view
                // cannot be compared, and the answer stands on the head held and its signature alone.
                const auto hashes = proofHashes(answer.value("witnessConsistency").toObject().value("proof"));
                if (!hashes) return out;
                if (!verifyConsistency(witness->size, head.size, witness->root, head.root, *hashes)) {
                    out.result = RemoteCheck::Result::BadProof;
                    out.against = *witness;
                    out.proof = *hashes;
                    out.viaWitness = true;
                    return out;
                }
            }
        }

        out.result = RemoteCheck::Result::Ok;
        return out;
    }

    /** @brief checkRemote() against one head held (or none). */
    inline RemoteCheck checkRemote(const QByteArray& serverKey, const QJsonObject& answer, const std::optional<SignedHead>& held) {
        return checkRemote(serverKey, answer, held ? QList<SignedHead>{ *held } : QList<SignedHead>());
    }

    // --- Gossip (the DM control "log-head:") -------------------------------------------

    /** @return What the control carries for @p head (DmControl::encodeLogHead()): base64 of its compact JSON. */
    inline QString gossipPayload(const SignedHead& head) {
        if (!head.isValid()) return {};
        return QString::fromLatin1(QJsonDocument(head.toJson()).toJson(QJsonDocument::Compact).toBase64());
    }

    /** @return The head a control's payload carries, shapes checked and size capped; nothing otherwise. */
    inline std::optional<SignedHead> parseGossipPayload(const QString& payload) {
        if (payload.isEmpty() || payload.size() > kMaxGossipChars) return std::nullopt;
        const auto json = QByteArray::fromBase64Encoding(payload.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!json) return std::nullopt;
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(*json, &error);
        if (error.error != QJsonParseError::NoError || !doc.isObject()) return std::nullopt;
        return SignedHead::fromJson(doc.object());
    }

    /** @brief What was last told a conversation: which head, when, and the head not proven yet told with it. */
    struct GossipSent {
        quint64 size = 0;
        QByteArray root;
        qint64 atMs = 0;
        quint64 extraSize = 0;   ///< The head waiting for its proof told besides, 0 when none.
        QByteArray extraRoot;
    };

    /**
     * @brief Whether a conversation is told @p current now.
     *
     * Only a head it was not told yet (or a head waiting for its proof, @p extra,
     * it was not told yet), and not within a day of the last one: a clock set
     * back by more than an hour counts the day as over.
     */
    inline bool gossipDue(const SignedHead& current, const std::optional<GossipSent>& last, qint64 nowMs,
                          const std::optional<SignedHead>& extra = std::nullopt) {
        if (!current.isValid()) return false;
        if (!last) return true;
        const bool sameHeld = last->size == current.size && last->root == current.root;
        const bool sameExtra = !extra || (last->extraSize == extra->size && last->extraRoot == extra->root);
        if (sameHeld && sameExtra) return false;
        if (nowMs + 60LL * 60 * 1000 < last->atMs) return true;
        return nowMs - last->atMs >= kGossipIntervalMs;
    }

    /** @brief What a head heard from a conversation leads to. */
    enum class Heard {
        Ignore,    ///< Not from a verified conversation, from oneself, malformed, or not the server's.
        Keep,      ///< Nothing held yet: it becomes the head held.
        Agree,     ///< The head held, or one of the same tree.
        Fork,      ///< The same size, another root: the alarm.
        AskProof,  ///< Another size: the server must prove the two consistent.
    };

    /**
     * @brief The gossip decision.
     * @param verified Whether the conversation it came in is verified.
     * @param ownDevice Whether one's own device sent it.
     * @param heard The head it carries, if it parsed.
     * @param signedByServer Whether it verifies under the pinned key of this server.
     * @param held The head this device holds, if any.
     */
    inline Heard onHeard(bool verified, bool ownDevice, const std::optional<SignedHead>& heard, bool signedByServer,
                         const std::optional<SignedHead>& held) {
        if (!verified || ownDevice || !heard || !signedByServer) return Heard::Ignore;
        if (!held) return Heard::Keep;
        switch (relate(*held, *heard)) {
            case Relation::Same:      return Heard::Agree;
            case Relation::Fork:      return Heard::Fork;
            case Relation::NeedProof: return Heard::AskProof;
        }
        return Heard::Ignore;
    }

    // --- Peer heads (the DM control "peer-head:", 17g-2b) ------------------------------

    /** @brief The longest "peer-head:" payload taken: a fingerprint and a head, about 560 base64 characters. */
    inline constexpr int kMaxPeerHeadChars = 800;

    /**
     * @struct PeerHead
     * @brief A head of a named server's key log, as one side of a conversation with a linked server's person holds it.
     */
    struct PeerHead {
        QString fingerprint;   ///< The server whose log it is: 64 lower-case hex digits (peer::fingerprintOf()).
        SignedHead head;
    };

    /** @return What a "peer-head:" control carries: base64 of {server, sth}; empty when either part is off. */
    inline QString peerHeadPayload(const QString& fingerprint, const SignedHead& head) {
        if (!head.isValid() || fingerprint.size() != 64) return {};
        const QJsonObject o{ { "server", fingerprint }, { "sth", head.toJson() } };
        return QString::fromLatin1(QJsonDocument(o).toJson(QJsonDocument::Compact).toBase64());
    }

    /** @return The server and head a "peer-head:" payload carries, shapes checked and size capped; nothing otherwise. */
    inline std::optional<PeerHead> parsePeerHeadPayload(const QString& payload) {
        if (payload.isEmpty() || payload.size() > kMaxPeerHeadChars) return std::nullopt;
        const auto json = QByteArray::fromBase64Encoding(payload.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!json) return std::nullopt;
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(*json, &error);
        if (error.error != QJsonParseError::NoError || !doc.isObject() || doc.object().size() != 2) return std::nullopt;

        const QString server = doc.object().value("server").toString();
        if (server.size() != 64 || std::any_of(server.cbegin(), server.cend(), [](QChar c) {
                return !((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f')));
            }))
            return std::nullopt;
        const std::optional<SignedHead> head = SignedHead::fromJson(doc.object().value("sth"));
        if (!head) return std::nullopt;
        return PeerHead{ server, *head };
    }

    /** @brief What a peer head heard from a conversation leads to. */
    enum class PeerHeard {
        Ignore,    ///< Not a verified conversation with a linked server's person, malformed, unknown server, unsigned, or nothing held to compare.
        Home,      ///< A head of this device's own server: the log-head decision (onHeard()) takes it from there.
        Agree,     ///< The head held for that server, or one of the same tree.
        Fork,      ///< The same size, another root: the linked server's alarm.
        AskProof,  ///< Another size: asked of that server, through the home server (KEYLOG_CONSISTENCY with `server`).
    };

    /**
     * @brief The peer-head decision.
     * @param verified Whether the conversation it came in is verified.
     * @param remotePeer Whether that conversation is with a linked server's person (peer heads are only theirs).
     * @param heard What the control carries, if it parsed.
     * @param home Whether it names this device's own server.
     * @param known Whether it names a linked server whose key this device holds.
     * @param signedByThatServer Whether the head verifies under the key of the server it names.
     * @param held The head held for that server, if any (a linked one's: the newest proven).
     */
    inline PeerHeard onPeerHeard(bool verified, bool remotePeer, const std::optional<PeerHead>& heard, bool home, bool known,
                                 bool signedByThatServer, const std::optional<SignedHead>& held) {
        if (!verified || !remotePeer || !heard || (!home && !known) || !signedByThatServer) return PeerHeard::Ignore;
        if (home) return PeerHeard::Home;
        if (!held) return PeerHeard::Ignore;
        switch (relate(*held, heard->head)) {
            case Relation::Same:      return PeerHeard::Agree;
            case Relation::Fork:      return PeerHeard::Fork;
            case Relation::NeedProof: return PeerHeard::AskProof;
        }
        return PeerHeard::Ignore;
    }

    // --- Heads at once around a verification (17g-2b) -----------------------------------------

    /**
     * @return Whether a conversation is told this device's heads at once, beside the daily gossip: when it has just
     *         been verified (@p was known and false, @p now true). A first sighting (rows read back at the start) is not.
     */
    inline bool tellOnVerified(const std::optional<bool>& was, bool now) {
        return was.has_value() && !*was && now;
    }

    /**
     * @return Whether a head heard is answered with this device's heads, once: from a verified conversation, a head
     *         taken (not ignored), and none answered there since this side's verification. The other side may have
     *         verified later than this one and ignored what it was told then; it would wait a day otherwise.
     */
    inline bool replyWithHeads(bool verified, bool headTaken, bool repliedSinceVerified) {
        return verified && headTaken && !repliedSinceVerified;
    }

    // --- Heads waiting for their proof ----------------------------------------------------

    /** @return How long to wait after @p failures failed checks of a head: 1 min, doubling, at most 1 h; 0 before any. */
    inline qint64 retryDelayMs(int failures) {
        if (failures <= 0) return 0;
        qint64 delay = kRetryFirstMs;
        for (int i = 1; i < failures && delay < kRetryLongestMs; ++i) delay *= 2;
        return std::min(delay, kRetryLongestMs);
    }

    /**
     * @return Whether a head first kept at @p firstMs, with @p failures failed checks, has waited too long:
     *         a day (a clock set back counts nothing), or kUnprovenTooManyFailures failures.
     */
    inline bool cannotVerify(qint64 firstMs, int failures, qint64 nowMs) {
        return failures >= kUnprovenTooManyFailures || nowMs - firstMs >= kUnprovenTooLongMs;
    }

    // --- Evidence ----------------------------------------------------------------------

    /**
     * @brief The id of a contradiction between two heads: the same for either order.
     *
     * BLAKE2b-128 over both heads' JSON, the smaller first; 32 hex digits.
     */
    inline QString contradictionId(const SignedHead& a, const SignedHead& b) {
        QByteArray x = QJsonDocument(a.toJson()).toJson(QJsonDocument::Compact);
        QByteArray y = QJsonDocument(b.toJson()).toJson(QJsonDocument::Compact);
        if (y < x) std::swap(x, y);
        QByteArray out(16, '\0');
        crypto_generichash_state state;
        crypto_generichash_init(&state, nullptr, 0, 16);
        const QByteArray domain = QByteArrayLiteral("SynapSYS/keylog/contradiction/v1");
        crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(domain.constData()), static_cast<unsigned long long>(domain.size()));
        for (const QByteArray& part : { x, y }) {
            QByteArray framed;
            appendFramed(framed, part);
            crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(framed.constData()), static_cast<unsigned long long>(framed.size()));
        }
        crypto_generichash_final(&state, reinterpret_cast<unsigned char*>(out.data()), 16);
        return QString::fromLatin1(out.toHex());
    }

}
