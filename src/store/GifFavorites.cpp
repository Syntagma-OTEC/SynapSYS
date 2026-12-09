#include "GifFavorites.h"

#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"
#include "src/platform/AppPaths.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace synapsys::network {

namespace {
    QString indexPath(const QString& dir) { return dir + QStringLiteral("/index.json"); }
    QString filePath(const QString& dir, const QString& hash) { return dir + QLatin1Char('/') + hash + QStringLiteral(".json"); }
}

// Not a link file: its folder travels as LinkTransfer's Gif kind.
GifFavorites::GifFavorites() : SealedAccountStore({ &GifFavorites::pathFor, false }) {
    files_.setMaxCost(32 * 1024);
}

GifFavorites& GifFavorites::instance() {
    static GifFavorites favorites;
    return favorites;
}

namespace {
    const bool kSealed = SealedStores::add([]() -> SealedAccountStore& { return GifFavorites::instance(); });
}

QString GifFavorites::dirFor(const QString& accountId) {
    return AccountFiles::accountFolder(QStringLiteral("gifs"), accountId);
}

QString GifFavorites::pathFor(const QString& accountId) {
    const QString dir = dirFor(accountId);
    return dir.isEmpty() ? QString() : indexPath(dir);
}

QString GifFavorites::hashOf(const QByteArray& file) {
    return QString::fromLatin1(QCryptographicHash::hash(file, QCryptographicHash::Sha256).toHex());
}

void GifFavorites::readPlain(const QJsonDocument& file) {
    for (const QJsonValue& v : file.array()) {
        const QJsonObject o = v.toObject();
        Entry e;
        e.hash = o["hash"].toString();
        e.name = o["name"].toString();
        e.size = QSize(o["width"].toInt(), o["height"].toInt());
        e.addedMs = o["added"].toInteger();
        e.source = o["source"].toString();
        if (e.hash.size() == 64) entries_.append(e);
    }
    emit changed();
}

void GifFavorites::clearState() {
    entries_.clear();
    files_.clear();
    emit changed();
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
    if (!isOpen() || isReadOnly() || !file.startsWith("GIF8") || file.size() > kMaxFileBytes) return false;

    const QString hash = hashOf(file);
    const QString dir = dirFor(accountId_);

    for (int i = 0; i < entries_.size(); ++i) {
        if (entries_[i].hash != hash) continue;
        Entry e = entries_.takeAt(i);
        e.addedMs = QDateTime::currentMSecsSinceEpoch();
        if (e.source.isEmpty()) e.source = source;
        entries_.prepend(e);
        save();
        emit changed();
        return true;
    }

    synapsys::utils::makePrivateDir(dir);
    SealedFiles::writeJsonAtomically(filePath(dir, hash), SealedFiles::seal(key(), file));
    files_.insert(hash, new QByteArray(file), static_cast<int>(std::max<qsizetype>(1, file.size() / 1024)));
    entries_.prepend({ hash, name, size, QDateTime::currentMSecsSinceEpoch(), source });

    while (entries_.size() > kMaxEntries) {
        const Entry dropped = entries_.takeLast();
        SealedFiles::removeFile(filePath(dir, dropped.hash));
        files_.remove(dropped.hash);
    }

    save();
    emit changed();
    return true;
}

void GifFavorites::remove(const QString& hash) {
    if (!isOpen() || isReadOnly()) return;

    const auto before = entries_.size();
    entries_.removeIf([&hash](const Entry& e) { return e.hash == hash; });
    if (entries_.size() == before) return;

    SealedFiles::removeFile(filePath(dirFor(accountId_), hash));
    files_.remove(hash);
    save();
    emit changed();
}

QByteArray GifFavorites::file(const QString& hash) {
    if (!isOpen() || !contains(hash)) return {};
    if (QByteArray* cached = files_.object(hash)) return *cached;

    try {
        const QByteArray bytes = SealedFiles::open(key(), SealedFiles::readJson(filePath(dirFor(accountId_), hash)));
        // What comes out has to be what went in.
        if (hashOf(bytes) != hash) return {};
        files_.insert(hash, new QByteArray(bytes), static_cast<int>(std::max<qsizetype>(1, bytes.size() / 1024)));
        return bytes;
    } catch (const std::exception&) {
        return {};
    }
}

QJsonDocument GifFavorites::writePlain() const {
    QJsonArray list;
    for (const Entry& e : entries_)
        list.append(QJsonObject{ {"hash", e.hash}, {"name", e.name}, {"width", e.size.width()},
                                 {"height", e.size.height()}, {"added", e.addedMs}, {"source", e.source} });
    return QJsonDocument(list);
}

}
