#include "MediaController.h"
#include "src/ui/Menu.h"

#include "src/controllers/ComposerAttachments.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/ReactionController.h"
#include "src/controllers/ThreadController.h"
#include "src/controllers/UiController.h"
#include "src/model/ChannelType.h"
#include "src/model/Media.h"
#include "src/model/Role.h"
#include "src/model/Thread.h"
#include "src/network/BlockedUsers.h"
#include "src/network/LinkPreviewFetcher.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/Attachments/FileGlyph.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/Media/MediaDialogs.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/CardText.h"
#include "src/utils/LinkPreviewPrefs.h"
#include "src/utils/NCCrypt.h"

#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>

namespace synapsys::controller {

namespace media = synapsys::model::media;
using synapsys::utils::MessageMarkup::Attachment;
using synapsys::utils::MessageMarkup::FileAttachment;
using synapsys::utils::MessageMarkup::LinkPreview;
namespace markup = synapsys::utils::MessageMarkup;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("MediaController", key); }

    /** @brief Whose the bar's buttons are while a media channel is open. */
    constexpr const char* kOwner = "media";

    /** @brief The filters, in the order the gallery offers them, as the server writes them. */
    const char* const kFilterKeys[] = { "all", "picture", "video", "link" };

    QString filterKey(int filter) { return QString::fromLatin1(kFilterKeys[std::clamp(filter, 0, 3)]); }

    /** @return Whether an item of @p kind shows in a gallery filtered by @p filter. */
    bool shows(int filter, const QString& kind) { return filter == 0 || filterKey(filter) == kind; }
}

MediaController::MediaController(ChatPage* page, UiController* uiController, MessageController* messageController,
                                 network::SocketManager* socketManager, session::ClientSession* session,
                                 network::AttachmentTransfer* transfer, ThreadController* threadController,
                                 ReactionController* reactions, ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), messageController_(messageController),
      socketManager_(socketManager), session_(session), transfer_(transfer), threadController_(threadController),
      reactions_(reactions), prompts_(prompts) {
    Q_ASSERT(page_ && uiController_ && messageController_ && socketManager_ && session_ && transfer_ && threadController_
             && reactions_ && prompts_);

    files_ = new ComposerAttachments(nullptr, transfer_, prompts_, this);
    // A link's picture that cannot be taken is left out, said nothing about.
    linkPicture_ = new ComposerAttachments(nullptr, transfer_, nullptr, this);
    fetcher_ = new network::LinkPreviewFetcher(this);
}

void MediaController::setMaxFileBytes(qint64 bytes) {
    maxFileBytes_ = bytes;
    files_->setMaxFileBytes(bytes);
    linkPicture_->setMaxFileBytes(bytes);
}

bool MediaController::mediaOpen() const {
    const quint64 channel = session_->currentChannelId();
    return page_ && session_->currentDmPeerId().isEmpty() && channel != 0 && session_->threadParent(channel) == 0
        && session_->channelType(channel) == model::ChannelType::Media;
}

void MediaController::connectSignals() {
    MediaView* view = page_->mediaView();
    ChannelBar* bar = page_->channelBar();

    // After the channel is open and its bar says so.
    auto later = [this] { QMetaObject::invokeMethod(this, &MediaController::placeChanged, Qt::QueuedConnection); };
    connect(session_, &session::ClientSession::currentChannelChanged, this, later);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(session_, &session::ClientSession::permissionsChanged, this, later);
    connect(session_, &session::ClientSession::cleared, this, [this] {
        channel_.clear();
        order_.clear();
        sealed_.clear();
        comments_.clear();
        threadsAsked_.clear();
        uploads_.clear();
        uploading_ = false;
        link_.reset();
        files_->clear();
        linkPicture_->clear();
        fetcher_->cancel();
        if (page_) page_->mediaView()->clear();
    });

    // Whose uploads show follows who is blocked.
    connect(&network::BlockedUsers::instance(), &network::BlockedUsers::changed, this, [this] { refreshView(); });

    // The bar: "Upload", and "Add link" beside it.
    connect(bar->actionButton(), &QPushButton::clicked, this, [this, bar] {
        if (bar->actionButton()->property("owner").toString() == QLatin1String(kOwner)) pickFiles();
    });
    connect(bar->secondaryButton(), &QPushButton::clicked, this, [this, bar] {
        if (bar->secondaryButton()->property("owner").toString() == QLatin1String(kOwner)) addLink();
    });

    // The view.
    connect(view, &MediaView::filterChanged, this, [this](int filter) {
        if (!mediaOpen()) return;
        filter_ = filter;
        filters_.insert(channel_, filter);
        page_->mediaView()->showGallery();
        requestPage(false);
    });
    connect(view, &MediaView::moreWanted, this, [this] { if (more_ && !loading_) requestPage(true); });
    connect(view, &MediaView::itemActivated, view, &MediaView::openItem);
    connect(view, &MediaView::backRequested, view, &MediaView::showGallery);
    connect(view, &MediaView::linkOpenRequested, uiController_, &UiController::openMessageLink);
    connect(view, &MediaView::reactionToggled, this, [this](const QString& id, const QString& key, bool on) {
        reactions_->sendToChannel(id, key, on);
    });
    connect(view, &MediaView::reactionPickerRequested, this, [this](const QString& id, const QRect& anchor) {
        reactions_->pick(anchor, [this, id](const QString& key) {
            // Added, or taken back if it is already this account's.
            const quint64 me = static_cast<quint64>(session_->user().userId());
            bool mine = false;
            const QVector<model::Reaction> reactions = sealed_.value(id).reactions();
            for (const model::Reaction& r : reactions)
                if (r.key == key) mine = r.users.contains(me);
            reactions_->sendToChannel(id, key, !mine);
        });
    });
    connect(view, &MediaView::commentsRequested, this, [this](const QString& id) {
        const auto it = sealed_.constFind(id);
        if (it == sealed_.constEnd()) return;
        threadController_->commentOnMessage(id, it->threadId(), itemFrom(*it).title);
    });
    connect(view, &MediaView::menuRequested, this, &MediaController::showMenu);

    // What the server says.
    connect(messageController_, &MessageController::mediaFrame, this, &MediaController::handleFrame);
    connect(messageController_, &MessageController::channelMessageArrived, this, [this](const model::Message& m) {
        if (!mediaOpen() || m.channelId() != channel_ || m.kind() != media::kMedia || m.deleted()) return;
        if (!shows(filter_, m.target()) || sealed_.contains(m.id())) return;

        keep(m, true);
        refreshView();
    });
    connect(messageController_, &MessageController::messageEdited, this,
            [this](const QString& id, const QString& content, const QString& channelId) {
        const auto it = sealed_.find(id);
        if (it == sealed_.end() || channelId != channel_) return;

        model::Message changed = *it;
        changed.setContent(content);
        *it = changed;
        page_->mediaView()->updateItem(itemFrom(changed));
    });
    connect(messageController_, &MessageController::messageDeleted, this, [this](const QString& id, const QString& channelId, bool) {
        if (channelId != channel_ || !sealed_.remove(id)) return;
        order_.removeAll(id);
        refreshView();
    });
    connect(messageController_, &MessageController::bulkMessagesChanged, this, [this](const QString& channelId) {
        if (mediaOpen() && channelId == channel_) requestPage(false);
    });
    connect(messageController_, &MessageController::reactionChanged, this,
            [this](const QString& channelId, const QString& id, const QString& key, quint64 userId, bool on) {
        const auto it = sealed_.find(id);
        if (channelId != channel_ || it == sealed_.end()) return;

        QVector<model::Reaction> reactions = it->reactions();
        auto r = std::find_if(reactions.begin(), reactions.end(), [&key](const model::Reaction& x) { return x.key == key; });
        if (on) {
            if (r == reactions.end()) reactions.append({ key, { userId } });
            else if (!r->users.contains(userId)) r->users.append(userId);
        } else if (r != reactions.end()) {
            r->users.removeAll(userId);
            if (r->users.isEmpty()) reactions.erase(r);
        }

        it->setReactions(reactions);
        page_->mediaView()->updateItem(itemFrom(*it));
    });
    connect(messageController_, &MessageController::reactionCleared, this,
            [this](const QString& channelId, const QString& id, const QString& key) {
        const auto it = sealed_.find(id);
        if (channelId != channel_ || it == sealed_.end()) return;

        QVector<model::Reaction> reactions = it->reactions();
        reactions.erase(std::remove_if(reactions.begin(), reactions.end(), [&key](const model::Reaction& r) { return r.key == key; }),
                        reactions.end());
        it->setReactions(reactions);
        page_->mediaView()->updateItem(itemFrom(*it));
    });

    // Its comments: a thread started from it, made, written in or deleted.
    connect(messageController_, &MessageController::threadChanged, this,
            [this](const model::Thread& t, const QString&) { noteThread(t); });
    connect(messageController_, &MessageController::threadsListed, this,
            [this](const QString&, int, const QVector<model::Thread>& threads, bool) {
        for (const model::Thread& t : threads) noteThread(t);
    });
    connect(messageController_, &MessageController::threadDeleted, this, [this](const QString& threadId, const QString&) {
        for (auto it = sealed_.begin(); it != sealed_.end(); ++it) {
            if (it->threadId() != threadId) continue;
            it->setThreadId(QString());
            comments_.remove(it.key());
            page_->mediaView()->updateItem(itemFrom(*it));
        }
    });

    // Uploads, one after another.
    connect(files_, &ComposerAttachments::allUploaded, this, &MediaController::finishUpload);
    connect(files_, &ComposerAttachments::uploadFailed, this, [this](const QString& error) {
        files_->clear();
        uploading_ = false;
        ++uploadsDone_;
        prompts_->warn(text("messageBox.mediaFailed.title"), error);
        nextUpload();
    });

    // A link: its preview, then its picture, then it.
    connect(fetcher_, &network::LinkPreviewFetcher::ready, this,
            [this](const QString& link, const LinkPreview& preview, const QByteArray& image) {
        if (!link_ || link != link_->link) return;

        link_->preview = preview;
        link_->preview.url = link;
        if (link_->title.isEmpty()) link_->title = preview.title.simplified().left(media::kMaxTitleChars);
        if (!image.isEmpty()) {
            linkPicture_->clear();
            linkPicture_->addData(image, QStringLiteral("preview"), QString());
            if (!linkPicture_->isEmpty()) return;   // its picture goes up first
        }

        sendItem(link_->channelId, QStringLiteral("link"), link_->title, markup::withLinkPreview(link_->preview, QString()), {});
        link_.reset();
        refreshStatus();
    });
    connect(fetcher_, &network::LinkPreviewFetcher::failed, this, [this](const QString& link) {
        if (!link_ || link != link_->link) return;
        sendPlainLink();
    });
    connect(linkPicture_, &ComposerAttachments::allUploaded, this, [this] {
        if (!link_) {
            linkPicture_->clear();
            return;
        }

        const QVector<Attachment> pictures = linkPicture_->attachments();
        const QStringList ids = linkPicture_->attachmentIds();
        if (!pictures.isEmpty()) link_->preview.imageId = pictures.first().id;
        const QString body = markup::withAttachments(pictures, markup::withLinkPreview(link_->preview, QString()));
        sendItem(link_->channelId, QStringLiteral("link"), link_->title, body, ids);
        linkPicture_->commitSent(false, true);
        link_.reset();
        refreshStatus();
    });
    connect(linkPicture_, &ComposerAttachments::uploadFailed, this, [this](const QString&) {
        // Without its picture, then.
        linkPicture_->clear();
        if (!link_) return;
        link_->preview.imageId.clear();
        sendItem(link_->channelId, QStringLiteral("link"), link_->title, markup::withLinkPreview(link_->preview, QString()), {});
        link_.reset();
        refreshStatus();
    });

    connect(socketManager_, &network::SocketManager::reconnected, this, [this] {
        if (mediaOpen()) requestPage(false);
    });
}

void MediaController::placeChanged() {
    if (!page_) return;
    ChannelBar* bar = page_->channelBar();
    QPushButton* action = bar->actionButton();
    QPushButton* secondary = bar->secondaryButton();

    if (!mediaOpen()) {
        for (QPushButton* b : { action, secondary }) {
            if (b->property("owner").toString() != QLatin1String(kOwner)) continue;
            b->hide();
            b->setProperty("owner", QVariant());
        }
        // A player here stops; the gallery is asked for again when the channel opens again.
        if (!channel_.isEmpty()) page_->mediaView()->showGallery();
        channel_.clear();
        return;
    }

    const quint64 channel = session_->currentChannelId();
    const bool mayAdd = session_->canIn(channel, model::CreateMedia);
    action->setProperty("owner", QString::fromLatin1(kOwner));
    action->setText(text("button.mediaUpload"));
    action->setVisible(mayAdd);
    secondary->setProperty("owner", QString::fromLatin1(kOwner));
    secondary->setText(text("button.mediaAddLink"));
    secondary->setVisible(mayAdd);
    bar->setTabs({}, -1);

    MediaView* view = page_->mediaView();
    view->setOwnUserId(static_cast<quint64>(session_->user().userId()));
    view->setCanReact(session_->canIn(channel, model::SendMessages));

    const QString id = QString::number(channel);
    if (id == channel_) {
        // Only what may be done here changed.
        refreshView();
        return;
    }

    // Another gallery: from the start, nothing open.
    channel_ = id;
    filter_ = filters_.value(id, 0);
    view->setFilter(filter_);
    view->showGallery();
    requestPage(false);
    refreshStatus();
}

void MediaController::requestPage(bool more) {
    if (channel_.isEmpty() || !socketManager_->isConnected()) return;

    QJsonObject request{ {"channelId", channel_}, {"filter", filterKey(filter_)} };
    const QString before = more && !order_.isEmpty() ? order_.last() : QString();
    if (!before.isEmpty()) request["before"] = before;

    if (!more) {
        order_.clear();
        sealed_.clear();
        page_->mediaView()->setItems({}, false);
        page_->mediaView()->showMessage(text("label.mediaLoading"));
    }
    asked_ = channel_ + QLatin1Char('|') + filterKey(filter_) + QLatin1Char('|') + before;
    loading_ = true;
    send(MAGIC_MEDIA_LIST, request);
}

void MediaController::handleFrame(quint32 magic, const QJsonObject& obj) {
    if (magic != MAGIC_MEDIA_LIST_RESPONSE || !page_) return;

    // Only the page last asked for: a filter changed meanwhile makes an earlier answer stale.
    const QString answered = obj["channelId"].toString() + QLatin1Char('|') + obj["filter"].toString() + QLatin1Char('|')
                           + obj["before"].toString();
    const bool ok = obj["status"].toString() == QLatin1String("success");
    if (ok && answered != asked_) return;
    if (!ok && obj["channelId"].toString() != channel_) return;
    loading_ = false;

    if (!ok) {
        page_->mediaView()->showMessage(messageController_->getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        return;
    }

    for (const QJsonValue& v : obj["items"].toArray()) {
        const model::Message m = model::Message::fromJsonObject(v.toObject());
        if (m.kind() != media::kMedia || m.id().isEmpty() || m.channelId() != channel_ || sealed_.contains(m.id())) continue;
        keep(m, false);
    }
    more_ = obj["more"].toBool();
    refreshView();
    askThreads();
}

void MediaController::keep(const model::Message& sealed, bool front) {
    sealed_.insert(sealed.id(), sealed);
    if (front) order_.prepend(sealed.id());
    else order_.append(sealed.id());
}

MediaView::Item MediaController::itemFrom(const model::Message& sealed) const {
    const model::Message opened = messageController_->decryptForDisplay(sealed);
    const media::MediaText words = utils::cards::mediaOf(opened);

    MediaView::Item item;
    item.id = sealed.id();
    item.title = words.title.isEmpty() ? text("label.mediaUntitled") : words.title;

    // What someone blocked reacted with is not counted.
    const auto& blocks = network::BlockedUsers::instance();
    for (model::Reaction r : sealed.reactions()) {
        r.users.erase(std::remove_if(r.users.begin(), r.users.end(),
                                     [&blocks](quint64 id) { return blocks.contains(QString::number(id)); }),
                      r.users.end());
        if (!r.users.isEmpty()) item.reactions.append(r);
    }
    item.threadId = sealed.threadId();
    item.comments = comments_.value(sealed.id());

    // Who added it, and what it is: how long, how large, from where.
    const QString who = uiController_->getMessageModel()->nameForUserId(sealed.userId());
    const QString by = who.isEmpty() ? sealed.username() : who;
    const QVector<Attachment> pictures = markup::attachments(words.body);
    QStringList meta;
    if (sealed.target() == QLatin1String("video")) {
        item.kind = MediaView::Kind::Video;
        for (const FileAttachment& f : markup::files(words.body))
            if (f.kind == FileAttachment::Kind::Video) {
                item.video = f;
                break;
            }
        for (const Attachment& a : pictures)
            if (a.id == item.video.posterId) item.picture = a;
        meta << text("label.mediaUploadedBy").arg(by);
        if (item.video.durationMs > 0) meta << FileGlyph::durationText(item.video.durationMs);
        if (item.video.bytes > 0) meta << FileGlyph::sizeText(item.video.bytes);
    } else if (sealed.target() == QLatin1String("link")) {
        item.kind = MediaView::Kind::Link;
        item.link = markup::linkPreview(words.body);
        for (const Attachment& a : pictures)
            if (!item.link.imageId.isEmpty() && a.id == item.link.imageId) item.picture = a;
        meta << text("label.mediaAddedBy").arg(by);
        const QString host = QUrl(item.link.url).host();
        if (!host.isEmpty()) meta << host;
    } else {
        item.kind = MediaView::Kind::Picture;
        if (!pictures.isEmpty()) item.picture = pictures.first();
        meta << text("label.mediaUploadedBy").arg(by);
        if (item.picture.width > 0 && item.picture.height > 0)
            meta << QStringLiteral("%1 × %2").arg(item.picture.width).arg(item.picture.height);
        if (item.picture.bytes > 0) meta << FileGlyph::sizeText(item.picture.bytes);
    }
    item.meta = meta.join(QStringLiteral(" · "));

    // Its maker changes its title or deletes it; a moderator deletes it.
    const quint64 me = static_cast<quint64>(session_->user().userId());
    item.mayChange = sealed.userId() == me || session_->canIn(channel_.toULongLong(), model::ManageMedia);
    return item;
}

void MediaController::refreshView() {
    if (!page_ || !mediaOpen()) return;

    QVector<MediaView::Item> items;
    items.reserve(order_.size());
    for (const QString& id : std::as_const(order_))
        if (const auto it = sealed_.constFind(id);
            it != sealed_.constEnd() && !network::BlockedUsers::instance().contains(QString::number(it->userId())))
            items.append(itemFrom(*it));

    MediaView* view = page_->mediaView();
    view->setItems(items, more_);
    view->showMessage(items.isEmpty() && !loading_ ? text(filter_ == 0 ? "label.mediaEmpty" : "label.mediaEmptyFilter") : QString());
}

void MediaController::askThreads() {
    // The items' comment counts: their threads, by id, a batch at a time.
    QJsonArray ids;
    auto flush = [&] {
        if (ids.isEmpty()) return;
        send(MAGIC_THREAD_LIST, QJsonObject{ {"channelId", channel_}, {"ids", ids} });
        ids = QJsonArray();
    };
    for (const QString& id : std::as_const(order_)) {
        const QString thread = sealed_.value(id).threadId();
        if (thread.isEmpty() || threadsAsked_.contains(thread)) continue;
        threadsAsked_.insert(thread);
        ids.append(thread);
        if (ids.size() == 50) flush();
    }
    flush();
}

void MediaController::noteThread(const model::Thread& thread) {
    if (thread.starterMessageId == 0) return;

    const QString starter = QString::number(thread.starterMessageId);
    const auto it = sealed_.find(starter);
    if (it == sealed_.end()) return;

    it->setThreadId(QString::number(thread.id));
    comments_.insert(starter, thread.messageCount);
    page_->mediaView()->updateItem(itemFrom(*it));
}

void MediaController::showMenu(const QString& itemId, const QPoint& at) {
    const auto it = sealed_.constFind(itemId);
    if (it == sealed_.constEnd() || !page_) return;

    const model::Message sealed = *it;
    const quint64 me = static_cast<quint64>(session_->user().userId());
    const bool own = sealed.userId() == me;
    const bool manage = session_->canIn(channel_.toULongLong(), model::ManageMedia);

    synapsys::ui::Menu menu(page_);
    if (own) {
        menu.addAction(synapsys::ui::menuIcon(u"edit"), text("action.mediaRename"), this, [this, itemId] {
            const auto found = sealed_.constFind(itemId);
            if (found == sealed_.constEnd()) return;
            const media::MediaText was = utils::cards::mediaOf(messageController_->decryptForDisplay(*found));
            const QString channelId = channel_;
            synapsys::ui::askForText(page_, text("dialog.mediaRename.title"), text("label.mediaTitle"), was.title,
                                     [this, itemId, channelId, was](const QString& typed) {
                const QString title = typed.simplified().left(media::kMaxTitleChars);
                if (title.isEmpty() || title == was.title) return;

                // Its words change; what it shows stays as it was.
                media::MediaText now = was;
                now.title = title;
                const QString sealed = seal(channelId, QString::fromUtf8(QJsonDocument(now.toJson()).toJson(QJsonDocument::Compact)));
                if (sealed.isEmpty()) return;
                send(MAGIC_MSG_EDIT, QJsonObject{ {"messageId", itemId}, {"channelId", channelId}, {"content", sealed} });
            });
        });
    }

    if (own || manage) {
        menu.addSeparator();
        synapsys::ui::Menu::markDanger(menu.addAction(text("action.mediaDelete"), this, [this, itemId] {
            const QString channelId = channel_;
            synapsys::ui::askToConfirm(page_, text("dialog.mediaDelete.title"), text("label.mediaDeleteBody"), [this, itemId, channelId] {
                send(MAGIC_MSG_DELETE, QJsonObject{ {"messageId", itemId}, {"channelId", channelId} });
            });
        }), u"del");
    }

    if (menu.isEmpty()) return;
    menu.exec(at);
}

void MediaController::pickFiles() {
    if (!mediaOpen()) return;
    const quint64 channel = session_->currentChannelId();
    if (!session_->canIn(channel, model::CreateMedia) || !session_->canIn(channel, model::AttachFiles)) {
        prompts_->warn(text("messageBox.mediaFailed.title"), messageController_->getErrorMessage(QStringLiteral("FORBIDDEN")));
        return;
    }

    // Remembered, the way a file picker is expected to remember.
    QSettings settings;
    const QString start = settings.value(QStringLiteral("composer/attachDir"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
    const QStringList paths = QFileDialog::getOpenFileNames(page_->window(), text("dialog.mediaPick.title"), start,
        text("dialog.mediaPick.filter") + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif *.mp4 *.m4v *.mov *.webm *.mkv *.avi *.ogv);;")
            + QCoreApplication::translate("ComposerAttachments", "dialog.attachImage.filter")
            + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif);;")
            + QCoreApplication::translate("ComposerAttachments", "dialog.attachFiles.filterVideos")
            + QStringLiteral(" (*.mp4 *.m4v *.mov *.webm *.mkv *.avi *.ogv)"));
    if (paths.isEmpty() || !mediaOpen()) return;
    settings.setValue(QStringLiteral("composer/attachDir"), QFileInfo(paths.first()).absolutePath());

    auto* dialog = new MediaUploadDialog(paths);
    const QString channelId = channel_;
    connect(dialog, &QDialog::accepted, this, [this, dialog, channelId] {
        const QStringList kept = dialog->paths();
        const QStringList titles = dialog->titles();
        for (int i = 0; i < kept.size(); ++i) uploads_.append({ channelId, kept[i], titles.value(i) });
        uploadsTotal_ += int(kept.size());
        nextUpload();
    });
    synapsys::ui::Overlay::open(dialog, page_->window());
}

void MediaController::nextUpload() {
    if (uploading_) return;

    while (!uploads_.isEmpty()) {
        current_ = uploads_.takeFirst();
        files_->clear();
        files_->addFiles({ current_.path }, QString());
        if (!files_->isEmpty()) {
            uploading_ = true;
            refreshStatus();
            return;
        }
        // Not taken: it said why. On to the next.
        ++uploadsDone_;
    }

    // All done.
    uploadsDone_ = 0;
    uploadsTotal_ = 0;
    refreshStatus();
}

void MediaController::finishUpload() {
    if (!uploading_) return;
    uploading_ = false;
    ++uploadsDone_;

    // A video with its poster, or one picture; anything else is not for a gallery.
    const QVector<Attachment> pictures = files_->attachments();
    const QVector<FileAttachment> files = files_->files();
    const bool video = files.size() == 1 && files.first().kind == FileAttachment::Kind::Video;
    const bool picture = files.isEmpty() && pictures.size() == 1;
    if (!video && !picture) {
        files_->clear();
        prompts_->warn(text("messageBox.mediaFailed.title"), text("label.mediaNotMedia").arg(QFileInfo(current_.path).fileName()));
        nextUpload();
        return;
    }

    const QString body = markup::withAttachments(pictures, markup::withFiles(files, QString()));
    sendItem(current_.channelId, video ? QStringLiteral("video") : QStringLiteral("picture"), current_.title, body,
             files_->attachmentIds());
    files_->commitSent(false, true);
    nextUpload();
}

void MediaController::addLink() {
    if (!mediaOpen()) return;
    if (!session_->canIn(session_->currentChannelId(), model::CreateMedia)) return;
    if (link_) {
        prompts_->info(text("messageBox.mediaBusy.title"), text("label.mediaLinkBusy"));
        return;
    }

    auto* dialog = new MediaLinkDialog;
    const QString channelId = channel_;
    connect(dialog, &QDialog::accepted, this, [this, dialog, channelId] {
        const QString link = dialog->link();
        if (!MediaLinkDialog::isAcceptable(link) || link_) return;

        link_ = PendingLink{ channelId, link, dialog->title(), LinkPreview{} };
        refreshStatus();

        // Fetching tells the site the link is being shared; with previews
        // off, this device never asks, here no more than in the composer.
        if (!utils::LinkPreviewPrefs::enabled()) {
            sendPlainLink();
            return;
        }
        fetcher_->fetch(link);
    });
    synapsys::ui::Overlay::open(dialog, page_->window());
}

void MediaController::sendPlainLink() {
    if (!link_) return;

    // Nothing the site would say: the link alone, by its host, named as it was asked to be.
    const QUrl url(link_->link);
    LinkPreview plain;
    plain.url = link_->link;
    plain.site = url.host();
    plain.title = link_->title.isEmpty() ? url.host() : link_->title;
    sendItem(link_->channelId, QStringLiteral("link"), plain.title, markup::withLinkPreview(plain, QString()), {});
    link_.reset();
    refreshStatus();
}

void MediaController::sendItem(const QString& channelId, const QString& kind, const QString& title, const QString& markupText,
                               const QStringList& attachmentIds) {
    media::MediaText words;
    words.title = title.simplified().left(media::kMaxTitleChars);
    words.body = markupText;
    const QString sealed = seal(channelId, QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)));
    if (sealed.isEmpty()) {
        prompts_->warn(text("messageBox.mediaFailed.title"), messageController_->getErrorMessage(QStringLiteral("ACTION_FAILED")));
        return;
    }

    QJsonObject request{ {"content", sealed}, {"channelId", channelId}, {"kind", media::kMedia}, {"media", kind},
                         {"attachments", QJsonArray::fromStringList(attachmentIds)} };
    send(MAGIC_CHAT_SEND, request);
}

void MediaController::refreshStatus() {
    if (!page_) return;

    QString words;
    if (uploadsTotal_ > 0) words = text("label.mediaUploading").arg(std::min(uploadsDone_ + 1, uploadsTotal_)).arg(uploadsTotal_);
    else if (link_) words = text("label.mediaAddingLink");
    page_->mediaView()->setStatus(words);
}

QString MediaController::seal(const QString& channelId, const QString& plain) const {
    if (!messageController_->hasChannelKey(channelId)) return {};
    return QString::fromStdString(NCCrypt(messageController_->getChannelKey(channelId)).msgEncrypt(plain.toStdString()));
}

void MediaController::send(quint32 magic, const QJsonObject& request) {
    if (!socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
