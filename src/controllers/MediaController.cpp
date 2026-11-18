#include "MediaController.h"
#include "src/ui/Menu.h"

#include "src/utils/TextSanitize.h"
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
#include "src/shared/SecureProtocol.h"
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
#include "src/ui/components/elements/Media/SoundQueue.h"
#include "src/utils/AudioSniff.h"
#include "src/utils/CardText.h"
#include "src/utils/LinkPreviewPrefs.h"
#include "src/shared/NCCrypt.h"

#include <QTimer>
#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenu>
#include <QPushButton>
#include <QRandomGenerator>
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
    const char* const kFilterKeys[] = { "all", "picture", "video", "audio", "link" };

    QString filterKey(int filter) { return QString::fromLatin1(kFilterKeys[std::clamp(filter, 0, 4)]); }

    /** @brief The tab that shows albums, not items. */
    constexpr int kAlbumsTab = 5;

    /** @return Whether an item of @p kind shows in a gallery filtered by @p filter. */
    bool shows(int filter, const QString& kind) { return filter == 0 || (filter != kAlbumsTab && filterKey(filter) == kind); }

    /** @brief What the picker's pages of the gallery are told apart by. */
    const QString kPickerRef = QStringLiteral("picker");

    QString kindIcon(MediaView::Kind kind) {
        switch (kind) {
            case MediaView::Kind::Video: return QStringLiteral(":/icons/assets/icons/media/play.svg");
            case MediaView::Kind::Audio: return QStringLiteral(":/icons/assets/icons/media/wave.svg");
            case MediaView::Kind::Link:  return QStringLiteral(":/icons/assets/icons/media/external.svg");
            case MediaView::Kind::Picture: break;
        }
        return QStringLiteral(":/icons/assets/icons/media/picture.svg");
    }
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
    coverPicture_ = new ComposerAttachments(nullptr, transfer_, prompts_, this);
    fetcher_ = new network::LinkPreviewFetcher(this);

    // One ask for a burst of changes to an album, and one look at it.
    albumRefresh_ = new QTimer(this);
    albumRefresh_->setSingleShot(true);
    albumRefresh_->setInterval(400);
    connect(albumRefresh_, &QTimer::timeout, this, [this] {
        const bool reopen = std::exchange(albumReopen_, false);
        if (!mediaOpen()) return;

        askAlbums();
        if (reopen && !openAlbum_.isEmpty()) openAlbum(openAlbum_);
    });
}

void MediaController::setMaxFileBytes(qint64 bytes) {
    maxFileBytes_ = bytes;
    files_->setMaxFileBytes(bytes);
    linkPicture_->setMaxFileBytes(bytes);
    coverPicture_->setMaxFileBytes(bytes);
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
        albumSealed_.clear();
        opened_.clear();
        albumRefresh_->stop();
        uploads_.clear();
        uploading_ = false;
        uploadsDone_ = 0;
        uploadsTotal_ = 0;
        current_ = {};
        link_.reset();
        files_->clear();
        linkPicture_->clear();
        coverPicture_->clear();
        coverJob_.reset();
        fetcher_->cancel();
        albums_.clear();
        mayCreateAlbum_ = false;
        filters_.clear();
        pickerBefore_.clear();
        openAlbum_.clear();
        albumItems_.clear();
        if (picker_) picker_->reject();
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
        if (filter == kAlbumsTab) {
            page_->mediaView()->showAlbumGrid();
            askAlbums();
            return;
        }
        requestPage(false);
    });
    connect(view, &MediaView::moreWanted, this, [this] { if (more_ && !loading_) requestPage(true); });
    connect(view, &MediaView::itemActivated, view, &MediaView::openItem);
    connect(view, &MediaView::backRequested, this, [this, view] {
        view->goBack();
        if (!view->albumOpen()) openAlbum_.clear();
        if (!view->albumOpen() && filter_ == kAlbumsTab) view->showAlbumGrid();
    });

    // Albums: their cards, and one open.
    MediaAlbumPage* album = view->albumPage();
    connect(view->albumGrid(), &MediaAlbumGrid::albumActivated, this, &MediaController::openAlbum);
    connect(view->albumGrid(), &MediaAlbumGrid::newRequested, this, [this] { pickForAlbum(QString()); });
    connect(album, &MediaAlbumPage::albumActivated, this, &MediaController::openAlbum);
    connect(album, &MediaAlbumPage::newRequested, this, [this] { pickForAlbum(QString()); });
    connect(album, &MediaAlbumPage::backRequested, this, [this, view] {
        openAlbum_.clear();
        view->showGallery();
        if (filter_ == kAlbumsTab) view->showAlbumGrid();
    });
    connect(album, &MediaAlbumPage::playAllRequested, this, [this] { playAlbum(QString()); });
    connect(album, &MediaAlbumPage::shuffleRequested, this, [this] { playAlbum(QString(), true); });

    // What plays, wherever one is: its bar goes where one can see it.
    connect(page_->sounds(), &SoundQueue::currentChanged, this, &MediaController::placeSounds);
    connect(page_, &ChatPage::soundPlacementChanged, this, &MediaController::placeSounds);
    connect(page_->sideDock(), &MediaDock::sourceRequested, this, [this](const QString& channelId) { emit openChannelRequested(channelId); });
    connect(album, &MediaAlbumPage::itemActivated, this, [this, view](const QString& id) {
        // A sound plays in the dock, the album queued after it; anything else opens.
        for (const MediaView::Item& i : std::as_const(albumItems_))
            if (i.id == id && i.kind == MediaView::Kind::Audio) {
                playAlbum(id);
                return;
            }
        view->openItem(id);
    });
    connect(album, &MediaAlbumPage::itemMenuRequested, this, &MediaController::showAlbumItemMenu);
    connect(album, &MediaAlbumPage::addRequested, this, [this] { pickForAlbum(openAlbum_); });
    connect(album, &MediaAlbumPage::coverRequested, this, &MediaController::showCoverMenu);
    connect(album, &MediaAlbumPage::renameRequested, this, [this] {
        const auto it = std::find_if(albums_.cbegin(), albums_.cend(), [this](const MediaAlbum& a) { return a.id == openAlbum_; });
        if (it == albums_.cend()) return;
        const QString albumId = openAlbum_, channelId = channel_, was = it->name;
        synapsys::ui::askForText(page_, text("dialog.albumRename.title"), text("label.albumName"), was,
                                 [this, albumId, channelId, was](const QString& typed) {
            const QString name = typed.simplified().left(media::kMaxAlbumNameChars);
            if (name.isEmpty() || name == was) return;
            const QString sealed = seal(channelId, name);
            if (!sealed.isEmpty()) editAlbum({ {"op", "rename"}, {"albumId", albumId}, {"name", sealed} });
        });
    });
    connect(album, &MediaAlbumPage::deleteRequested, this, [this] {
        const QString albumId = openAlbum_;
        synapsys::ui::askToConfirm(page_, text("dialog.albumDelete.title"), text("label.albumDeleteBody"), [this, albumId] {
            editAlbum({ {"op", "delete"}, {"albumId", albumId} });
        });
    });
    connect(view, &MediaView::linkOpenRequested, uiController_, &UiController::openMessageLink);
    connect(view, &MediaView::reactionToggled, this, [this](const QString& id, const QString& key, bool on) {
        reactions_->sendToChannel(id, key, on);
    });
    connect(view, &MediaView::reactionPickerRequested, this, [this](const QString& id, const QRect& anchor) {
        reactions_->pick(anchor, [this, id](const QString& key) {
            // Added, or taken back if it is already this account's.
            const quint64 me = static_cast<quint64>(session_->user().userId());
            bool mine = false;
            const QVector<model::Reaction> reactions = sealedOf(id).reactions();
            for (const model::Reaction& r : reactions)
                if (r.key == key) mine = r.users.contains(me);
            reactions_->sendToChannel(id, key, !mine);
        });
    });
    connect(view, &MediaView::commentsRequested, this, [this](const QString& id) {
        const model::Message* found = sealedFind(id);
        if (!found) return;
        threadController_->commentOnMessage(id, found->threadId(), itemFrom(*found).title);
    });
    connect(view, &MediaView::menuRequested, this, &MediaController::showMenu);

    // What the server says.
    connect(messageController_, &MessageController::mediaFrame, this, &MediaController::handleFrame);
    connect(messageController_, &MessageController::channelMessageArrived, this, [this](const model::Message& m) {
        if (!mediaOpen() || m.channelId() != channel_ || m.kind() != media::kMedia || m.deleted()) return;
        if (!shows(filter_, m.target()) || sealed_.contains(m.id())) return;

        // One tile in front: the others are not opened again.
        keep(m, true);
        if (network::BlockedUsers::instance().contains(QString::number(m.userId()))) return;
        page_->mediaView()->prependItem(itemFrom(m));
        page_->mediaView()->showMessage(QString());
    });
    connect(messageController_, &MessageController::messageEdited, this,
            [this](const QString& id, const QString& content, const QString& channelId) {
        // An item of the album open: asked for again, its new title with it.
        if (channelId == channel_ && !openAlbum_.isEmpty()
            && std::any_of(albumItems_.cbegin(), albumItems_.cend(), [&id](const MediaView::Item& i) { return i.id == id; }))
            scheduleAlbumRefresh(true);

        model::Message* found = sealedFind(id);
        if (!found || channelId != channel_) return;
        const auto it = found;

        model::Message changed = *it;
        changed.setContent(content);
        *it = changed;
        page_->mediaView()->updateItem(itemFrom(changed));
    });
    connect(messageController_, &MessageController::messageDeleted, this, [this](const QString& id, const QString& channelId, bool) {
        if (channelId != channel_) return;
        albumSealed_.remove(id);
        if (!sealed_.remove(id)) return;
        order_.removeAll(id);
        page_->mediaView()->removeItem(id);
        if (order_.isEmpty()) refreshView();
    });
    connect(messageController_, &MessageController::bulkMessagesChanged, this, [this](const QString& channelId) {
        if (mediaOpen() && channelId == channel_) requestPage(false);
    });
    connect(messageController_, &MessageController::reactionChanged, this,
            [this](const QString& channelId, const QString& id, const QString& key, quint64 userId, bool on) {
        model::Message* it = sealedFind(id);
        if (channelId != channel_ || !it) return;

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
        model::Message* it = sealedFind(id);
        if (channelId != channel_ || !it) return;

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
        for (QHash<QString, model::Message>* kept : { &sealed_, &albumSealed_ }) {
            for (auto it = kept->begin(); it != kept->end(); ++it) {
                if (it->threadId() != threadId) continue;
                it->setThreadId(QString());
                comments_.remove(it.key());
                page_->mediaView()->updateItem(itemFrom(*it));
            }
        }
    });

    // A cover, once it is up.
    connect(coverPicture_, &ComposerAttachments::allUploaded, this, &MediaController::finishCover);
    connect(coverPicture_, &ComposerAttachments::uploadFailed, this, [this](const QString& error) {
        coverPicture_->clear();
        coverJob_.reset();
        prompts_->warn(text("messageBox.mediaFailed.title"), error);
    });

    // A picture that passed the first look and could not be prepared: said already, and nothing more is waited for.
    connect(coverPicture_, &ComposerAttachments::lastRefused, this, [this] {
        coverPicture_->clear();
        coverJob_.reset();
    });
    connect(files_, &ComposerAttachments::lastRefused, this, [this] {
        files_->clear();
        uploading_ = false;
        ++uploadsDone_;
        nextUpload();
    });
    connect(linkPicture_, &ComposerAttachments::lastRefused, this, [this] {
        // Without its picture, then.
        linkPicture_->clear();
        if (!link_) return;
        link_->preview.imageId.clear();
        sendItem(link_->channelId, QStringLiteral("link"), link_->title, markup::withLinkPreview(link_->preview, QString()), {});
        link_.reset();
        refreshStatus();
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
        // A player here stops; a sound goes on, in the sidebar. The gallery is asked for again when the channel opens again.
        if (!channel_.isEmpty()) page_->mediaView()->showGallery();
        channel_.clear();
        placeSounds();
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

    // Another gallery: from the start, nothing open; what plays goes on.
    channel_ = id;
    view->setChannelId(id);
    placeSounds();
    filter_ = filters_.value(id, 0);
    openAlbum_.clear();
    albums_.clear();
    view->setFilter(filter_);
    view->showGallery();
    if (filter_ == kAlbumsTab) view->showAlbumGrid();
    else requestPage(false);
    askAlbums();
    refreshStatus();
}

void MediaController::requestPage(bool more) {
    if (channel_.isEmpty() || !socketManager_->isConnected() || filter_ == kAlbumsTab) return;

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
    if (!page_) return;

    switch (magic) {
        case MAGIC_MEDIA_ALBUMS_RESPONSE:
            if (obj["channelId"].toString() == channel_ && obj["status"].toString() == QLatin1String("success")) showAlbums(obj);
            return;
        case MAGIC_MEDIA_ALBUM_RESPONSE:
            showAlbum(obj);
            return;
        case MAGIC_MEDIA_ALBUM_EDIT_RESPONSE:
            if (obj["status"].toString() != QLatin1String("success")) {
                prompts_->warn(text("messageBox.albumFailed.title"), messageController_->getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
                return;
            }
            // A new one opens; the change itself comes back as an update to everyone looking.
            if (obj["op"].toString() == QLatin1String("create")) openAlbum(obj["albumId"].toString());
            return;
        case MAGIC_MEDIA_ALBUM_UPDATE:
            if (obj["channelId"].toString() != channel_ || !mediaOpen()) return;

            // Bursts of them (an album being filled or renamed in a loop) are one ask, and one look at the open album.
            if (obj["albumId"].toString() != openAlbum_ || !obj["gone"].toBool()) {
                scheduleAlbumRefresh(obj["albumId"].toString() == openAlbum_);
                return;
            }

            askAlbums();
            openAlbum_.clear();
            page_->mediaView()->showGallery();
            if (filter_ == kAlbumsTab) page_->mediaView()->showAlbumGrid();
            return;
        case MAGIC_MEDIA_LIST_RESPONSE:
            break;
        default:
            return;
    }

    // The picker's own pages.
    if (obj["ref"].toString() == kPickerRef) {
        if (!picker_ || obj["channelId"].toString() != channel_) return;
        QVector<MediaAlbumPickDialog::Choice> choices;
        const QJsonArray items = obj["items"].toArray();
        for (const QJsonValue& v : items) {
            const model::Message m = model::Message::fromJsonObject(v.toObject());
            if (m.kind() != media::kMedia || m.id().isEmpty() || m.channelId() != channel_) continue;
            pickerBefore_ = m.id();
            if (pickerSkip_.contains(m.id()) || network::BlockedUsers::instance().contains(QString::number(m.userId()))) continue;
            const MediaView::Item item = itemFrom(m);
            choices.append({ item.id, item.title, item.meta, kindIcon(item.kind) });
        }
        picker_->addChoices(choices, obj["more"].toBool());
        return;
    }
    if (!obj["ref"].toString().isEmpty()) return;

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

    // A page after the ones shown adds its own tiles; a first page is the whole gallery.
    const bool next = !obj["before"].toString().isEmpty() && !order_.isEmpty();
    QVector<MediaView::Item> added;
    for (const QJsonValue& v : obj["items"].toArray()) {
        const model::Message m = model::Message::fromJsonObject(v.toObject());
        if (m.kind() != media::kMedia || m.id().isEmpty() || m.channelId() != channel_ || sealed_.contains(m.id())) continue;
        keep(m, false);
        if (next && !network::BlockedUsers::instance().contains(QString::number(m.userId()))) added.append(itemFrom(m));
    }
    more_ = obj["more"].toBool();
    if (next) page_->mediaView()->appendItems(added, more_);
    else refreshView();
    askThreads();
}

void MediaController::keep(const model::Message& sealed, bool front) {
    sealed_.insert(sealed.id(), sealed);
    if (front) order_.prepend(sealed.id());
    else order_.append(sealed.id());
}

const model::Message* MediaController::sealedFind(const QString& id) const {
    if (const auto it = sealed_.constFind(id); it != sealed_.constEnd()) return &*it;
    if (const auto it = albumSealed_.constFind(id); it != albumSealed_.constEnd()) return &*it;
    return nullptr;
}

model::Message* MediaController::sealedFind(const QString& id) {
    return const_cast<model::Message*>(std::as_const(*this).sealedFind(id));
}

model::Message MediaController::sealedOf(const QString& id) const {
    const model::Message* found = sealedFind(id);
    return found ? *found : model::Message();
}

void MediaController::scheduleAlbumRefresh(bool reopen) {
    albumReopen_ = albumReopen_ || reopen;
    albumRefresh_->start();
}

MediaView::Item MediaController::itemFrom(const model::Message& sealed) const {
    // Opened once per version of its words: an album asked for again does not open every item again.
    auto kept = opened_.find(sealed.id());
    if (kept == opened_.end() || kept->first != sealed.content()) {
        if (opened_.size() >= kMostOpenedKept) opened_.clear();
        kept = opened_.insert(sealed.id(), { sealed.content(), messageController_->decryptForDisplay(sealed) });
    }
    const media::MediaText words = utils::cards::mediaOf(kept->second);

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
    item.by = by;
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
    } else if (sealed.target() == QLatin1String("audio")) {
        item.kind = MediaView::Kind::Audio;
        for (const FileAttachment& f : markup::files(words.body))
            if (f.kind == FileAttachment::Kind::Audio) {
                item.sound = f;
                break;
            }
        for (const Attachment& a : pictures)
            if (!item.sound.posterId.isEmpty() && a.id == item.sound.posterId) item.picture = a;
        meta << text("label.mediaUploadedBy").arg(by);
        if (item.sound.durationMs > 0) meta << FileGlyph::durationText(item.sound.durationMs);
        if (item.sound.bytes > 0) meta << FileGlyph::sizeText(item.sound.bytes);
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
    if (filter_ == kAlbumsTab) return;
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
    model::Message* it = sealedFind(starter);
    if (!it) return;

    it->setThreadId(QString::number(thread.id));
    comments_.insert(starter, thread.messageCount);
    page_->mediaView()->updateItem(itemFrom(*it));
}

void MediaController::showMenu(const QString& itemId, const QPoint& at) {
    const model::Message* it = sealedFind(itemId);
    if (!it || !page_) return;

    const model::Message sealed = *it;
    const quint64 me = static_cast<quint64>(session_->user().userId());
    const bool own = sealed.userId() == me;
    const bool manage = session_->canIn(channel_.toULongLong(), model::ManageMedia);

    synapsys::ui::Menu menu(page_);

    // A sound into an album this account may change, or a new one with it: albums hold tracks only.
    if (sealed.target() == QLatin1String("audio") && session_->canIn(channel_.toULongLong(), model::CreateMedia)) {
        QMenu* into = menu.addMenu(text("action.mediaAddToAlbum"));
        for (const MediaAlbum& a : std::as_const(albums_)) {
            if (!mayEditAlbum(a.makerId)) continue;
            const QString albumId = a.id;
            into->addAction(a.name, this, [this, albumId, itemId] {
                editAlbum({ {"op", "add"}, {"albumId", albumId}, {"itemIds", QJsonArray{ itemId }} });
            });
        }
        if (!into->isEmpty()) into->addSeparator();
        into->addAction(text("action.mediaNewAlbum"), this, [this, itemId] { pickForAlbum(QString(), { itemId }); });
        menu.addSeparator();
    }

    if (own) {
        menu.addAction(synapsys::ui::menuIcon(u"edit"), text("action.mediaRename"), this, [this, itemId] {
            const model::Message* found = sealedFind(itemId);
            if (!found) return;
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

    // A sound of one's own: another cover, from the device, or none and its gradient.
    if (own && sealed.target() == QLatin1String("audio")) {
        menu.addAction(synapsys::ui::menuIcon(u"image"), text("action.mediaSoundCover"), this, [this, itemId] {
            pickCoverFile(CoverJob{ channel_, QString(), itemId });
        });
        if (!itemFrom(sealed).picture.id.isEmpty())
            menu.addAction(text("action.mediaSoundCoverNone"), this, [this, itemId] { setSoundCover(itemId, Attachment(), QString()); });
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
        text("dialog.mediaPick.filter") + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif *.mp4 *.m4v *.mov *.webm *.mkv *.avi *.ogv"
                                                          " *.ogg *.opus *.oga *.flac *.mp3 *.wav *.m4a);;")
            + QCoreApplication::translate("ComposerAttachments", "dialog.attachImage.filter")
            + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif);;")
            + QCoreApplication::translate("ComposerAttachments", "dialog.attachFiles.filterVideos")
            + QStringLiteral(" (*.mp4 *.m4v *.mov *.webm *.mkv *.avi *.ogv);;")
            + text("dialog.mediaPick.filterSounds") + QStringLiteral(" (*.ogg *.opus *.oga *.flac *.mp3 *.wav *.m4a)"));
    if (paths.isEmpty() || !mediaOpen()) return;
    settings.setValue(QStringLiteral("composer/attachDir"), QFileInfo(paths.first()).absolutePath());

    auto* dialog = new MediaUploadDialog(paths);
    const QString channelId = channel_;
    connect(dialog, &QDialog::accepted, this, [this, dialog, channelId] {
        const QStringList kept = dialog->paths();
        const QStringList titles = dialog->titles();
        const QStringList covers = dialog->covers();
        for (int i = 0; i < kept.size(); ++i) uploads_.append({ channelId, kept[i], titles.value(i), covers.value(i) });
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
        if (utils::AudioSniff::looksLikeAudio(current_.path)) files_->addSound(current_.path, current_.cover, QString());
        else files_->addFiles({ current_.path }, QString());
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

    // A video with its poster, a sound with its cover, or one picture; anything else is not for a gallery.
    const QVector<Attachment> pictures = files_->attachments();
    const QVector<FileAttachment> files = files_->files();
    const bool video = files.size() == 1 && files.first().kind == FileAttachment::Kind::Video;
    const bool sound = files.size() == 1 && files.first().kind == FileAttachment::Kind::Audio;
    const bool picture = files.isEmpty() && pictures.size() == 1;
    if (!video && !sound && !picture) {
        files_->clear();
        prompts_->warn(text("messageBox.mediaFailed.title"), text("label.mediaNotMedia").arg(QFileInfo(current_.path).fileName()));
        nextUpload();
        return;
    }

    const QString body = markup::withAttachments(pictures, markup::withFiles(files, QString()));
    sendItem(current_.channelId, video ? QStringLiteral("video") : sound ? QStringLiteral("audio") : QStringLiteral("picture"), current_.title, body,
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

void MediaController::askAlbums() {
    if (!channel_.isEmpty()) send(MAGIC_MEDIA_ALBUMS, { {"channelId", channel_} });
}

void MediaController::openAlbum(const QString& albumId) {
    if (albumId.isEmpty() || !mediaOpen()) return;
    openAlbum_ = albumId;
    send(MAGIC_MEDIA_ALBUM, { {"albumId", albumId} });
}

bool MediaController::mayEditAlbum(quint64 makerId) const {
    return makerId == static_cast<quint64>(session_->user().userId()) || session_->canIn(channel_.toULongLong(), model::ManageMedia);
}

void MediaController::showAlbums(const QJsonObject& obj) {
    albums_.clear();
    for (const QJsonValue& v : obj["albums"].toArray()) {
        const QJsonObject o = v.toObject();
        MediaAlbum a;
        a.id = o["id"].toString();
        a.name = unseal(channel_, o["name"].toString());
        a.makerId = o["makerId"].toString().toULongLong();
        a.maker = uiController_->getMessageModel()->nameForUserId(a.makerId);
        a.coverId = o["coverId"].toString();
        a.cover = albumCover(o);
        a.count = o["count"].toInt();
        const QJsonObject counts = o["counts"].toObject();
        a.pictures = counts["picture"].toInt();
        a.videos = counts["video"].toInt();
        a.sounds = counts["audio"].toInt();
        a.links = counts["link"].toInt();
        if (!a.id.isEmpty()) albums_.append(a);
    }
    mayCreateAlbum_ = obj["mayCreate"].toBool();

    MediaView* view = page_->mediaView();
    view->albumGrid()->setAlbums(albums_, mayCreateAlbum_);
    QVector<MediaAlbum> others;
    for (const MediaAlbum& a : std::as_const(albums_))
        if (a.id != openAlbum_) others.append(a);
    view->albumPage()->setOthers(others, mayCreateAlbum_);
}

void MediaController::showAlbum(const QJsonObject& obj) {
    const QJsonObject album = obj["album"].toObject();
    const QString albumId = obj["status"].toString() == QLatin1String("success") ? album["id"].toString() : obj["albumId"].toString();
    if (albumId != openAlbum_ || !mediaOpen()) return;

    if (obj["status"].toString() != QLatin1String("success")) {
        openAlbum_.clear();
        prompts_->warn(text("messageBox.albumFailed.title"), messageController_->getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED"))));
        return;
    }
    if (album["channelId"].toString() != channel_) return;

    // Its items by id, opened, in its order; what someone blocked added is left out.
    QHash<QString, model::Message> byId;
    for (const QJsonValue& v : obj["items"].toArray()) {
        const model::Message m = model::Message::fromJsonObject(v.toObject());
        if (m.kind() == media::kMedia && m.channelId() == channel_) byId.insert(m.id(), m);
    }
    albumItems_.clear();
    albumSealed_.clear();
    for (const QJsonValue& v : album["items"].toArray()) {
        const auto it = byId.constFind(v.toString());
        if (it == byId.constEnd() || network::BlockedUsers::instance().contains(QString::number(it->userId()))) continue;

        // Kept for its menu, its comments and its reactions, as the gallery's own are, unless the gallery has it.
        if (!sealed_.contains(it->id())) albumSealed_.insert(it->id(), *it);
        albumItems_.append(itemFrom(sealed_.value(it->id(), *it)));
    }
    albumMayEdit_ = obj["mayEdit"].toBool();

    MediaAlbum shown;
    shown.id = albumId;
    shown.name = unseal(channel_, album["name"].toString());
    shown.makerId = album["makerId"].toString().toULongLong();
    shown.maker = uiController_->getMessageModel()->nameForUserId(shown.makerId);
    shown.coverId = album["coverId"].toString();
    shown.cover = albumCover(album);
    shown.count = int(albumItems_.size());
    for (const MediaView::Item& i : std::as_const(albumItems_)) {
        if (i.kind == MediaView::Kind::Picture) ++shown.pictures;
        if (i.kind == MediaView::Kind::Video) ++shown.videos;
        if (i.kind == MediaView::Kind::Audio) ++shown.sounds;
        if (i.kind == MediaView::Kind::Link) ++shown.links;
    }

    MediaView* view = page_->mediaView();
    view->albumPage()->setAlbum(shown, albumItems_, albumMayEdit_, session_->canIn(channel_.toULongLong(), model::CreateMedia));
    QVector<MediaAlbum> others;
    for (const MediaAlbum& a : std::as_const(albums_))
        if (a.id != albumId) others.append(a);
    view->albumPage()->setOthers(others, mayCreateAlbum_);

    // Shown at once, unless one of its items is open from it: that stays, the album behind it.
    if (!(view->albumOpen() && !view->openItemId().isEmpty())) view->showAlbum(albumItems_);
}

void MediaController::editAlbum(const QJsonObject& request) {
    send(MAGIC_MEDIA_ALBUM_EDIT, request);
}

void MediaController::pickForAlbum(const QString& albumId, const QStringList& first) {
    if (!mediaOpen() || !session_->canIn(channel_.toULongLong(), model::CreateMedia)) return;

    // Made from one item: named, and made, with it alone.
    if (albumId.isEmpty() && !first.isEmpty()) {
        const QString channelId = channel_;
        synapsys::ui::askForText(page_, text("dialog.albumNew.title"), text("label.albumName"), QString(),
                                 [this, channelId, first](const QString& typed) {
            const QString name = typed.simplified().left(media::kMaxAlbumNameChars);
            const QString sealed = name.isEmpty() ? QString() : seal(channelId, name);
            if (!sealed.isEmpty())
                editAlbum({ {"op", "create"}, {"channelId", channelId}, {"name", sealed}, {"itemIds", QJsonArray::fromStringList(first)} });
        });
        return;
    }

    if (picker_) picker_->reject();
    pickerAlbum_ = albumId;
    pickerFilter_ = QStringLiteral("audio");   // an album holds tracks only
    pickerBefore_.clear();
    pickerSkip_.clear();
    for (const MediaView::Item& i : std::as_const(albumItems_))
        if (!albumId.isEmpty()) pickerSkip_.insert(i.id);

    auto* dialog = new MediaAlbumPickDialog(albumId.isEmpty());
    picker_ = dialog;
    const QString channelId = channel_;
    connect(dialog, &MediaAlbumPickDialog::moreWanted, this, &MediaController::askPickerPage);
    connect(dialog, &QDialog::accepted, this, [this, dialog, channelId, albumId] {
        const QJsonArray ids = QJsonArray::fromStringList(dialog->picked());
        if (!albumId.isEmpty()) {
            if (!ids.isEmpty()) editAlbum({ {"op", "add"}, {"albumId", albumId}, {"itemIds", ids} });
            return;
        }
        const QString sealed = seal(channelId, dialog->name());
        if (!sealed.isEmpty()) editAlbum({ {"op", "create"}, {"channelId", channelId}, {"name", sealed}, {"itemIds", ids} });
    });
    synapsys::ui::Overlay::open(dialog, page_->window());
    askPickerPage();
}

void MediaController::showCoverMenu(const QPoint& at) {
    if (!mediaOpen() || openAlbum_.isEmpty() || !page_) return;

    // One of its own with a picture, as before; any picture of the channel; one from the device; or its gradient.
    synapsys::ui::Menu menu(page_);
    QMenu* own = menu.addMenu(text("action.albumCoverFromAlbum"));
    for (const MediaView::Item& i : std::as_const(albumItems_)) {
        if (i.picture.id.isEmpty()) continue;
        const QString id = i.id;
        own->addAction(QIcon(kindIcon(i.kind)), i.title, this, [this, id] {
            editAlbum({ {"op", "cover"}, {"albumId", openAlbum_}, {"itemId", id} });
        });
    }
    if (own->isEmpty()) own->addAction(text("label.albumNoPictures"))->setEnabled(false);
    menu.addAction(synapsys::ui::menuIcon(u"image"), text("action.albumCoverFromChannel"), this, &MediaController::pickCoverPicture);
    if (session_->canIn(channel_.toULongLong(), model::AttachFiles))
        menu.addAction(synapsys::ui::menuIcon(u"upload"), text("action.albumCoverFromDevice"), this, [this] {
            pickCoverFile(CoverJob{ channel_, openAlbum_, QString() });
        });
    menu.addSeparator();
    menu.addAction(text("action.albumCoverNone"), this, [this] {
        editAlbum({ {"op", "cover"}, {"albumId", openAlbum_}, {"itemId", "0"} });
    });
    menu.exec(at);
}

void MediaController::pickCoverPicture() {
    if (!mediaOpen() || openAlbum_.isEmpty()) return;
    if (picker_) picker_->reject();

    // The channel's pictures, a page at a time, one to tick.
    pickerAlbum_ = openAlbum_;
    pickerFilter_ = QStringLiteral("picture");
    pickerBefore_.clear();
    pickerSkip_.clear();
    auto* dialog = new MediaAlbumPickDialog(false, true);
    picker_ = dialog;
    const QString albumId = openAlbum_;
    connect(dialog, &MediaAlbumPickDialog::moreWanted, this, &MediaController::askPickerPage);
    connect(dialog, &QDialog::accepted, this, [this, dialog, albumId] {
        const QStringList picked = dialog->picked();
        if (picked.size() == 1) editAlbum({ {"op", "cover"}, {"albumId", albumId}, {"itemId", picked.first()} });
    });
    synapsys::ui::Overlay::open(dialog, page_->window());
    askPickerPage();
}

void MediaController::pickCoverFile(const CoverJob& job) {
    if (!mediaOpen() || coverJob_) {
        if (coverJob_) prompts_->info(text("messageBox.mediaBusy.title"), text("label.mediaCoverBusy"));
        return;
    }

    // Remembered with the other pictures picked.
    QSettings settings;
    const QString start = settings.value(QStringLiteral("composer/attachDir"),
                                         QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
    const QString path = QFileDialog::getOpenFileName(page_, text("dialog.coverFile.title"), start,
                                                      text("label.coverFileFilter") + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif *.bmp)"));
    if (path.isEmpty()) return;
    settings.setValue(QStringLiteral("composer/attachDir"), QFileInfo(path).absolutePath());

    coverJob_ = job;
    coverPicture_->clear();
    coverPicture_->addFiles({ path }, QString());

    // Not a picture it takes, or none taken: it said why.
    if (coverPicture_->isEmpty() || coverPicture_->attachmentIds().size() > 1 || !coverPicture_->files().isEmpty()) {
        coverPicture_->clear();
        coverJob_.reset();
    }
}

void MediaController::finishCover() {
    if (!coverJob_) return;
    const CoverJob job = *coverJob_;
    coverJob_.reset();

    const QVector<Attachment> pictures = coverPicture_->attachments();
    const QStringList ids = coverPicture_->attachmentIds();
    if (pictures.size() != 1 || ids.size() != 1 || job.channelId != channel_) {
        coverPicture_->clear();
        prompts_->warn(text("messageBox.mediaFailed.title"), text("label.coverNotPicture"));
        return;
    }

    if (!job.albumId.isEmpty()) {
        // An album's own: its picture's token sealed, its file named for the server to give the album.
        const QString sealed = seal(job.channelId, markup::withAttachments(pictures, QString()));
        if (sealed.isEmpty() || sealed.size() > media::kMaxSealedAlbumCover) {
            coverPicture_->clear();
            prompts_->warn(text("messageBox.mediaFailed.title"), messageController_->getErrorMessage(QStringLiteral("ACTION_FAILED")));
            return;
        }
        editAlbum({ {"op", "cover"}, {"albumId", job.albumId}, {"attachmentId", ids.first()}, {"picture", sealed} });
    } else {
        setSoundCover(job.itemId, pictures.first(), ids.first());
    }
    coverPicture_->commitSent(false, true);
}

void MediaController::setSoundCover(const QString& itemId, const Attachment& cover, const QString& blob) {
    const model::Message* it = sealedFind(itemId);
    if (!it) return;

    // Its words again: the sound's cover now this picture, or none; the one it had let go of.
    const media::MediaText was = utils::cards::mediaOf(messageController_->decryptForDisplay(*it));
    QVector<FileAttachment> files = markup::files(was.body);
    QVector<Attachment> pictures = markup::attachments(was.body);
    QString old;
    for (FileAttachment& f : files) {
        if (f.kind != FileAttachment::Kind::Audio) continue;
        old = f.posterId;
        f.posterId = cover.id;
    }
    if (!old.isEmpty())
        pictures.erase(std::remove_if(pictures.begin(), pictures.end(), [&old](const Attachment& a) { return a.id == old; }), pictures.end());
    if (!cover.id.isEmpty()) pictures.append(cover);

    media::MediaText now = was;
    now.body = markup::withAttachments(pictures, markup::withFiles(files, markup::body(was.body)));
    const QString sealed = seal(it->channelId(), QString::fromUtf8(QJsonDocument(now.toJson()).toJson(QJsonDocument::Compact)));
    if (sealed.isEmpty()) return;

    QJsonObject request{ {"messageId", itemId}, {"channelId", it->channelId()}, {"content", sealed} };
    if (!blob.isEmpty()) request["attachments"] = QJsonArray{ blob };
    if (!old.isEmpty() && old != cover.id) request["dropAttachments"] = QJsonArray{ old };
    send(MAGIC_MSG_EDIT, request);
}

Attachment MediaController::albumCover(const QJsonObject& summary) const {
    // A picture uploaded for it, sealed with its key: opened whole, not cut as a name is.
    if (const QString sealed = summary["coverPicture"].toString(); !sealed.isEmpty()) {
        model::Message m;
        m.setChannelId(channel_);
        m.setContent(sealed);
        const QVector<Attachment> found = markup::attachments(messageController_->decryptForDisplay(m).content());
        if (!found.isEmpty()) return found.first();
    }

    // Or an item's: one of its own, or a picture of the channel.
    const model::Message item = model::Message::fromJsonObject(summary["cover"].toObject());
    if (item.kind() == media::kMedia && item.channelId() == channel_) return itemFrom(item).picture;
    return {};
}

void MediaController::askPickerPage() {
    if (!picker_ || channel_.isEmpty()) return;
    QJsonObject request{ {"channelId", channel_}, {"filter", pickerFilter_}, {"ref", kPickerRef} };
    if (!pickerBefore_.isEmpty()) request["before"] = pickerBefore_;
    send(MAGIC_MEDIA_LIST, request);
}

void MediaController::showAlbumItemMenu(const QString& itemId, const QPoint& at) {
    const int at0 = int(std::find_if(albumItems_.cbegin(), albumItems_.cend(), [&itemId](const MediaView::Item& i) { return i.id == itemId; })
                        - albumItems_.cbegin());
    if (at0 >= albumItems_.size() || !page_) return;
    const QString albumId = openAlbum_;

    synapsys::ui::Menu menu(page_);
    menu.addAction(text("action.albumOpenItem"), this, [this, itemId] { page_->mediaView()->openItem(itemId); });
    if (!albumItems_.at(at0).picture.id.isEmpty())
        menu.addAction(text("action.albumMakeCover"), this, [this, albumId, itemId] {
            editAlbum({ {"op", "cover"}, {"albumId", albumId}, {"itemId", itemId} });
        });
    if (at0 > 0)
        menu.addAction(text("action.albumMoveUp"), this, [this, albumId, itemId, at0] {
            editAlbum({ {"op", "move"}, {"albumId", albumId}, {"itemId", itemId}, {"to", at0 - 1} });
        });
    if (at0 + 1 < albumItems_.size())
        menu.addAction(text("action.albumMoveDown"), this, [this, albumId, itemId, at0] {
            editAlbum({ {"op", "move"}, {"albumId", albumId}, {"itemId", itemId}, {"to", at0 + 1} });
        });
    menu.addSeparator();
    synapsys::ui::Menu::markDanger(menu.addAction(text("action.albumRemoveItem"), this, [this, albumId, itemId] {
        editAlbum({ {"op", "remove"}, {"albumId", albumId}, {"itemId", itemId} });
    }), u"close");
    menu.exec(at);
}

SoundQueue::Entry MediaController::entryOf(const MediaView::Item& item) const {
    SoundQueue::Entry e;
    e.channelId = channel_;
    e.itemId = item.id;
    e.title = item.title;
    e.by = item.by;
    e.video = item.kind == MediaView::Kind::Video;
    e.file = e.video ? item.video : item.sound;
    e.picture = item.picture;
    return e;
}

void MediaController::playAlbum(const QString& itemId, bool shuffle) {
    QVector<SoundQueue::Entry> queue;
    int start = 0;
    for (const MediaView::Item& i : std::as_const(albumItems_)) {
        if (i.kind != MediaView::Kind::Audio && i.kind != MediaView::Kind::Video) continue;
        if ((i.kind == MediaView::Kind::Audio ? i.sound.id : i.video.id).isEmpty()) continue;
        if (i.id == itemId) start = int(queue.size());
        queue.append(entryOf(i));
    }
    if (queue.isEmpty()) return;

    // Shuffled from wherever chance starts it.
    if (shuffle) start = int(QRandomGenerator::global()->bounded(int(queue.size())));
    page_->sounds()->play(queue, start, shuffle);
}

void MediaController::placeSounds() {
    if (!page_) return;

    // Where it plays from: its channel, or the conversation a card of it is in.
    const SoundQueue* sounds = page_->sounds();
    const SoundQueue::Entry* playing = sounds->current();
    const QString here = session_->currentDmPeerId().isEmpty() ? QString::number(session_->currentChannelId()) : QString();
    const bool home = playing && !playing->channelId.isEmpty() && playing->channelId == here;

    // A video does not go along; away, the sound has its bar in the sidebar, unless a card shows it.
    page_->sounds()->setAway(playing && !home);
    const bool inGallery = home && mediaOpen();
    page_->mediaView()->setDockShown(playing && inGallery);
    page_->sideDock()->setVisible(playing && !inGallery && !page_->soundInCard());
}

QString MediaController::unseal(const QString& channelId, const QString& sealed) const {
    model::Message m;
    m.setChannelId(channelId);
    m.setContent(sealed);
    // A name any member who may make albums chose: no bidi or invisible characters in it.
    return synapsys::text::displayName(messageController_->decryptForDisplay(m).content(), media::kMaxAlbumNameChars);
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
