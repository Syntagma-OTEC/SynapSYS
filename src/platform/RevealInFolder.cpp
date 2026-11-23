#include "RevealInFolder.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QUrl>

#if defined(SYNAPSYS_HAVE_QTDBUS) && !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#endif

namespace synapsys::utils {

void revealInFolder(const QString& path) {
    const QFileInfo info(path);
    if (!info.exists()) return;

#if defined(Q_OS_WIN)
    // One argument, as Explorer wants it: "/select," and the path together.
    if (QProcess::startDetached(QStringLiteral("explorer.exe"),
                                { QStringLiteral("/select,") + QDir::toNativeSeparators(info.absoluteFilePath()) }))
        return;
#elif defined(Q_OS_MACOS)
    if (QProcess::startDetached(QStringLiteral("open"), { QStringLiteral("-R"), info.absoluteFilePath() }))
        return;
#elif defined(SYNAPSYS_HAVE_QTDBUS)
    // What every freedesktop file manager answers to: select these, in their folder.
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("/org/freedesktop/FileManager1"),
        QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("ShowItems"));
    call << QStringList{ QUrl::fromLocalFile(info.absoluteFilePath()).toString() } << QString();

    // Not waited for on the UI thread; without a file manager to answer, the folder opens instead.
    auto* watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call, 3000));
    const QString folder = info.absolutePath();
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, watcher, [folder](QDBusPendingCallWatcher* w) {
        if (w->isError()) QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
        w->deleteLater();
    });
    return;
#endif

    // The folder only, never the file.
    QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
}

}
