#include "SaveAttachment.h"

#include "src/utils/AttachmentFiles.h"

#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace SaveAttachment {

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
    synapsys::utils::AttachmentFiles::instance().saveAs(file, dm, path);
}

}
