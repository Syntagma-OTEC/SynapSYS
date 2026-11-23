#include "SyncPeer.h"
#include "src/crypto/SecretWipe.h"

#include "src/shared/SecureProtocol.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

namespace synapsys::network {

namespace {
    constexpr int kRecordHeaderBytes = 5;          ///< Type and length.
    constexpr int kMaxEndRecordBytes = 4096;       ///< 'F' is small.
    constexpr int kStreamHeaderBytes = crypto_secretstream_xchacha20poly1305_HEADERBYTES;
    constexpr int kStreamABytes = crypto_secretstream_xchacha20poly1305_ABYTES;
    constexpr int kAeadABytes = crypto_aead_xchacha20poly1305_ietf_ABYTES;

    void appendRecord(QByteArray& out, char type, const QByteArray& bytes) {
        out += type;
        const quint32 length = qToBigEndian(static_cast<quint32>(bytes.size()));
        out.append(reinterpret_cast<const char*>(&length), sizeof(length));
        out += bytes;
    }

    QByteArray bigEndian32(quint32 value) {
        const quint32 be = qToBigEndian(value);
        return QByteArray(reinterpret_cast<const char*>(&be), sizeof(be));
    }

    std::optional<QByteArray> strictBase64(const QJsonValue& value) {
        if (!value.isString()) return std::nullopt;
        const auto decoded = QByteArray::fromBase64Encoding(value.toString().toLatin1(),
                                                            QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded) return std::nullopt;
        return decoded.decoded;
    }

    std::optional<quint64> strictInteger(const QJsonValue& value, quint64 min, quint64 max) {
        if (!value.isDouble()) return std::nullopt;
        const double v = value.toDouble();
        if (v < static_cast<double>(min) || v > static_cast<double>(max)
            || v != static_cast<double>(static_cast<quint64>(v)))
            return std::nullopt;
        return static_cast<quint64>(v);
    }

    /** @brief The stream key of the direction @p senderId sends in. */
    QByteArray streamKey(const QByteArray& k, const QString& senderId) {
        QByteArray message = QByteArrayLiteral("SynapSYS/sync/peer/stream/v1");
        appendFramed(message, senderId.toLatin1());
        return SyncCrypto::keyedHash(k, message);
    }
}

SyncPeer::SyncPeer(const QByteArray& sk, quint32 skv, const QString& ownDeviceId, const QString& peerDeviceId,
                   Role role, const QMap<QString, SyncEntry::Head>& ownHeads)
    : role_(role), skv_(skv), ownId_(ownDeviceId), peerId_(peerDeviceId), sk_(sk), ownHeads_(ownHeads)
{
    if (sk.size() != SyncCrypto::kKeyBytes || !model::ids::isDeviceId(ownDeviceId)
        || !model::ids::isDeviceId(peerDeviceId) || ownDeviceId == peerDeviceId || ownHeads.size() > kMaxHeads) {
        fail(QStringLiteral("bad key, devices or heads"));
        return;
    }

    authKey_ = SyncCrypto::peerAuthKey(sk_, ownId_, peerId_);
    ownNonce_ = QByteArray(kNonceBytes, 0);
    randombytes_buf(ownNonce_.data(), kNonceBytes);
}

SyncPeer::~SyncPeer() {
    wipeSecrets();
}

void SyncPeer::wipeSecrets() {
    synapsys::crypto::wipeOwned(sk_);
    synapsys::crypto::wipeOwned(authKey_);
    synapsys::crypto::wipeOwned(pullKey_);
    synapsys::crypto::wipeOwned(outBuffer_);
    synapsys::crypto::wipeOwned(inBuffer_);
    for (Entry& e : entries_) synapsys::crypto::wipeOwned(e.plaintext);
    entries_.clear();
    sodium_memzero(&push_, sizeof(push_));
    sodium_memzero(&pull_, sizeof(pull_));
}

SyncPeer::Status SyncPeer::fail(const QString& why) {
    if (status_ != Status::Failed) {
        status_ = Status::Failed;
        error_ = why;
    }
    wipeSecrets();
    return status_;
}

QByteArray SyncPeer::helloAd(const QString& sender, const QString& receiver, const QByteArray& senderNonce,
                             const QByteArray& askerNonce) const {
    QByteArray ad = QByteArrayLiteral("SynapSYS/sync/peer/hello/v1");
    appendFramed(ad, sender.toLatin1());
    appendFramed(ad, receiver.toLatin1());
    appendFramed(ad, bigEndian32(skv_));
    appendFramed(ad, senderNonce);
    appendFramed(ad, askerNonce);
    return ad;
}

QByteArray SyncPeer::hello() {
    if (status_ == Status::Failed || helloSent_) return {};

    // The asker opens; the giver answers the asker's.
    if ((role_ == Role::Asker && helloTaken_) || (role_ == Role::Giver && !helloTaken_)) return {};

    QJsonObject heads;
    for (auto it = ownHeads_.constBegin(); it != ownHeads_.constEnd(); ++it) {
        QJsonObject head;
        head["c"] = static_cast<double>(it->c);
        head["h"] = QString::fromLatin1(it->hash.toBase64());
        heads[it.key()] = head;
    }
    QByteArray plain = QJsonDocument(heads).toJson(QJsonDocument::Compact);

    // Sealed under K_auth with this side's nonce; the giver's names the asker's nonce too.
    const QByteArray ad = helloAd(ownId_, peerId_, ownNonce_, role_ == Role::Giver ? peerNonce_ : QByteArray());
    QByteArray sealed(plain.size() + kAeadABytes, 0);
    unsigned long long sealedLen = 0;
    crypto_aead_xchacha20poly1305_ietf_encrypt(
        reinterpret_cast<unsigned char*>(sealed.data()), &sealedLen,
        reinterpret_cast<const unsigned char*>(plain.constData()), static_cast<unsigned long long>(plain.size()),
        reinterpret_cast<const unsigned char*>(ad.constData()), static_cast<unsigned long long>(ad.size()),
        nullptr, reinterpret_cast<const unsigned char*>(ownNonce_.constData()),
        reinterpret_cast<const unsigned char*>(authKey_.constData()));
    synapsys::crypto::wipeOwned(plain);

    QJsonObject h;
    h["t"] = QStringLiteral("hello");
    h["v"] = static_cast<double>(skv_);
    h["n"] = QString::fromLatin1(ownNonce_.toBase64());
    h["heads"] = QString::fromLatin1(sealed.toBase64());
    const QByteArray out = QJsonDocument(h).toJson(QJsonDocument::Compact);
    if (out.size() > kMaxHelloBytes) {
        fail(QStringLiteral("hello too large"));
        return {};
    }
    helloSent_ = true;

    // The giver has both hellos now.
    if (role_ == Role::Giver && !startStreams()) return {};
    return out;
}

bool SyncPeer::acceptHello(const QByteArray& payload) {
    if (status_ == Status::Failed) return false;
    if (helloTaken_ || (role_ == Role::Asker && !helloSent_) || (role_ == Role::Giver && helloSent_)) {
        fail(QStringLiteral("hello out of turn"));
        return false;
    }
    if (payload.size() > kMaxHelloBytes) {
        fail(QStringLiteral("hello too large"));
        return false;
    }

    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &parseError);
    const QJsonObject h = doc.object();
    if (parseError.error != QJsonParseError::NoError || !doc.isObject() || h.value("t").toString() != QLatin1String("hello")) {
        fail(QStringLiteral("not a hello"));
        return false;
    }

    // Under the same key version, with a nonce of its own.
    const std::optional<quint64> v = strictInteger(h.value("v"), 1, 4294967295ULL);
    if (!v || *v != skv_) {
        fail(QStringLiteral("the peer uses another key version"));
        return false;
    }
    const std::optional<QByteArray> nonce = strictBase64(h.value("n"));
    std::optional<QByteArray> sealed = strictBase64(h.value("heads"));
    if (!nonce || nonce->size() != kNonceBytes || *nonce == ownNonce_ || !sealed || sealed->size() < kAeadABytes) {
        fail(QStringLiteral("malformed hello"));
        return false;
    }

    // It opens only for a holder of SK, and the giver's only for this asker's nonce.
    const QByteArray ad = helloAd(peerId_, ownId_, *nonce, role_ == Role::Asker ? ownNonce_ : QByteArray());
    QByteArray plain(sealed->size() - kAeadABytes, 0);
    unsigned long long plainLen = 0;
    const int rc = crypto_aead_xchacha20poly1305_ietf_decrypt(
        reinterpret_cast<unsigned char*>(plain.data()), &plainLen, nullptr,
        reinterpret_cast<const unsigned char*>(sealed->constData()), static_cast<unsigned long long>(sealed->size()),
        reinterpret_cast<const unsigned char*>(ad.constData()), static_cast<unsigned long long>(ad.size()),
        reinterpret_cast<const unsigned char*>(nonce->constData()),
        reinterpret_cast<const unsigned char*>(authKey_.constData()));
    if (rc != 0) {
        synapsys::crypto::wipeOwned(plain);
        fail(QStringLiteral("hello does not open (another key, tampered or replayed)"));
        return false;
    }
    plain.resize(static_cast<int>(plainLen));

    // The peer's heads, strictly.
    const QJsonDocument headsDoc = QJsonDocument::fromJson(plain);
    synapsys::crypto::wipeOwned(plain);
    const QJsonObject heads = headsDoc.object();
    if (!headsDoc.isObject() || heads.size() > kMaxHeads) {
        fail(QStringLiteral("malformed heads"));
        return false;
    }
    QMap<QString, SyncEntry::Head> parsed;
    for (auto it = heads.begin(); it != heads.end(); ++it) {
        const QJsonObject head = it.value().toObject();
        const std::optional<quint64> c = strictInteger(head.value("c"), 1, SyncEntry::kMaxCounter);
        const std::optional<QByteArray> hash = strictBase64(head.value("h"));
        if (!model::ids::isDeviceId(it.key()) || !c || !hash || hash->size() != SyncEntry::kHashBytes) {
            fail(QStringLiteral("malformed heads"));
            return false;
        }
        parsed.insert(it.key(), { *c, *hash });
    }

    peerNonce_ = *nonce;
    peerHeads_ = parsed;
    helloTaken_ = true;

    // The asker has both hellos now.
    if (role_ == Role::Asker) return startStreams();
    return true;
}

bool SyncPeer::startStreams() {
    QByteArray k = SyncCrypto::peerKey(sk_, ownId_, ownNonce_, peerId_, peerNonce_);
    QByteArray pushKey = streamKey(k, ownId_);
    pullKey_ = streamKey(k, peerId_);
    synapsys::crypto::wipeOwned(k);
    if (pushKey.size() != crypto_secretstream_xchacha20poly1305_KEYBYTES
        || pullKey_.size() != crypto_secretstream_xchacha20poly1305_KEYBYTES) {
        synapsys::crypto::wipeOwned(pushKey);
        fail(QStringLiteral("no stream keys"));
        return false;
    }

    pushHeader_ = QByteArray(kStreamHeaderBytes, 0);
    crypto_secretstream_xchacha20poly1305_init_push(&push_, reinterpret_cast<unsigned char*>(pushHeader_.data()),
                                                    reinterpret_cast<const unsigned char*>(pushKey.constData()));
    synapsys::crypto::wipeOwned(pushKey);

    // SK and K_auth are of no further use here.
    synapsys::crypto::wipeOwned(sk_);
    synapsys::crypto::wipeOwned(authKey_);
    status_ = Status::Open;
    return true;
}

bool SyncPeer::push(SyncCrypto::Kind kind, const QByteArray& plaintext) {
    if (status_ != Status::Open || finishing_ || plaintext.size() > SyncCrypto::kMaxPlainBytes
        || !SyncCrypto::isKind(static_cast<int>(kind)))
        return false;

    QByteArray bytes(1, static_cast<char>(kind));
    bytes += plaintext;
    appendRecord(outBuffer_, 'E', bytes);
    synapsys::crypto::wipeOwned(bytes);
    ++pushed_;
    return true;
}

void SyncPeer::finish() {
    if (status_ != Status::Open || finishing_) return;

    QJsonObject end;
    end["entries"] = static_cast<double>(pushed_);
    appendRecord(outBuffer_, 'F', QJsonDocument(end).toJson(QJsonDocument::Compact));
    finishing_ = true;
}

bool SyncPeer::hasPending() const {
    return (status_ == Status::Open || status_ == Status::Finished) && !pushEnded_ && !outBuffer_.isEmpty();
}

QByteArray SyncPeer::next() {
    if (!hasPending()) return {};

    // As much of the record stream as fits; the message that takes its end is the final one.
    const bool first = !pushStarted_;
    const int capacity = kMaxPayloadBytes - kStreamABytes - (first ? kStreamHeaderBytes : 0);
    const int take = qMin(capacity, static_cast<int>(outBuffer_.size()));
    QByteArray chunk = outBuffer_.left(take);
    QByteArray rest = outBuffer_.mid(take);
    synapsys::crypto::wipeOwned(outBuffer_);
    outBuffer_ = rest;
    const bool last = finishing_ && outBuffer_.isEmpty();

    QByteArray out;
    if (first) out = pushHeader_;
    const int offset = static_cast<int>(out.size());
    out.resize(offset + chunk.size() + kStreamABytes);
    unsigned long long cipherLen = 0;
    crypto_secretstream_xchacha20poly1305_push(
        &push_, reinterpret_cast<unsigned char*>(out.data() + offset), &cipherLen,
        reinterpret_cast<const unsigned char*>(chunk.constData()), static_cast<unsigned long long>(chunk.size()),
        nullptr, 0,
        last ? crypto_secretstream_xchacha20poly1305_TAG_FINAL : crypto_secretstream_xchacha20poly1305_TAG_MESSAGE);
    out.resize(offset + static_cast<int>(cipherLen));
    synapsys::crypto::wipeOwned(chunk);
    pushStarted_ = true;

    if (last) {
        pushEnded_ = true;
        sodium_memzero(&push_, sizeof(push_));
        updateStatus();
    }
    return out;
}

SyncPeer::Status SyncPeer::consume(const QByteArray& payload) {
    if (status_ == Status::Failed) return status_;
    if (status_ == Status::Handshake) return fail(QStringLiteral("stream before the handshake"));
    if (pullEnded_) return fail(QStringLiteral("data after the end"));
    if (payload.size() > kMaxPayloadBytes) return fail(QStringLiteral("payload too large"));

    // The first payload opens the peer's stream.
    int offset = 0;
    if (!pullStarted_) {
        if (payload.size() < kStreamHeaderBytes) return fail(QStringLiteral("no stream header"));
        if (crypto_secretstream_xchacha20poly1305_init_pull(
                &pull_, reinterpret_cast<const unsigned char*>(payload.constData()),
                reinterpret_cast<const unsigned char*>(pullKey_.constData())) != 0)
            return fail(QStringLiteral("bad stream header"));
        synapsys::crypto::wipeOwned(pullKey_);
        offset = kStreamHeaderBytes;
    }

    const int cipherLen = static_cast<int>(payload.size()) - offset;
    if (cipherLen < kStreamABytes) return fail(QStringLiteral("payload too short"));
    QByteArray plain(cipherLen - kStreamABytes, 0);
    unsigned long long plainLen = 0;
    unsigned char tag = 0;
    if (crypto_secretstream_xchacha20poly1305_pull(
            &pull_, reinterpret_cast<unsigned char*>(plain.data()), &plainLen, &tag,
            reinterpret_cast<const unsigned char*>(payload.constData() + offset),
            static_cast<unsigned long long>(cipherLen), nullptr, 0) != 0) {
        synapsys::crypto::wipeOwned(plain);
        return fail(QStringLiteral("payload does not open (tampered, replayed, reordered or another key)"));
    }
    plain.resize(static_cast<int>(plainLen));
    pullStarted_ = true;

    const bool lastMessage = tag == crypto_secretstream_xchacha20poly1305_TAG_FINAL;
    if (!lastMessage && tag != crypto_secretstream_xchacha20poly1305_TAG_MESSAGE) {
        synapsys::crypto::wipeOwned(plain);
        return fail(QStringLiteral("unexpected stream tag"));
    }

    inBuffer_ += plain;
    synapsys::crypto::wipeOwned(plain);
    if (!takeRecords(lastMessage)) return status_;

    updateStatus();
    return status_;
}

bool SyncPeer::takeRecords(bool lastMessage) {
    int pos = 0;
    bool ended = false;
    while (inBuffer_.size() - pos >= kRecordHeaderBytes) {
        if (ended) {
            fail(QStringLiteral("records after the end"));
            return false;
        }

        // Its length is checked before the rest of it has come.
        const char type = inBuffer_.at(pos);
        quint32 length = 0;
        memcpy(&length, inBuffer_.constData() + pos + 1, sizeof(length));
        length = qFromBigEndian(length);
        const quint32 limit = type == 'E' ? static_cast<quint32>(SyncCrypto::kMaxPlainBytes) + 1
                            : type == 'F' ? static_cast<quint32>(kMaxEndRecordBytes) : 0;
        if (limit == 0) {
            fail(QStringLiteral("unknown record"));
            return false;
        }
        if (length > limit) {
            fail(QStringLiteral("record too large"));
            return false;
        }
        if (static_cast<quint32>(inBuffer_.size() - pos - kRecordHeaderBytes) < length) break;

        const QByteArray bytes = QByteArray::fromRawData(inBuffer_.constData() + pos + kRecordHeaderBytes,
                                                         static_cast<int>(length));
        pos += kRecordHeaderBytes + static_cast<int>(length);

        if (type == 'E') {
            if (bytes.isEmpty() || !SyncCrypto::isKind(static_cast<unsigned char>(bytes.at(0)))) {
                fail(QStringLiteral("bad entry record"));
                return false;
            }
            entries_.append({ static_cast<SyncCrypto::Kind>(static_cast<unsigned char>(bytes.at(0))), bytes.mid(1) });
            ++received_;
            continue;
        }

        // 'F': as many entries as came.
        const QJsonObject end = QJsonDocument::fromJson(QByteArray(bytes)).object();
        const std::optional<quint64> count = strictInteger(end.value("entries"), 0, SyncEntry::kMaxCounter);
        if (!count || *count != static_cast<quint64>(received_)) {
            fail(QStringLiteral("bad end record"));
            return false;
        }
        ended = true;
    }

    // What is left waits for the next message (wiped as it moves).
    QByteArray rest = inBuffer_.mid(pos);
    synapsys::crypto::wipeOwned(inBuffer_);
    inBuffer_ = rest;

    if (ended && (!lastMessage || !inBuffer_.isEmpty())) {
        fail(ended && !lastMessage ? QStringLiteral("end before the final message") : QStringLiteral("records after the end"));
        return false;
    }
    if (lastMessage && !ended) {
        fail(QStringLiteral("final message without an end record"));
        return false;
    }
    if (ended) pullEnded_ = true;
    return true;
}

QList<SyncPeer::Entry> SyncPeer::takeEntries() {
    QList<Entry> out;
    out.swap(entries_);
    return out;
}

void SyncPeer::updateStatus() {
    if (status_ == Status::Open && pushEnded_ && pullEnded_) status_ = Status::Finished;
}

} // namespace synapsys::network
