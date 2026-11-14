/**
 * @file ForwardController.cpp
 * @brief Implementation of ForwardController.h.
 * @author SashexSRB
 */

#include "ForwardController.h"
#include "src/network/PersonalNotes.h"

#include "src/controllers/ChannelController.h"
#include "src/controllers/ThreadController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/dm/DmConversationController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/model/ChannelType.h"
#include "src/model/Forward.h"
#include "src/model/Message.h"
#include "src/model/Role.h"
#include "src/network/AttachmentTransfer.h"
#include "src/network/BlockedUsers.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/elements/Threads/ThreadPanel.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/models/DmConversationsModel.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/AttachmentCrypto.h"
#include "src/utils/AttachmentFiles.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/FileCrypto.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QFile>
#include <QTimer>
#include <QFutureWatcher>
#include <QIODevice>
#include <QJsonObject>
#include <QStandardItemModel>
#include <QtConcurrent>


namespace synapsys::controller {

namespace fwd = synapsys::model::forward;
using utils::AttachmentFiles;
using utils::AttachmentImages;
using utils::MessageMarkup::Attachment;
using utils::MessageMarkup::FileAttachment;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("ForwardController", key); }

    /** @brief A key as a token carries it. */
    QString keyText(const QByteArray& key) {
        return QString::fromLatin1(key.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    }

    /** @brief A file sealed again, off the UI thread. */
    struct Resealed {
        bool ok = false;
        QByteArray key;
    };
}

ForwardController::ForwardController(ChatPage* page, UiController* uiController, ChannelController* channelController,
                                     ThreadController* threadController, DmMessageController* dmMessages,
                                     DmConversationController* dmConversations, network::SocketManager* socketManager,
                                     network::AttachmentTransfer* transfer, session::ClientSession* session,
                                     ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), channelController_(channelController),
      threadController_(threadController), dmMessages_(dmMessages), dmConversations_(dmConversations),
      socketManager_(socketManager), transfer_(transfer), session_(session), prompts_(prompts) {
    Q_ASSERT(page_ && uiController_ && channelController_ && threadController_ && dmMessages_ && dmConversations_
             && socketManager_ && transfer_ && session_ && prompts_);
}

void ForwardController::connectSignals() {
    uiController_->setForwardTest([this](const QModelIndex& index) { return mayForward(index); });
    connect(uiController_, &UiController::forwardMessageRequested, this, &ForwardController::open);

    // The boxes of forwards, in the channel's list and the thread's: where from, and the way there.
    const auto describer = [this](const QVariantMap& source) { return describe(source); };
    for (UiMessageView* view : { page_->form()->listMessages, page_->threadPanel()->view() }) {
        auto* delegate = static_cast<UiMessageDelegate*>(view->itemDelegate());
        delegate->setForwardDescriber(describer);
        connect(delegate, &UiMessageDelegate::forwardSourceClicked, this, &ForwardController::goToSource);
    }

    connect(transfer_, &network::AttachmentTransfer::uploadFinished, this, &ForwardController::onUploaded);
    connect(transfer_, &network::AttachmentTransfer::uploadFailed, this, &ForwardController::onUploadFailed);

    // The source's files as they arrive.
    const auto recheck = [this](const QString& id) {
        const QList<int> waiting = forwards_.keys();
        for (int f : waiting)
            if (forwards_.value(f).waiting.contains(id)) gather(f);
    };
    connect(&AttachmentImages::instance(), &AttachmentImages::changed, this, recheck);
    connect(&AttachmentFiles::instance(), &AttachmentFiles::changed, this, recheck);

    // Logged out: whatever was on its way stops, quietly, its files sealed again thrown away.
    connect(session_, &session::ClientSession::cleared, this, [this] {
        for (const Job& job : std::as_const(jobs_))
            for (const Upload& u : job.uploads)
                if (!u.sealedPath.isEmpty()) QFile::remove(u.sealedPath);
        jobs_.clear();
        uploads_.clear();
        forwards_.clear();
    });
}

bool ForwardController::mayForward(const QModelIndex& index) const {
    if (!index.isValid() || session_->user().userId() == 0) return false;
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());
    if (!model || index.row() >= model->messages().size()) return false;

    // A person's plain message: not a post, a poll, an item, a reflex's, or one only this user sees.
    const model::Message& m = model->messages().at(index.row());
    if (m.deleted() || !m.kind().isEmpty() || !m.reflexId().isEmpty() || m.userId() == model::Message::kReflexAuthorId
        || index.data(UiMessageModel::PrivateRole).toBool() || index.data(UiMessageModel::DividerRole).toBool())
        return false;
    if (m.content().trimmed().isEmpty() || m.id().isEmpty()) return false;

    // A personal note: to anywhere on the server this is signed in to.
    if (model == uiController_->getMessageModel() && !session_->currentNotebookId().isEmpty()) return true;

    // Not out of a conversation that keeps nothing: that is what it was for.
    const bool dm = model == uiController_->getMessageModel() && !session_->currentDmPeerId().isEmpty();
    if (dm) return dmMessages_->isEphemeral(session_->currentDmPeerId()) == false;
    return model != uiController_->getMessageModel() || session_->currentChannelId() != 0;
}

bool ForwardController::sourceOf(const QModelIndex& index, Source* out) const {
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());
    if (!model || index.row() >= model->messages().size()) return false;
    const model::Message& m = model->messages().at(index.row());

    Source s;
    s.content = m.content();
    s.messageId = m.id();
    s.authorId = m.userId();
    s.sentMs = m.timestamp().toMSecsSinceEpoch();
    s.name = index.data(UiMessageModel::ShownNameRole).toString();

    if (model == uiController_->getMessageModel() && !session_->currentNotebookId().isEmpty()) {
        const network::PersonalNotes::Notebook* notebook = network::PersonalNotes::instance().notebook(session_->currentNotebookId());
        if (!notebook) return false;
        s.note = true;
        s.where = notebook->name;
    } else if (model == uiController_->getMessageModel() && !session_->currentDmPeerId().isEmpty()) {
        s.dm = true;
        s.placeId = session_->currentDmPeerId();
        s.where = text("label.aDirectMessage");
    } else {
        const quint64 place = model == threadController_->model() ? threadController_->openThreadId() : session_->currentChannelId();
        if (place == 0) return false;
        s.placeId = QString::number(place);
        s.where = describe({ { QStringLiteral("dm"), false }, { QStringLiteral("channelId"), s.placeId } }).place;
    }

    *out = s;
    return true;
}

bool ForwardController::isSlow(quint64 channelId) const {
    return session_->moderation(channelId).slowSeconds > 0 && !session_->canIn(channelId, model::ManageMessages)
        && !session_->canIn(channelId, model::ManageChannels);
}

QVector<ForwardDialog::Target> ForwardController::targetsFor(const Source& source) const {
    QVector<ForwardDialog::Target> out;
    const bool files = !utils::MessageMarkup::attachments(source.content).isEmpty()
                    || !utils::MessageMarkup::files(source.content).isEmpty();

    // Channels this account may write in, with files if it carries any, whose turn is free under a slow mode.
    QStandardItemModel* channels = uiController_->getChannelModel();
    for (int cat = 0; cat < channels->rowCount(); ++cat) {
        QStandardItem* category = channels->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            const QStandardItem* item = category->child(row);
            const QString id = item->data(PersistentIdRole).toString();
            const quint64 channel = id.toULongLong();
            if (channel == 0 || id.startsWith(QStringLiteral("temp-"))) continue;
            if (!model::takesChat(session_->channelType(channel)) || !session_->canIn(channel, model::SendMessages)) continue;
            if (files && !session_->canIn(channel, model::AttachFiles)) continue;
            if (!channelController_->canEncryptFor(id) || channelController_->slowModeWait(channel) > 0) continue;

            ForwardDialog::Target t;
            t.id = id;
            t.name = item->text();
            t.detail = isSlow(channel) ? text("label.targetSlow").arg(category->text()) : category->text();
            out.append(t);
        }
    }

    // What the files weigh, for a linked server's person's cap (17g-3).
    QVector<qint64> sizes;
    for (const auto& a : utils::MessageMarkup::attachments(source.content)) sizes << a.bytes;
    for (const auto& f : utils::MessageMarkup::files(source.content)) sizes << f.bytes;

    // People with a conversation open, neither of whom blocked the other.
    const DmConversationsModel* conversations = dmConversations_->model();
    const auto& blocks = network::BlockedUsers::instance();
    for (int r = 0; r < conversations->rowCount(); ++r) {
        const QModelIndex row = conversations->index(r, 0);
        const QString peer = row.data(DmConversationsModel::PeerUserIdRole).toString();
        if (peer.isEmpty() || blocks.contains(peer) || blocks.blockedBy(peer)) continue;
        if (row.data(DmConversationsModel::SessionStateRole).toInt() != static_cast<int>(DmConversationsModel::SessionState::Active))
            continue;
        if (dmTargetCheck_ && !dmTargetCheck_(peer, sizes)) continue;

        ForwardDialog::Target t;
        t.dm = true;
        t.id = peer;
        t.name = row.data(DmConversationsModel::PeerUsernameRole).toString();
        t.detail = text("label.targetDm");
        t.avatar = row.data(DmConversationsModel::PeerAvatarRole).toString();
        out.append(t);
    }
    return out;
}

void ForwardController::open(const QModelIndex& index) {
    Source source;
    if (!mayForward(index) || !sourceOf(index, &source)) return;

    // What goes with it, by name.
    ForwardDialog::Preview preview;
    preview.author = source.name;
    preview.where = source.where;
    preview.fromDm = source.dm;
    const auto* model = static_cast<const UiMessageModel*>(index.model());
    preview.text = MessageDocument::plainExcerpt(utils::MessageMarkup::body(source.content),
        [model](quint64 id) { return model->nameForUserId(id); }, 300,
        [model](quint64 id) { return model->nameForChannelId(id); },
        [model](quint64 id) { return model->nameForRoleId(id); });
    for (const Attachment& a : utils::MessageMarkup::attachments(source.content)) preview.files << a.name;
    for (const FileAttachment& f : utils::MessageMarkup::files(source.content)) preview.files << f.name;

    auto* dialog = new ForwardDialog(targetsFor(source), preview, fwd::kMaxTargets);
    connect(dialog, &QDialog::accepted, this, [this, dialog, source] {
        const QVector<ForwardDialog::Target> picked = dialog->picked();
        if (picked.isEmpty()) return;

        const int id = ++nextId_;
        Forward f;
        f.source = source;
        f.targets = picked;
        f.note = dialog->note().left(ForwardDialog::kMaxNote);
        forwards_.insert(id, f);
        gather(id);
    });
    ui::Overlay::open(dialog, page_);
}

void ForwardController::gather(int forward) {
    auto it = forwards_.find(forward);
    if (it == forwards_.end() || it->started || it->failed) return;
    Forward& f = *it;
    f.waiting.clear();

    // Each picture opened here, and each file here sealed, fetched first if it is not.
    for (const Attachment& a : utils::MessageMarkup::attachments(f.source.content)) {
        if (f.pictures.contains(a.id)) continue;
        if (AttachmentImages::instance().hasFailed(a)) return fail(forward, text("error.pictureMissing"));

        const QByteArray plain = AttachmentImages::instance().fileFor(a);
        if (plain.isEmpty()) f.waiting.insert(a.id);
        else f.pictures.insert(a.id, plain);
    }

    for (const FileAttachment& file : utils::MessageMarkup::files(f.source.content)) {
        const auto status = AttachmentFiles::instance().statusFor(file, f.source.dm);
        if (status.state == AttachmentFiles::State::Failed) return fail(forward, text("error.fileMissing"));
        if (status.state == AttachmentFiles::State::Ready) continue;

        if (status.state == AttachmentFiles::State::Remote) AttachmentFiles::instance().fetch(file, f.source.dm);
        f.waiting.insert(file.id);
    }

    if (f.waiting.isEmpty()) startUploads(forward);
}

void ForwardController::startUploads(int forward) {
    Forward& f = forwards_[forward];
    f.started = true;

    const QVector<Attachment> pictures = utils::MessageMarkup::attachments(f.source.content);
    const QVector<FileAttachment> files = utils::MessageMarkup::files(f.source.content);

    // One job per place: its own uploads, for that place alone.
    for (const ForwardDialog::Target& target : f.targets) {
        const int id = ++nextId_;
        Job job;
        job.forward = forward;
        job.target = target;

        for (const Attachment& a : pictures) {
            Upload u;
            u.image = true;
            u.sourceId = a.id;
            u.picture = a;
            const crypto::AttachmentCrypto::Sealed sealed = crypto::AttachmentCrypto::seal(f.pictures.value(a.id));
            u.key = sealed.key;
            u.blob = sealed.blob;
            job.uploads.append(u);
        }
        for (const FileAttachment& file : files) {
            Upload u;
            u.sourceId = file.id;
            u.file = file;
            job.uploads.append(u);
        }
        job.pending = static_cast<int>(job.uploads.size());
        jobs_.insert(id, job);

        // Pictures go at once; files once sealed again, off the UI thread.
        const QString toUser = target.dm ? target.id : QString();
        for (int i = 0; i < jobs_[id].uploads.size(); ++i) {
            Upload& u = jobs_[id].uploads[i];
            if (!u.image) {
                sealFile(id, i);
                continue;
            }
            u.ref = transfer_->upload(u.blob, toUser);
            if (u.ref.isEmpty()) return fail(forward, text("error.uploadFailed"));
            uploads_.insert(u.ref, { id, i });
        }

        if (jobs_[id].pending == 0) finish(id);
    }
}

void ForwardController::sealFile(int jobId, int index) {
    Job& job = jobs_[jobId];
    Upload& u = job.uploads[index];
    const Forward& f = forwards_.value(job.forward);

    // Read through its own key, written under a new one; nothing opened ever lands on disk.
    QIODevice* reader = AttachmentFiles::instance().openReader(u.file, f.source.dm, nullptr);
    if (!reader) return fail(job.forward, text("error.fileMissing"));

    u.sealedPath = AttachmentFiles::outgoingPath();
    const QString path = u.sealedPath;
    const qint64 size = u.file.bytes;
    auto* watcher = new QFutureWatcher<Resealed>(this);
    connect(watcher, &QFutureWatcher<Resealed>::finished, this, [this, watcher, reader, jobId, index] {
        const Resealed done = watcher->result();
        watcher->deleteLater();
        delete reader;

        auto it = jobs_.find(jobId);
        if (it == jobs_.end() || it->failed) return;
        Upload& u = it->uploads[index];
        if (!done.ok) return fail(it->forward, text("error.fileMissing"));

        u.key = done.key;
        u.ref = transfer_->uploadFile(u.sealedPath, it->target.dm ? it->target.id : QString());
        if (u.ref.isEmpty()) return fail(it->forward, text("error.uploadFailed"));
        uploads_.insert(u.ref, { jobId, index });
    });

    // The reader is only read there, and deleted back here once it is done.
    watcher->setFuture(QtConcurrent::run([reader, path, size]() {
        Resealed out;
        out.key = crypto::FileCrypto::newKey();

        QFile sealed(path);
        if (!sealed.open(QIODevice::WriteOnly)) return out;
        out.ok = reader->size() == size && crypto::FileCrypto::seal(*reader, size, sealed, out.key);
        sealed.close();
        if (!out.ok) QFile::remove(path);
        return out;
    }));
}

void ForwardController::onUploaded(const QString& ref, const QString& attachmentId) {
    const auto where = uploads_.constFind(ref);
    if (where == uploads_.constEnd()) return;
    const auto [jobId, index] = *where;
    uploads_.erase(where);

    auto it = jobs_.find(jobId);
    if (it == jobs_.end() || it->failed) return;
    it->uploads[index].newId = attachmentId;
    it->uploads[index].ref.clear();
    if (--it->pending == 0) finish(jobId);
}

void ForwardController::onUploadFailed(const QString& ref, const QString& error) {
    const auto where = uploads_.constFind(ref);
    if (where == uploads_.constEnd()) return;
    const int jobId = where->first;
    uploads_.erase(where);

    if (const auto it = jobs_.constFind(jobId); it != jobs_.constEnd())
        fail(it->forward, error.isEmpty() ? text("error.uploadFailed") : text("error.uploadFailedWhy").arg(error));
}

void ForwardController::finish(int jobId) {
    const auto it = jobs_.constFind(jobId);
    if (it == jobs_.constEnd()) return;
    const Job job = *it;
    jobs_.erase(it);
    const Forward f = forwards_.value(job.forward);

    // The copy: the source's words, its files under their new names, under where it came from.
    fwd::Header header;
    header.dm = f.source.dm;
    if (!f.source.dm) {
        header.channelId = f.source.placeId.toULongLong();
        header.messageId = f.source.messageId.toULongLong();
        header.authorId = f.source.authorId;
    }
    header.sentMs = f.source.sentMs;
    header.name = f.source.name;

    QHash<QString, QPair<QString, QString>> renamed;
    QStringList ids;
    for (const Upload& u : job.uploads) {
        renamed.insert(u.sourceId, { u.newId, keyText(u.key) });
        ids << u.newId;
    }
    QString copy = fwd::copyOf(f.source.content, header, renamed);
    if (copy.isEmpty()) return fail(job.forward, text("error.copyFailed"));

    // What the server checks it against: the message it came from, or, out of a
    // DM, the channel message a forward in it names; else that it came from a DM.
    // A note's copy is an ordinary message: no header, nothing to check.
    QJsonObject from;
    if (f.source.note) {
        int length = 0;
        if (fwd::header(copy, &length)) copy = copy.mid(length);
    } else {
        const auto written = fwd::header(copy);
        if (!f.source.dm) from = QJsonObject{ {"messageId", f.source.messageId} };
        else if (written && !written->dm) from = QJsonObject{ {"messageId", QString::number(written->messageId)} };
        else from = QJsonObject{ {"dm", true} };
    }

    const QString me = session_->user().username();
    const bool dm = job.target.dm;
    const bool persist = !dm || !dmMessages_->isEphemeral(job.target.id);
    if (dm) {
        if (!f.note.isEmpty()) dmMessages_->sendDmMessage(job.target.id, f.note);
        if (!dmMessages_->sendDmMessage(job.target.id, copy)) return fail(job.forward, text("error.sendFailed"));
    } else {
        // In a slow channel one message goes through at a time: the copy, without its note.
        const quint64 channel = job.target.id.toULongLong();
        if (!f.note.isEmpty() && !isSlow(channel))
            socketManager_->sendMessage(model::Message(me, f.note, job.target.id));
        socketManager_->sendMessage(model::Message(me, copy, job.target.id), ids, from);
        channelController_->noteSent(channel);
    }

    // Its files are this client's own now: never fetched back.
    for (const Upload& u : job.uploads) {
        if (u.image) {
            Attachment a = u.picture;
            a.id = u.newId;
            a.key = u.key;
            AttachmentImages::instance().addOwn(a, u.blob, f.pictures.value(u.sourceId), dm, persist);
        } else {
            FileAttachment file = u.file;
            file.id = u.newId;
            file.key = u.key;
            AttachmentFiles::instance().addOwn(file, u.sealedPath, dm, persist);
        }
    }

    // The forward is done once none of its places is left.
    bool more = false;
    for (const Job& other : std::as_const(jobs_)) more = more || other.forward == job.forward;
    if (!more) forwards_.remove(job.forward);
}

void ForwardController::fail(int forward, const QString& why) {
    auto it = forwards_.find(forward);
    if (it == forwards_.end() || it->failed) return;
    it->failed = true;

    // Every place of it stops: uploads cancelled, files sealed again thrown away.
    for (auto job = jobs_.begin(); job != jobs_.end();) {
        if (job->forward != forward) {
            ++job;
            continue;
        }
        for (const Upload& u : job->uploads) {
            if (!u.ref.isEmpty()) {
                transfer_->cancelUpload(u.ref);
                uploads_.remove(u.ref);
            } else if (!u.newId.isEmpty()) {
                transfer_->release(u.newId);
            }
            if (!u.sealedPath.isEmpty()) QFile::remove(u.sealedPath);
        }
        job = jobs_.erase(job);
    }
    forwards_.erase(it);

    prompts_->warn(text("messageBox.forwardFailed.title"), why);
}

UiMessageDelegate::ForwardSource ForwardController::describe(const QVariantMap& source) const {
    UiMessageDelegate::ForwardSource out;
    const UiMessageModel* names = uiController_->getMessageModel();

    // A personal note saved from a message: as it was named then; the way back only on that server, to what is seen there.
    if (source.value(QStringLiteral("saved")).toBool()) {
        out.place = source.value(QStringLiteral("place")).toString();
        out.author = source.value(QStringLiteral("name")).toString();
        const QString server = source.value(QStringLiteral("serverId")).toString();
        if (server.isEmpty() || !socketManager_->isConnected() || socketManager_->connectedServerId() != server) return out;

        const QString place = source.value(QStringLiteral("placeId")).toString();
        if (source.value(QStringLiteral("dm")).toBool()) {
            const DmConversationsModel* conversations = dmConversations_->model();
            for (int r = 0; r < conversations->rowCount() && !out.opens; ++r)
                out.opens = conversations->index(r, 0).data(DmConversationsModel::PeerUserIdRole).toString() == place;
            return out;
        }
        const quint64 parent = session_->threadParent(place.toULongLong());
        const quint64 channel = parent != 0 ? parent : place.toULongLong();
        out.opens = session_->channelIds().contains(channel) && session_->canIn(channel, model::ViewChannel);
        return out;
    }
    if (source.value(QStringLiteral("dm")).toBool()) {
        out.place = text("label.aDirectMessage");
        return out;
    }

    // A thread in its channel, or a channel; one this account cannot see is just "a channel".
    const quint64 place = source.value(QStringLiteral("channelId")).toString().toULongLong();
    const quint64 parent = session_->threadParent(place);
    const quint64 channel = parent != 0 ? parent : place;
    const QString channelName = names->nameForChannelId(channel);
    const bool seen = session_->channelIds().contains(channel) && session_->canIn(channel, model::ViewChannel);
    if (seen && !channelName.isEmpty()) {
        const model::Thread thread = threadController_->knownThread(place);
        out.place = parent != 0 && !thread.name.isEmpty() ? text("label.inThread").arg(channelName, thread.name)
                                                          : QStringLiteral("#") + channelName;
        out.opens = true;
    }

    // By the name they have now, when they are known here; else as the forwarder saw it.
    if (const quint64 author = source.value(QStringLiteral("authorId")).toString().toULongLong(); author != 0) {
        const QString name = names->nameForUserId(author);
        if (name != QCoreApplication::translate("UiMessageModel", "label.unknownUser")
            && name != QCoreApplication::translate("UiMessageModel", "label.deletedUser"))
            out.author = name;
    }
    return out;
}

void ForwardController::goToSource(const QVariantMap& source) {
    // A saved note's: its conversation, then the message in it, once its history is in; or as a forward's.
    if (source.value(QStringLiteral("saved")).toBool()) {
        if (!describe(source).opens) return;
        const QString message = source.value(QStringLiteral("messageId")).toString();
        if (source.value(QStringLiteral("dm")).toBool()) {
            dmConversations_->switchToDmConversation(source.value(QStringLiteral("placeId")).toString());
            QTimer::singleShot(0, channelController_, [this, message] { channelController_->jumpToMessage(message); });
            return;
        }
    }
    if ((source.value(QStringLiteral("dm")).toBool() && !source.value(QStringLiteral("saved")).toBool()) || !describe(source).opens) return;

    const QString place = source.value(QStringLiteral("channelId")).toString();
    const QString message = source.value(QStringLiteral("messageId")).toString();
    const quint64 parent = session_->threadParent(place.toULongLong());
    if (parent != 0) {
        const model::Thread thread = threadController_->knownThread(place.toULongLong());
        if (thread.id != 0) threadController_->openAt(thread, message);
        else channelController_->openMessage(QString::number(parent), message);
        return;
    }
    channelController_->openMessage(place, message);
}

}
