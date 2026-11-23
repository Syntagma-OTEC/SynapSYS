#include "GifFavorites.h"

#include "src/vault/LocalVault.h"
#include "src/platform/AppPaths.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <sodium.h>

namespace synapsys::network {

namespace {
    QString indexPath(const QString& dir) { return dir + QStringLiteral("/index.json"); }
    QString filePath(const QString& dir, const QString& hash) { return dir + QLatin1Char('/') + hash + QStringLiteral(".json"); }
}

GifFavorites& GifFavorites::instance() {
    static GifFavorites favorites;
    return favorites;
}

QString GifFavorites::dirFor(const QString& accountId) {
    return LocalVault::accountFolder(QStringLiteral("gifs"), accountId);
}

QString GifFavorites::hashOf(const QByteArray& file) {
    return QString::fromLatin1(QCryptographicHash::hash(file, QCryptographicHash::Sha256).toHex());
}

void GifFavorites::open(const QString& accountId, const QByteArray& masterKey) {
    // The folder is named after the id: only one shaped like an account id.
    if (!LocalVault::isAccountId(accountId) || masterKey.isEmpty()) return;
    if (accountId == accountId_ && masterKey == masterKey_) return;

    close();
    accountId_ = accountId;
    masterKey_ = masterKey;

    const QJsonObject sealed = LocalVault::readJson(indexPath(dirFor(accountId_)));
    if (!sealed.isEmpty()) {
        try {
            const QJsonArray list = QJsonDocument::fromJson(LocalVault::open(masterKey_, sealed)).array();
            for (const QJsonValue& v : list) {
                const QJsonObject o = v.toObject();
                Entry e;
                e.hash = o["hash"].toString();
                e.name = o["name"].toString();
                e.size = QSize(o["width"].toInt(), o["height"].toInt());
                e.addedMs = o["added"].toInteger();
                e.source = o["source"].toString();
                if (e.hash.size() == 64) entries_.append(e);
            }
        } catch (const std::exception& ex) {
            // Sealed under another key: a reset vault. Nothing here can be read.
            qWarning() << "GIF favourites could not be opened:" << ex.what();
        }
    }

    emit changed();
}

void GifFavorites::close() {
    if (!masterKey_.isEmpty()) sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_.clear();
    accountId_.clear();
    entries_.clear();
    files_.clear();
    emit changed();
}

void GifFavorites::replaceKey(const QByteArray& newKey) {
    if (!isOpen() || newKey.isEmpty()) return;

    sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_ = QByteArray(newKey.constData(), newKey.size());
}

bool GifFavorites::contains(const QString& hash) const {
    for (const Entry& e : entries_) if (e.hash == hash) return true;
    return false;
}

QString GifFavorites::hashForSource(const QString& source) const {
    if (source.isEmpty()) return {};
    for (const Entry& e : entries_) if (e.source == source) return e.hash;
    return {};
}

bool GifFavorites::add(const QByteArray& file, const QString& name, const QSize& size, const QString& source) {
    if (!isOpen() || !file.startsWith("GIF8") || file.size() > kMaxFileBytes) return false;

    const QString hash = hashOf(file);
    const QString dir = dirFor(accountId_);

    for (int i = 0; i < entries_.size(); ++i) {
        if (entries_[i].hash != hash) continue;
        Entry e = entries_.takeAt(i);
        e.addedMs = QDateTime::currentMSecsSinceEpoch();
        if (e.source.isEmpty()) e.source = source;
        entries_.prepend(e);
        saveIndex();
        emit changed();
        return true;
    }

    synapsys::utils::makePrivateDir(dir);
    LocalVault::writeJsonAtomically(filePath(dir, hash), LocalVault::seal(masterKey_, file));
    files_.insert(hash, new QByteArray(file), static_cast<int>(std::max<qsizetype>(1, file.size() / 1024)));
    entries_.prepend({ hash, name, size, QDateTime::currentMSecsSinceEpoch(), source });

    while (entries_.size() > kMaxEntries) {
        const Entry dropped = entries_.takeLast();
        LocalVault::removeFile(filePath(dir, dropped.hash));
        files_.remove(dropped.hash);
    }

    saveIndex();
    emit changed();
    return true;
}

void GifFavorites::remove(const QString& hash) {
    if (!isOpen()) return;

    const auto before = entries_.size();
    entries_.removeIf([&hash](const Entry& e) { return e.hash == hash; });
    if (entries_.size() == before) return;

    LocalVault::removeFile(filePath(dirFor(accountId_), hash));
    files_.remove(hash);
    saveIndex();
    emit changed();
}

QByteArray GifFavorites::file(const QString& hash) {
    if (!isOpen() || !contains(hash)) return {};
    if (QByteArray* cached = files_.object(hash)) return *cached;

    try {
        const QByteArray bytes = LocalVault::open(masterKey_, LocalVault::readJson(filePath(dirFor(accountId_), hash)));
        // What comes out has to be what went in.
        if (hashOf(bytes) != hash) return {};
        files_.insert(hash, new QByteArray(bytes), static_cast<int>(std::max<qsizetype>(1, bytes.size() / 1024)));
        return bytes;
    } catch (const std::exception&) {
        return {};
    }
}

void GifFavorites::saveIndex() {
    QJsonArray list;
    for (const Entry& e : entries_)
        list.append(QJsonObject{ {"hash", e.hash}, {"name", e.name}, {"width", e.size.width()},
                                 {"height", e.size.height()}, {"added", e.addedMs}, {"source", e.source} });

    const QString dir = dirFor(accountId_);
    synapsys::utils::makePrivateDir(dir);
    LocalVault::writeJsonAtomically(indexPath(dir),
        LocalVault::seal(masterKey_, QJsonDocument(list).toJson(QJsonDocument::Compact)));
}

}
