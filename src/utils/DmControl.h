/**
 * @file DmControl.h
 * @brief Control markers carried inside a direct conversation's own encryption.
 * @author SashexSRB
 *
 * Switching history on or off, and telling the other side the conversation
 * was saved, travel as ordinary direct messages: sealed under the ratchet
 * like any text, so the server can neither read nor forge them, and ordered
 * with the messages around them, which is what lets each side know exactly
 * which messages came before a switch and which after.
 *
 * A marker is told apart from text by a leading NUL, which nothing typed can
 * produce: stripTyped() removes any from what the composer sends.
 */

#pragma once

#include <QJsonDocument>
#include <QtGlobal>
#include <sodium.h>
#include <QJsonObject>
#include <QString>

#include "src/network/PeerRef.h"
#include "src/shared/UsernamePolicy.h"

namespace synapsys::utils::DmControl {

    /** @brief What a marker says. */
    enum class Kind {
        None,          ///< Not a marker: an ordinary message.
        RequestOn,     ///< The sender asks to keep history from here.
        RequestOff,    ///< The sender asks to stop keeping history.
        SetOn,         ///< The sender keeps what it sends from here.
        SetOff,        ///< The sender stops keeping what it sends from here.
        DeclinedOn,    ///< The sender turned down keeping history.
        DeclinedOff,   ///< The sender turned down turning history off.
        Exported,      ///< The sender saved a copy of the conversation.
        End,           ///< The sender ended the conversation.
        Delete,        ///< The sender takes back one of its messages; deleteTarget() says which.
        Edit,          ///< The sender rewrites one of its messages; parseEdit() says which and how.
        Pin,           ///< The sender pins a message, either side's; pinTarget() says which.
        Unpin,         ///< The sender unpins one; pinTarget() says which.
        React,         ///< The sender reacts to a message, either side's; parseReaction() says which and with what.
        Unreact,       ///< The sender takes a reaction back; parseReaction() says which and with what.
        Call,          ///< A call's ring, answer or end; parseCall() says which.
        VerifyCall,    ///< The sender opened "Compare safety words" in the conversation's call (17b); parseVerifyCall().
        LogHead,       ///< The sender's latest head of the server's key log, in a verified conversation (17b-2); parseLogHead().
        PeerHead,      ///< A named server's head as the sender holds it, in a verified conversation with a linked server's person (17g-2b); parsePeerHead().
        Friend,        ///< A friend request or its answer (17h); parseFriend(). Never shown, never unread.
        Presence,      ///< The sender's online, away or offline, for a friend it shares it with (17h); parsePresence().

        // Between one's own devices only (linked devices, 17d), over the self-session:

        RequestAnswered, ///< Another own device answered a person's request; parseRequestAnswered().
        PeerName,        ///< Another own device learned a linked server's person's username (17g-2b); parsePeerName().
        PeerPending,     ///< Another own device's request to a linked server's person went, or ended (17g-2b); parsePeerPending().
        RequestCanceled, ///< Another own device canceled a request it sent (17g-3b); parseRequestCanceled().
        DeviceName,      ///< Another own device was named or renamed; parseDeviceName().
        AccountKeys,     ///< The account keys were replaced; parseAccountKeys().
        AccountKeysAck,  ///< Another own device holds the account keys of a version; parseAccountKeysAck().
        SyncHead,        ///< Another own device's head in the sync log (17d-2); parseSyncHead().
        KeysNeed,        ///< Another own device meets log entries under an SK it lacks (17d-3); parseKeysNeed().
        KeysNone         ///< Another own device holds no SK of a version asked for either (17d-3); parseKeysNone().
    };

    /** @brief Starts every marker, and nothing typed. */
    inline constexpr QChar kLead = QChar(u'\0');

    /**
     * @brief The text a marker is sent as.
     * @param kind The marker; None yields an empty string.
     */
    inline QString encode(Kind kind) {
        const char* name = nullptr;
        switch (kind) {
            case Kind::RequestOn:   name = "history:request:on";   break;
            case Kind::RequestOff:  name = "history:request:off";  break;
            case Kind::SetOn:       name = "history:set:on";       break;
            case Kind::SetOff:      name = "history:set:off";      break;
            case Kind::DeclinedOn:  name = "history:declined:on";  break;
            case Kind::DeclinedOff: name = "history:declined:off"; break;
            case Kind::Exported:    name = "exported";             break;
            case Kind::End:         name = "end";                  break;
            case Kind::Delete:
            case Kind::Edit:
            case Kind::Pin:
            case Kind::Unpin:
            case Kind::React:
            case Kind::Unreact:
            case Kind::Call:
            case Kind::VerifyCall:
            case Kind::LogHead:
            case Kind::PeerHead:
            case Kind::Friend:
            case Kind::Presence:
            case Kind::RequestAnswered:
            case Kind::PeerName:
            case Kind::PeerPending:
            case Kind::RequestCanceled:
            case Kind::DeviceName:
            case Kind::AccountKeys:
            case Kind::AccountKeysAck:
            case Kind::SyncHead:
            case Kind::KeysNeed:
            case Kind::KeysNone:       return {};   // carry a payload: see encodeDelete(), encodeEdit(), encodePin(), encodeReaction(), encodeCall() and the own-device markers
            case Kind::None:        return {};
        }
        return QString(kLead) + QLatin1String(name);
    }

    /** @brief What a Delete marker starts with, before the message's id. */
    inline QString deletePrefix() { return QString(kLead) + QLatin1String("delete:"); }

    /** @brief What an Edit marker starts with, before the message's id. */
    inline QString editPrefix() { return QString(kLead) + QLatin1String("edit:"); }

    /** @brief What a Pin marker starts with, before the message's id. */
    inline QString pinPrefix() { return QString(kLead) + QLatin1String("pin:"); }

    /** @brief What an Unpin marker starts with, before the message's id. */
    inline QString unpinPrefix() { return QString(kLead) + QLatin1String("unpin:"); }

    /**
     * @brief The text a pin or an unpin is sent as.
     *
     * Inside the ratchet like every marker: the server learns nothing of
     * which message, or that anything was pinned at all.
     *
     * @param messageId The message, by its id; see DmEnvelope.
     * @param pin true to pin, false to unpin.
     */
    inline QString encodePin(const QString& messageId, bool pin) { return (pin ? pinPrefix() : unpinPrefix()) + messageId; }

    /**
     * @brief The message a Pin or Unpin marker names.
     * @param plaintext What arrived.
     * @return Its id, or empty if this is neither.
     */
    inline QString pinTarget(const QString& plaintext) {
        if (plaintext.startsWith(pinPrefix())) return plaintext.mid(pinPrefix().size());
        if (plaintext.startsWith(unpinPrefix())) return plaintext.mid(unpinPrefix().size());
        return {};
    }

    /**
     * @brief The text a deletion is sent as.
     *
     * Inside the ratchet like every marker, so the server cannot make one
     * side drop the other's messages: only the author, sealed under a key the
     * server never had, can take a message back.
     *
     * @param messageId The message, by its id; see DmEnvelope.
     */
    inline QString reactPrefix() { return QString(kLead) + QLatin1String("react:"); }

    inline QString unreactPrefix() { return QString(kLead) + QLatin1String("unreact:"); }

    /** @brief A reaction to a message: its id, a line break, and what with. */
    inline QString encodeReaction(const QString& messageId, const QString& key, bool on) {
        return (on ? reactPrefix() : unreactPrefix()) + messageId + QLatin1Char('\n') + key;
    }

    /**
     * @brief Reads a reaction marker.
     * @return false if it is not one, or says nothing.
     */
    inline bool parseReaction(const QString& plaintext, QString& messageId, QString& key, bool& on) {
        QString rest;
        if (plaintext.startsWith(reactPrefix())) { on = true; rest = plaintext.mid(reactPrefix().size()); }
        else if (plaintext.startsWith(unreactPrefix())) { on = false; rest = plaintext.mid(unreactPrefix().size()); }
        else return false;

        const qsizetype nl = rest.indexOf(QLatin1Char('\n'));
        if (nl <= 0) return false;
        messageId = rest.left(nl);
        key = rest.mid(nl + 1);
        return !key.isEmpty();
    }

    /** @brief Starts a call signal: a ring, an answer, a refusal, an end (DmCallController). */
    inline QString callPrefix() { return QString(kLead) + QLatin1String("call:"); }

    /** @brief The longest call signal read; a ring with its key is about 150 characters. */
    inline constexpr int kMaxCallSignal = 1024;

    /** @return A call signal as a marker: its fields as compact JSON. */
    inline QString encodeCall(const QJsonObject& signal) {
        return callPrefix() + QString::fromUtf8(QJsonDocument(signal).toJson(QJsonDocument::Compact));
    }

    /**
     * @brief Reads a call signal.
     * @param plaintext What arrived.
     * @param signal Its fields, when it is one.
     * @return Whether it is a call signal of a sane size with a JSON object in it.
     */
    inline bool parseCall(const QString& plaintext, QJsonObject& signal) {
        if (!plaintext.startsWith(callPrefix()) || plaintext.size() > kMaxCallSignal) return false;
        const QJsonDocument doc = QJsonDocument::fromJson(plaintext.mid(callPrefix().size()).toUtf8());
        if (!doc.isObject()) return false;
        signal = doc.object();
        return true;
    }

    // --- Comparing safety words in a call (17b) ------------------------------------------

    /** @brief Starts "Compare safety words": the other side's call view opens the same panel. */
    inline QString verifyCallPrefix() { return QString(kLead) + QLatin1String("verify-call:"); }

    /** @return The marker, with a nonce of 32 lower-case hex digits that tells one opening from the next. */
    inline QString encodeVerifyCall(const QString& nonce) { return verifyCallPrefix() + nonce; }

    /**
     * @brief Reads a "Compare safety words" marker.
     * @param plaintext What arrived.
     * @param nonce Its nonce, when it is one.
     * @return Whether it is one, with exactly 32 lower-case hex digits after the prefix.
     */
    inline bool parseVerifyCall(const QString& plaintext, QString& nonce) {
        if (!plaintext.startsWith(verifyCallPrefix())) return false;
        const QString rest = plaintext.mid(verifyCallPrefix().size());
        if (rest.size() != 32) return false;
        for (QChar c : rest)
            if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f')))) return false;
        nonce = rest;
        return true;
    }

    // --- Key log heads swapped in verified conversations (17b-2) ---------------------------

    /** @brief Starts a key log head: the sender's latest, which the receiver checks against its own. */
    inline QString logHeadPrefix() { return QString(kLead) + QLatin1String("log-head:"); }

    /** @brief The longest payload a head marker may carry; a head is about 270 characters. */
    inline constexpr int kMaxLogHead = 640;

    /** @return The marker, with @p payload (base64 of the head's JSON, keylog::gossipPayload()). */
    inline QString encodeLogHead(const QString& payload) { return logHeadPrefix() + payload; }

    /**
     * @brief Reads a key log head marker.
     * @param plaintext What arrived.
     * @param payload What follows the prefix, when it is one.
     * @return Whether it is one: 1..kMaxLogHead base64 characters after the prefix. The head in it is keylog's to read.
     */
    inline bool parseLogHead(const QString& plaintext, QString& payload) {
        if (!plaintext.startsWith(logHeadPrefix())) return false;
        const QString rest = plaintext.mid(logHeadPrefix().size());
        if (rest.isEmpty() || rest.size() > kMaxLogHead) return false;
        for (QChar c : rest)
            if (!((c >= QLatin1Char('A') && c <= QLatin1Char('Z')) || (c >= QLatin1Char('a') && c <= QLatin1Char('z'))
                  || (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char('+') || c == QLatin1Char('/')
                  || c == QLatin1Char('=')))
                return false;
        payload = rest;
        return true;
    }

    // --- A linked server's head, in a conversation with its person (17g-2b) ------------

    /** @brief Starts a peer head: a named server's head as the sender holds it, which the receiver checks against its own. */
    inline QString peerHeadPrefix() { return QString(kLead) + QLatin1String("peer-head:"); }

    /** @brief The longest payload a peer head marker may carry (keylog::kMaxPeerHeadChars). */
    inline constexpr int kMaxPeerHead = 800;

    /** @return The marker, with @p payload (base64 of {server, sth}, keylog::peerHeadPayload()). */
    inline QString encodePeerHead(const QString& payload) { return peerHeadPrefix() + payload; }

    /**
     * @brief Reads a peer head marker.
     * @param plaintext What arrived.
     * @param payload What follows the prefix, when it is one.
     * @return Whether it is one: 1..kMaxPeerHead base64 characters after the prefix. What it says is keylog's to read.
     */
    inline bool parsePeerHead(const QString& plaintext, QString& payload) {
        if (!plaintext.startsWith(peerHeadPrefix())) return false;
        const QString rest = plaintext.mid(peerHeadPrefix().size());
        if (rest.isEmpty() || rest.size() > kMaxPeerHead) return false;
        for (QChar c : rest)
            if (!((c >= QLatin1Char('A') && c <= QLatin1Char('Z')) || (c >= QLatin1Char('a') && c <= QLatin1Char('z'))
                  || (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char('+') || c == QLatin1Char('/')
                  || c == QLatin1Char('=')))
                return false;
        payload = rest;
        return true;
    }

    // --- Friends (17h) ------------------------------------------------------------------

    /** @brief Starts a friend marker: "friend:" and compact JSON {"kind":"friend/request"|"friend/accept"}. */
    inline QString friendPrefix() { return QString(kLead) + QLatin1String("friend:"); }

    /** @brief Starts a presence marker: "presence:" and compact JSON {"kind":"presence","state":…,"until":ms}. */
    inline QString presencePrefix() { return QString(kLead) + QLatin1String("presence:"); }

    /** @brief The longest friend marker read; one is about 40 characters. */
    inline constexpr int kMaxFriendMarker = 128;

    /** @brief The longest presence marker read; one is about 70 characters. */
    inline constexpr int kMaxPresenceMarker = 160;

    /** @return A friend request (@p accept false) or its answer (@p accept true) as a marker. */
    inline QString encodeFriend(bool accept) {
        const QJsonObject o{ { "kind", accept ? QStringLiteral("friend/accept") : QStringLiteral("friend/request") } };
        return friendPrefix() + QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    }

    /**
     * @brief Reads a friend marker.
     * @param accept Set to whether it answers a request (else it asks).
     * @return false unless it is one: a JSON object of a sane size whose kind is friend/request or friend/accept.
     */
    inline bool parseFriend(const QString& plaintext, bool& accept) {
        if (!plaintext.startsWith(friendPrefix()) || plaintext.size() > kMaxFriendMarker) return false;
        const QJsonDocument doc = QJsonDocument::fromJson(plaintext.mid(friendPrefix().size()).toUtf8());
        if (!doc.isObject()) return false;
        const QString kind = doc.object().value("kind").toString();
        if (kind != QLatin1String("friend/request") && kind != QLatin1String("friend/accept")) return false;
        accept = kind == QLatin1String("friend/accept");
        return true;
    }

    /** @return Whether @p plaintext is a friend marker (a request or its answer). */
    inline bool isFriendMarker(const QString& plaintext) {
        bool accept = false;
        return parseFriend(plaintext, accept);
    }

    /** @brief The presence states a marker may carry: what crosses to a friend on another server, nothing more. */
    inline bool isPresenceState(const QString& state) {
        return state == QLatin1String("online") || state == QLatin1String("away") || state == QLatin1String("offline");
    }

    /** @return A presence marker: @p state (online, away or offline), valid until @p untilMs (ms since the epoch). */
    inline QString encodePresence(const QString& state, qint64 untilMs) {
        const QJsonObject o{ { "kind", QStringLiteral("presence") }, { "state", state },
                             { "until", static_cast<double>(untilMs) } };
        return presencePrefix() + QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    }

    /**
     * @brief Reads a presence marker.
     * @param state Set to online, away or offline.
     * @param untilMs Set to when it stops counting (ms since the epoch); the receiver bounds it against its own clock.
     * @return false unless it is one: a JSON object of a sane size, kind presence, a known state, a whole positive until
     *         below 2^53.
     */
    inline bool parsePresence(const QString& plaintext, QString& state, qint64& untilMs) {
        if (!plaintext.startsWith(presencePrefix()) || plaintext.size() > kMaxPresenceMarker) return false;
        const QJsonDocument doc = QJsonDocument::fromJson(plaintext.mid(presencePrefix().size()).toUtf8());
        if (!doc.isObject()) return false;
        const QJsonObject o = doc.object();
        if (o.value("kind").toString() != QLatin1String("presence")) return false;
        const QString s = o.value("state").toString();
        const QJsonValue until = o.value("until");
        if (!isPresenceState(s) || !until.isDouble()) return false;
        const double u = until.toDouble();
        if (!(u > 0) || u > 9007199254740992.0 || u != static_cast<double>(static_cast<qint64>(u))) return false;
        state = s;
        untilMs = static_cast<qint64>(u);
        return true;
    }

    // --- The empty control (17d) -----------------------------------------------------

    /**
     * @brief A marker that says nothing: sent once over sessions just set up.
     *
     * A device that answered a session setup cannot send on it until it has
     * received something; this is that something. parse() knows it as None,
     * so every reader, on either path, drops it without a word.
     */
    inline QString encodeEmpty() { return QString(kLead) + QLatin1String("empty"); }

    /** @return Whether @p plaintext is the empty control. */
    inline bool isEmptyControl(const QString& plaintext) { return plaintext == encodeEmpty(); }

    // --- Own-device markers (17d) ---------------------------------------------------

    /** @brief Starts a request-answered marker: "request-answered:<peerUserId>:accept|reject". */
    inline QString requestAnsweredPrefix() { return QString(kLead) + QLatin1String("request-answered:"); }

    /** @brief Starts a device-name marker: "device-name:<deviceId>:<name>". */
    inline QString deviceNamePrefix() { return QString(kLead) + QLatin1String("device-name:"); }

    /** @brief Starts an account-keys marker: "account-keys:<base64 of the keys' JSON>". */
    inline QString accountKeysPrefix() { return QString(kLead) + QLatin1String("account-keys:"); }
    inline QString accountKeysAckPrefix() { return QString(kLead) + QLatin1String("account-keys-ack:"); }

    /** @brief Starts a sync-head marker: "sync-head:<counter>:<base64 of the 32-byte link hash>". */
    inline QString syncHeadPrefix() { return QString(kLead) + QLatin1String("sync-head:"); }

    /** @brief Starts a keys-need marker: "keys-need:<version>". */
    inline QString keysNeedPrefix() { return QString(kLead) + QLatin1String("keys-need:"); }

    /** @brief Starts a keys-none marker: "keys-none:<version>". */
    inline QString keysNonePrefix() { return QString(kLead) + QLatin1String("keys-none:"); }

    /** @brief The longest own-device marker read; account keys are about 150 characters. */
    inline constexpr int kMaxOwnMarker = 1024;

    /** @brief Starts a peer-name marker: "peer-name:<remote store key>:<username>" (17g-2b). */
    inline QString peerNamePrefix() { return QString(kLead) + QLatin1String("peer-name:"); }

    /** @brief Tells one's other devices a linked server's person's username, as a lookup gave it here. */
    inline QString encodePeerName(const QString& peerKey, const QString& name) {
        return peerNamePrefix() + peerKey + QLatin1Char(':') + name;
    }

    /** @return false unless it is one: a remote store key and a valid username. */
    inline bool parsePeerName(const QString& plaintext, QString& peerKey, QString& name) {
        if (!plaintext.startsWith(peerNamePrefix()) || plaintext.size() > kMaxOwnMarker) return false;
        const QString rest = plaintext.mid(peerNamePrefix().size());
        const qsizetype colon = rest.indexOf(QLatin1Char(':'));
        if (colon <= 0) return false;
        const QString key = rest.left(colon);
        const QString who = rest.mid(colon + 1);
        if (!network::peer::isRemote(key) || !utils::isValidUsername(who)) return false;
        peerKey = key;
        name = who;
        return true;
    }

    /** @brief Starts a request-canceled marker: "request-canceled:<store key>" (17g-3b). */
    inline QString requestCanceledPrefix() { return QString(kLead) + QLatin1String("request-canceled:"); }

    /** @brief Tells one's other devices that a request this account sent to @p peerKey was canceled here. */
    inline QString encodeRequestCanceled(const QString& peerKey) {
        return requestCanceledPrefix() + peerKey;
    }

    /** @return false unless it is one: a store key (a userId here or a remote key), nothing else. */
    inline bool parseRequestCanceled(const QString& plaintext, QString& peerKey) {
        if (!plaintext.startsWith(requestCanceledPrefix()) || plaintext.size() > kMaxOwnMarker) return false;
        const QString key = plaintext.mid(requestCanceledPrefix().size());
        if (!network::peer::isKey(key)) return false;
        peerKey = key;
        return true;
    }

    /** @brief Starts a peer-pending marker: "peer-pending:<remote store key>:on|off" (17g-2b). */
    inline QString peerPendingPrefix() { return QString(kLead) + QLatin1String("peer-pending:"); }

    /** @brief Tells one's other devices that a request to a linked server's person went (on) or is over (off). */
    inline QString encodePeerPending(const QString& peerKey, bool pending) {
        return peerPendingPrefix() + peerKey + (pending ? QLatin1String(":on") : QLatin1String(":off"));
    }

    /** @return false unless it is one: a remote store key and on or off. */
    inline bool parsePeerPending(const QString& plaintext, QString& peerKey, bool& pending) {
        if (!plaintext.startsWith(peerPendingPrefix()) || plaintext.size() > kMaxOwnMarker) return false;
        const QString rest = plaintext.mid(peerPendingPrefix().size());
        const qsizetype colon = rest.lastIndexOf(QLatin1Char(':'));
        if (colon <= 0) return false;
        const QString key = rest.left(colon);
        const QString word = rest.mid(colon + 1);
        if (!network::peer::isRemote(key) || (word != QLatin1String("on") && word != QLatin1String("off"))) return false;
        peerKey = key;
        pending = word == QLatin1String("on");
        return true;
    }

    /**
     * @brief Tells one's other devices that this one answered a person's request.
     * @param peerUserId The person who asked (decimal id).
     * @param accepted Whether it was accepted.
     */
    inline QString encodeRequestAnswered(const QString& peerUserId, bool accepted) {
        return requestAnsweredPrefix() + peerUserId + (accepted ? QLatin1String(":accept") : QLatin1String(":reject"));
    }

    /**
     * @brief Reads a request-answered marker.
     * @return false unless it is one, with a decimal user id (or a remote store key) and accept or reject.
     */
    inline bool parseRequestAnswered(const QString& plaintext, QString& peerUserId, bool& accepted) {
        if (!plaintext.startsWith(requestAnsweredPrefix()) || plaintext.size() > kMaxOwnMarker) return false;
        const QString rest = plaintext.mid(requestAnsweredPrefix().size());
        const qsizetype colon = rest.indexOf(QLatin1Char(':'));
        if (colon <= 0 || colon > 2 + network::peer::kTagChars + 20) return false;
        const QString id = rest.left(colon);
        const QString answer = rest.mid(colon + 1);

        // A decimal id, or a linked server's person by their store key (PeerRef.h, 17g-2).
        if (!network::peer::isRemote(id)) {
            if (id.size() > 20) return false;
            for (const QChar c : id)
                if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
        }
        if (answer != QLatin1String("accept") && answer != QLatin1String("reject")) return false;
        peerUserId = id;
        accepted = answer == QLatin1String("accept");
        return true;
    }

    /**
     * @brief Tells one's other devices what a device of the account is called.
     * @param deviceId The device (32 lower-case hex digits).
     * @param name Its name, plain text; cleaned by the reader.
     */
    inline QString encodeDeviceName(const QString& deviceId, const QString& name) {
        return deviceNamePrefix() + deviceId + QLatin1Char(':') + name;
    }

    /**
     * @brief Reads a device-name marker.
     * @return false unless it is one with a 32-digit lower-case hex id; the name may be empty.
     */
    inline bool parseDeviceName(const QString& plaintext, QString& deviceId, QString& name) {
        if (!plaintext.startsWith(deviceNamePrefix()) || plaintext.size() > kMaxOwnMarker) return false;
        const QString rest = plaintext.mid(deviceNamePrefix().size());
        if (rest.size() < 33 || rest.at(32) != QLatin1Char(':')) return false;
        const QString id = rest.left(32);
        for (const QChar c : id)
            if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f')))) return false;
        deviceId = id;
        name = rest.mid(33);
        return true;
    }

    /** @brief Hands the account keys (AccountKeys::toJson()) to one's other devices. */
    inline QString encodeAccountKeys(const QJsonObject& keys) {
        return accountKeysPrefix()
             + QString::fromLatin1(QJsonDocument(keys).toJson(QJsonDocument::Compact).toBase64());
    }

    /**
     * @brief Reads an account-keys marker.
     * @return false unless it is one carrying a JSON object; AccountKeys::fromJson() checks the rest.
     */
    inline bool parseAccountKeys(const QString& plaintext, QJsonObject& keys) {
        if (!plaintext.startsWith(accountKeysPrefix()) || plaintext.size() > kMaxOwnMarker) return false;
        QByteArray raw = QByteArray::fromBase64(plaintext.mid(accountKeysPrefix().size()).toLatin1(),
                                                QByteArray::AbortOnBase64DecodingErrors);
        const QJsonDocument doc = QJsonDocument::fromJson(raw);

        // The keys in the clear: not left in a buffer nobody wipes.
        if (!raw.isEmpty()) sodium_memzero(raw.data(), static_cast<size_t>(raw.size()));
        if (!doc.isObject()) return false;
        keys = doc.object();
        return true;
    }

    /** @brief Tells one's other devices this one holds the account keys of @p version. */
    inline QString encodeAccountKeysAck(quint32 version) {
        return accountKeysAckPrefix() + QString::number(version);
    }

    /**
     * @brief Reads an account-keys acknowledgement.
     * @param version Set to the version it names (from 1).
     * @return false unless it is one.
     */
    inline bool parseAccountKeysAck(const QString& plaintext, quint32& version) {
        if (!plaintext.startsWith(accountKeysAckPrefix()) || plaintext.size() > 64) return false;
        const QString digits = plaintext.mid(accountKeysAckPrefix().size());
        if (digits.isEmpty() || digits.size() > 10) return false;
        for (const QChar c : digits)
            if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
        bool ok = false;
        const qulonglong v = digits.toULongLong(&ok);
        if (!ok || v == 0 || v > 0xFFFFFFFFull) return false;
        version = static_cast<quint32>(v);
        return true;
    }

    /**
     * @brief Tells one's other devices how far this one has written to the sync log.
     * @param counter Its last entry's counter (from 1).
     * @param hash That entry's link hash, 32 bytes.
     */
    inline QString encodeSyncHead(quint64 counter, const QByteArray& hash) {
        return syncHeadPrefix() + QString::number(counter) + QLatin1Char(':') + QString::fromLatin1(hash.toBase64());
    }

    /**
     * @brief Reads a sync-head marker.
     * @return false unless it is one: a counter from 1 to 2^53 and a 32-byte hash.
     */
    inline bool parseSyncHead(const QString& plaintext, quint64& counter, QByteArray& hash) {
        if (!plaintext.startsWith(syncHeadPrefix()) || plaintext.size() > 128) return false;
        const QString rest = plaintext.mid(syncHeadPrefix().size());
        const qsizetype colon = rest.indexOf(QLatin1Char(':'));
        if (colon <= 0 || colon > 16) return false;
        for (const QChar c : rest.left(colon))
            if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
        bool ok = false;
        const qulonglong c = rest.left(colon).toULongLong(&ok);
        const auto bytes = QByteArray::fromBase64Encoding(rest.mid(colon + 1).toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!ok || c == 0 || c > (1ull << 53) || !bytes || (*bytes).size() != 32) return false;
        counter = c;
        hash = *bytes;
        return true;
    }

    namespace detail {
        /** @brief "<prefix><1..10 digits>", a version from 1 below 2^32. */
        inline bool parseVersionMarker(const QString& plaintext, const QString& prefix, quint32& version) {
            if (!plaintext.startsWith(prefix) || plaintext.size() > 64) return false;
            const QString digits = plaintext.mid(prefix.size());
            if (digits.isEmpty() || digits.size() > 10) return false;
            for (const QChar c : digits)
                if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
            bool ok = false;
            const qulonglong v = digits.toULongLong(&ok);
            if (!ok || v == 0 || v > 0xFFFFFFFFull) return false;
            version = static_cast<quint32>(v);
            return true;
        }
    }

    /**
     * @brief Asks one's other devices for the sync key of @p version, which this one lacks (17d-3).
     *
     * A sibling holding it answers with the account-keys marker, its ring
     * carrying that version (AccountKeys::toJson(keys, true)).
     */
    inline QString encodeKeysNeed(quint32 version) {
        return keysNeedPrefix() + QString::number(version);
    }

    /**
     * @brief Reads a keys-need marker.
     * @param version Set to the version it asks for (from 1).
     * @return false unless it is one.
     */
    inline bool parseKeysNeed(const QString& plaintext, quint32& version) {
        return detail::parseVersionMarker(plaintext, keysNeedPrefix(), version);
    }

    /**
     * @brief Answers a keys-need marker this device cannot answer with keys (17d-3).
     *
     * Sent only by a device whose newest SK is at least @p version: a gap in
     * its own ring, not keys it has yet to receive. The asker may then fold
     * over the rows under it (SyncGate::goesStale()).
     */
    inline QString encodeKeysNone(quint32 version) {
        return keysNonePrefix() + QString::number(version);
    }

    /**
     * @brief Reads a keys-none marker.
     * @param version Set to the version no SK is held of (from 1).
     * @return false unless it is one.
     */
    inline bool parseKeysNone(const QString& plaintext, quint32& version) {
        return detail::parseVersionMarker(plaintext, keysNonePrefix(), version);
    }

    inline QString encodeDelete(const QString& messageId) { return deletePrefix() + messageId; }

    /**
     * @brief The text an edit is sent as: the target's id, then the new text.
     *
     * The id rides inside the ciphertext so a relay cannot point an edit at a
     * different message than the one its author meant.
     *
     * @param messageId The message, by its id; see DmEnvelope.
     * @param newText The replacement text, already stripped of NULs.
     */
    inline QString encodeEdit(const QString& messageId, const QString& newText) {
        return editPrefix() + messageId + QLatin1Char('\n') + newText;
    }

    /**
     * @brief The message a Delete marker names.
     * @param plaintext What arrived.
     * @return Its id, or empty if this is not a Delete marker.
     */
    inline QString deleteTarget(const QString& plaintext) {
        if (!plaintext.startsWith(deletePrefix())) return {};
        return plaintext.mid(deletePrefix().size());
    }

    /**
     * @brief Splits an Edit marker into the message it names and the new text.
     * @param plaintext What arrived.
     * @param messageId Receives the id.
     * @param newText Receives the text.
     * @return false if this is not an Edit marker or it has no text.
     */
    inline bool parseEdit(const QString& plaintext, QString& messageId, QString& newText) {
        if (!plaintext.startsWith(editPrefix())) return false;
        const qsizetype nl = plaintext.indexOf(QLatin1Char('\n'), editPrefix().size());
        if (nl < 0) return false;
        messageId = plaintext.mid(editPrefix().size(), nl - editPrefix().size());
        newText   = plaintext.mid(nl + 1);
        return !messageId.isEmpty() && !newText.isEmpty();
    }

    /**
     * @brief Reads a decrypted message as a marker.
     * @param plaintext What arrived.
     * @return The marker, None for text; an unknown marker is also None,
     *         and is dropped rather than shown by the caller.
     */
    inline Kind parse(const QString& plaintext) {
        if (!plaintext.startsWith(kLead)) return Kind::None;

        for (Kind k : { Kind::RequestOn, Kind::RequestOff, Kind::SetOn, Kind::SetOff,
                        Kind::DeclinedOn, Kind::DeclinedOff, Kind::Exported, Kind::End })
            if (plaintext == encode(k)) return k;
        if (!deleteTarget(plaintext).isEmpty()) return Kind::Delete;
        if (!pinTarget(plaintext).isEmpty()) return plaintext.startsWith(pinPrefix()) ? Kind::Pin : Kind::Unpin;

        {
            QString id, key;
            bool on = false;
            if (parseReaction(plaintext, id, key, on)) return on ? Kind::React : Kind::Unreact;
        }

        {
            QJsonObject signal;
            if (parseCall(plaintext, signal)) return Kind::Call;
            QString nonce;
            if (parseVerifyCall(plaintext, nonce)) return Kind::VerifyCall;
            QString head;
            if (parseLogHead(plaintext, head)) return Kind::LogHead;
            if (parsePeerHead(plaintext, head)) return Kind::PeerHead;
            bool accept = false;
            if (parseFriend(plaintext, accept)) return Kind::Friend;
            QString state;
            qint64 until = 0;
            if (parsePresence(plaintext, state, until)) return Kind::Presence;
        }

        {
            QString a, b;
            bool yes = false;
            QJsonObject keys;
            if (parseRequestAnswered(plaintext, a, yes)) return Kind::RequestAnswered;
            if (parsePeerName(plaintext, a, b)) return Kind::PeerName;
            if (parsePeerPending(plaintext, a, yes)) return Kind::PeerPending;
            if (parseRequestCanceled(plaintext, a)) return Kind::RequestCanceled;
            if (parseDeviceName(plaintext, a, b)) return Kind::DeviceName;
            if (parseAccountKeys(plaintext, keys)) return Kind::AccountKeys;
            quint32 version = 0;
            if (parseAccountKeysAck(plaintext, version)) return Kind::AccountKeysAck;
            quint64 counter = 0;
            QByteArray hash;
            if (parseSyncHead(plaintext, counter, hash)) return Kind::SyncHead;
            if (parseKeysNeed(plaintext, version)) return Kind::KeysNeed;
            if (parseKeysNone(plaintext, version)) return Kind::KeysNone;
        }

        QString id, text;
        if (parseEdit(plaintext, id, text)) return Kind::Edit;
        return Kind::None;
    }

    /** @return Whether the text is a marker at all, known or not. */
    inline bool isMarker(const QString& plaintext) { return plaintext.startsWith(kLead); }

    /**
     * @brief Makes typed text unable to pass for a marker.
     * @param typed What the composer is about to send.
     * @return It without NUL characters.
     */
    inline QString stripTyped(QString typed) { return typed.remove(kLead); }

}
