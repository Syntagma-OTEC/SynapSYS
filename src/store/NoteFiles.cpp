/**
 * @file NoteFiles.cpp
 * @brief Implementation of NoteFiles.h.
 * @author SashexSRB
 */

#include "NoteFiles.h"

#include "src/platform/AppPaths.h"
#include "src/crypto/AttachmentCrypto.h"
#include "src/crypto/FileCrypto.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <sodium.h>

namespace synapsys::utils::notefiles {

QString pathOf(const QString& id) {
    return noteFilesDir() + QLatin1Char('/') + id;
}

QString newId() {
    QByteArray raw(16, 0);
    randombytes_buf(raw.data(), static_cast<size_t>(raw.size()));
    return QString::fromLatin1(raw.toHex());
}

qint64 usedBytes() {
    qint64 total = 0;
    for (const QFileInfo& f : QDir(noteFilesDir()).entryInfoList(QDir::Files)) total += f.size();
    return total;
}

QStringList idsIn(const QString& text) {
    QStringList ids;
    for (const Attachment& a : MessageMarkup::attachments(text)) ids << a.id;
    for (const FileAttachment& f : MessageMarkup::files(text)) ids << f.id;
    return ids;
}

bool keepImage(const QByteArray& plain, const Attachment& like, Attachment* out) {
    if (plain.isEmpty() || !makePrivateDir(noteFilesDir())) return false;
    const crypto::AttachmentCrypto::Sealed sealed = crypto::AttachmentCrypto::seal(plain);

    Attachment kept = like;
    kept.id = newId();
    kept.key = sealed.key;
    kept.bytes = plain.size();

    QSaveFile file(pathOf(kept.id));
    if (!file.open(QIODevice::WriteOnly) || file.write(sealed.blob) != sealed.blob.size() || !file.commit()) return false;
    makePrivateFile(pathOf(kept.id));
    *out = kept;
    return true;
}

bool keepFile(QIODevice& plain, qint64 size, const FileAttachment& like, FileAttachment* out) {
    if (size < 0 || !makePrivateDir(noteFilesDir())) return false;

    FileAttachment kept = like;
    kept.id = newId();
    kept.key = crypto::FileCrypto::newKey();
    kept.bytes = size;

    const QString path = pathOf(kept.id);
    QFile sealed(path);
    if (!sealed.open(QIODevice::WriteOnly)) return false;
    const bool ok = crypto::FileCrypto::seal(plain, size, sealed, kept.key);
    sealed.close();
    if (!ok) {
        QFile::remove(path);
        return false;
    }
    makePrivateFile(path);
    *out = kept;
    return true;
}

bool writeImage(const Attachment& a, const QString& path) {
    QFile sealed(pathOf(a.id));
    if (!sealed.open(QIODevice::ReadOnly)) return false;
    const QByteArray plain = crypto::AttachmentCrypto::open(sealed.readAll(), a.key);
    if (plain.isEmpty()) return false;

    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(plain) == plain.size() && file.commit();
}

bool writeFile(const FileAttachment& f, const QString& path) {
    QFile sealed(pathOf(f.id));
    if (!sealed.open(QIODevice::ReadOnly)) return false;

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    if (!crypto::FileCrypto::open(sealed, file, f.key)) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

void remove(const QString& text) {
    for (const QString& id : idsIn(text)) QFile::remove(pathOf(id));
}

}
