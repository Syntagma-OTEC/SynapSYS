#include "SealedFiles.h"
#include "KeyRing.h"
#include "src/crypto/SecretWipe.h"
#include "src/platform/DevicePrivateFile.h"

#include <sodium.h>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QMutexLocker>
#include <QRecursiveMutex>
#include <QScopeGuard>
#include <functional>
#include <stdexcept>

namespace synapsys::network {

namespace {
    QByteArray b64(const QJsonObject& obj, const char* key) {
        return QByteArray::fromBase64(obj[QLatin1String(key)].toString().toLatin1());
    }

    QString toB64(const QByteArray& raw) {
        return QString::fromLatin1(raw.toBase64());
    }
}

QJsonObject SealedFiles::seal(const QByteArray& key, const QByteArray& plaintext) {
    // A key a rotation replaced seals under the key that replaced it, and the
    // envelope says which.
    QByteArray sealing = KeyRing::sealingKey(key);
    QJsonObject envelope = sealRaw(sealing, plaintext);
    envelope["kid"] = KeyRing::keyId(sealing);
    synapsys::crypto::wipeOwned(sealing);
    return envelope;
}

QJsonObject SealedFiles::sealRaw(const QByteArray& key, const QByteArray& plaintext) {
    if (key.size() != crypto_secretbox_KEYBYTES)
        throw std::runtime_error("Seal attempted with a key of the wrong size");

    QByteArray nonce(crypto_secretbox_NONCEBYTES, 0);
    randombytes_buf(nonce.data(), static_cast<size_t>(nonce.size()));

    QByteArray cipher(plaintext.size() + crypto_secretbox_MACBYTES, 0);
    crypto_secretbox_easy(
        reinterpret_cast<unsigned char*>(cipher.data()),
        reinterpret_cast<const unsigned char*>(plaintext.constData()),
        static_cast<unsigned long long>(plaintext.size()),
        reinterpret_cast<const unsigned char*>(nonce.constData()),
        reinterpret_cast<const unsigned char*>(key.constData())
    );

    QJsonObject envelope;
    envelope["nonce"]  = toB64(nonce);
    envelope["cipher"] = toB64(cipher);
    return envelope;
}

QByteArray SealedFiles::open(const QByteArray& key, const QJsonObject& envelope) {
    if (envelope.value("format").toInt(kSealedFormat) > kSealedFormat) throw NewerFormat();

    // Under the key it names, when that is held and is not the one given.
    const QString kid = envelope.value("kid").toString();
    if (!kid.isEmpty() && kid != KeyRing::keyId(key)) {
        QByteArray held = KeyRing::heldKey(kid);
        if (!held.isEmpty()) {
            const auto wipeHeld = qScopeGuard([&held] { synapsys::crypto::wipeOwned(held); });
            return openRaw(held, envelope);
        }
    }

    // From before key ids: under the key given, or one a rotation replaced.
    if (kid.isEmpty()) {
        try {
            return openRaw(key, envelope);
        } catch (const std::exception&) {
            QList<QByteArray> keys = KeyRing::heldKeys();
            const auto wipeKeys = qScopeGuard([&keys] { synapsys::crypto::wipeOwned(keys); });
            for (const QByteArray& other : std::as_const(keys)) {
                if (other == key) continue;
                try {
                    return openRaw(other, envelope);
                } catch (const std::exception&) {
                }
            }
            throw;
        }
    }

    return openRaw(key, envelope);
}

QByteArray SealedFiles::openRaw(const QByteArray& key, const QJsonObject& envelope) {
    if (key.size() != crypto_secretbox_KEYBYTES)
        throw std::runtime_error("Open attempted with a key of the wrong size");

    const QByteArray nonce  = b64(envelope, "nonce");
    const QByteArray cipher = b64(envelope, "cipher");

    if (nonce.size() != crypto_secretbox_NONCEBYTES)
        throw std::runtime_error("Corrupted sealed file (bad nonce)");
    if (cipher.size() < crypto_secretbox_MACBYTES)
        throw std::runtime_error("Corrupted sealed file (bad ciphertext size)");

    QByteArray plain(cipher.size() - crypto_secretbox_MACBYTES, 0);
    if (crypto_secretbox_open_easy(
            reinterpret_cast<unsigned char*>(plain.data()),
            reinterpret_cast<const unsigned char*>(cipher.constData()),
            static_cast<unsigned long long>(cipher.size()),
            reinterpret_cast<const unsigned char*>(nonce.constData()),
            reinterpret_cast<const unsigned char*>(key.constData())
        ) != 0) {
        throw std::runtime_error("Failed to open sealed file - wrong key or corrupted file");
    }
    return plain;
}

QJsonObject SealedFiles::readJson(const QString& path) {
    return synapsys::utils::DevicePrivateFile::read(path).object();
}

QJsonDocument SealedFiles::readSealed(const QString& path, const QByteArray& key) {
    if (!QFile::exists(path)) return {};
    try {
        const QJsonObject envelope = readJson(path);
        if (!envelope.contains("cipher")) throw std::runtime_error("Not a sealed file: " + path.toStdString());
        QByteArray plain = open(key, envelope);
        const QJsonDocument json = QJsonDocument::fromJson(plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        if (json.isNull()) throw std::runtime_error("Sealed file holds no JSON: " + path.toStdString());
        synapsys::utils::DevicePrivateFile::release(path);
        return json;
    } catch (const std::exception&) {
        synapsys::utils::DevicePrivateFile::hold(path);
        throw;
    }
}

void SealedFiles::writeSealed(const QString& path, const QByteArray& key, const QJsonDocument& json) {
    QByteArray plain = json.toJson(QJsonDocument::Compact);
    const QJsonObject envelope = seal(key, plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
    writeJsonAtomically(path, envelope);
}

void SealedFiles::writeJsonAtomically(const QString& path, const QJsonObject& obj) {
    const QMutexLocker locked(&fileLock(path));
    if (!synapsys::utils::DevicePrivateFile::write(path, QJsonDocument(obj)))
        throw std::runtime_error("Failed to write: " + path.toStdString());
}

QRecursiveMutex& SealedFiles::fileLock(const QString& path) {
    // A fixed set, so nothing grows with the files written; two files that
    // share one only wait for each other.
    static QRecursiveMutex locks[64];
    return locks[qHash(path) % 64];
}

bool SealedFiles::removeFile(const QString& path) {
    const QMutexLocker locked(&fileLock(path));
    return QFile::remove(path);
}

namespace {
    /** @brief Deepest a sealed file's JSON is walked for envelopes; the stores nest a level or two. */
    constexpr int kMaxResealDepth = 16;

    /** @brief What a walk did: an object not the leaf's (Pass), nothing, a change, or a failure that ends it. */
    enum class Step { Pass, Same, Changed, Failed };

    /** @brief Hands every object of @p value to @p leaf, outside in, and keeps what it changed; deeper than kMaxResealDepth is @p tooDeep. */
    Step walkJson(QJsonValue& value, int depth, Step tooDeep, const std::function<Step(QJsonObject&)>& leaf) {
        if (depth > kMaxResealDepth) return tooDeep;

        Step all = Step::Same;
        auto visit = [&](QJsonValue& child) {
            const Step step = walkJson(child, depth + 1, tooDeep, leaf);
            if (step == Step::Changed) all = Step::Changed;
            return step != Step::Failed;
        };

        if (value.isObject()) {
            QJsonObject obj = value.toObject();
            const Step here = leaf(obj);
            if (here != Step::Pass) {
                if (here == Step::Changed) value = obj;
                return here;
            }

            for (auto it = obj.begin(); it != obj.end(); ++it) {
                QJsonValue child = it.value();
                if (!visit(child)) return Step::Failed;
                it.value() = child;
            }
            if (all == Step::Changed) value = obj;
            return all;
        }

        if (value.isArray()) {
            QJsonArray arr = value.toArray();
            for (qsizetype i = 0; i < arr.size(); ++i) {
                QJsonValue child = arr.at(i);
                if (!visit(child)) return Step::Failed;
                arr.replace(i, child);
            }
            if (all == Step::Changed) value = arr;
        }
        return all;
    }

    bool isEnvelope(const QJsonObject& obj) {
        return obj.value("nonce").isString() && obj.value("cipher").isString();
    }
}

std::optional<QJsonObject> SealedFiles::openedCopy(const QString& path, const QByteArray& key) {
    QJsonObject file;
    {
        const QMutexLocker locked(&fileLock(path));
        const QJsonDocument doc = synapsys::utils::DevicePrivateFile::read(path);
        if (!doc.isObject()) return std::nullopt;
        file = doc.object();
    }

    // Every envelope opened in place; one that does not open makes the whole
    // copy useless, so none is made.
    QJsonValue root(file);
    const Step done = walkJson(root, 0, Step::Failed, [&](QJsonObject& obj) {
        if (!isEnvelope(obj)) return Step::Pass;
        QByteArray plain;
        try {
            plain = open(key, obj);
        } catch (const std::exception&) {
            return Step::Failed;
        }
        // What the store keeps beside the seal ("v" and the like) stays.
        obj.remove(QStringLiteral("nonce"));
        obj.remove(QStringLiteral("cipher"));
        obj.remove(QStringLiteral("kid"));
        obj["$plain"] = toB64(plain);
        synapsys::crypto::wipeOwned(plain);
        return Step::Changed;
    });
    if (done == Step::Failed) return std::nullopt;
    return root.toObject();
}

std::optional<QJsonObject> SealedFiles::sealedCopy(const QJsonObject& opened, const QByteArray& key) {
    QJsonValue root(opened);
    const Step done = walkJson(root, 0, Step::Failed, [&](QJsonObject& obj) {
        if (!obj.contains("$plain")) return Step::Pass;
        const QJsonValue b64 = obj.take(QStringLiteral("$plain"));
        if (!b64.isString() || obj.contains("nonce") || obj.contains("cipher")) return Step::Failed;
        auto decoded = QByteArray::fromBase64Encoding(b64.toString().toLatin1(),
                                                      QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded) return Step::Failed;
        const QJsonObject sealed = seal(key, *decoded);
        synapsys::crypto::wipeOwned(*decoded);
        for (auto it = sealed.begin(); it != sealed.end(); ++it) obj.insert(it.key(), it.value());
        return Step::Changed;
    });
    if (done == Step::Failed) return std::nullopt;
    return root.toObject();
}

SealedFiles::Resealed SealedFiles::resealFile(const QString& path, const QByteArray& currentKey,
                                            const QList<QByteArray>& oldKeys)
{
    Resealed result;
    const QString current = KeyRing::keyId(currentKey);
    if (current.isEmpty() || oldKeys.isEmpty()) return result;

    QHash<QString, int> oldById;
    for (int i = 0; i < oldKeys.size(); ++i) oldById.insert(KeyRing::keyId(oldKeys.at(i)), i);

    // Read, sealed and written under the lock every write takes: a store
    // writing meanwhile writes before or after, never in between.
    const QMutexLocker locked(&fileLock(path));
    const QJsonObject file = readJson(path);
    if (file.isEmpty()) return result;

    // Sealed again under the current key: an envelope it names, or one from
    // before key ids that an old key opens. One under another key (a
    // notebook's, another account's) is not this rotation's, and stays.
    auto resealEnvelope = [&](const QJsonObject& envelope, QJsonObject& out) -> bool {
        const QString kid = envelope.value("kid").toString();
        if (kid == current) return false;

        QList<int> tries;
        if (kid.isEmpty()) {
            for (int i = 0; i < oldKeys.size(); ++i) tries << i;
        } else if (oldById.contains(kid)) {
            tries << oldById.value(kid);
        } else {
            return false;
        }

        for (int i : std::as_const(tries)) {
            QByteArray plain;
            try {
                plain = openRaw(oldKeys.at(i), envelope);
            } catch (const std::exception&) {
                continue;
            }

            const QJsonObject sealed = sealRaw(currentKey, plain);
            synapsys::crypto::wipeOwned(plain);
            out = envelope;
            out["nonce"]  = sealed["nonce"];
            out["cipher"] = sealed["cipher"];
            out["kid"]    = current;
            ++result.resealed;
            return true;
        }

        // It names an old key, and that key does not open it: damaged, and as
        // unreadable after the rotation as before.
        if (!kid.isEmpty()) ++result.unreadable;
        return false;
    };

    QJsonValue root(file);
    const Step done = walkJson(root, 0, Step::Same, [&](QJsonObject& obj) {
        if (!isEnvelope(obj)) return Step::Pass;
        QJsonObject out;
        if (!resealEnvelope(obj, out)) return Step::Same;
        obj = out;
        return Step::Changed;
    });
    if (done == Step::Changed) writeJsonAtomically(path, root.toObject());
    return result;
}

}
