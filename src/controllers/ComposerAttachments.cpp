#include "ComposerAttachments.h"

#include "src/network/AttachmentTransfer.h"
#include "src/ui/components/elements/DynQTextEdit/AttachmentTray.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/AttachmentCrypto.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/ImagePrep.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QtConcurrent>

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
        if (code == QLatin1String("NO_DM_SESSION"))               return say("error.uploadNoDmSession");
        return say("error.uploadFailed");
    }

    QString sentName(const QString& name, const QString& type) {
        const QString ext = type == QLatin1String("jpeg") ? QStringLiteral("jpg") : type;
        const QFileInfo info(name);
        const QString suffix = info.suffix().toLower();
        if (suffix == ext || (type == QLatin1String("jpeg") && suffix == QLatin1String("jpeg"))) return name;
        return (info.completeBaseName().isEmpty() ? name : info.completeBaseName()) + QLatin1Char('.') + ext;
    }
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
    connect(transfer_, &network::AttachmentTransfer::uploadFinished, this,
            [this](const QString& ref, const QString& attachmentId) {
        Item* item = byRef(ref);
        if (!item) return;
        item->state = State::Ready;
        item->attachment.id = attachmentId;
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
        if (info.size() > ImagePrep::kMaxSourceBytes) {
            if (prompts_) prompts_->warn(say("messageBox.attachmentRefused.title"), refusal(ImagePrep::Error::TooLarge, info.fileName()));
            continue;
        }
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            if (prompts_) prompts_->warn(say("messageBox.attachmentRefused.title"), refusal(ImagePrep::Error::Unreadable, info.fileName()));
            continue;
        }
        add(f.readAll(), info.fileName(), dmPeerId);
    }
}

void ComposerAttachments::addData(const QByteArray& bytes, const QString& name, const QString& dmPeerId) {
    add(bytes, name, dmPeerId);
}

void ComposerAttachments::add(const QByteArray& bytes, const QString& name, const QString& dmPeerId) {
    if (items_.size() >= kMaxPerMessage) {
        if (prompts_) prompts_->warn(say("messageBox.attachmentRefused.title"), say("messageBox.attachmentTooMany.body").arg(kMaxPerMessage));
        return;
    }
    // The cheap refusals at once, not after a trip through the thread pool.
    if (bytes.size() > ImagePrep::kMaxSourceBytes || ImagePrep::sniff(bytes).isEmpty()) {
        if (prompts_) prompts_->warn(say("messageBox.attachmentRefused.title"),
                       refusal(bytes.size() > ImagePrep::kMaxSourceBytes ? ImagePrep::Error::TooLarge
                                                                          : ImagePrep::Error::Unsupported, name));
        return;
    }

    Item item;
    item.key = QStringLiteral("a%1").arg(++nextKey_);
    item.name = name;
    item.dmPeerId = dmPeerId;
    items_.append(item);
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
            items_.removeIf([&key](const Item& i) { return i.key == key; });
            refreshTray();
            if (prompts_) prompts_->warn(say("messageBox.attachmentRefused.title"), refusal(prepared.image.error, name));
            if (allReady() && !items_.isEmpty()) emit allUploaded();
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

void ComposerAttachments::upload(Item& item) {
    item.state = State::Uploading;
    item.progress = 0;
    item.error.clear();
    item.disconnected = false;
    item.uploadRef = transfer_->upload(item.blob, item.dmPeerId);
    refreshTray();
}

void ComposerAttachments::remove(const QString& key) {
    Item* item = byKey(key);
    if (!item) return;
    if (!item->uploadRef.isEmpty()) transfer_->cancelUpload(item->uploadRef);
    else if (item->state == State::Ready) transfer_->release(item->attachment.id);
    items_.removeIf([&key](const Item& i) { return i.key == key; });
    refreshTray();
    // Taking off the one that held the message back lets it go.
    if (!items_.isEmpty() && allReady()) emit allUploaded();
}

bool ComposerAttachments::allReady() const {
    for (const Item& item : items_) if (item.state != State::Ready) return false;
    return true;
}

bool ComposerAttachments::anyFailed() const {
    for (const Item& item : items_) if (item.state == State::Failed) return true;
    return false;
}

QVector<ComposerAttachments::Attachment> ComposerAttachments::attachments() const {
    QVector<Attachment> out;
    for (const Item& item : items_) if (item.state == State::Ready) out.append(item.attachment);
    return out;
}

QStringList ComposerAttachments::attachmentIds() const {
    QStringList out;
    for (const Item& item : items_) if (item.state == State::Ready) out << item.attachment.id;
    return out;
}

void ComposerAttachments::commitSent(bool dm, bool persist) {
    for (const Item& item : items_)
        if (item.state == State::Ready)
            utils::AttachmentImages::instance().addOwn(item.attachment, item.blob, item.file, dm, persist);
    items_.clear();
    waitingText_.clear();
    refreshTray();
}

void ComposerAttachments::clear() {
    for (const Item& item : items_) {
        if (!item.uploadRef.isEmpty()) transfer_->cancelUpload(item.uploadRef);
        else if (item.state == State::Ready) transfer_->release(item.attachment.id);
    }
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

void ComposerAttachments::refreshTray() {
    if (!editor_) return;
    QVector<AttachmentTray::Item> shown;
    for (const Item& item : items_) {
        AttachmentTray::Item t;
        t.key = item.key;
        t.name = item.name;
        t.thumb = item.thumb;
        t.progress = item.progress;
        t.error = item.error;
        switch (item.state) {
            case State::Preparing: t.state = AttachmentTray::State::Preparing; break;
            case State::Uploading: t.state = AttachmentTray::State::Uploading; break;
            case State::Ready:     t.state = AttachmentTray::State::Ready;     break;
            case State::Failed:    t.state = AttachmentTray::State::Failed;    break;
        }
        shown.append(t);
    }
    editor_->attachmentTray()->setItems(shown);
    editor_->attachmentTray()->setStatus(items_.isEmpty() ? QString() : waitingText_);
    editor_->refreshAttachmentTray();
}

}
