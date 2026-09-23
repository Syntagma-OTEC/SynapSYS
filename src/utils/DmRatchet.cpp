#include "DmRatchet.h"

#include <sodium.h>

#include <QJsonArray>
#include <QJsonObject>

#include <stdexcept>

namespace synapsys::crypto {

namespace {
    QByteArray b64(const QByteArray& raw) { return raw.toBase64(); }
    QByteArray unb64(const QString& s)    { return QByteArray::fromBase64(s.toLatin1()); }
}

void DmRatchet::kdfRootKey(const QByteArray& rootKey, const QByteArray& dhOutput,
                            QByteArray& outRootKey, QByteArray& outChainKey) {
    // Root key as HKDF salt, DH output as keying material - the standard
    // construction. Salting with the previous root is what chains the DH steps
    // together, so recovering one of them does not unravel the rest.
    QByteArray prk(crypto_kdf_hkdf_sha256_KEYBYTES, 0);
    crypto_kdf_hkdf_sha256_extract(
        reinterpret_cast<unsigned char*>(prk.data()),
        reinterpret_cast<const unsigned char*>(rootKey.constData()), rootKey.size(),
        reinterpret_cast<const unsigned char*>(dhOutput.constData()), dhOutput.size()
    );

    QByteArray out(64, 0);
    const char info[] = "SynapSYS-DR-Root-v1";
    crypto_kdf_hkdf_sha256_expand(
        reinterpret_cast<unsigned char*>(out.data()), out.size(),
        info, sizeof(info) - 1,
        reinterpret_cast<const unsigned char*>(prk.constData())
    );
    sodium_memzero(prk.data(), prk.size());

    outRootKey  = out.left(32);
    outChainKey = out.mid(32, 32);
    sodium_memzero(out.data(), out.size());
}

void DmRatchet::kdfChainKey(const QByteArray& chainKey,
                             QByteArray& outNextChainKey, QByteArray& outMessageKey) {
    // Two HMACs under the same chain key with different constants. One-way, so
    // holding the successor tells you nothing about the key that produced it -
    // which is the forward secrecy the whole design exists for.
    const unsigned char messageConstant = 0x01;
    const unsigned char chainConstant   = 0x02;

    outMessageKey.resize(crypto_auth_hmacsha256_BYTES);
    crypto_auth_hmacsha256(
        reinterpret_cast<unsigned char*>(outMessageKey.data()),
        &messageConstant, 1,
        reinterpret_cast<const unsigned char*>(chainKey.constData())
    );

    outNextChainKey.resize(crypto_auth_hmacsha256_BYTES);
    crypto_auth_hmacsha256(
        reinterpret_cast<unsigned char*>(outNextChainKey.data()),
        &chainConstant, 1,
        reinterpret_cast<const unsigned char*>(chainKey.constData())
    );
}

QByteArray DmRatchet::dh(const QByteArray& privateKey, const QByteArray& publicKey) {
    if (privateKey.size() != crypto_scalarmult_SCALARBYTES ||
        publicKey.size()  != crypto_scalarmult_BYTES)
        throw std::runtime_error("DmRatchet: ratchet key of the wrong length");

    QByteArray shared(crypto_scalarmult_BYTES, 0);
    if (crypto_scalarmult(
            reinterpret_cast<unsigned char*>(shared.data()),
            reinterpret_cast<const unsigned char*>(privateKey.constData()),
            reinterpret_cast<const unsigned char*>(publicKey.constData())) != 0) {
        // A low-order public key. Rejected rather than used, or the shared
        // secret would be a constant the peer chose.
        throw std::runtime_error("DmRatchet: unusable ratchet public key");
    }
    return shared;
}

DmRatchet::State DmRatchet::initiator(const QByteArray& x3dhSecret, const QByteArray& peerSpkPublicKey) {
    if (x3dhSecret.size() != 32)
        throw std::runtime_error("DmRatchet: X3DH secret must be 32 bytes");

    State state;
    state.rootKey          = x3dhSecret;
    state.receivePublicKey = peerSpkPublicKey;

    state.sendPrivateKey.resize(crypto_scalarmult_SCALARBYTES);
    state.sendPublicKey.resize(crypto_scalarmult_BYTES);
    crypto_box_keypair(
        reinterpret_cast<unsigned char*>(state.sendPublicKey.data()),
        reinterpret_cast<unsigned char*>(state.sendPrivateKey.data())
    );

    kdfRootKey(state.rootKey, dh(state.sendPrivateKey, state.receivePublicKey),
               state.rootKey, state.sendChainKey);

    return state;
}

DmRatchet::State DmRatchet::responder(const QByteArray& x3dhSecret, const QByteArray& ownSpkPrivateKey) {
    if (x3dhSecret.size() != 32)
        throw std::runtime_error("DmRatchet: X3DH secret must be 32 bytes");
    if (ownSpkPrivateKey.size() != crypto_scalarmult_SCALARBYTES)
        throw std::runtime_error("DmRatchet: signed prekey of the wrong length");

    State state;
    state.rootKey        = x3dhSecret;
    state.sendPrivateKey = ownSpkPrivateKey;

    state.sendPublicKey.resize(crypto_scalarmult_BYTES);
    crypto_scalarmult_base(
        reinterpret_cast<unsigned char*>(state.sendPublicKey.data()),
        reinterpret_cast<const unsigned char*>(ownSpkPrivateKey.constData())
    );

    // No chains yet, and deliberately so. The responder cannot derive one until
    // the initiator's first message tells it which ratchet key to mix in.
    return state;
}

QByteArray DmRatchet::nextSendingKey(State& state, Header& outHeader) {
    if (state.sendChainKey.isEmpty())
        throw std::runtime_error("DmRatchet: nothing to send with yet - no message has been received");

    QByteArray messageKey;
    kdfChainKey(state.sendChainKey, state.sendChainKey, messageKey);

    outHeader.ratchetPublicKey     = state.sendPublicKey;
    outHeader.previousChainLength  = state.previousSendCount;
    outHeader.messageNumber        = state.sendCount;

    ++state.sendCount;
    return messageKey;
}

QString DmRatchet::skippedKeyFor(const QByteArray& ratchetPublicKey, quint32 messageNumber) {
    return QString::fromLatin1(b64(ratchetPublicKey)) + QLatin1Char('|') + QString::number(messageNumber);
}

void DmRatchet::skipMessageKeys(State& state, quint32 until) {
    if (state.receiveChainKey.isEmpty()) return;

    if (static_cast<qint64>(until) - static_cast<qint64>(state.receiveCount) > kMaxSkip)
        throw std::runtime_error("DmRatchet: header skips too many messages");

    while (state.receiveCount < until) {
        if (state.skipped.size() >= kMaxSkippedKeys)
            throw std::runtime_error("DmRatchet: too many undelivered message keys held");

        QByteArray messageKey;
        kdfChainKey(state.receiveChainKey, state.receiveChainKey, messageKey);
        state.skipped.insert(skippedKeyFor(state.receivePublicKey, state.receiveCount), messageKey);
        ++state.receiveCount;
    }
}

void DmRatchet::stepDhRatchet(State& state, const Header& header) {
    state.previousSendCount = state.sendCount;
    state.sendCount         = 0;
    state.receiveCount      = 0;
    state.receivePublicKey  = header.ratchetPublicKey;

    // Receiving chain from our current key against theirs, then a brand new key
    // pair for the sending chain. Both steps advance the root key, so the two
    // chains of one turn are unrelated to each other and to every earlier turn.
    kdfRootKey(state.rootKey, dh(state.sendPrivateKey, state.receivePublicKey),
               state.rootKey, state.receiveChainKey);

    crypto_box_keypair(
        reinterpret_cast<unsigned char*>(state.sendPublicKey.data()),
        reinterpret_cast<unsigned char*>(state.sendPrivateKey.data())
    );

    kdfRootKey(state.rootKey, dh(state.sendPrivateKey, state.receivePublicKey),
               state.rootKey, state.sendChainKey);
}

QByteArray DmRatchet::receivingKey(State& state, const Header& header) {
    const QString skippedKey = skippedKeyFor(header.ratchetPublicKey, header.messageNumber);
    if (const auto it = state.skipped.constFind(skippedKey); it != state.skipped.constEnd())
        return it.value();   // removed by consumeSkipped, once it has actually decrypted

    if (header.ratchetPublicKey != state.receivePublicKey) {
        // The peer has ratcheted. Finish their previous chain first, so
        // anything still in flight from it can still be read afterwards.
        skipMessageKeys(state, header.previousChainLength);
        stepDhRatchet(state, header);
    }

    skipMessageKeys(state, header.messageNumber);

    QByteArray messageKey;
    kdfChainKey(state.receiveChainKey, state.receiveChainKey, messageKey);
    ++state.receiveCount;
    return messageKey;
}

void DmRatchet::consumeSkipped(State& state, const Header& header) {
    state.skipped.remove(skippedKeyFor(header.ratchetPublicKey, header.messageNumber));
}

QJsonObject DmRatchet::toJson(const State& state) {
    QJsonObject obj;
    obj["rootKey"]           = QString::fromLatin1(b64(state.rootKey));
    obj["sendPrivateKey"]    = QString::fromLatin1(b64(state.sendPrivateKey));
    obj["sendPublicKey"]     = QString::fromLatin1(b64(state.sendPublicKey));
    obj["receivePublicKey"]  = QString::fromLatin1(b64(state.receivePublicKey));
    obj["sendChainKey"]      = QString::fromLatin1(b64(state.sendChainKey));
    obj["receiveChainKey"]   = QString::fromLatin1(b64(state.receiveChainKey));
    obj["sendCount"]         = QString::number(state.sendCount);
    obj["receiveCount"]      = QString::number(state.receiveCount);
    obj["previousSendCount"] = QString::number(state.previousSendCount);

    QJsonArray skipped;
    for (auto it = state.skipped.constBegin(); it != state.skipped.constEnd(); ++it) {
        QJsonObject entry;
        entry["id"]  = it.key();
        entry["key"] = QString::fromLatin1(b64(it.value()));
        skipped.append(entry);
    }
    obj["skipped"] = skipped;

    return obj;
}

DmRatchet::State DmRatchet::fromJson(const QJsonObject& obj) {
    State state;
    state.rootKey           = unb64(obj["rootKey"].toString());
    state.sendPrivateKey    = unb64(obj["sendPrivateKey"].toString());
    state.sendPublicKey     = unb64(obj["sendPublicKey"].toString());
    state.receivePublicKey  = unb64(obj["receivePublicKey"].toString());
    state.sendChainKey      = unb64(obj["sendChainKey"].toString());
    state.receiveChainKey   = unb64(obj["receiveChainKey"].toString());
    state.sendCount         = obj["sendCount"].toString().toUInt();
    state.receiveCount      = obj["receiveCount"].toString().toUInt();
    state.previousSendCount = obj["previousSendCount"].toString().toUInt();

    for (const QJsonValue& v : obj["skipped"].toArray()) {
        const QJsonObject entry = v.toObject();
        state.skipped.insert(entry["id"].toString(), unb64(entry["key"].toString()));
    }

    return state;
}

} // namespace synapsys::crypto
