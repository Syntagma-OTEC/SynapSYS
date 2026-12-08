#include "KeyRing.h"
#include "src/crypto/SecretWipe.h"

#include <sodium.h>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>

namespace synapsys::network {

namespace {
    constexpr auto kKeyIdDomain = "SynapSYS/vault/key-id/v1";

    /** @brief The keys held, by id, and which replaced which; process-wide, as the stores and their writer threads are. */
    struct Ring {
        QMutex lock;
        QHash<QString, QByteArray> keys;     ///< Key id -> key.
        QHash<QString, QString> successor;   ///< Old key id -> id of the key that replaced it.
    };

    Ring& ring() {
        static Ring r;
        return r;
    }

    /** @brief The id of the key that, through any number of rotations, replaced @p kid; @p kid itself if none. */
    QString newestSuccessor(const Ring& r, QString kid) {
        // Each rotation points its old keys at the key it made, so a chain is
        // short; bounded all the same.
        for (int hops = 0; hops < KeyRing::kMaxOldKeys && r.successor.contains(kid); ++hops) kid = r.successor.value(kid);
        return kid;
    }
}

QByteArray KeyRing::heldKey(const QString& kid) {
    Ring& r = ring();
    const QMutexLocker locked(&r.lock);
    const auto it = r.keys.constFind(kid);
    return it == r.keys.constEnd() ? QByteArray() : QByteArray(it->constData(), it->size());
}

QList<QByteArray> KeyRing::heldKeys() {
    Ring& r = ring();
    const QMutexLocker locked(&r.lock);
    QList<QByteArray> out;
    for (const QByteArray& key : std::as_const(r.keys)) out.append(QByteArray(key.constData(), key.size()));
    return out;
}

QString KeyRing::keyId(const QByteArray& key) {
    if (key.size() != crypto_secretbox_KEYBYTES) return {};

    static const QByteArray domain(kKeyIdDomain);
    unsigned char out[8];
    crypto_generichash_state state;
    crypto_generichash_init(&state, nullptr, 0, sizeof(out));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(domain.constData()),
                              static_cast<unsigned long long>(domain.size()));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(key.constData()),
                              static_cast<unsigned long long>(key.size()));
    crypto_generichash_final(&state, out, sizeof(out));
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(out), sizeof(out)).toHex());
}

void KeyRing::holdKeys(const QByteArray& currentKey, const QList<QByteArray>& oldKeys) {
    const QString current = keyId(currentKey);
    if (current.isEmpty()) return;

    Ring& r = ring();
    const QMutexLocker locked(&r.lock);
    r.keys.insert(current, QByteArray(currentKey.constData(), currentKey.size()));
    QSet<QString> replaced;
    for (const QByteArray& old : oldKeys) {
        const QString kid = keyId(old);
        if (kid.isEmpty() || kid == current) continue;
        r.keys.insert(kid, QByteArray(old.constData(), old.size()));
        r.successor.insert(kid, current);
        replaced.insert(kid);
    }

    // Flat: what pointed at a key replaced now points at the key that
    // replaced it, so no chain grows with the rotations of a session.
    for (auto it = r.successor.begin(); it != r.successor.end(); ++it)
        if (replaced.contains(it.value())) it.value() = current;

    // Never a loop: the key held now is nobody's old key.
    r.successor.remove(current);
}

void KeyRing::dropKeys(const QList<QByteArray>& keys) {
    Ring& r = ring();
    const QMutexLocker locked(&r.lock);
    for (const QByteArray& key : keys) {
        const QString kid = keyId(key);
        if (auto it = r.keys.find(kid); it != r.keys.end()) {
            synapsys::crypto::wipeOwned(*it);
            r.keys.erase(it);
        }
        r.successor.remove(kid);
    }
}

bool KeyRing::isSucceededBy(const QByteArray& key, const QByteArray& newKey) {
    const QString kid = keyId(key);
    const QString newKid = keyId(newKey);
    if (kid.isEmpty() || newKid.isEmpty()) return false;
    if (kid == newKid) return true;

    Ring& r = ring();
    const QMutexLocker locked(&r.lock);
    return newestSuccessor(r, kid) == newKid;
}

void KeyRing::releaseOldKeys(const QByteArray& currentKey) {
    const QString current = keyId(currentKey);
    if (current.isEmpty()) return;

    Ring& r = ring();
    const QMutexLocker locked(&r.lock);
    for (auto it = r.keys.begin(); it != r.keys.end();) {
        if (it.key() != current && newestSuccessor(r, it.key()) == current) {
            synapsys::crypto::wipeOwned(*it);
            it = r.keys.erase(it);
        } else {
            ++it;
        }
    }
}

void KeyRing::forgetKeys() {
    Ring& r = ring();
    const QMutexLocker locked(&r.lock);
    for (QByteArray& key : r.keys) synapsys::crypto::wipeOwned(key);
    r.keys.clear();
    r.successor.clear();
}

QByteArray KeyRing::sealingKey(const QByteArray& key) {
    const QString kid = keyId(key);
    if (kid.isEmpty()) return key;

    Ring& r = ring();
    const QMutexLocker locked(&r.lock);
    const QString newest = newestSuccessor(r, kid);
    if (newest == kid) return key;

    const auto it = r.keys.constFind(newest);
    return it == r.keys.constEnd() ? key : QByteArray(it->constData(), it->size());
}

}
