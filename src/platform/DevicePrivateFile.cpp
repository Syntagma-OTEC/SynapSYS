#include "DevicePrivateFile.h"
#include "AppPaths.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QSaveFile>
#include <QDebug>

namespace synapsys::utils::DevicePrivateFile {

namespace {
    QMutex g_heldLock;
    QHash<QString, QByteArray> g_held; ///< Path -> digest of the bytes it held when it did not read.

    QByteArray digestOf(const QString& path) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return QFile::exists(path) ? QByteArrayLiteral("unopened") : QByteArray();
        return QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha256);
    }
}

QJsonDocument read(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (QFile::exists(path)) hold(path);
        return {};
    }
    const QJsonDocument json = QJsonDocument::fromJson(f.readAll());
    if (json.isNull()) hold(path);
    return json;
}

void hold(const QString& path) {
    const QByteArray digest = digestOf(path);
    if (digest.isEmpty()) return;
    const QMutexLocker locked(&g_heldLock);
    if (g_held.value(path) != digest) qWarning() << "A local file this client cannot read is left as it is:" << path;
    g_held.insert(path, digest);
}

bool held(const QString& path) {
    const QMutexLocker locked(&g_heldLock);
    const auto it = g_held.constFind(path);
    if (it == g_held.constEnd()) return false;
    if (digestOf(path) == *it) return true;
    g_held.erase(it);
    return false;
}

void release(const QString& path) {
    const QMutexLocker locked(&g_heldLock);
    g_held.remove(path);
}

bool write(const QString& path, const QJsonDocument& json) {
    if (held(path)) return false;
    QDir().mkpath(QFileInfo(path).absolutePath());

    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(json.toJson(QJsonDocument::Compact));
    if (!f.commit()) return false;

    makePrivateFile(path);
    return true;
}

}
