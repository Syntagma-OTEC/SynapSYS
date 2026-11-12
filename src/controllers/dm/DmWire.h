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

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>
#include <sodium.h>

#include "src/network/DeviceList.h"
#include "src/network/KeyLog.h"
#include "src/network/SecureProtocol.h"
#include "src/utils/DmMessageCrypto.h"
#include "src/utils/DmRatchet.h"

namespace synapsys::controller::dmwire {

    /** @return Whether @p id is a decimal user id the server could have given (1..20 digits, not 0). */
    inline bool isUserId(const QString& id) {
        if (id.isEmpty() || id.size() > 20) return false;
        for (const QChar c : id)
            if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
        return id.toULongLong() != 0;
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
            if (!isUserId(in.toUserId)) return std::nullopt;
            if (obj.contains("edit")) {
                in.editOf = obj.value("edit").toString();
                if (in.editOf.isEmpty() || in.editOf.size() > 32) return std::nullopt;
            }
        } else {
            in.fromUserId = obj.value("fromUserId").toString();
            if (!isUserId(in.fromUserId)) return std::nullopt;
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
     */
    inline QJsonObject envelope(const QString& toUserId, qint64 timestampMs, const crypto::DmMessageCrypto::Encrypted& body,
                                const QJsonArray& keys, quint32 listVersion, quint32 ownListVersion,
                                const QString& messageId = QString()) {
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
        if (!isUserId(r.fromUserId) || !isDeviceId(r.fromDeviceId) || !isDeviceId(r.toDeviceId)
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
        if (!isUserId(b.userId) || b.dhPublicKey.size() != int(crypto_scalarmult_BYTES)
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
        if (!isUserId(a.userId) || a.serverSignature.size() != int(crypto_sign_BYTES) || !ts || !list) return std::nullopt;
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
        if (!network::keylog::verifyDeviceList(a.log, a.userId, a.list, serverKey)) return false;
        QList<QByteArray> ids;
        for (const QString& id : a.list.ids) ids << id.toLatin1();
        const QByteArray transcript = network::deviceListTranscript(a.userId.toUtf8(), a.list.version, ids,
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
        return network::keylog::verifyIdentity(b.identityLog, b.userId, b.dhPublicKey, b.signPublicKey, serverKey)
            && network::keylog::verifyDeviceList(b.listLog, b.userId, b.list, serverKey);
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
