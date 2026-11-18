/**
 * @file SyncWire.h
 * @brief The protocol-56 sync log frames as the client reads and writes them (17d-2).
 * @author SashexSRB
 *
 * Pure functions, no state: a frame's JSON in, a checked struct out, or the
 * other way round. Shapes only (ids, sizes, base64, the blob's length a
 * bucket plus the seal); whether a blob opens is for SyncCrypto to say.
 */

#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <optional>

#include "src/controllers/dm/DmWire.h"
#include "src/network/SyncCrypto.h"

namespace synapsys::controller::syncwire {

    using dmwire::bytesOf;
    using model::ids::isDeviceId;

    /** @brief Most entries one APPEND carries; the server's limit. */
    inline constexpr int kMaxAppendEntries = 64;

    /**
     * @brief Most bytes of blobs one APPEND carries: the server's 2816 KiB of decoded blobs.
     *
     * Base64 makes that 3.7 MiB on the wire, under the 4 MiB frame every
     * request keeps to; one entry always goes (1 MiB + 40 at most).
     */
    inline constexpr qint64 kMaxAppendBytes = 2816LL * 1024;

    /** @brief Most pins one APPEND carries; the server's limit. */
    inline constexpr int kMaxAppendPins = 256;

    /** @brief Most pins one entry carries; the server's limit. */
    inline constexpr int kMaxEntryPins = 16;

    /** @brief Catch-up payloads unacknowledged at most, each way; the server's window. */
    inline constexpr int kPeerWindow = 8;

    /** @brief Most entries one READ asks for; the server's limit. */
    inline constexpr int kMaxReadEntries = 256;

    /** @brief A sequence number as the server writes it: a number or a string of digits, 1 .. 2^53 - 1. */
    inline qint64 seqOf(const QJsonValue& v) {
        const auto n = dmwire::numberOf(v);
        if (!n || *n == 0 || *n >= (1ull << 53)) return 0;
        return static_cast<qint64>(*n);
    }

    /** @brief A byte count (used, cap): 0 when absent or not a number. */
    inline qint64 bytesCount(const QJsonValue& v) {
        const auto n = dmwire::numberOf(v);
        return n && *n < (1ull << 53) ? static_cast<qint64>(*n) : 0;
    }

    /** @brief What a refusal of a whole frame says. */
    struct Refusal {
        QString error;            ///< Empty when the frame was answered.
        int retryAfterSeconds = 0;
    };

    inline Refusal refusalOf(const QJsonObject& obj) {
        Refusal r;
        if (obj.contains("error")) {
            r.error = obj.value("error").toString(QStringLiteral("INVALID_FORMAT")).left(32);
            r.retryAfterSeconds = std::clamp(obj.value("retryAfterSeconds").toInt(), 0, 3600);
        }
        return r;
    }

    // --- Append -----------------------------------------------------------------------

    /** @brief One entry of an append, sealed. */
    struct AppendEntry {
        quint32 skv = 0;
        QByteArray tag;
        bool once = false;
        network::SyncCrypto::Kind kind = network::SyncCrypto::Kind::Item;
        QByteArray blob;
        QStringList pins;
        QString compactionId;     ///< Snapshot pages only.
    };

    inline QJsonObject appendRequest(const QList<AppendEntry>& entries) {
        QJsonArray array;
        for (const AppendEntry& e : entries) {
            QJsonObject o{ { "skv", static_cast<qint64>(e.skv) }, { "tag", QString::fromLatin1(e.tag.toBase64()) },
                           { "kind", static_cast<int>(e.kind) }, { "blob", QString::fromLatin1(e.blob.toBase64()) } };
            if (e.once) o["once"] = true;
            if (!e.pins.isEmpty()) o["pins"] = QJsonArray::fromStringList(e.pins.mid(0, kMaxEntryPins));
            if (!e.compactionId.isEmpty()) o["compactionId"] = e.compactionId;
            array.append(o);
        }
        return QJsonObject{ { "entries", array } };
    }

    struct AppendResult {
        qint64 seq = 0;
        QString error;
        QStringList missing;      ///< Pins the server could not take (the file was gone).
    };

    struct AppendAnswer {
        Refusal refusal;
        QList<AppendResult> results;
        qint64 used = 0;
        qint64 cap = 0;
        std::optional<bool> enabled;
    };

    inline AppendAnswer parseAppendAnswer(const QJsonObject& obj) {
        AppendAnswer a;
        a.refusal = refusalOf(obj);
        if (!a.refusal.error.isEmpty()) return a;

        for (const QJsonValue& v : obj.value("results").toArray()) {
            const QJsonObject o = v.toObject();
            AppendResult r;
            r.seq = seqOf(o.value("seq"));
            if (r.seq == 0) r.error = o.value("error").toString(QStringLiteral("INVALID_FORMAT")).left(32);
            for (const QJsonValue& m : o.value("missing").toArray())
                if (isDeviceId(m.toString())) r.missing << m.toString();
            a.results.append(r);
        }
        a.used = bytesCount(obj.value("used"));
        a.cap = bytesCount(obj.value("cap"));
        if (obj.value("enabled").isBool()) a.enabled = obj.value("enabled").toBool();
        return a;
    }

    // --- Read -------------------------------------------------------------------------

    inline QJsonObject readRequest(qint64 after, int max = kMaxReadEntries) {
        return QJsonObject{ { "after", after }, { "max", std::clamp(max, 1, kMaxReadEntries) } };
    }

    /** @brief One row of the log as the server hands it over. */
    struct ReadEntry {
        qint64 seq = 0;
        quint32 skv = 0;
        QByteArray tag;
        network::SyncCrypto::Kind kind = network::SyncCrypto::Kind::Item;
        QByteArray blob;
        QString device;           ///< The writer, from the server's binding.
    };

    struct ReadAnswer {
        Refusal refusal;
        QList<ReadEntry> entries;  ///< Well-formed rows only, in seq order.
        int malformed = 0;         ///< Rows dropped for their shape (each a gap for its writer).
        bool more = false;
        qint64 upto = 0;           ///< The last seq the server examined (0 when it did not say): rows it skipped are gaps.
        qint64 used = 0;
        qint64 cap = 0;
        std::optional<bool> enabled;
    };

    inline ReadAnswer parseReadAnswer(const QJsonObject& obj) {
        ReadAnswer a;
        a.refusal = refusalOf(obj);
        if (!a.refusal.error.isEmpty()) return a;

        qint64 last = 0;
        for (const QJsonValue& v : obj.value("entries").toArray()) {
            const QJsonObject o = v.toObject();
            ReadEntry e;
            e.seq = seqOf(o.value("seq"));
            const auto skv = dmwire::numberOf(o.value("skv"));
            const int kind = o.value("kind").toInt(-1);
            e.tag = bytesOf(o.value("tag"));
            e.blob = bytesOf(o.value("blob"));
            e.device = o.value("device").toString();
            const bool ok = e.seq > last && skv && *skv >= 1 && *skv <= 0x7FFFFFFF
                         && network::SyncCrypto::isKind(kind) && e.tag.size() == network::SyncCrypto::kTagBytes
                         && network::SyncCrypto::isSealedSize(e.blob.size()) && isDeviceId(e.device);
            if (!ok) {
                ++a.malformed;
                continue;
            }
            e.skv = static_cast<quint32>(*skv);
            e.kind = static_cast<network::SyncCrypto::Kind>(kind);
            last = e.seq;
            a.entries.append(e);
        }
        a.more = obj.value("more").toBool(false);
        a.upto = obj.contains("upto") ? seqOf(obj.value("upto")) : 0;
        if (a.upto > 0 && a.upto < last) a.upto = last;
        a.used = bytesCount(obj.value("used"));
        a.cap = bytesCount(obj.value("cap"));
        if (obj.value("enabled").isBool()) a.enabled = obj.value("enabled").toBool();
        return a;
    }

    // --- Compaction, switch -------------------------------------------------------------

    struct CompactBeginAnswer {
        Refusal refusal;
        QString compactionId;
        int leaseSeconds = 0;
    };

    inline CompactBeginAnswer parseCompactBegin(const QJsonObject& obj) {
        CompactBeginAnswer a;
        a.refusal = refusalOf(obj);
        if (!a.refusal.error.isEmpty()) return a;
        a.compactionId = obj.value("compactionId").toString();
        a.leaseSeconds = std::clamp(obj.value("leaseSeconds").toInt(600), 1, 3600);
        if (!isDeviceId(a.compactionId)) a.refusal.error = QStringLiteral("INVALID_FORMAT");
        return a;
    }

    inline QJsonObject compactCommitRequest(const QString& compactionId, qint64 uptoSeq, const QList<qint64>& pageSeqs,
                                            const QStringList& unpin) {
        QJsonArray pages;
        for (qint64 s : pageSeqs) pages.append(s);
        QJsonObject obj{ { "compactionId", compactionId }, { "uptoSeq", uptoSeq }, { "pageSeqs", pages } };
        if (!unpin.isEmpty()) obj["unpin"] = QJsonArray::fromStringList(unpin);
        return obj;
    }

    /** @brief COMPACT_COMMIT and SET_ENABLED answers: the switch and the size, or a refusal. */
    struct StateAnswer {
        Refusal refusal;
        std::optional<bool> enabled;
        qint64 used = 0;
        qint64 cap = 0;
    };

    inline StateAnswer parseStateAnswer(const QJsonObject& obj) {
        StateAnswer a;
        a.refusal = refusalOf(obj);
        if (!a.refusal.error.isEmpty()) return a;
        if (obj.value("enabled").isBool()) a.enabled = obj.value("enabled").toBool();
        a.used = bytesCount(obj.value("used"));
        a.cap = bytesCount(obj.value("cap"));
        return a;
    }

    // --- Catch-up relay --------------------------------------------------------------------

    struct OfferAnswer {
        Refusal refusal;
        QString pairId;
        QString toDeviceId;
    };

    inline OfferAnswer parseOfferAnswer(const QJsonObject& obj) {
        OfferAnswer a;
        a.refusal = refusalOf(obj);
        a.toDeviceId = isDeviceId(obj.value("toDeviceId").toString()) ? obj.value("toDeviceId").toString() : QString();
        if (!a.refusal.error.isEmpty()) return a;
        a.pairId = obj.value("pairId").toString();
        if (!isDeviceId(a.pairId)) a.refusal.error = QStringLiteral("INVALID_FORMAT");
        return a;
    }

    struct Paired {
        QString pairId;
        bool asker = false;
        QString peerDeviceId;
    };

    inline std::optional<Paired> parsePaired(const QJsonObject& obj) {
        Paired p;
        p.pairId = obj.value("pairId").toString();
        p.peerDeviceId = obj.value("peerDeviceId").toString();
        const QString role = obj.value("role").toString();
        if (!isDeviceId(p.pairId) || !isDeviceId(p.peerDeviceId)) return std::nullopt;
        if (role != QLatin1String("asker") && role != QLatin1String("giver")) return std::nullopt;
        p.asker = role == QLatin1String("asker");
        return p;
    }

    struct PeerMessage {
        QString pairId;
        QByteArray payload;       ///< Empty when only an acknowledgement.
        int ack = 0;
        Refusal refusal;          ///< The server's own: RATE_LIMITED.
        bool malformed = false;   ///< A payload that is not base64.
    };

    inline std::optional<PeerMessage> parsePeerMessage(const QJsonObject& obj) {
        PeerMessage m;
        m.pairId = obj.value("pairId").toString();
        if (!isDeviceId(m.pairId)) return std::nullopt;
        m.refusal = refusalOf(obj);
        m.ack = std::clamp(obj.value("ack").toInt(), 0, 8);
        const QString text = obj.value("payload").toString();
        if (!text.isEmpty()) {
            m.payload = bytesOf(text);
            m.malformed = m.payload.isEmpty();
        }
        return m;
    }

    inline QJsonObject peerMessageRequest(const QString& pairId, const QByteArray& payload, int ack) {
        QJsonObject obj{ { "pairId", pairId } };
        if (!payload.isEmpty()) obj["payload"] = QString::fromLatin1(payload.toBase64());
        if (ack > 0) obj["ack"] = ack;
        return obj;
    }

}
