/**
 * @file PeerRef.cpp
 * @brief The hashing half of PeerRef.h, kept here so the header needs no sodium.
 * @author SashexSRB
 */
#include "PeerRef.h"

#include <sodium.h>

namespace synapsys::network {

QString PeerRef::key(const QByteArray& homeKey) const {
    return peer::keyOf(*this, homeKey);
}

namespace peer {

QString tagOfServerKey(const QByteArray& serverKey) {
    if (serverKey.size() != int(crypto_sign_PUBLICKEYBYTES)) return {};
    static const QByteArray domain("synapsys-vault-server-v1", 25);
    unsigned char out[16];
    crypto_generichash_state state;
    crypto_generichash_init(&state, nullptr, 0, sizeof(out));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(domain.constData()),
                              static_cast<unsigned long long>(domain.size()));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(serverKey.constData()),
                              static_cast<unsigned long long>(serverKey.size()));
    crypto_generichash_final(&state, out, sizeof(out));
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(out), sizeof(out)).toHex());
}

QString fingerprintOf(const QByteArray& serverKey) {
    if (serverKey.size() != int(crypto_sign_PUBLICKEYBYTES)) return {};
    unsigned char hash[32];
    crypto_generichash(hash, sizeof(hash), reinterpret_cast<const unsigned char*>(serverKey.constData()),
                       static_cast<unsigned long long>(serverKey.size()), nullptr, 0);
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(hash), sizeof(hash)).toHex());
}

quint64 numericId(const QString& key) {
    if (model::ids::isUserId(key)) return key.toULongLong();
    if (!isRemote(key)) return 0;
    const QByteArray bytes = key.toLatin1();
    unsigned char hash[8];
    crypto_generichash(hash, sizeof(hash), reinterpret_cast<const unsigned char*>(bytes.constData()),
                       static_cast<unsigned long long>(bytes.size()), nullptr, 0);
    quint64 n = 0;
    for (unsigned char b : hash) n = (n << 8) | b;
    return (n & ~(quint64(1) << 63)) | (quint64(1) << 63);
}

QString parkedFileId(const QString& fingerprint, const QString& fileId) {
    const QByteArray fp = QByteArray::fromHex(normalFingerprint(fingerprint).toLatin1());
    if (fp.size() != 32 || !model::ids::isHexId(fileId)) return {};
    const QByteArray id = QByteArray::fromHex(fileId.toLatin1());

    static const QByteArray domain("SynapSYS/plexus/file/v1");
    unsigned char out[16];
    crypto_generichash_state state;
    crypto_generichash_init(&state, nullptr, 0, sizeof(out));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(domain.constData()),
                              static_cast<unsigned long long>(domain.size()));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(fp.constData()),
                              static_cast<unsigned long long>(fp.size()));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(id.constData()),
                              static_cast<unsigned long long>(id.size()));
    crypto_generichash_final(&state, out, sizeof(out));
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(out), sizeof(out)).toHex());
}

QString unansweredKey(const QString& tag, const QString& name) {
    if (!model::ids::isTag(tag) || name.isEmpty() || name.size() > 64) return {};
    const QByteArray bytes = QByteArray("synapsys-unanswered-v1") + '\0' + tag.toLatin1() + '\0' + name.toLower().toUtf8();
    unsigned char hash[8];
    crypto_generichash(hash, sizeof(hash), reinterpret_cast<const unsigned char*>(bytes.constData()),
                       static_cast<unsigned long long>(bytes.size()), nullptr, 0);
    quint64 n = 0;
    for (unsigned char b : hash) n = (n << 8) | b;
    return remoteKey(tag, QString::number(n | (quint64(1) << 63)));
}

}

}
