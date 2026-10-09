#include "SaveAttachment.h"

#include "src/utils/AttachmentFiles.h"
#include "src/utils/TextSanitize.h"
#include "src/ui/pages/OverlayMessages.h"

#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace SaveAttachment {

namespace {
    /**
     * @brief Whether a file runs something of its own when it is opened.
     *
     * Programs, scripts, installers, shortcuts and the like, on any of the
     * systems the client runs on. Trailing dots and spaces are left out
     * first, as Windows leaves them out when it names the file.
     */
    bool runsWhenOpened(const QString& fileName) {
        static const QStringList kinds = {
            QStringLiteral("exe"), QStringLiteral("scr"), QStringLiteral("com"), QStringLiteral("bat"),
            QStringLiteral("cmd"), QStringLiteral("msi"), QStringLiteral("lnk"), QStringLiteral("url"),
            QStringLiteral("hta"), QStringLiteral("js"), QStringLiteral("jse"), QStringLiteral("vbs"),
            QStringLiteral("vbe"), QStringLiteral("wsf"), QStringLiteral("ps1"), QStringLiteral("desktop"),
            QStringLiteral("sh"), QStringLiteral("appimage"), QStringLiteral("jar"), QStringLiteral("reg"),
            QStringLiteral("cpl"), QStringLiteral("pif"),
        };

        QString name = fileName;
        while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' '))) name.chop(1);
        return kinds.contains(QFileInfo(name).suffix().toLower());
    }
}

void ask(QWidget* parent, const synapsys::utils::MessageMarkup::FileAttachment& file, bool dm) {
    namespace MessageMarkup = synapsys::utils::MessageMarkup;
    QSettings settings;
    const QString dir = settings.value(QStringLiteral("files/saveDir"),
        QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)).toString();

    // Somebody else chose this name; only a plain file name is put in front of the user.
    QString name = MessageMarkup::safeFileName(file.name, MessageMarkup::kFileNameMax);
    if (name.isEmpty()) name = QCoreApplication::translate("SaveAttachment", "label.defaultFileName");

    const QString path = QFileDialog::getSaveFileName(parent,
        QCoreApplication::translate("SaveAttachment", "dialog.saveFile.title"), dir + QLatin1Char('/') + name);
    if (path.isEmpty()) return;

    settings.setValue(QStringLiteral("files/saveDir"), QFileInfo(path).absolutePath());
    auto save = [file, dm, path] { synapsys::utils::AttachmentFiles::instance().saveAs(file, dm, path); };

    // Someone else's program is one double-click from running: said plainly
    // before it is saved, whichever of the two names makes it one.
    if (runsWhenOpened(path) || runsWhenOpened(name)) {
        synapsys::ui::askToConfirm(parent,
            QCoreApplication::translate("SaveAttachment", "messageBox.saveRunnable.title"),
            QCoreApplication::translate("SaveAttachment", "messageBox.saveRunnable.body")
                .arg(synapsys::text::withoutControls(QFileInfo(path).fileName())),
            save);
        return;
    }

    save();
}

}
