#include "DevicePrivateFile.h"
#include "AppPaths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace synapsys::utils::DevicePrivateFile {

QJsonDocument read(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll());
}

bool write(const QString& path, const QJsonDocument& json) {
    QDir().mkpath(QFileInfo(path).absolutePath());

    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(json.toJson(QJsonDocument::Compact));
    if (!f.commit()) return false;

    makePrivateFile(path);
    return true;
}

}
