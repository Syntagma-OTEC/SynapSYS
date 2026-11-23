#include "ComposerAttachments.h"
#include "src/model/PeerRef.h"

#include "src/network/AttachmentTransfer.h"
#include "src/ui/components/elements/Attachments/FileGlyph.h"
#include "src/ui/components/elements/DynQTextEdit/AttachmentTray.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/crypto/AttachmentCrypto.h"
#include "src/media/AudioProbe.h"
#include "src/media/AudioSniff.h"
#include "src/store/AttachmentFiles.h"
#include "src/store/AttachmentImages.h"
#include "src/platform/AppPaths.h"
#include "src/crypto/FileCrypto.h"
#include "src/media/ImagePrep.h"
#include "src/media/VideoProbe.h"

#include <QBuffer>
#include <QDir>
#include <QTimer>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QSet>
#include <QtConcurrent>

#include <sodium.h>

namespace ImagePrep = synapsys::utils::ImagePrep;

namespace synapsys::controller {

namespace {
    QString say(const char* key) { return QCoreApplication::translate("ComposerAttachments", key); }

    /** @brief What preparing one image produced. */
    struct Prepared {
        ImagePrep::Prepared image;
        crypto::AttachmentCrypto::Sealed sealed;
        QImage thumb;
    };

    /** @brief What sealing one file produced. */
    struct Sealed {
        bool ok = false;
        QByteArray key;
    };

    QString refusal(ImagePrep::Error error, const QString& name) {
        switch (error) {
            case ImagePrep::Error::Unsupported:   return say("messageBox.attachmentUnsupported.body").arg(name);
            case ImagePrep::Error::TooLarge:      return say("messageBox.attachmentTooLarge.body").arg(name);
            case ImagePrep::Error::TooManyPixels: return say("messageBox.attachmentTooManyPixels.body").arg(name);
            default:                              return say("messageBox.attachmentUnreadable.body").arg(name);
        }
    }

    QString uploadError(const QString& code) {
        if (code == QLatin1String("DISCONNECTED"))                return say("error.uploadDisconnected");
        if (code == QLatin1String("ATTACHMENT_TOO_LARGE"))        return say("error.uploadTooLarge");
        if (code == QLatin1String("TOO_MANY_UPLOADS")
            || code == QLatin1String("RATE_LIMITED"))             return say("error.uploadTooMany");
        if (code == QLatin1String("RECIPIENT_OFFLINE_NO_MAILBOX")) return say("error.uploadRecipientOffline");
        if (code == QLatin1String("MAILBOX_FULL"))                return say("error.uploadMailboxFull");
        if (code == QLatin1String("STORAGE_QUOTA"))               return say("error.uploadStorageQuota");
        if (code == QLatin1String("NO_DM_SESSION"))               return say("error.uploadNoDmSession");
        if (code == QLatin1String("NO_DEVICES")
            || code == QLatin1String("DEVICE_NOT_LINKED"))        return say("error.uploadNoDevices");
        // To a linked server's person (17g-3): their server takes no files from here now, or one blocked them.
        if (code == QLatin1String("NOT_LINKED")
            || code == QLatin1String("NOT_SUPPORTED"))            return say("error.uploadRemoteNoFiles");
        if (code == QLatin1String("BLOCKED_BY_YOU"))              return say("error.uploadBlockedByYou");
        // To a Plexus Hub (17g-6b): larger than the hub takes, its storage full, its host away, not (or no longer) in it.
        if (code == QLatin1String("FILE_TOO_LARGE"))              return say("error.uploadHubTooLarge");
        if (code == QLatin1String("HUB_STORAGE_FULL"))            return say("error.uploadHubStorageFull");
        if (code == QLatin1String("HOST_OFFLINE"))                return say("error.uploadHubHostOffline");
        if (code == QLatin1String("NOT_MEMBER")
            || code == QLatin1String("NOT_FOUND"))                return say("error.uploadHubNotMember");
        if (code == QLatin1String("BANNED"))                      return say("error.uploadHubBanned");
        return say("error.uploadFailed");
    }

    QString sentName(const QString& name, const QString& type) {
        const QString ext = type == QLatin1String("jpeg") ? QStringLiteral("jpg") : type;
        const QFileInfo info(name);
        const QString suffix = info.suffix().toLower();
        if (suffix == ext || (type == QLatin1String("jpeg") && suffix == QLatin1String("jpeg"))) return name;
        return (info.completeBaseName().isEmpty() ? name : info.completeBaseName()) + QLatin1Char('.') + ext;
    }

    /** @brief Whether a name is one a video player would take, which is all a guess needs to go on. */
    bool looksLikeVideo(const QString& path) {
        static const QSet<QString> kinds = { "mp4", "m4v", "mov", "webm", "mkv", "avi", "ogv" };
        return kinds.contains(QFileInfo(path).suffix().toLower());
    }

    /** @brief The first bytes of a file, enough to tell an image by its signature. */
    QByteArray head(const QString& path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.read(64) : QByteArray();
    }
}

QPixmap ComposerAttachments::withPlayMark(const QPixmap& poster) {
    QPixmap out = poster;
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QSizeF size = out.deviceIndependentSize();
    const QPointF centre(size.width() / 2, size.height() / 2);
    const qreal r = std::min(size.width(), size.height()) * 0.22;

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 150));
    p.drawEllipse(centre, r, r);

    QPainterPath triangle;
    triangle.moveTo(centre + QPointF(-r * 0.3, -r * 0.45));
    triangle.lineTo(centre + QPointF(r * 0.5, 0));
    triangle.lineTo(centre + QPointF(-r * 0.3, r * 0.45));
    triangle.closeSubpath();
    p.setBrush(Qt::white);
    p.drawPath(triangle);

    return out;
}

ComposerAttachments::ComposerAttachments(DynQTextEdit* editor, network::AttachmentTransfer* transfer,
                                         ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), editor_(editor), transfer_(transfer), prompts_(prompts)
{
    if (editor_) connect(editor_->attachmentTray(), &AttachmentTray::removeRequested, this, &ComposerAttachments::remove);

    connect(transfer_, &network::AttachmentTransfer::uploadProgress, this,
            [this](const QString& ref, qint64 sent, qint64 total) {
        if (Item* item = byRef(ref)) {
            item->progress = total > 0 ? double(sent) / double(total) : 0;
            refreshTray();
        }
    });
    connect(transfer_, &network::AttachmentTransfer::uploadHashed, this, [this](const QString& ref, const QString& hash) {
        if (Item* item = byRef(ref)) item->blobHash = hash;
    });
    connect(transfer_, &network::AttachmentTransfer::uploadFinished, this,
            [this](const QString& ref, const QString& attachmentId) {
        Item* item = byRef(ref);
        if (!item) return;

        item->state = State::Ready;
        if (onDisk(item->kind)) item->fileInfo.id = attachmentId;
        else item->attachment.id = attachmentId;
        item->uploadRef.clear();
        refreshTray();
        if (allReady()) emit allUploaded();
    });
    connect(transfer_, &network::AttachmentTransfer::uploadFailed, this,
            [this](const QString& ref, const QString& error) {
        Item* item = byRef(ref);
        if (!item) return;

        item->state = State::Failed;
        item->uploadRef.clear();
        item->disconnected = error == QLatin1String("DISCONNECTED");
        item->error = uploadError(error);
        refreshTray();
        emit uploadFailed(item->error);
    });
}

ComposerAttachments::Item* ComposerAttachments::byKey(const QString& key) {
    for (Item& item : items_) if (item.key == key) return &item;
    return nullptr;
}

ComposerAttachments::Item* ComposerAttachments::byRef(const QString& ref) {
    if (ref.isEmpty()) return nullptr;
    for (Item& item : items_) if (item.uploadRef == ref) return &item;
    return nullptr;
}

void ComposerAttachments::addFiles(const QStringList& paths, const QString& dmPeerId) {
    for (const QString& path : paths) {
        const QFileInfo info(path);
        if (!info.isFile() || !info.isReadable()) {
            if (prompts_) prompts_->warn(say("messageBox.attachmentRefused.title"), refusal(ImagePrep::Error::Unreadable, info.fileName()));
            continue;
        }

        // An image small enough to prepare is shown as one; a larger one, or
        // one that cannot be made small enough, goes as a file after all.
        const bool image = !ImagePrep::sniff(head(path)).isEmpty();
        if (info.size() <= ImagePrep::kMaxSourceBytes && image) {
            QFile f(path);
            if (f.open(QIODevice::ReadOnly)) {
                add(f.readAll(), info.fileName(), dmPeerId, path);
                continue;
            }
        }

        // Where only pictures and videos are shown, nothing goes as a file.
        if (picturesAndVideosOnly_ && !looksLikeVideo(path)) {
            if (prompts_)
                prompts_->warn(say("messageBox.attachmentRefused.title"),
                               image ? refusal(ImagePrep::Error::TooLarge, info.fileName()) : say("messageBox.notPictureOrVideo.body").arg(info.fileName()));
            continue;
        }

        // A sound plays in its card, once it is known to; one that does not goes as a file.
        const Kind kind = looksLikeVideo(path) ? Kind::Video
                        : !picturesAndVideosOnly_ && utils::AudioSniff::looksLikeAudio(path) ? Kind::Sound : Kind::File;
        addFile(path, dmPeerId, kind);
    }
}

void ComposerAttachments::addSound(const QString& path, const QString& coverPath, const QString& dmPeerId) {
    const QFileInfo info(path);
    if (!info.isFile() || !info.isReadable()) {
        if (prompts_) prompts_->warn(say("messageBox.attachmentRefused.title"), refusal(ImagePrep::Error::Unreadable, info.fileName()));
        return;
    }

    const QString key = addFile(path, dmPeerId, Kind::Sound);
    if (key.isEmpty()) return;
    if (Item* item = byKey(key)) item->mustPlay = true;
    if (coverPath.isEmpty()) return;

    // Its cover goes as an image, prepared like a poster.
    QFile cover(coverPath);
    if (cover.size() <= ImagePrep::kMaxSourceBytes && cover.open(QIODevice::ReadOnly))
        add(cover.readAll(), QFileInfo(coverPath).fileName(), dmPeerId, QString(), Kind::Poster, key);
}

void ComposerAttachments::addData(const QByteArray& bytes, const QString& name, const QString& dmPeerId) {
    add(bytes, name, dmPeerId);
}

void ComposerAttachments::add(const QByteArray& bytes, const QString& name, const QString& dmPeerId,
                              const QString& sourcePath, Kind kind, const QString& videoKey) {
    // A poster's place was kept when its video came.
    if (kind != Kind::Poster && slotsUsed() + 1 > kMaxPerMessage) {
        if (prompts_)
            prompts_->warn(say("messageBox.attachmentRefused.title"), say("messageBox.attachmentTooMany.body").arg(kMaxPerMessage));
        return;
    }

    // The cheap refusals at once, not after a trip through the thread pool.
    if (bytes.size() > ImagePrep::kMaxSourceBytes || ImagePrep::sniff(bytes).isEmpty()) {
        if (prompts_ && kind != Kind::Poster)
            prompts_->warn(say("messageBox.attachmentRefused.title"),
                           refusal(bytes.size() > ImagePrep::kMaxSourceBytes ? ImagePrep::Error::TooLarge
                                                                              : ImagePrep::Error::Unsupported, name));
        return;
    }

    Item item;
    item.key = QStringLiteral("a%1").arg(++nextKey_);
    item.kind = kind;
    item.name = name;
    item.dmPeerId = dmPeerId;
    item.sourcePath = sourcePath;
    item.videoKey = videoKey;
    items_.append(item);

    if (kind == Kind::Poster) {
        if (Item* video = byKey(videoKey)) video->posterKey = item.key;
    }

    refreshTray();

    const QString key = item.key;
    const qreal ratio = qGuiApp ? qGuiApp->devicePixelRatio() : 1.0;
    auto* watcher = new QFutureWatcher<Prepared>(this);
    connect(watcher, &QFutureWatcher<Prepared>::finished, this, [this, watcher, key, ratio]() {
        Prepared prepared = watcher->result();
        watcher->deleteLater();

        Item* item = byKey(key);
        if (!item) return;   // taken off while it was being prepared

        if (prepared.image.error != ImagePrep::Error::None) {
            const QString name = item->name;
            const QString source = item->sourcePath;
            const QString dm = item->dmPeerId;
            const Kind kind = item->kind;
            const QString videoKey = item->videoKey;
            const bool tooBig = prepared.image.error == ImagePrep::Error::TooLarge
                             || prepared.image.error == ImagePrep::Error::TooManyPixels;
            bool refused = false;

            items_.removeIf([&key](const Item& i) { return i.key == key; });

            if (kind == Kind::Poster) {
                // A video without a poster is still a video.
                if (Item* video = byKey(videoKey)) video->posterKey.clear();
            } else if (tooBig && !source.isEmpty() && !picturesAndVideosOnly_) {
                addFile(source, dm);
            } else {
                refused = true;
                if (prompts_) prompts_->warn(say("messageBox.attachmentRefused.title"), refusal(prepared.image.error, name));
            }

            refreshTray();
            if (allReady() && !items_.isEmpty()) emit allUploaded();
            else if (refused && items_.isEmpty()) emit lastRefused();
            return;
        }

        item->file = prepared.image.bytes;
        item->blob = prepared.sealed.blob;
        item->name = sentName(item->name, prepared.image.type);
        item->attachment.key = prepared.sealed.key;
        item->attachment.type = prepared.image.type;
        item->attachment.width = prepared.image.size.width();
        item->attachment.height = prepared.image.size.height();
        item->attachment.bytes = prepared.image.bytes.size();
        item->attachment.name = item->name;
        item->thumb = QPixmap::fromImage(prepared.thumb);
        item->thumb.setDevicePixelRatio(ratio);

        if (item->kind == Kind::Poster) {
            if (Item* owner = byKey(item->videoKey)) owner->thumb = owner->kind == Kind::Video ? withPlayMark(item->thumb) : item->thumb;
        }

        emit imagePrepared();
        upload(*item);
    });

    watcher->setFuture(QtConcurrent::run([bytes, ratio]() {
        Prepared out;
        out.image = ImagePrep::prepare(bytes);
        if (out.image.error != ImagePrep::Error::None) return out;

        out.sealed = crypto::AttachmentCrypto::seal(out.image.bytes);
        const int edge = int(64 * ratio);
        out.thumb = ImagePrep::decode(out.image.bytes, out.image.type,
                                      out.image.size.scaled(edge, edge, Qt::KeepAspectRatioByExpanding));
        return out;
    }));
}

QString ComposerAttachments::addFile(const QString& path, const QString& dmPeerId, Kind kind) {
    const QFileInfo info(path);
    const bool video = kind == Kind::Video;

    // A video or a sound takes two places, for its picture.
    if (slotsUsed() + (kind == Kind::File ? 1 : 2) > kMaxPerMessage) {
        if (prompts_) prompts_->warn(say("messageBox.attachmentRefused.title"), say("messageBox.attachmentTooMany.body").arg(kMaxPerMessage));
        return {};
    }

    if (info.size() > maxFileBytes_) {
        // A hub's cap is the hub's (both servers' and the link's), not this server's alone (17g-6b).
        const bool hub = network::AttachmentTransfer::isHubTarget(dmPeerId);
        if (prompts_) prompts_->warn(say("messageBox.attachmentRefused.title"),
                                     say(hub ? "messageBox.fileTooLargeHub.body" : "messageBox.fileTooLarge.body")
                                         .arg(info.fileName(), FileGlyph::sizeText(maxFileBytes_)));
        return {};
    }

    const qreal ratio = qGuiApp ? qGuiApp->devicePixelRatio() : 1.0;
    Item item;
    item.key = QStringLiteral("a%1").arg(++nextKey_);
    item.kind = kind;
    item.name = utils::MessageMarkup::safeFileName(info.fileName(), utils::MessageMarkup::kFileNameMax);
    if (item.name.isEmpty()) item.name = say("label.defaultFileName");
    item.dmPeerId = dmPeerId;
    item.sourcePath = path;
    item.sealedPath = utils::AttachmentFiles::outgoingPath();
    item.fileInfo.kind = video ? FileAttachment::Kind::Video : kind == Kind::Sound ? FileAttachment::Kind::Audio : FileAttachment::Kind::File;
    item.fileInfo.name = item.name;
    item.fileInfo.bytes = info.size();
    item.probed = kind != Kind::Sound;

    const QColor ink = qGuiApp ? qGuiApp->palette().text().color() : QColor(Qt::white);
    const QColor paper = qGuiApp ? qGuiApp->palette().base().color() : QColor(Qt::black);
    item.thumb = FileGlyph::pixmap(item.name, QSize(64, 64), ratio, paper, ink);

    items_.append(item);
    refreshTray();

    // Sealed as it is, a segment at a time, to a file of its own: nothing
    // about it is changed, and it is never in memory whole.
    const QString key = item.key;
    const QString sealedPath = item.sealedPath;
    const qint64 size = info.size();

    auto* watcher = new QFutureWatcher<Sealed>(this);
    connect(watcher, &QFutureWatcher<Sealed>::finished, this, [this, watcher, key]() {
        const Sealed sealed = watcher->result();
        watcher->deleteLater();

        Item* item = byKey(key);
        if (!item) return;

        if (!sealed.ok) {
            item->state = State::Failed;
            item->error = say("error.fileUnreadable");
            refreshTray();
            emit uploadFailed(item->error);
            return;
        }

        item->fileInfo.key = sealed.key;
        upload(*item);
    });

    watcher->setFuture(QtConcurrent::run([path, sealedPath, size]() {
        Sealed out;
        out.key = crypto::FileCrypto::newKey();

        QFile in(path);
        QFile sealed(sealedPath);
        if (!in.open(QIODevice::ReadOnly) || !sealed.open(QIODevice::WriteOnly)) return out;

        // Read as far as it was when it was attached, so a file still growing
        // is sent as it was, and matches the size the message states.
        out.ok = crypto::FileCrypto::seal(in, size, sealed, out.key);
        sealed.close();
        if (!out.ok) QFile::remove(sealedPath);
        return out;
    }));

    if (video) probeVideo(key, path);
    if (kind == Kind::Sound) probeSound(key, path);
    return key;
}

void ComposerAttachments::probeSound(const QString& key, const QString& path) {
    auto* probe = new utils::AudioProbe(path, this);
    connect(probe, &utils::AudioProbe::finished, this, [this, key](bool ok, qint64 durationMs) {
        Item* item = byKey(key);
        if (!item) return;

        // What no receiver would play is not sent as a sound: in a media channel not at all, anywhere else as a file.
        if (!ok && item->mustPlay) {
            const QString name = item->name;
            remove(key);   // its cover with it
            emit uploadFailed(say("messageBox.soundUnplayable.body").arg(name));
            return;
        }
        if (!ok) {
            item->kind = Kind::File;
            item->fileInfo.kind = FileAttachment::Kind::File;
            item->probed = true;
            refreshTray();
            if (allReady()) emit allUploaded();
            return;
        }

        item->fileInfo.durationMs = durationMs;
        item->probed = true;
        if (allReady()) emit allUploaded();
    });
}

void ComposerAttachments::probeVideo(const QString& key, const QString& path) {
    auto* probe = new utils::VideoProbe(path, this);
    connect(probe, &utils::VideoProbe::finished, this, [this, key](const utils::VideoProbe::Result& result) {
        Item* item = byKey(key);
        if (!item) return;

        if (!result.ok) {
            // Nothing here could play it, so nobody's player is offered it: a file, then, where files go.
            if (picturesAndVideosOnly_) {
                const QString name = item->name;
                remove(key);
                if (prompts_) prompts_->warn(say("messageBox.attachmentRefused.title"), say("messageBox.videoUnplayable.body").arg(name));
                return;
            }
            item->kind = Kind::File;
            item->fileInfo.kind = FileAttachment::Kind::File;
            refreshTray();
            return;
        }

        item->fileInfo.width = result.width;
        item->fileInfo.height = result.height;
        item->fileInfo.durationMs = result.durationMs;
        if (result.poster.isNull()) return;

        // The poster goes as an image, prepared like any other.
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        result.poster.save(&buffer, "PNG");

        const QString name = QFileInfo(item->name).completeBaseName() + QStringLiteral(".png");
        add(png, name, item->dmPeerId, QString(), Kind::Poster, key);
    });
}

qint64 ComposerAttachments::localBytes() {
    qint64 total = 0;
    for (const QFileInfo& f : QDir(utils::noteFilesDir()).entryInfoList(QDir::Files)) total += f.size();
    return total;
}

void ComposerAttachments::upload(Item& item) {
    item.state = State::Uploading;
    item.progress = 0;
    item.error.clear();
    item.disconnected = false;

    // A notebook's: kept here under an id of its own, within what notes may take on the device.
    if (local_) {
        qint64 pending = 0;
        for (const Item& other : std::as_const(items_))
            if (other.state == State::Ready) pending += onDisk(other.kind) ? QFileInfo(other.sealedPath).size() : other.blob.size();
        const qint64 bytes = onDisk(item.kind) ? QFileInfo(item.sealedPath).size() : item.blob.size();
        if (localBytes() + pending + bytes > kMaxLocalBytes) {
            item.state = State::Failed;
            item.error = say("error.notesFull");
            refreshTray();
            emit uploadFailed(item.error);
            return;
        }

        QByteArray raw(16, 0);
        randombytes_buf(raw.data(), static_cast<size_t>(raw.size()));
        const QString id = QString::fromLatin1(raw.toHex());
        utils::AttachmentImages::instance().markNoteIds({ id });
        utils::AttachmentFiles::instance().markNoteIds({ id });
        if (onDisk(item.kind)) item.fileInfo.id = id;
        else item.attachment.id = id;
        item.state = State::Ready;
        refreshTray();
        QTimer::singleShot(0, this, [this] { if (allReady()) emit allUploaded(); });
        return;
    }

    // To a linked server's person, a picture is held to the same limit as a file (17g-3): the smaller of both
    // servers' may be well below what pictures may be here.
    const qint64 bytes = onDisk(item.kind) ? item.fileInfo.bytes : item.attachment.bytes;
    if ((network::peer::isRemote(item.dmPeerId) || network::AttachmentTransfer::isHubTarget(item.dmPeerId)) && bytes > maxFileBytes_) {
        item.state = State::Failed;
        item.error = uploadError(network::AttachmentTransfer::isHubTarget(item.dmPeerId) ? QStringLiteral("FILE_TOO_LARGE")
                                                                                        : QStringLiteral("ATTACHMENT_TOO_LARGE"));
        refreshTray();
        emit uploadFailed(item.error);
        return;
    }

    if (onDisk(item.kind)) {
        item.uploadRef = transfer_->uploadFile(item.sealedPath, item.dmPeerId);
        if (item.uploadRef.isEmpty()) {
            item.state = State::Failed;
            item.error = say("error.fileUnreadable");
        }
    } else {
        item.uploadRef = transfer_->upload(item.blob, item.dmPeerId);
    }

    refreshTray();
}

void ComposerAttachments::discardItem(const Item& item) {
    if (!item.uploadRef.isEmpty()) transfer_->cancelUpload(item.uploadRef);
    else if (item.state == State::Ready && !local_)
        transfer_->release(onDisk(item.kind) ? item.fileInfo.id : item.attachment.id);
    if (!item.sealedPath.isEmpty()) QFile::remove(item.sealedPath);
}

void ComposerAttachments::remove(const QString& key) {
    Item* item = byKey(key);
    if (!item) return;

    // A video's poster goes with it.
    const QString poster = item->posterKey;
    discardItem(*item);
    items_.removeIf([&key](const Item& i) { return i.key == key; });

    if (Item* p = byKey(poster)) {
        discardItem(*p);
        items_.removeIf([&poster](const Item& i) { return i.key == poster; });
    }

    refreshTray();

    // Taking off the one that held the message back lets it go.
    if (!items_.isEmpty() && allReady()) emit allUploaded();
}

bool ComposerAttachments::allReady() const {
    for (const Item& item : items_) if (item.state != State::Ready || !item.probed) return false;
    return true;
}

bool ComposerAttachments::anyFailed() const {
    for (const Item& item : items_) if (item.state == State::Failed) return true;
    return false;
}

QVector<ComposerAttachments::Attachment> ComposerAttachments::attachments() const {
    QVector<Attachment> out;
    for (const Item& item : items_)
        if (item.state == State::Ready && (item.kind == Kind::Image || item.kind == Kind::Poster)) out.append(item.attachment);
    return out;
}

QVector<ComposerAttachments::FileAttachment> ComposerAttachments::files() const {
    QVector<FileAttachment> out;
    for (const Item& item : items_) {
        if (item.state != State::Ready || !onDisk(item.kind)) continue;
        FileAttachment f = item.fileInfo;
        f.posterId.clear();
        for (const Item& p : items_)
            if (p.key == item.posterKey && p.state == State::Ready) f.posterId = p.attachment.id;
        out.append(f);
    }
    return out;
}

QStringList ComposerAttachments::attachmentIds() const {
    QStringList out;
    for (const Item& item : items_) {
        if (item.state != State::Ready) continue;
        out << (onDisk(item.kind) ? item.fileInfo.id : item.attachment.id);
    }
    return out;
}

QHash<QString, QString> ComposerAttachments::blobHashes() const {
    QHash<QString, QString> out;
    for (const Item& item : items_)
        if (item.state == State::Ready && !item.blobHash.isEmpty()) out.insert(onDisk(item.kind) ? item.fileInfo.id : item.attachment.id, item.blobHash);
    return out;
}

void ComposerAttachments::commitSent(bool dm, bool persist, const std::function<QString(const QString&)>& keepAs) {
    const auto as = [&](const QString& id) { return keepAs ? keepAs(id) : id; };
    const QVector<FileAttachment> sentFiles = files();
    for (const Item& item : items_) {
        if (item.state != State::Ready) continue;
        if (onDisk(item.kind)) {
            for (FileAttachment f : sentFiles) {
                if (f.id != item.fileInfo.id) continue;
                f.id = as(f.id);
                if (!f.posterId.isEmpty()) f.posterId = as(f.posterId);
                if (!f.id.isEmpty()) utils::AttachmentFiles::instance().addOwn(f, item.sealedPath, dm, persist);
            }
        } else {
            Attachment a = item.attachment;
            a.id = as(a.id);
            if (!a.id.isEmpty()) utils::AttachmentImages::instance().addOwn(a, item.blob, item.file, dm, persist);
        }
    }

    items_.clear();
    waitingText_.clear();
    refreshTray();
}

void ComposerAttachments::clear() {
    for (const Item& item : items_) discardItem(item);
    items_.clear();
    waitingText_.clear();
    refreshTray();
}

void ComposerAttachments::retryDisconnected() {
    for (Item& item : items_)
        if (item.state == State::Failed && item.disconnected) upload(item);
}

void ComposerAttachments::setWaitingText(const QString& text) {
    waitingText_ = text;
    refreshTray();
}

QVector<ComposerAttachments::Ready> ComposerAttachments::readyInOrder() const {
    QVector<Ready> out;
    for (const Item& item : items_) {
        if (item.state != State::Ready) continue;
        if (item.kind == Kind::Image) {
            Ready r;
            r.image = item.attachment;
            out.append(r);
        } else if (item.kind == Kind::Video) {
            Ready r;
            r.video = true;
            r.file = item.fileInfo;
            r.file.posterId.clear();
            for (const Item& p : items_)
                if (p.key == item.posterKey && p.state == State::Ready) {
                    r.poster = p.attachment;
                    r.file.posterId = p.attachment.id;
                }
            out.append(r);
        }
    }
    return out;
}

int ComposerAttachments::slotsUsed() const {
    // A video holds its poster's place from the start, whether the poster is made yet or not.
    int used = 0;
    for (const Item& i : items_) used += i.kind == Kind::Video || i.kind == Kind::Sound ? 2 : i.kind == Kind::Poster ? 0 : 1;
    return used;
}

int ComposerAttachments::shownCount() const {
    return static_cast<int>(std::count_if(items_.cbegin(), items_.cend(), [](const Item& i) { return i.kind != Kind::Poster; }));
}

void ComposerAttachments::refreshTray() {
    emit trayChanged();
    if (!editor_) return;

    editor_->attachmentTray()->setItems(trayItems());
    editor_->attachmentTray()->setStatus(items_.isEmpty() ? QString() : waitingText_);
    editor_->refreshAttachmentTray();
}

QVector<AttachmentTray::Item> ComposerAttachments::trayItems() const {
    QVector<AttachmentTray::Item> shown;
    for (const Item& item : items_) {
        if (item.kind == Kind::Poster) continue;   // shown as its video's tile

        AttachmentTray::Item t;
        t.key = item.key;
        t.name = item.name;
        t.thumb = item.thumb;
        t.progress = item.progress;
        t.error = item.error;
        auto state = item.state;

        // A video is sendable once its poster is too.
        if (!item.posterKey.isEmpty() && state == State::Ready) {
            for (const Item& p : items_)
                if (p.key == item.posterKey && p.state != State::Ready) state = p.state == State::Failed ? State::Failed : State::Uploading;
        }

        switch (state) {
            case State::Preparing: t.state = AttachmentTray::State::Preparing; break;
            case State::Uploading: t.state = AttachmentTray::State::Uploading; break;
            case State::Ready:     t.state = AttachmentTray::State::Ready;     break;
            case State::Failed:    t.state = AttachmentTray::State::Failed;    break;
        }

        shown.append(t);
    }
    return shown;
}

}
