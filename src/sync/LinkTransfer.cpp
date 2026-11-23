#include "LinkTransfer.h"
#include "src/crypto/SecretWipe.h"

#include "src/crypto/DeviceIdentity.h"
#include "src/vault/LocalVault.h"
#include "src/shared/SecureProtocol.h"
#include "SyncItems.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QtEndian>

#include <algorithm>
#include <exception>

namespace synapsys::network {

namespace {
    constexpr int kRecordHeaderBytes = 5;          ///< Type and length.
    constexpr int kMaxControlRecordBytes = 4096;   ///< 'H', 'I' and 'F' are small.

    constexpr int kStreamHeaderBytes = crypto_secretstream_xchacha20poly1305_HEADERBYTES;
    constexpr int kStreamABytes = crypto_secretstream_xchacha20poly1305_ABYTES;

    void appendRecord(QByteArray& out, char type, const QByteArray& bytes) {
        out += type;
        const quint32 length = qToBigEndian(static_cast<quint32>(bytes.size()));
        out.append(reinterpret_cast<const char*>(&length), sizeof(length));
        out += bytes;
    }

    QByteArray compact(const QJsonObject& obj) {
        return QJsonDocument(obj).toJson(QJsonDocument::Compact);
    }

    /** @brief A small JSON object, strictly: parses, is an object. */
    std::optional<QJsonObject> parseObject(const QByteArray& bytes) {
        QJsonParseError error{};
        const QJsonDocument doc = QJsonDocument::fromJson(bytes, &error);
        if (error.error != QJsonParseError::NoError || !doc.isObject()) return std::nullopt;
        return doc.object();
    }

    /** @brief A non-negative integer as JSON carries it, at most @p max. */
    std::optional<qint64> strictCount(const QJsonValue& value, qint64 max) {
        if (!value.isDouble()) return std::nullopt;
        const double v = value.toDouble();
        if (v < 0 || v > static_cast<double>(max) || v != static_cast<double>(static_cast<qint64>(v))) return std::nullopt;
        return static_cast<qint64>(v);
    }

    /** @brief The "devices" item's names, strictly; nothing when anything is off. */
    std::optional<QMap<QString, QString>> deviceNamesFrom(const QJsonObject& json) {
        const bool withPlatforms = json.contains("platforms");
        if (json.size() != (withPlatforms ? 2 : 1) || !json.value("names").isObject()) return std::nullopt;
        const QJsonObject names = json.value("names").toObject();
        if (names.size() > LinkTransfer::kMaxDeviceNames) return std::nullopt;

        QMap<QString, QString> out;
        for (auto it = names.begin(); it != names.end(); ++it) {
            if (!model::ids::isDeviceId(it.key()) || !it.value().isString()) return std::nullopt;
            const QString name = it.value().toString();
            if (name.size() > 64) return std::nullopt;
            out.insert(it.key(), name);
        }
        return out;
    }

    /** @brief The "devices" item's platforms, strictly (absent is none); nothing when anything is off. */
    std::optional<QMap<QString, QString>> devicePlatformsFrom(const QJsonObject& json) {
        QMap<QString, QString> out;
        if (!json.contains("platforms")) return out;
        if (!json.value("platforms").isObject()) return std::nullopt;

        const QJsonObject platforms = json.value("platforms").toObject();
        if (platforms.size() > LinkTransfer::kMaxDeviceNames) return std::nullopt;
        for (auto it = platforms.begin(); it != platforms.end(); ++it) {
            if (!model::ids::isDeviceId(it.key()) || !DeviceIdentity::isPlatform(it.value().toString())) return std::nullopt;
            out.insert(it.key(), it.value().toString());
        }
        return out;
    }

    /** @brief BLAKE2b-256 keyed by @p key over @p message; empty for a key that is not 32 bytes. */
    QByteArray keyedHash(const QByteArray& key, const QByteArray& message) {
        if (key.size() != 32) return {};
        QByteArray out(32, 0);
        crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), static_cast<size_t>(out.size()),
                           reinterpret_cast<const unsigned char*>(message.constData()),
                           static_cast<unsigned long long>(message.size()),
                           reinterpret_cast<const unsigned char*>(key.constData()), static_cast<size_t>(key.size()));
        return out;
    }
}

// --- Allow-list and files ---------------------------------------------------------

QString LinkTransfer::kindName(Kind kind) {
    switch (kind) {
    case Kind::Identity:    return QStringLiteral("identity");
    case Kind::AccountKeys: return QStringLiteral("accountKeys");
    case Kind::Store:       return QStringLiteral("store");
    case Kind::Gif:         return QStringLiteral("gif");
    case Kind::Devices:     return QStringLiteral("devices");
    case Kind::Gate:        return QStringLiteral("gate");
    }
    return QString();
}

std::optional<LinkTransfer::Kind> LinkTransfer::kindFromName(const QString& name) {
    for (Kind k : { Kind::Identity, Kind::AccountKeys, Kind::Store, Kind::Gif, Kind::Devices, Kind::Gate })
        if (kindName(k) == name) return k;
    return std::nullopt;
}

std::optional<LinkTransfer::Kind> LinkTransfer::kindOf(const QString& name, const QString& accountId) {
    if (!LocalVault::isAccountId(accountId)) return std::nullopt;

    // The account id is 32 upper-case hex digits (checked): safe inside a pattern.
    const QString a = accountId;
    static const QString perAccount = QStringLiteral(
        "dm_peers|dm_unread|saved_messages|member_notes|favourite_channels|notify_settings|read_state|plexus_peers|friends");

    if (name == QStringLiteral("dm_identity_%1.json").arg(a)) return Kind::Identity;
    if (name == QStringLiteral("dm_account_keys_%1.json").arg(a)) return Kind::AccountKeys;

    const QRegularExpression store(QStringLiteral("\\A(?:%1)_%2\\.json\\z").arg(perAccount, a));
    const QRegularExpression perPeer(QStringLiteral("\\A(?:dm_history|dm_conv)_%1_(?:[0-9]{1,20}|r[0-9a-f]{32}-[0-9]{1,20})\\.json\\z").arg(a));
    if (store.match(name).hasMatch() || perPeer.match(name).hasMatch()) return Kind::Store;

    const QRegularExpression gif(QStringLiteral("\\Agifs/%1/(?:index|[0-9a-f]{64})\\.json\\z").arg(a));
    if (gif.match(name).hasMatch()) return Kind::Gif;

    return std::nullopt;
}

QList<LinkTransfer::Entry> LinkTransfer::exportableFiles(const QString& accountId) {
    QList<Entry> out;
    if (!LocalVault::isAccountId(accountId)) return out;

    const QDir dir(LocalVault::dataDir());
    const QStringList patterns = { QStringLiteral("*_%1.json").arg(accountId),
                                   QStringLiteral("*_%1_*.json").arg(accountId) };
    for (const QFileInfo& f : dir.entryInfoList(patterns, QDir::Files, QDir::Name)) {
        const std::optional<Kind> kind = kindOf(f.fileName(), accountId);
        if (kind) out.append({ *kind, f.fileName(), f.size() });
    }

    const QString gifsRel = QStringLiteral("gifs/") + accountId;
    const QDir gifs(LocalVault::dataDir() + QLatin1Char('/') + gifsRel);
    if (gifs.exists() && LocalVault::insideDataDir(gifs)) {
        for (const QFileInfo& f : gifs.entryInfoList({ QStringLiteral("*.json") }, QDir::Files, QDir::Name)) {
            const QString name = gifsRel + QLatin1Char('/') + f.fileName();
            const std::optional<Kind> kind = kindOf(name, accountId);
            if (kind) out.append({ *kind, name, f.size() });
        }
    }

    // The identity and the keys first: without them nothing else is of use.
    std::stable_sort(out.begin(), out.end(), [](const Entry& x, const Entry& y) {
        return static_cast<int>(x.kind) < static_cast<int>(y.kind);
    });
    return out;
}

std::optional<QJsonObject> LinkTransfer::readStore(const QString& accountId, const QString& name,
                                                   const QByteArray& masterKey) {
    if (!kindOf(name, accountId)) return std::nullopt;
    return LocalVault::openedCopy(LocalVault::dataDir() + QLatin1Char('/') + name, masterKey);
}

bool LinkTransfer::writeStore(const QString& accountId, const QString& name, const QJsonObject& opened,
                              const QByteArray& masterKey) {
    const std::optional<Kind> kind = kindOf(name, accountId);
    if (!kind || *kind == Kind::Devices || *kind == Kind::Gate) return false;

    std::optional<QJsonObject> sealed = LocalVault::sealedCopy(opened, masterKey);
    if (!sealed) return false;

    try {
        LocalVault::writeJsonAtomically(LocalVault::dataDir() + QLatin1Char('/') + name, *sealed);
    } catch (const std::exception& e) {
        qWarning() << "Link: a received store could not be written:" << e.what();
        return false;
    }
    return true;
}

QByteArray LinkTransfer::streamKey(const QByteArray& isk) {
    if (isk.size() != 32) return {};

    static const QByteArray label = QByteArrayLiteral("SynapSYS/link/stream/v1");
    QByteArray key(crypto_secretstream_xchacha20poly1305_KEYBYTES, 0);
    crypto_generichash(reinterpret_cast<unsigned char*>(key.data()), static_cast<size_t>(key.size()),
                       reinterpret_cast<const unsigned char*>(label.constData()),
                       static_cast<unsigned long long>(label.size()),
                       reinterpret_cast<const unsigned char*>(isk.constData()), static_cast<size_t>(isk.size()));
    return key;
}

QByteArray LinkTransfer::macKey(const QByteArray& isk) {
    return keyedHash(isk, QByteArrayLiteral("SynapSYS/link/mac/v1"));
}

QByteArray LinkTransfer::deviceTag(const QByteArray& macKey, const QString& sid, const QString& deviceId,
                                   const QString& platform) {
    QByteArray message = QByteArrayLiteral("SynapSYS/link/device/v1");
    appendFramed(message, sid.toLatin1());
    appendFramed(message, deviceId.toLatin1());
    appendFramed(message, platform.toLatin1());
    return keyedHash(macKey, message);
}

QByteArray LinkTransfer::doneTag(const QByteArray& macKey, const QString& sid, const QString& deviceId) {
    QByteArray message = QByteArrayLiteral("SynapSYS/link/done/v1");
    appendFramed(message, sid.toLatin1());
    appendFramed(message, deviceId.toLatin1());
    return keyedHash(macKey, message);
}

// --- Writer ----------------------------------------------------------------------

LinkTransfer::Writer::Writer(const QByteArray& isk, const Header& header, const QList<Entry>& entries,
                             StoreReader reader, const QMap<QString, QString>& deviceNames, Progress progress)
    : header_(header), entries_(entries), reader_(std::move(reader)), deviceNames_(deviceNames),
      progress_(std::move(progress))
{
    QByteArray key = streamKey(isk);
    if (key.isEmpty() || !LocalVault::isAccountId(header.accountId)) {
        fail(QStringLiteral("bad key or header"));
        return;
    }

    streamHeader_ = QByteArray(kStreamHeaderBytes, 0);
    crypto_secretstream_xchacha20poly1305_init_push(&state_, reinterpret_cast<unsigned char*>(streamHeader_.data()),
                                                    reinterpret_cast<const unsigned char*>(key.constData()));
    synapsys::crypto::wipeOwned(key);

    for (const Entry& e : entries_) total_ += qMax<qint64>(0, e.sizeHint);
}

LinkTransfer::Writer::~Writer() {
    synapsys::crypto::wipeOwned(itemBytes_);
    sodium_memzero(&state_, sizeof(state_));
}

void LinkTransfer::Writer::fail(const QString& why) {
    if (error_.isEmpty()) error_ = why;
    synapsys::crypto::wipeOwned(itemBytes_);
    sodium_memzero(&state_, sizeof(state_));
}

bool LinkTransfer::Writer::loadNextItem() {
    // Files first, one at a time; a file gone meanwhile is skipped.
    while (nextEntry_ < entries_.size()) {
        const Entry entry = entries_.at(nextEntry_++);
        if (!kindOf(entry.name, header_.accountId) || entry.kind == Kind::Devices || entry.kind == Kind::Gate) continue;

        std::optional<QJsonObject> json = reader_ ? reader_(entry.name) : std::nullopt;

        // A store gone meanwhile is skipped; without the identity or the account keys nothing works.
        if (!json && (entry.kind == Kind::Identity || entry.kind == Kind::AccountKeys)) {
            fail(QStringLiteral("%1 could not be read").arg(entry.name));
            return false;
        }
        if (!json) continue;
        if (entry.kind == Kind::Identity) identitySent_ = true;
        if (entry.kind == Kind::AccountKeys) accountKeysSent_ = true;

        itemBytes_ = compact(*json);
        if (itemBytes_.size() > kMaxItemBytes) {
            fail(QStringLiteral("%1 is too large to send").arg(entry.name));
            return false;
        }

        QJsonObject begin;
        begin["kind"] = kindName(entry.kind);
        begin["name"] = entry.name;
        begin["size"] = static_cast<double>(itemBytes_.size());
        itemRecord_ = compact(begin);
        itemOffset_ = 0;
        itemOpen_ = true;
        return true;
    }

    // Then the device names, last; only once the identity and the account keys went.
    if (!devicesQueued_) {
        if (!identitySent_ || !accountKeysSent_) {
            fail(QStringLiteral("the identity or the account keys are missing"));
            return false;
        }
        devicesQueued_ = true;

        QJsonObject names;
        QJsonObject platforms;
        for (auto it = deviceNames_.constBegin(); it != deviceNames_.constEnd(); ++it) {
            if (!model::ids::isDeviceId(it.key())) continue;
            names[it.key()] = it.value().left(64);
            const QString platform = devicePlatforms_.value(it.key());
            if (DeviceIdentity::isPlatform(platform)) platforms[it.key()] = platform;
            if (names.size() >= kMaxDeviceNames) break;
        }
        QJsonObject json;
        json["names"] = names;
        json["platforms"] = platforms;
        itemBytes_ = compact(json);
        total_ += itemBytes_.size();

        QJsonObject begin;
        begin["kind"] = kindName(Kind::Devices);
        begin["name"] = QStringLiteral("devices");
        begin["size"] = static_cast<double>(itemBytes_.size());
        itemRecord_ = compact(begin);
        itemOffset_ = 0;
        itemOpen_ = true;
        return true;
    }

    // Then who wrote to the sync log, when this device knows it.
    if (!gateQueued_) {
        gateQueued_ = true;
        if (!gate_.isEmpty() && SyncGate::parseSeed(gate_)) {
            itemBytes_ = compact(gate_);
            total_ += itemBytes_.size();

            QJsonObject begin;
            begin["kind"] = kindName(Kind::Gate);
            begin["name"] = QStringLiteral("gate");
            begin["size"] = static_cast<double>(itemBytes_.size());
            itemRecord_ = compact(begin);
            itemOffset_ = 0;
            itemOpen_ = true;
            return true;
        }
    }

    return false;
}

QByteArray LinkTransfer::Writer::next() {
    if (finished_ || failed()) return {};

    const bool first = !started_;
    const int capacity = kMaxPayloadBytes - kStreamABytes - (first ? kStreamHeaderBytes : 0);

    QByteArray plain;
    plain.reserve(capacity);

    if (first) {
        QJsonObject h;
        h["v"] = kVersion;
        h["accountId"] = header_.accountId;
        h["userId"] = header_.userId;
        h["serverTag"] = header_.serverTag;
        h["deviceId"] = header_.deviceId;
        h["platform"] = header_.platform;
        h["total"] = static_cast<double>(total_);
        appendRecord(plain, 'H', compact(h));
        started_ = true;
    }

    bool lastMessage = false;
    while (!lastMessage) {
        const int room = capacity - static_cast<int>(plain.size()) - kRecordHeaderBytes;
        if (room <= 0) break;

        if (itemOpen_) {
            // Its 'I' record whole, or not in this message.
            if (!itemRecord_.isEmpty()) {
                if (itemRecord_.size() > room) break;
                appendRecord(plain, 'I', itemRecord_);
                itemRecord_.clear();
                continue;
            }

            const qint64 left = itemBytes_.size() - itemOffset_;
            const int slice = static_cast<int>(qMin<qint64>(left, room));
            appendRecord(plain, 'D', itemBytes_.mid(static_cast<int>(itemOffset_), slice));
            itemOffset_ += slice;
            done_ += slice;

            if (itemOffset_ >= itemBytes_.size()) {
                synapsys::crypto::wipeOwned(itemBytes_);
                itemOpen_ = false;
                ++items_;
            }
            continue;
        }

        if (loadNextItem()) continue;
        if (failed()) return {};

        // Nothing left: the end, in a message of its own kind.
        QJsonObject f;
        f["items"] = static_cast<double>(items_);
        f["bytes"] = static_cast<double>(done_);
        const QByteArray end = compact(f);
        if (end.size() > room) break;
        appendRecord(plain, 'F', end);
        lastMessage = true;
    }

    QByteArray out;
    if (first) out = streamHeader_;
    const int offset = static_cast<int>(out.size());
    out.resize(offset + plain.size() + kStreamABytes);

    unsigned long long cipherLen = 0;
    crypto_secretstream_xchacha20poly1305_push(
        &state_, reinterpret_cast<unsigned char*>(out.data() + offset), &cipherLen,
        reinterpret_cast<const unsigned char*>(plain.constData()), static_cast<unsigned long long>(plain.size()),
        nullptr, 0,
        lastMessage ? crypto_secretstream_xchacha20poly1305_TAG_FINAL : crypto_secretstream_xchacha20poly1305_TAG_MESSAGE);
    out.resize(offset + static_cast<int>(cipherLen));
    synapsys::crypto::wipeOwned(plain);

    if (lastMessage) {
        finished_ = true;
        total_ = done_;
        sodium_memzero(&state_, sizeof(state_));
    } else if (done_ > total_) {
        total_ = done_;
    }

    if (progress_) progress_(done_, total_);
    return out;
}

// --- Reader ----------------------------------------------------------------------

LinkTransfer::Reader::Reader(const QByteArray& isk, const Header& expected, Sink sink, Progress progress)
    : key_(streamKey(isk)), expected_(expected), sink_(std::move(sink)), progress_(std::move(progress))
{
    if (key_.isEmpty()) fail(QStringLiteral("bad key"));
}

LinkTransfer::Reader::~Reader() {
    synapsys::crypto::wipeOwned(key_);
    synapsys::crypto::wipeOwned(itemBytes_);
    sodium_memzero(&state_, sizeof(state_));
}

LinkTransfer::Reader::Status LinkTransfer::Reader::fail(const QString& why) {
    if (status_ != Status::Failed) {
        status_ = Status::Failed;
        error_ = why;
    }
    synapsys::crypto::wipeOwned(key_);
    synapsys::crypto::wipeOwned(itemBytes_);
    sodium_memzero(&state_, sizeof(state_));
    return status_;
}

LinkTransfer::Reader::Status LinkTransfer::Reader::consume(const QByteArray& payload) {
    if (status_ == Status::Failed) return status_;
    if (status_ == Status::Finished) return fail(QStringLiteral("data after the end"));
    if (payload.size() > kMaxPayloadBytes) return fail(QStringLiteral("payload too large"));

    int offset = 0;
    if (!started_) {
        if (payload.size() < kStreamHeaderBytes) return fail(QStringLiteral("no stream header"));
        if (crypto_secretstream_xchacha20poly1305_init_pull(
                &state_, reinterpret_cast<const unsigned char*>(payload.constData()),
                reinterpret_cast<const unsigned char*>(key_.constData())) != 0)
            return fail(QStringLiteral("bad stream header"));
        synapsys::crypto::wipeOwned(key_);
        started_ = true;
        offset = kStreamHeaderBytes;
    }

    const int cipherLen = static_cast<int>(payload.size()) - offset;
    if (cipherLen < kStreamABytes) return fail(QStringLiteral("payload too short"));

    QByteArray plain(cipherLen - kStreamABytes, 0);
    unsigned long long plainLen = 0;
    unsigned char tag = 0;
    if (crypto_secretstream_xchacha20poly1305_pull(
            &state_, reinterpret_cast<unsigned char*>(plain.data()), &plainLen, &tag,
            reinterpret_cast<const unsigned char*>(payload.constData() + offset),
            static_cast<unsigned long long>(cipherLen), nullptr, 0) != 0)
        return fail(QStringLiteral("payload does not open (tampered, reordered or another key)"));
    plain.resize(static_cast<int>(plainLen));

    const bool lastMessage = tag == crypto_secretstream_xchacha20poly1305_TAG_FINAL;
    if (!lastMessage && tag != crypto_secretstream_xchacha20poly1305_TAG_MESSAGE) {
        synapsys::crypto::wipeOwned(plain);
        return fail(QStringLiteral("unexpected stream tag"));
    }

    // The records, each whole inside this message.
    int pos = 0;
    bool ended = false;
    while (pos < plain.size()) {
        if (ended) {
            synapsys::crypto::wipeOwned(plain);
            return fail(QStringLiteral("records after the end"));
        }
        if (plain.size() - pos < kRecordHeaderBytes) {
            synapsys::crypto::wipeOwned(plain);
            return fail(QStringLiteral("truncated record"));
        }

        const char type = plain.at(pos);
        quint32 length = 0;
        memcpy(&length, plain.constData() + pos + 1, sizeof(length));
        length = qFromBigEndian(length);
        pos += kRecordHeaderBytes;
        if (length > static_cast<quint32>(plain.size() - pos)) {
            synapsys::crypto::wipeOwned(plain);
            return fail(QStringLiteral("truncated record"));
        }

        const QByteArray bytes = QByteArray::fromRawData(plain.constData() + pos, static_cast<int>(length));
        pos += static_cast<int>(length);

        const bool lastInFinal = lastMessage && pos == plain.size();
        if (!record(type, bytes, lastInFinal)) {
            synapsys::crypto::wipeOwned(plain);
            return status_;
        }
        if (type == 'F') ended = true;
    }
    synapsys::crypto::wipeOwned(plain);

    if (lastMessage && !ended) return fail(QStringLiteral("final message without an end record"));
    if (ended) status_ = Status::Finished;

    if (done_ > total_) total_ = done_;
    if (status_ == Status::Finished) total_ = done_;
    if (progress_) progress_(done_, total_);
    return status_;
}

bool LinkTransfer::Reader::refuse(const QString& why) {
    fail(why);
    return false;
}

bool LinkTransfer::Reader::record(char type, const QByteArray& bytes, bool lastInFinal) {
    if (!headerSeen_ && type != 'H') return refuse(QStringLiteral("no header"));

    switch (type) {
    case 'H': {
        if (headerSeen_ || bytes.size() > kMaxControlRecordBytes) return refuse(QStringLiteral("bad header"));
        const std::optional<QJsonObject> h = parseObject(bytes);
        if (!h || h->value("v").toInt(-1) != kVersion) return refuse(QStringLiteral("unknown version"));

        // For this account on this server, and nobody else's.
        if (h->value("accountId").toString() != expected_.accountId || h->value("userId").toString() != expected_.userId
            || h->value("serverTag").toString() != expected_.serverTag || !LocalVault::isAccountId(expected_.accountId))
            return refuse(QStringLiteral("transfer for another account"));

        // And for this device: the one the old device puts on the list.
        if (h->value("deviceId").toString() != expected_.deviceId)
            return refuse(QStringLiteral("transfer for another device"));

        const std::optional<qint64> total = strictCount(h->value("total"), kMaxTotalBytes);
        if (!total) return refuse(QStringLiteral("bad header"));
        total_ = *total;
        headerSeen_ = true;
        return true;
    }

    case 'I': {
        if (itemOpen_ || bytes.size() > kMaxControlRecordBytes) return refuse(QStringLiteral("item out of order"));
        const std::optional<QJsonObject> begin = parseObject(bytes);
        if (!begin) return refuse(QStringLiteral("bad item"));

        const std::optional<Kind> kind = kindFromName(begin->value("kind").toString());
        const QString name = begin->value("name").toString();
        const std::optional<qint64> size = strictCount(begin->value("size"), kMaxItemBytes);
        if (!kind || !size || *size == 0) return refuse(QStringLiteral("bad item"));

        // Only names on the allow-list, of the kind they claim, each once.
        const bool nameOk = *kind == Kind::Devices ? name == QLatin1String("devices")
                          : *kind == Kind::Gate  ? name == QLatin1String("gate")
                                                 : kindOf(name, expected_.accountId) == kind;
        if (!nameOk) return refuse(QStringLiteral("item name not allowed"));
        if (seenNames_.contains(name)) return refuse(QStringLiteral("item sent twice"));
        if (announced_ + *size > kMaxTotalBytes) return refuse(QStringLiteral("transfer too large"));

        seenNames_.insert(name);
        announced_ += *size;
        itemOpen_ = true;
        itemKind_ = *kind;
        itemName_ = name;
        itemSize_ = *size;
        itemBytes_.clear();
        return true;
    }

    case 'D': {
        if (!itemOpen_ || bytes.isEmpty()) return refuse(QStringLiteral("data out of order"));
        if (itemBytes_.size() + bytes.size() > itemSize_) return refuse(QStringLiteral("item longer than announced"));

        itemBytes_.append(bytes);
        done_ += bytes.size();
        if (itemBytes_.size() == itemSize_) return completeItem();
        return true;
    }

    case 'F': {
        if (itemOpen_ || !lastInFinal || bytes.size() > kMaxControlRecordBytes)
            return refuse(QStringLiteral("end out of order"));
        const std::optional<QJsonObject> end = parseObject(bytes);
        if (!end) return refuse(QStringLiteral("bad end"));

        const std::optional<qint64> items = strictCount(end->value("items"), kMaxTotalBytes);
        const std::optional<qint64> sent = strictCount(end->value("bytes"), kMaxTotalBytes);
        if (!items || !sent || *items != items_ || *sent != done_)
            return refuse(QStringLiteral("end does not match what arrived"));

        // Nothing works here without them: a transfer that left either out is no transfer.
        if (!identityIn_ || !accountKeysIn_) return refuse(QStringLiteral("the identity or the account keys did not come"));
        return true;
    }

    default:
        return refuse(QStringLiteral("unknown record"));
    }
}

bool LinkTransfer::Reader::completeItem() {
    std::optional<QJsonObject> json = parseObject(itemBytes_);
    synapsys::crypto::wipeOwned(itemBytes_);
    itemOpen_ = false;
    if (!json) return refuse(QStringLiteral("item is not a JSON object"));

    if (itemKind_ == Kind::Devices) {
        const std::optional<QMap<QString, QString>> names = deviceNamesFrom(*json);
        const std::optional<QMap<QString, QString>> platforms = devicePlatformsFrom(*json);
        if (!names || !platforms) return refuse(QStringLiteral("bad device names"));
        deviceNames_ = *names;
        devicePlatforms_ = *platforms;
    }
    if (itemKind_ == Kind::Gate && !SyncGate::parseSeed(*json)) return refuse(QStringLiteral("bad writer seed"));
    if (itemKind_ == Kind::Identity) identityIn_ = true;
    if (itemKind_ == Kind::AccountKeys) accountKeysIn_ = true;

    Item item;
    item.kind = itemKind_;
    item.name = itemName_;
    item.json = *json;
    ++items_;

    if (sink_ && !sink_(item)) return refuse(QStringLiteral("item could not be stored"));
    return true;
}

} // namespace synapsys::network
