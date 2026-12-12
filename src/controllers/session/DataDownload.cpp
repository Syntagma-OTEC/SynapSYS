#include "DataDownload.h"

#include "src/content/MessageMarkup.h"
#include "src/controllers/chat/MessageController.h"
#include "src/controllers/session/AuthController.h"
#include "src/crypto/AttachmentCrypto.h"
#include "src/crypto/FileCrypto.h"
#include "src/network/AttachmentTransfer.h"
#include "src/shared/Zip.h"
#include "src/store/AttachmentFiles.h"

#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QtConcurrent/QtConcurrentRun>

namespace synapsys::controller {

namespace {

    namespace markup = utils::MessageMarkup;

    constexpr qint64 kCopyBytes = 1 << 20;

    // Copies @p size bytes of @p in from @p from into the open entry.
    bool copyInto(zip::ZipWriter& zip, QIODevice& in, qint64 from, qint64 size) {
        if (!in.seek(from)) return false;
        for (qint64 left = size; left > 0;) {
            const QByteArray part = in.read(qMin(left, kCopyBytes));
            if (part.isEmpty() || !zip.write(part)) return false;
            left -= part.size();
        }
        return true;
    }

}

DataDownload::DataDownload(MessageController& messages, network::AttachmentTransfer& transfer, QObject* parent)
    : QObject(parent), transfer_(transfer) {
    connect(&messages, &MessageController::dataExportAnswered, this, &DataDownload::onAnswer);
    connect(&messages, &MessageController::dataExportNotice, this, &DataDownload::onNotice);
    connect(&transfer_, &network::AttachmentTransfer::fetchSaved, this, &DataDownload::onSaved);
    connect(&transfer_, &network::AttachmentTransfer::fetchFailed, this, &DataDownload::onFailed);
    connect(&transfer_, &network::AttachmentTransfer::fetchProgress, this, [this](const QString& id, qint64 received, qint64 total) {
        if (state_ == State::Fetching && id == archiveId_ && total > 0) set(State::Fetching, int(received * 100 / total));
    });
}

bool DataDownload::expect(const QString& path) {
    // Asked again while the server builds, it answers for the same archive.
    if (state_ == State::Fetching || state_ == State::Packing) return false;
    path_ = path;
    missing_ = 0;
    set(State::Asked);
    return true;
}

void DataDownload::onAnswer(bool ok, const QJsonObject& answer, const QString& error) {
    if (state_ != State::Asked && state_ != State::Building) return;
    emit answered(ok, error);
    if (!ok) return set(State::Idle);
    if (answer.contains(QLatin1String("exportId"))) return fetchArchive(answer);
    set(State::Building);
}

void DataDownload::onNotice(const QJsonObject& notice) {
    const QString what = notice["state"].toString();
    const bool ours = state_ == State::Asked || state_ == State::Building;

    // The notice goes to every device: one that did not ask tells its holder.
    if (!ours) {
        if (what == QLatin1String("building")) emit requestedElsewhere();
        return;
    }
    if (what == QLatin1String("ready")) fetchArchive(notice);
    else if (what == QLatin1String("failed")) set(State::Failed);
}

void DataDownload::fetchArchive(const QJsonObject& ready) {
    archiveId_ = ready["exportId"].toString();
    // A fresh folder beside the target, never one that was there already: only it is removed afterwards.
    QTemporaryDir fresh(path_ + QStringLiteral(".parts-XXXXXX"));
    if (!fresh.isValid()) return set(State::Failed, 0, fresh.errorString());
    fresh.setAutoRemove(false);
    work_ = fresh.path();
    set(State::Fetching);
    transfer_.fetchToFile(archiveId_, work_ + QStringLiteral("/archive.zip"), qint64(ready["size"].toDouble()));
}

void DataDownload::onSaved(const QString& id, const QString& path) {
    if (state_ != State::Fetching) return;
    if (id == archiveId_) {
        transfer_.release(id);
        QFile archive(work_ + QStringLiteral("/archive.zip"));
        files_ = archive.open(QIODevice::ReadOnly) ? filesNamedIn(archive) : QVector<File>();
        next_ = 0;
        return fetchNextFile();
    }
    if (next_ < files_.size() && files_[next_].id == id) {
        files_[next_++].sealedPath = path;
        fetchNextFile();
    }
}

void DataDownload::onFailed(const QString& id, const QString& error) {
    if (state_ != State::Fetching) return;
    if (id == archiveId_) {
        cleanUp();
        return set(State::Failed, 0, error);
    }
    if (next_ < files_.size() && files_[next_].id == id) {
        ++missing_;
        ++next_;
        fetchNextFile();
    }
}

QVector<DataDownload::File> DataDownload::filesNamedIn(QIODevice& archive) {
    QVector<File> files;
    const auto entries = zip::zipEntries(archive);
    if (!entries) return files;

    // Every file token in what the account wrote: one JSON object a line, its text under "content".
    QSet<QString> seen;
    const auto add = [&](const File& f) {
        if (seen.contains(f.id)) return;
        seen.insert(f.id);
        files.append(f);
    };
    for (const zip::ZipEntry& entry : *entries) {
        if (!entry.name.startsWith(QLatin1String("data/")) || !entry.name.endsWith(QLatin1String(".json"))) continue;
        archive.seek(qint64(entry.dataOffset));
        while (archive.pos() < qint64(entry.dataOffset + entry.size)) {
            QByteArray line = archive.readLine().trimmed();
            if (line.endsWith(',')) line.chop(1);
            const QString content = QJsonDocument::fromJson(line).object()["content"].toString();
            if (content.isEmpty()) continue;

            for (const markup::Attachment& a : markup::attachments(content))
                add({a.id, a.key, a.name, a.bytes + crypto::AttachmentCrypto::kOverhead, true, {}});
            for (const markup::FileAttachment& f : markup::files(content))
                add({f.id, f.key, f.name, crypto::FileCrypto::sealedSize(f.bytes), false, {}});
        }
    }
    return files;
}

void DataDownload::fetchNextFile() {
    while (next_ < files_.size()) {
        File& f = files_[next_];
        set(State::Fetching, 100 * next_ / int(files_.size()));

        // A file this device keeps already needs no second fetch.
        const QString kept = f.image ? QString() : utils::AttachmentFiles::instance().cachedPath(f.id);
        if (kept.isEmpty()) return transfer_.fetchToFile(f.id, work_ + QLatin1Char('/') + f.id, f.sealedBytes);
        f.sealedPath = kept;
        ++next_;
    }
    pack();
}

void DataDownload::pack() {
    set(State::Packing);

    // Off the window's thread: the server's entries copied over, then each file opened with its key.
    auto* watcher = new QFutureWatcher<int>(this);
    connect(watcher, &QFutureWatcher<int>::finished, this, [this, watcher] {
        const int unopened = watcher->result();
        watcher->deleteLater();
        cleanUp();
        if (unopened < 0) return set(State::Failed, 0, path_);
        missing_ += unopened;
        set(State::Saved, 100, path_);
    });
    watcher->setFuture(QtConcurrent::run(&DataDownload::repack, work_ + QStringLiteral("/archive.zip"), path_, files_));
}

int DataDownload::repack(const QString& archivePath, const QString& path, const QVector<File>& files) {
    QFile archive(archivePath);
    QSaveFile out(path);
    if (!archive.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly)) return -1;
    const auto entries = zip::zipEntries(archive);
    if (!entries) return -1;

    zip::ZipWriter zip(out);
    for (const zip::ZipEntry& e : *entries)
        if (!zip.begin(e.name) || !copyInto(zip, archive, qint64(e.dataOffset), qint64(e.size)) || !zip.end()) return -1;

    int unopened = 0;
    for (const File& f : files) {
        QFile sealed(f.sealedPath);
        if (f.sealedPath.isEmpty() || !sealed.open(QIODevice::ReadOnly)) continue;
        const QString name = QStringLiteral("files/%1-%2").arg(f.id.left(8), markup::safeFileName(f.name, markup::kFileNameMax));

        if (f.image) {
            const QByteArray plain = crypto::AttachmentCrypto::open(sealed.readAll(), f.key);
            if (plain.isEmpty()) ++unopened;
            else if (!zip.add(name, plain)) return -1;
            continue;
        }
        QTemporaryFile plain;
        if (!plain.open() || !crypto::FileCrypto::open(sealed, plain, f.key)) {
            ++unopened;
            continue;
        }
        if (!zip.begin(name) || !copyInto(zip, plain, 0, plain.size()) || !zip.end()) return -1;
    }
    return zip.finish() && out.commit() ? unopened : -1;
}

void DataDownload::set(State state, int percent, const QString& detail) {
    state_ = state;
    percent_ = percent;
    detail_ = detail;
    emit changed();
}

void DataDownload::cleanUp() {
    if (!work_.isEmpty()) QDir(work_).removeRecursively();
    work_.clear();
    archiveId_.clear();
    files_.clear();
    next_ = 0;
}

}
