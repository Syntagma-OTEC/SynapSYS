/**
 * @file DmWire.h
 * @brief The protocol-54 DM frames as the client reads and writes them (linked devices, 17d).
 * @author SashexSRB
 *
 * Pure functions, no state: a frame's JSON in, a checked struct out, or the
 * other way round. Every field is checked for shape here (ids, key sizes,
 * base64), so the controllers only ever see well-formed values; whether a
 * key or a signature is the right one is for the crypto to say.
 */

#pragma once

#include <QDateTime>
#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <functional>
#include <optional>
#include <sodium.h>

#include "src/network/DeviceList.h"
#include "src/network/KeyLog.h"
#include "src/network/PeerRef.h"
#include "src/network/SecureProtocol.h"
#include "src/utils/DmMessageCrypto.h"
#include "src/utils/DmRatchet.h"
#include "src/utils/TextSanitize.h"

namespace synapsys::controller::dmwire {

    /** @return Whether @p id is a decimal user id the server could have given (1..20 digits, not 0). */
    inline bool isUserId(const QString& id) {
        if (id.isEmpty() || id.size() > 20) return false;
        for (const QChar c : id)
            if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
        return id.toULongLong() != 0;
    }

    /**
     * @return Whether @p id names a person: a userId of this server, or the store key of someone on a linked
     *         server (PeerRef.h). Frames from linked servers have their ids turned into store keys by normalize()
     *         before anything reads them; nothing else ever is one.
     */
    inline bool isPeer(const QString& id) {
        return network::peer::isKey(id);
    }

    /** @return Whether @p id is a device id: 32 lower-case hex digits. */
    inline bool isDeviceId(const QString& id) {
        if (id.size() != 32) return false;
        for (const QChar c : id)
            if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f'))))
                return false;
        return true;
    }

    /** @return The bytes of a base64 field, or empty when it is not strict base64. */
    inline QByteArray bytesOf(const QJsonValue& v) {
        const QByteArray text = v.toString().toLatin1();
        if (text.isEmpty()) return {};
        const auto decoded = QByteArray::fromBase64Encoding(text, QByteArray::AbortOnBase64DecodingErrors);
        return decoded ? *decoded : QByteArray();
    }

    /** @return A number carried as a decimal string (or a JSON number), or nothing. */
    inline std::optional<quint64> numberOf(const QJsonValue& v) {
        if (v.isDouble()) {
            const double d = v.toDouble();
            if (d < 0 || d > 9007199254740991.0) return std::nullopt;
            return static_cast<quint64>(d);
        }
        const QString s = v.toString();
        if (s.isEmpty() || s.size() > 19) return std::nullopt;
        for (const QChar c : s)
            if (c < QLatin1Char('0') || c > QLatin1Char('9')) return std::nullopt;
        return s.toULongLong();
    }

    // --- Messages ----------------------------------------------------------------------

    /**
     * @struct Incoming
     * @brief One device's copy of a direct message, an edit, or a copy of one's own.
     */
    struct Incoming {
        bool sentCopy = false;       ///< MAGIC_DM_MESSAGE_SENT_COPY: sent by another of one's own devices.
        QString fromUserId;          ///< The sender (empty on a sent copy: oneself).
        QString toUserId;            ///< On a sent copy: whom it was sent to (oneself for an own-device control).
        QString fromDeviceId;        ///< The sending device.
        QString editOf;              ///< For an edit: the message it changes; empty otherwise.
        qint64 timestampMs = 0;      ///< The sender's clock.
        crypto::DmMessageCrypto::Encrypted body;  ///< The body, sealed once for all devices.
        crypto::DmMessageCrypto::Encrypted key;   ///< This device's key envelope.
        crypto::DmRatchet::Header header;          ///< This device's ratchet header.
    };

    /**
     * @brief Reads MAGIC_DM_MESSAGE_RECEIVE, MAGIC_DM_MESSAGE_EDIT_RECEIVE or MAGIC_DM_MESSAGE_SENT_COPY.
     * @param obj The frame.
     * @param magic Which of the three it came as.
     * @return It, or nothing when any field is off.
     */
    inline std::optional<Incoming> parseIncoming(const QJsonObject& obj, quint32 magic) {
        Incoming in;
        in.sentCopy = magic == MAGIC_DM_MESSAGE_SENT_COPY;
        in.fromDeviceId = obj.value("fromDeviceId").toString();
        if (!isDeviceId(in.fromDeviceId)) return std::nullopt;

        if (in.sentCopy) {
            in.toUserId = obj.value("toUserId").toString();
            if (!isPeer(in.toUserId)) return std::nullopt;
            if (obj.contains("edit")) {
                in.editOf = obj.value("edit").toString();
                if (in.editOf.isEmpty() || in.editOf.size() > 32) return std::nullopt;
            }
        } else {
            in.fromUserId = obj.value("fromUserId").toString();
            if (!isPeer(in.fromUserId)) return std::nullopt;
            if (magic == MAGIC_DM_MESSAGE_EDIT_RECEIVE) {
                in.editOf = obj.value("messageId").toString();
                if (in.editOf.isEmpty() || in.editOf.size() > 32) return std::nullopt;
            }
        }

        const auto ts = numberOf(obj.value("timestamp"));
        if (!ts) return std::nullopt;
        in.timestampMs = static_cast<qint64>(*ts);

        const QJsonObject body = obj.value("body").toObject();
        in.body.ciphertext = bytesOf(body.value("ciphertext"));
        in.body.nonce = bytesOf(body.value("nonce"));
        if (in.body.ciphertext.size() < int(crypto_aead_xchacha20poly1305_ietf_ABYTES)
            || in.body.ciphertext.size() > crypto::DmMessageCrypto::kMaxBodyBytes
            || in.body.nonce.size() != int(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES))
            return std::nullopt;

        const QJsonObject key = obj.value("key").toObject();
        in.key.ciphertext = bytesOf(key.value("ciphertext"));
        in.key.nonce = bytesOf(key.value("nonce"));
        in.header.ratchetPublicKey = bytesOf(key.value("ratchetKey"));
        const auto prev = numberOf(key.value("prevChain"));
        const auto num = numberOf(key.value("msgNum"));
        if (!prev || !num || *prev > 0xFFFFFFFFull || *num > 0xFFFFFFFFull
            || in.key.ciphertext.size() < int(crypto_aead_xchacha20poly1305_ietf_ABYTES) || in.key.ciphertext.size() > 256
            || in.key.nonce.size() != int(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES)
            || in.header.ratchetPublicKey.size() != int(crypto_scalarmult_BYTES))
            return std::nullopt;
        in.header.previousChainLength = static_cast<quint32>(*prev);
        in.header.messageNumber = static_cast<quint32>(*num);
        return in;
    }

    /** @brief One device's key entry of a message being sent. */
    inline QJsonObject keyEntry(const QString& deviceId, bool own, const crypto::DmRatchet::Header& header,
                                const crypto::DmMessageCrypto::Encrypted& key) {
        return QJsonObject{
            {"deviceId", deviceId},
            {"own", own},
            {"ratchetKey", QString::fromLatin1(header.ratchetPublicKey.toBase64())},
            {"prevChain", QString::number(header.previousChainLength)},
            {"msgNum", QString::number(header.messageNumber)},
            {"nonce", QString::fromLatin1(key.nonce.toBase64())},
            {"ciphertext", QString::fromLatin1(key.ciphertext.toBase64())},
        };
    }

    /**
     * @brief A whole v54 send (or edit, with @p messageId) as MAGIC_DM_MESSAGE_SEND / _EDIT carries it.
     * @param toUserId The person (oneself for an own-device control).
     * @param timestampMs The send time.
     * @param body The sealed body.
     * @param keys One keyEntry() per device.
     * @param listVersion The recipient's list version the keys were made for.
     * @param ownListVersion One's own list version.
     * @param messageId For an edit, the message it changes; empty for a send.
     * @param sendId For someone on a linked server (17g-2): the send's id the status names; empty otherwise.
     * @param files For someone on a linked server (17g-3): the attachment ids its server pushes before it; only with a
     *        send id, never more than 10, left out when empty.
     */
    inline QJsonObject envelope(const QString& toUserId, qint64 timestampMs, const crypto::DmMessageCrypto::Encrypted& body,
                                const QJsonArray& keys, quint32 listVersion, quint32 ownListVersion,
                                const QString& messageId = QString(), const QString& sendId = QString(),
                                const QStringList& files = QStringList()) {
        QJsonObject out{
            {"toUserId", toUserId},
            {"timestamp", QString::number(timestampMs)},
            {"body", QJsonObject{ {"ciphertext", QString::fromLatin1(body.ciphertext.toBase64())},
                                  {"nonce", QString::fromLatin1(body.nonce.toBase64())} }},
            {"keys", keys},
            {"listVersion", QString::number(listVersion)},
            {"ownListVersion", QString::number(ownListVersion)},
        };
        if (!messageId.isEmpty()) out["messageId"] = messageId;
        if (!sendId.isEmpty()) out["sendId"] = sendId;
        if (!sendId.isEmpty() && !files.isEmpty()) out["files"] = QJsonArray::fromStringList(files.mid(0, 10));
        return out;
    }

    // --- Requests ------------------------------------------------------------------------

    /**
     * @struct Request
     * @brief A DM_REQUEST as one device receives it.
     */
    struct Request {
        QString fromUserId;
        QString fromDeviceId;
        QString toDeviceId;
        bool device = false;          ///< A silent device session, not a person's request.
        bool replaces = false;        ///< A device session the sender built while it held one with this device.
        QByteArray ephemeralPublicKey;
        qint64 spkKeyId = 0;
        bool hasOpk = false;
        qint64 opkKeyId = 0;
        bool ephemeral = false;
        QJsonObject first;            ///< The first message (17g-2: a linked server's; 17h: a friend request here), read by firstOf().
    };

    /** @return The request, or nothing when a field is off. */
    inline std::optional<Request> parseRequest(const QJsonObject& obj) {
        Request r;
        r.fromUserId = obj.value("fromUserId").toString();
        r.fromDeviceId = obj.value("fromDeviceId").toString();
        r.toDeviceId = obj.value("toDeviceId").toString();
        r.device = obj.value("device").toBool(false);
        r.replaces = r.device && obj.value("replaces").toBool(false);
        r.ephemeralPublicKey = bytesOf(obj.value("ephemeralPublicKey"));
        const auto spk = numberOf(obj.value("spkKeyId"));
        r.hasOpk = obj.contains("opkKeyId");
        const auto opk = r.hasOpk ? numberOf(obj.value("opkKeyId")) : std::optional<quint64>(0);
        r.ephemeral = obj.value("ephemeral").toBool(false);
        // From a linked server, or from someone here with a friend request (17h); a device session never carries one.
        r.first = r.device ? QJsonObject() : obj.value("first").toObject();
        if (!isPeer(r.fromUserId) || !isDeviceId(r.fromDeviceId) || !isDeviceId(r.toDeviceId)
            || r.ephemeralPublicKey.size() != int(crypto_scalarmult_BYTES) || !spk || *spk == 0 || !opk)
            return std::nullopt;
        r.spkKeyId = static_cast<qint64>(*spk);
        r.opkKeyId = static_cast<qint64>(*opk);
        return r;
    }

    // --- Bundles and lists ---------------------------------------------------------------

    /**
     * @struct Bundle
     * @brief A protocol-54 prekey bundle, shapes checked, signatures not yet.
     */
    struct Bundle {
        QString userId;
        QByteArray dhPublicKey;
        QByteArray signPublicKey;
        network::DeviceList list;
        QList<network::DmDeviceBundle> devices;
        qint64 timestampMs = 0;
        QByteArray serverSignature;
        QJsonObject identityLog;   ///< The identity's proof in the key log (17b-2), unchecked: bundleLogged() checks it.
        QJsonObject listLog;       ///< The list's, likewise.
    };

    /** @return The bundle, or nothing when a field is off. */
    inline std::optional<Bundle> parseBundle(const QJsonObject& obj) {
        Bundle b;
        b.userId = obj.value("userId").toString();
        b.dhPublicKey = QByteArray::fromHex(obj.value("dhPublicKey").toString().toLatin1());
        b.signPublicKey = bytesOf(obj.value("signPublicKey"));
        b.serverSignature = bytesOf(obj.value("serverSignature"));
        const auto ts = numberOf(obj.value("timestamp"));
        const auto list = network::DeviceList::fromJson(obj.value("list").toObject());
        if (!isPeer(b.userId) || network::peer::isUnanswered(b.userId) || b.dhPublicKey.size() != int(crypto_scalarmult_BYTES)
            || b.signPublicKey.size() != int(crypto_sign_PUBLICKEYBYTES)
            || b.serverSignature.size() != int(crypto_sign_BYTES) || !ts || !list)
            return std::nullopt;
        b.timestampMs = static_cast<qint64>(*ts);
        b.list = *list;
        b.identityLog = obj.value("log").toObject();
        b.listLog = obj.value("list").toObject().value("log").toObject();

        const QJsonValue parts = obj.value("bundles");
        if (!parts.isArray() || parts.toArray().size() > network::DeviceList::kMaxDevices) return std::nullopt;
        for (const QJsonValue& v : parts.toArray()) {
            const QJsonObject p = v.toObject();
            const QJsonObject spk = p.value("spk").toObject();
            network::DmDeviceBundle d;
            d.deviceId = p.value("deviceId").toString().toLatin1();
            d.spkPublicKey = bytesOf(spk.value("publicKey"));
            d.spkSignature = bytesOf(spk.value("signature"));
            const auto spkId = numberOf(spk.value("keyId"));
            if (!isDeviceId(QString::fromLatin1(d.deviceId)) || d.spkPublicKey.size() != int(crypto_scalarmult_BYTES)
                || d.spkSignature.size() != int(crypto_sign_BYTES) || !spkId || *spkId == 0)
                return std::nullopt;
            d.spkKeyId = static_cast<qint64>(*spkId);
            if (p.contains("opk")) {
                const QJsonObject opk = p.value("opk").toObject();
                d.opkPublicKey = bytesOf(opk.value("publicKey"));
                const auto opkId = numberOf(opk.value("keyId"));
                if (d.opkPublicKey.size() != int(crypto_scalarmult_BYTES) || !opkId || *opkId == 0) return std::nullopt;
                d.opkKeyId = static_cast<qint64>(*opkId);
            }
            b.devices.append(d);
        }
        return b;
    }

    /**
     * @struct ListAnswer
     * @brief A MAGIC_DEVICE_LIST_FETCH_RESPONSE, shapes checked.
     */
    struct ListAnswer {
        QString userId;
        network::DeviceList list;
        qint64 timestampMs = 0;
        QByteArray serverSignature;
        QHash<QString, qint64> lastActive;  ///< For one's own list only: device id -> ms since the epoch.
        QJsonObject log;                    ///< The list's proof in the key log (17b-2), unchecked: listAnswerSigned() checks it.
    };

    /** @return The device -> last active map of a frame (strings of milliseconds), bad entries skipped. */
    inline QHash<QString, qint64> lastActiveOf(const QJsonObject& obj) {
        QHash<QString, qint64> out;
        const QJsonObject seen = obj.value("lastActive").toObject();
        for (auto it = seen.constBegin(); it != seen.constEnd() && out.size() < network::DeviceList::kMaxDevices; ++it) {
            const auto ms = numberOf(it.value());
            if (isDeviceId(it.key()) && ms) out.insert(it.key(), static_cast<qint64>(*ms));
        }
        return out;
    }

    /** @return The answer, or nothing when a field is off. */
    inline std::optional<ListAnswer> parseListAnswer(const QJsonObject& obj) {
        ListAnswer a;
        a.userId = obj.value("userId").toString();
        a.serverSignature = bytesOf(obj.value("serverSignature"));
        const auto ts = numberOf(obj.value("timestamp"));
        const auto list = network::DeviceList::fromJson(obj);
        if (!isPeer(a.userId) || a.serverSignature.size() != int(crypto_sign_BYTES) || !ts || !list) return std::nullopt;
        a.timestampMs = static_cast<qint64>(*ts);
        a.list = *list;
        a.lastActive = lastActiveOf(obj);
        a.log = obj.value("log").toObject();
        return a;
    }

    /**
     * @brief Whether a list answer is the server's: its signature verifies under @p serverKey, and its
     *        `log` proves the list in the key log under a head signed by the same key (17b-2).
     *
     * One without the proof, or with a bad one, is refused as one with a bad signature is.
     */
    inline bool listAnswerSigned(const ListAnswer& a, const QByteArray& serverKey) {
        if (serverKey.size() != int(crypto_sign_PUBLICKEYBYTES)) return false;

        // Under the userId their server knows them by; @p serverKey is that server's (SocketManager::serverKeyOf).
        const QString userId = network::peer::userIdOf(a.userId);
        if (!network::keylog::verifyDeviceList(a.log, userId, a.list, serverKey)) return false;
        QList<QByteArray> ids;
        for (const QString& id : a.list.ids) ids << id.toLatin1();
        const QByteArray transcript = network::deviceListTranscript(userId.toUtf8(), a.list.version, ids,
                                                                    a.list.signature, a.timestampMs);
        return crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(a.serverSignature.constData()),
                                           reinterpret_cast<const unsigned char*>(transcript.constData()),
                                           static_cast<unsigned long long>(transcript.size()),
                                           reinterpret_cast<const unsigned char*>(serverKey.constData())) == 0;
    }

    /**
     * @brief Whether both proofs of a bundle hold: its identity and its list in the key log, under heads of @p serverKey (17b-2).
     *
     * Missing or bad, the bundle is refused as one with a bad signature is.
     */
    inline bool bundleLogged(const Bundle& b, const QByteArray& serverKey) {
        const QString userId = network::peer::userIdOf(b.userId);
        return network::keylog::verifyIdentity(b.identityLog, userId, b.dhPublicKey, b.signPublicKey, serverKey)
            && network::keylog::verifyDeviceList(b.listLog, userId, b.list, serverKey);
    }

    /**
     * @brief Whether a DEVICE_HELLO answer's own list (listVersion, devices, signature) is in the key log (17b-2).
     * @param hello The answer.
     * @param userId One's own account.
     * @param list The list read from it.
     * @param serverKey The server's pinned key.
     */
    inline bool helloListLogged(const QJsonObject& hello, const QString& userId, const network::DeviceList& list,
                                const QByteArray& serverKey) {
        return network::keylog::verifyDeviceList(hello.value("log"), userId, list, serverKey).has_value();
    }

    /**
     * @brief The devices a message must carry a key for, given the sessions held and the list.
     * @param withSession The devices a session is held with.
     * @param listed The verified list's devices.
     * @param exclude A device left out (one's own, for the own side).
     * @return Those on both, @p exclude left out, sorted.
     */
    inline QStringList targets(const QStringList& withSession, const QStringList& listed, const QString& exclude = {}) {
        QStringList out;
        for (const QString& id : withSession)
            if (id != exclude && listed.contains(id) && !out.contains(id)) out << id;
        out.sort();
        return out;
    }


    // --- Linked servers (Plexus, 17g-2) ----------------------------------------------------

    /** @brief The fields a frame names another server with: to it, from it, or a fetch about it. */
    inline constexpr const char* kServerFields[] = { "toServer", "fromServer", "server" };

    /** @brief The fields that carry a person's userId in the DM frames. */
    inline constexpr const char* kUserFields[] = { "fromUserId", "toUserId", "userId" };

    /**
     * @struct ServerMark
     * @brief Which server a frame is about, as its server field says.
     */
    struct ServerMark {
        bool remote = false;   ///< It names another server.
        bool bad = false;      ///< More than one server field, or one that is not a fingerprint: read as nothing.
        QString fingerprint;   ///< 64 lower-case hex digits.
        QString userField;     ///< The user id the server field qualifies: toServer-toUserId, fromServer-fromUserId, server-userId.
    };

    /** @return The server a frame names; a frame without a server field is local. */
    inline ServerMark serverMarkOf(const QJsonObject& obj) {
        ServerMark mark;
        int found = 0;
        for (int i = 0; i < 3; ++i) {
            const QLatin1String field(kServerFields[i]);
            if (!obj.contains(field)) continue;
            ++found;
            mark.fingerprint = network::peer::normalFingerprint(obj.value(field).toString());
            mark.userField = QLatin1String(i == 0 ? "toUserId" : i == 1 ? "fromUserId" : "userId");
        }
        mark.remote = found > 0;
        mark.bad = found > 1 || (found == 1 && mark.fingerprint.isEmpty());
        return mark;
    }

    /**
     * @brief Turns the userId a linked server's frame qualifies into a store key under that server's tag.
     *
     * The server field names the user id beside it (toServer-toUserId, fromServer-fromUserId, server-userId): that
     * one becomes "r<tag>-<userId>"; any other user field is this server's (one's own id on a copy) and stays.
     * A remote id is never read as a local one: every user field present must be a plain userId as it comes. A
     * local frame (no server field) carries plain userIds only: one already in the remote form would pass for a
     * person on a linked server without the server saying so.
     *
     * @param obj The frame; changed in place.
     * @param tag The server's tag (PeerRef.h); empty for a local frame.
     * @param userField The field the server field qualifies (ServerMark::userField); ignored for a local frame.
     * @return false when a field is off: the frame is dropped then.
     */
    inline bool normalize(QJsonObject& obj, const QString& tag, const QString& userField = QString()) {
        for (const char* field : kUserFields) {
            const QLatin1String name(field);
            if (!obj.contains(name)) continue;
            const QString id = obj.value(name).toString();

            // "0" and empty name nobody (a refusal of a frame that did not parse); passed on as they are.
            if (id.isEmpty() || id == QLatin1String("0")) continue;
            if (!network::peer::isUserId(id)) return false;

            // 2^63 and up is this client's own range for addresses nobody was found at (peer::unansweredKey()):
            // no server gives such an id, so a frame naming one is refused (17g-2b).
            if (id.toULongLong() >= (quint64(1) << 63)) return false;
            if (tag.isEmpty() || name != userField) continue;

            const QString key = network::peer::remoteKey(tag, id);
            if (key.isEmpty()) return false;
            obj[name] = key;
        }
        return true;
    }

    /**
     * @brief Addresses an outgoing frame to a person: the userId into @p userField, and for someone on a linked
     *        server their server's fingerprint into @p serverField. A local frame keeps its pre-60 shape exactly.
     * @param obj The frame; changed in place.
     * @param peerKey The person's store key.
     * @param fingerprint Their server's fingerprint (64 hex) when they are remote; ignored for a local key.
     * @param userField "toUserId" or "userId".
     * @param serverField "toServer" or "server".
     * @return false when the key is off, or remote without a fingerprint: nothing may go then.
     */
    inline bool address(QJsonObject& obj, const QString& peerKey, const QString& fingerprint, const char* userField,
                        const char* serverField) {
        if (network::peer::isUserId(peerKey)) {
            obj[QLatin1String(userField)] = peerKey;
            return true;
        }
        const QString fp = network::peer::normalFingerprint(fingerprint);
        if (!network::peer::isRemote(peerKey) || fp.isEmpty()) return false;
        obj[QLatin1String(userField)] = network::peer::userIdOf(peerKey);
        obj[QLatin1String(serverField)] = fp;
        return true;
    }

    /** @return A new send id: 16 random bytes, base64 (remote sends and edits carry one). */
    inline QString newSendId() {
        QByteArray id(16, Qt::Uninitialized);
        randombytes_buf(id.data(), static_cast<size_t>(id.size()));
        return QString::fromLatin1(id.toBase64());
    }

    /** @return Whether @p id is a send id: base64 of 16 bytes. */
    inline bool isSendId(const QString& id) {
        if (id.size() != 24) return false;
        const auto decoded = QByteArray::fromBase64Encoding(id.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        return decoded && (*decoded).size() == 16;
    }

    /**
     * @brief The first message a request to someone on a linked server carries (DM_REQUEST.first): DM_MESSAGE_SEND's
     *        envelope without its recipient. Their server hands each device of theirs its own key; the home server
     *        makes the copies for one's own other devices, once per send id.
     * @param sendId The send's id.
     * @param timestampMs The send time.
     * @param body The sealed body.
     * @param keys One keyEntry() per device, theirs and one's own other ones.
     * @param listVersion Their list version the keys were made for.
     * @param ownListVersion One's own list version.
     */
    inline QJsonObject firstMessage(const QString& sendId, qint64 timestampMs, const crypto::DmMessageCrypto::Encrypted& body,
                                    const QJsonArray& keys, quint32 listVersion, quint32 ownListVersion) {
        return QJsonObject{
            {"sendId", sendId},
            {"timestamp", QString::number(timestampMs)},
            {"body", QJsonObject{ {"ciphertext", QString::fromLatin1(body.ciphertext.toBase64())},
                                  {"nonce", QString::fromLatin1(body.nonce.toBase64())} }},
            {"keys", keys},
            {"listVersion", QString::number(listVersion)},
            {"ownListVersion", QString::number(ownListVersion)},
        };
    }

    /**
     * @brief Reads a request's `first` as the message this device can open: the body and this device's key.
     * @param request The request it came with (from a linked server).
     * @return It as an Incoming from the requester, or nothing when it is missing or a field is off.
     */
    inline std::optional<Incoming> firstOf(const Request& request) {
        if (request.first.isEmpty() || !network::peer::isKey(request.fromUserId)) return std::nullopt;

        // This device's key, as its server handed it (`key`), reshaped as a received frame and read by the one
        // parser; a `keys` array (as kept by older builds) is searched for this device's entry.
        QJsonObject mine = request.first.value("key").toObject();
        if (mine.isEmpty()) {
            const QJsonValue keys = request.first.value("keys");
            if (!keys.isArray() || keys.toArray().size() > 2 * network::DeviceList::kMaxDevices) return std::nullopt;
            for (const QJsonValue& v : keys.toArray())
                if (v.toObject().value("deviceId").toString() == request.toDeviceId) mine = v.toObject();
        }
        if (mine.isEmpty()) return std::nullopt;

        const QJsonObject frame{
            {"fromUserId", request.fromUserId},
            {"fromDeviceId", request.fromDeviceId},
            {"timestamp", request.first.value("timestamp")},
            {"body", request.first.value("body")},
            {"key", mine},
        };
        return parseIncoming(frame, MAGIC_DM_MESSAGE_RECEIVE);
    }

    /** @return A request's `first` in the sealed form FirstContactStore keeps: only what this device needs. */
    inline QJsonObject keptFirst(const Request& request) {
        const std::optional<Incoming> in = firstOf(request);
        if (!in) return {};
        QJsonObject key = request.first.value("key").toObject();
        if (key.isEmpty())
            for (const QJsonValue& v : request.first.value("keys").toArray())
                if (v.toObject().value("deviceId").toString() == request.toDeviceId) key = v.toObject();
        return QJsonObject{ {"sendId", request.first.value("sendId").toString()},
                            {"timestamp", request.first.value("timestamp")},
                            {"body", request.first.value("body")},
                            {"key", key} };
    }

    /**
     * @brief What a held request's preview shows of its first message (board PlexusRequest: "Links and pictures stay
     *        hidden until you accept"): pictures and videos as @p picture, files and sounds as @p file, link cards,
     *        replies and forwards left out, mentions as "@" / "#", control characters gone, one line, at most
     *        @p maxChars. A link typed in the text stays text (the row draws it plain, never clickable).
     */
    inline QString previewText(const QString& body, const QString& picture, const QString& file, int maxChars) {
        static const QRegularExpression token(QStringLiteral("<(img|video|file|audio|link|reply|fwd|sticker):[^<>\\n]*>"));
        static const QRegularExpression mention(QStringLiteral("<([@#])[^<>\\s]{1,40}>"));
        QString out;
        out.reserve(body.size());
        qsizetype at = 0;
        for (auto it = token.globalMatch(body); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            out += body.mid(at, m.capturedStart() - at);
            const QString kind = m.captured(1);
            if (kind == QLatin1String("img") || kind == QLatin1String("video") || kind == QLatin1String("sticker"))
                out += QLatin1Char(' ') + picture + QLatin1Char(' ');
            else if (kind == QLatin1String("file") || kind == QLatin1String("audio"))
                out += QLatin1Char(' ') + file + QLatin1Char(' ');
            at = m.capturedEnd();
        }
        out += body.mid(at);
        out.replace(mention, QStringLiteral("\\1"));
        return text::leftCodePoints(text::withoutControls(out).simplified(), maxChars);
    }

    /**
     * @struct Lookup
     * @brief A MAGIC_PLEXUS_DM_LOOKUP_RESPONSE.
     */
    struct Lookup {
        enum class Status { Found, NotFound, NotLinked, Unreachable, NotSupported, RateLimited, LogForked, Other };

        Status status = Status::Other;
        QString fingerprint;           ///< The server asked (64 hex).
        QString alias;                 ///< Its alias here.
        QString name;                  ///< The name asked for, as the answer repeats it.
        std::optional<Bundle> bundle;  ///< Found: the person's keys (userId a store key once normalized).
        QJsonObject proofs;            ///< Found: witness, consistency, witnessConsistency (keylog::checkRemote()).
    };

    /** @return The status word of a lookup answer. */
    inline Lookup::Status lookupStatusOf(const QString& word) {
        if (word == QLatin1String("found")) return Lookup::Status::Found;
        if (word == QLatin1String("notFound")) return Lookup::Status::NotFound;
        if (word == QLatin1String("notLinked")) return Lookup::Status::NotLinked;
        if (word == QLatin1String("unreachable")) return Lookup::Status::Unreachable;
        if (word == QLatin1String("notSupported")) return Lookup::Status::NotSupported;
        if (word == QLatin1String("rateLimited")) return Lookup::Status::RateLimited;
        if (word == QLatin1String("logForked")) return Lookup::Status::LogForked;
        return Lookup::Status::Other;
    }

    /**
     * @brief Reads a lookup answer, already normalize()d.
     *
     * The status word is `status` (found, notFound, notLinked, notSupported, unreachable, rateLimited, logForked);
     * an answer whose `status` is "success" carries it in `result` instead, and an `error` maps to its status (NOT_FOUND, NOT_LINKED, PEER_UNREACHABLE,
     * NOT_SUPPORTED, RATE_LIMITED, PEER_LOG_FORKED). Found without a bundle that parses is Other.
     */
    inline Lookup parseLookup(const QJsonObject& obj) {
        Lookup l;
        l.fingerprint = network::peer::normalFingerprint(obj.value("server").toString());
        l.alias = obj.value("alias").toString();
        if (!network::peer::isAlias(l.alias)) l.alias.clear();
        l.name = obj.value("name").toString();

        QString word = obj.value("status").toString();
        if (word == QLatin1String("success")) word = obj.value("result").toString();
        if (word.isEmpty() || word == QLatin1String("error")) {
            const QString error = obj.value("error").toString();
            if (error == QLatin1String("NOT_FOUND")) word = QStringLiteral("notFound");
            else if (error == QLatin1String("NOT_LINKED")) word = QStringLiteral("notLinked");
            else if (error == QLatin1String("PEER_UNREACHABLE")) word = QStringLiteral("unreachable");
            else if (error == QLatin1String("NOT_SUPPORTED")) word = QStringLiteral("notSupported");
            else if (error == QLatin1String("RATE_LIMITED")) word = QStringLiteral("rateLimited");
            else if (error == QLatin1String("PEER_LOG_FORKED")) word = QStringLiteral("logForked");
        }
        l.status = lookupStatusOf(word);
        if (l.status != Lookup::Status::Found) return l;

        l.bundle = parseBundle(obj);
        if (!l.bundle || !network::peer::isRemote(l.bundle->userId) || network::peer::isUnanswered(l.bundle->userId)) {
            l.bundle.reset();
            l.status = Lookup::Status::Other;
            return l;
        }
        for (const char* field : { "witness", "consistency", "witnessConsistency" })
            if (obj.contains(QLatin1String(field))) l.proofs[QLatin1String(field)] = obj.value(QLatin1String(field));
        return l;
    }

    /** @brief Where a send to someone on a linked server stands (17g-2). */
    enum class SendState {
        None,       ///< Not a remote send, or not known.
        Queued,     ///< The home server took it and queued it for the link.
        Delivered,  ///< Their server put it in their mailboxes.
        Expired,    ///< Not taken in time (7 days by default); may still turn out delivered (a lost acknowledgement).
        Refused,    ///< Their server refused it (an error says why).
    };

    /** @return The state a PLEXUS_DM_STATUS word names; None for anything else. */
    inline SendState sendStateOf(const QString& word) {
        if (word == QLatin1String("delivered")) return SendState::Delivered;
        if (word == QLatin1String("expired")) return SendState::Expired;
        if (word == QLatin1String("refused")) return SendState::Refused;
        return SendState::None;
    }

    /**
     * @struct Status
     * @brief A MAGIC_PLEXUS_DM_STATUS, already normalize()d.
     */
    struct Status {
        QString peer;        ///< Whom the send went to (a remote store key).
        QString sendId;
        SendState state = SendState::None;
        QString error;       ///< For refused: why, as the error words go (at most 64 characters, A-Z and '_').
    };

    /** @return The status, or nothing when a field is off. */
    inline std::optional<Status> parseStatus(const QJsonObject& obj) {
        Status s;
        s.peer = obj.value("toUserId").toString();
        s.sendId = obj.value("sendId").toString();
        s.state = sendStateOf(obj.value("state").toString());
        if (!network::peer::isRemote(s.peer) || !isSendId(s.sendId) || s.state == SendState::None) return std::nullopt;

        const QString error = obj.value("error").toString();
        if (error.size() <= 64 && std::all_of(error.cbegin(), error.cend(), [](QChar c) {
                return (c >= QLatin1Char('A') && c <= QLatin1Char('Z')) || c == QLatin1Char('_') || (c >= QLatin1Char('0') && c <= QLatin1Char('9'));
            }))
            s.error = error;
        return s;
    }

    /** @return An error word as the servers write them (at most 64 of A-Z, 0-9 and '_'); empty for anything else. */
    inline QString errorWord(const QString& error) {
        if (error.size() > 64) return {};
        for (const QChar c : error)
            if (!((c >= QLatin1Char('A') && c <= QLatin1Char('Z')) || (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char('_')))
                return {};
        return error;
    }

    /**
     * @class SendStates
     * @brief The state of each remote send, by its send id; what the 17g-2b state lines show.
     *
     * Queued once the home server takes it; then delivered, expired or refused as the statuses say. Delivered is
     * final, and so is a refusal that named the send by its id. Expired is not: an item reported expired whose
     * acknowledgement was lost may turn out delivered by a later status (17g-2a decision 8), so expired ->
     * delivered is taken; so is refused -> delivered for a refusal that did not name the send (a request's
     * refusal taken for the first message it carried). Nothing else goes back. A status for a send not known
     * (sent before a restart) is still recorded, so a late one is shown.
     */
    class SendStates {
    public:
        /** @brief The most sends followed; the oldest go first beyond it. */
        static constexpr qsizetype kMax = 4096;

        /** @brief One send followed. */
        struct Entry {
            QString peer;
            QString messageId;   ///< The message (or edit's target) it carries; empty for a control.
            SendState state = SendState::None;
            QString error;
            bool named = true;   ///< Refused: the refusal named this send by its id (final).
            bool edit = false;   ///< It carries an edit of messageId (a Retry goes through the edit path, 17g-2b).
            qint64 sentMs = 0;   ///< When it went (an address nobody was found at expires from it, 17g-2b).
            bool first = false;  ///< It is a request's first message (a Retry sends the request again).
        };

        /**
         * @brief A remote send went out.
         * @param sendId Its id.
         * @param peer Whom to.
         * @param messageId The message it carries, if any.
         */
        void sent(const QString& sendId, const QString& peer, const QString& messageId, bool edit = false, qint64 atMs = 0) {
            if (!isSendId(sendId)) return;
            if (!entries_.contains(sendId)) order_.append(sendId);
            Entry e{ peer, messageId, SendState::None, QString() };
            e.edit = edit;
            e.sentMs = atMs > 0 ? atMs : QDateTime::currentMSecsSinceEpoch();
            entries_.insert(sendId, e);
            trim();
        }

        /** @brief Marks a send as a request's first message. */
        void markFirst(const QString& sendId) {
            const auto it = entries_.find(sendId);
            if (it != entries_.end()) it->first = true;
        }

        /** @return Every send followed, by its id, oldest first. */
        QList<QPair<QString, Entry>> all() const {
            QList<QPair<QString, Entry>> out;
            for (const QString& id : order_) out.append({ id, entries_.value(id) });
            return out;
        }

        /**
         * @return The sends to keep across a restart (17g-2b): those carrying a message, to a person for whom
         *         @p kept says yes, as JSON: [{id, peer, message, state, error?, edit?, unnamed?, at}].
         */
        QJsonArray toJson(const std::function<bool(const QString&)>& kept) const {
            QJsonArray out;
            for (const QString& id : order_) {
                const Entry e = entries_.value(id);
                if (e.messageId.isEmpty() || e.state == SendState::None || !kept(e.peer)) continue;
                QJsonObject o{ { "id", id }, { "peer", e.peer }, { "message", e.messageId },
                               { "state", static_cast<int>(e.state) }, { "at", static_cast<double>(e.sentMs) } };
                if (!e.error.isEmpty()) o["error"] = e.error;
                if (e.edit) o["edit"] = true;
                if (e.first) o["first"] = true;
                if (!e.named) o["unnamed"] = true;
                out.append(o);
            }
            return out;
        }

        /** @brief Takes back what toJson() wrote, every field checked; what this device holds already stays. */
        void fromJson(const QJsonArray& list) {
            for (const QJsonValue& v : list) {
                const QJsonObject o = v.toObject();
                const QString id = o.value("id").toString();
                Entry e;
                e.peer = o.value("peer").toString();
                e.messageId = o.value("message").toString();
                const int state = o.value("state").toInt(-1);
                e.error = errorWord(o.value("error").toString());
                e.edit = o.value("edit").toBool(false);
                e.first = o.value("first").toBool(false);
                e.named = !o.value("unnamed").toBool(false);
                e.sentMs = static_cast<qint64>(o.value("at").toDouble());
                if (!isSendId(id) || entries_.contains(id) || !network::peer::isRemote(e.peer) || e.messageId.isEmpty()
                    || e.messageId.size() > 128 || state < int(SendState::Queued) || state > int(SendState::Refused) || e.sentMs <= 0)
                    continue;
                e.state = static_cast<SendState>(state);
                order_.append(id);
                entries_.insert(id, e);
            }
            trim();
        }

        /**
         * @brief A state for a send: the home server's answer (Queued) or a status.
         * @return Whether it changed the state (a step back, or one after a final state, does not).
         */
        bool apply(const QString& sendId, SendState state, const QString& error = QString(), const QString& peer = QString(),
                   bool named = true) {
            if (!isSendId(sendId) || state == SendState::None) return false;
            auto it = entries_.find(sendId);
            if (it == entries_.end()) {
                order_.append(sendId);
                it = entries_.insert(sendId, Entry{ peer, QString(), SendState::None, QString() });
                trim();
                it = entries_.find(sendId);
                if (it == entries_.end()) return false;
            }
            const bool unnamedRefusal = it->state == SendState::Refused && !it->named && state == SendState::Delivered;
            if (!allowed(it->state, state) && !unnamedRefusal) return false;
            it->state = state;
            it->error = state == SendState::Refused ? error : QString();
            it->named = state != SendState::Refused || named;
            return true;
        }

        /** @return Whether a send may go from @p from to @p to. */
        static bool allowed(SendState from, SendState to) {
            switch (from) {
                case SendState::None:      return to != SendState::None;
                case SendState::Queued:    return to == SendState::Delivered || to == SendState::Expired || to == SendState::Refused;
                case SendState::Expired:   return to == SendState::Delivered;
                case SendState::Delivered:
                case SendState::Refused:   return false;
            }
            return false;
        }

        /** @return The state of a send; None when it is not known. */
        SendState stateOf(const QString& sendId) const { return entries_.value(sendId).state; }

        /** @return The send, if it is known. */
        std::optional<Entry> entry(const QString& sendId) const {
            const auto it = entries_.constFind(sendId);
            if (it == entries_.constEnd()) return std::nullopt;
            return *it;
        }

        /** @return The state of the newest send that carries @p messageId to @p peer; None when there is none. */
        SendState stateOfMessage(const QString& peer, const QString& messageId) const {
            for (qsizetype i = order_.size() - 1; i >= 0; --i) {
                const Entry e = entries_.value(order_.at(i));
                if (e.peer == peer && e.messageId == messageId && !messageId.isEmpty()) return e.state;
            }
            return SendState::None;
        }

        /** @return The newest send that carries @p messageId to @p peer, if there is one. */
        std::optional<Entry> entryOfMessage(const QString& peer, const QString& messageId) const {
            for (qsizetype i = order_.size() - 1; i >= 0 && !messageId.isEmpty(); --i) {
                const auto it = entries_.constFind(order_.at(i));
                if (it != entries_.constEnd() && it->peer == peer && it->messageId == messageId) return *it;
            }
            return std::nullopt;
        }

        /** @return Each message to @p peer with a state, by its newest send (oldest message first). */
        QList<Entry> messagesTo(const QString& peer) const {
            QList<Entry> out;
            QSet<QString> seen;
            for (qsizetype i = order_.size() - 1; i >= 0; --i) {
                const auto it = entries_.constFind(order_.at(i));
                if (it == entries_.constEnd() || it->peer != peer || it->messageId.isEmpty() || it->state == SendState::None) continue;
                if (seen.contains(it->messageId)) continue;
                seen.insert(it->messageId);
                out.prepend(*it);
            }
            return out;
        }

        /** @return How many messages to @p peer wait in the queue now (their newest send queued; controls not counted). */
        int queuedFor(const QString& peer) const {
            int n = 0;
            for (const Entry& e : messagesTo(peer)) n += e.state == SendState::Queued;
            return n;
        }

        /** @brief Forgets everything (sign-out). */
        void clear() {
            entries_.clear();
            order_.clear();
        }

        /** @return How many sends are followed. */
        qsizetype size() const { return entries_.size(); }

    private:
        void trim() {
            while (order_.size() > kMax) entries_.remove(order_.takeFirst());
        }

    public:
        /** @brief Forgets every send to @p peer (17g-3b: a request canceled; nothing of it is followed any more). */
        void forgetPeer(const QString& peer) {
            for (auto it = entries_.begin(); it != entries_.end();) {
                if (it->peer == peer) {
                    order_.removeAll(it.key());
                    it = entries_.erase(it);
                } else {
                    ++it;
                }
            }
        }

    private:
        QHash<QString, Entry> entries_;
        QStringList order_;
    };

    /**
     * @class AnswerQueue
     * @brief Matches the server's answers to DM sends with the sends, first in, first out.
     *
     * The server handles a connection's frames in order and answers each
     * send (and edit) on MAGIC_DM_MESSAGE_SEND_RESPONSE, so the oldest send
     * not answered yet is the one an answer is for. Matching is exact only
     * once the server has answered a send with a success: a server that
     * answers refusals alone cannot be matched, and exact() stays false. An
     * answer naming another person than the oldest send means the two are
     * out of step: the queue is dropped and matching stops for the connection.
     * An answer naming nobody (empty, or "0": a send whose recipient did not
     * parse) is the oldest send's.
     */
    class AnswerQueue {
    public:
        /** @brief A send went out. @param seq Its number (never 0). @param peer Whom it went to. */
        void sent(quint64 seq, const QString& peer) {
            if (broken_) return;
            pending_.append({ seq, peer });

            // Bounded: a server that never answers a success leaves them here.
            while (pending_.size() > kMaxPending) pending_.removeFirst();
        }

        /**
         * @brief An answer came.
         * @param peer The person it names; empty when it names nobody.
         * @param accepted Whether it is a success.
         * @return The send it answers, or 0 when it cannot be told (see exact()).
         */
        quint64 answered(const QString& peer, bool accepted) {
            if (accepted) exact_ = true;
            if (broken_ || pending_.isEmpty()) return 0;

            const bool nobody = peer.isEmpty() || peer == QLatin1String("0");
            if (!nobody && pending_.first().peer != peer) {
                broken_ = true;
                exact_ = false;
                pending_.clear();
                return 0;
            }
            const quint64 seq = pending_.takeFirst().seq;
            return exact_ ? seq : 0;
        }

        /** @return Whether answers are matched exactly on this connection. */
        bool exact() const { return exact_ && !broken_; }

        /** @brief A new connection: nothing is waiting for an answer. */
        void clear() {
            pending_.clear();
            exact_ = false;
            broken_ = false;
        }

        /** @return How many sends wait for an answer. */
        qsizetype pending() const { return pending_.size(); }

    private:
        struct Sent { quint64 seq; QString peer; };
        static constexpr qsizetype kMaxPending = 512;
        QList<Sent> pending_;
        bool exact_ = false;
        bool broken_ = false;
    };
}
