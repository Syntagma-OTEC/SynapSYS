#include "ComposerController.h"
#include "src/controllers/personal/NotesController.h"
#include "src/controllers/sources/ChannelSource.h"
#include "src/ui/base/Avatars.h"
#include "src/model/Card.h"
#include "src/media/ExpressionCatalog.h"
#include "src/network/ComposerAttachments.h"
#include <QGuiApplication>
#include <QUrl>
#include <QMenu>
#include <QTimer>
#include "src/prefs/LinkPreviewPrefs.h"
#include "src/network/LinkPreviewFetcher.h"
#include "src/store/GifFavorites.h"
#include "src/network/GifService.h"
#include "src/model/PeerRef.h"

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/controllers/core/UiController.h"
#include "ChannelController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/Style.h"
#include "src/ui/base/rows/PersonRowDelegate.h"
#include "src/ui/sidebar/ChannelItemDelegate.h"
#include "src/ui/sidebar/ChannelTreeRoles.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/ui/chat/UiMessageDelegate.h"
#include "src/ui/people/UsersTreeModel.h"
#include "src/model/Message.h"
#include "src/content/MessageMarkup.h"
#include <QStandardItemModel>
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QFileDialog>
#include <QSettings>
#include <QStandardPaths>
#include <QTextCursor>

using synapsys::model::Message;
namespace MessageMarkup = synapsys::utils::MessageMarkup;

namespace synapsys::controller {

ComposerController::ComposerController(
    const Target&         target,
    UiController*           uiController,
    network::SocketManager* socketManager,
    session::ClientSession* session,
    ui::IUserPrompts*       prompts,
    ChannelController*      channelController,
    DmMessageController*    dmMessageController,
    network::AttachmentTransfer* attachmentTransfer,
    network::GifService*    gifService,
    QObject*                parent
)
    : QObject(parent),
      input_(target.input),
      view_(target.view),
      model_(target.model),
      channel_(target.channel),
      main_(target.main),
      sources_(target.sources),
      uiController_(uiController),
      socketManager_(socketManager),
      session_(session),
      prompts_(prompts),
      channelController_(channelController),
      dmMessageController_(dmMessageController)
{
    Q_ASSERT(input_ && view_ && model_ && channel_);
    Q_ASSERT(uiController_);
    Q_ASSERT(socketManager_);
    Q_ASSERT(session_);
    Q_ASSERT(prompts_);
    Q_ASSERT(channelController_);
    Q_ASSERT(dmMessageController_);

    attachments_ = new ComposerAttachments(input_, attachmentTransfer, prompts_, this);
    gifs_ = gifService;
    gifSend_ = new ComposerAttachments(nullptr, attachmentTransfer, prompts_, this);
    previewImage_ = new ComposerAttachments(nullptr, attachmentTransfer, nullptr, this);

    previewFetcher_ = new network::LinkPreviewFetcher(this);
    previewDebounce_ = new QTimer(this);
    previewDebounce_->setSingleShot(true);
    previewDebounce_->setInterval(700);
}

void ComposerController::setMaxFileBytes(qint64 bytes) {
    homeMaxBytes_ = bytes > 0 ? bytes : ComposerAttachments::kDefaultMaxFileBytes;
    attachments_->setMaxFileBytes(bytes);
}

qint64 ComposerController::fileCapFor(const QString& peer) const {
    if (!synapsys::network::peer::isRemote(peer)) return homeMaxBytes_;
    return remoteCap_ ? remoteCap_(peer, homeMaxBytes_) : 0;
}

bool ComposerController::prepareAttachTarget() {
    // A notebook, a channel, someone here: as before. A linked server's person or a hub: their limit and this server's.
    const QString peer = dmPeer();
    MessageSource* source = peer.isEmpty() ? messages() : nullptr;
    const qint64 cap = source ? source->maxFileBytes(homeMaxBytes_) : fileCapFor(peer);
    if ((source || synapsys::network::peer::isRemote(peer)) && cap <= 0) return false;

    for (ComposerAttachments* tray : { attachments_, gifSend_, previewImage_ }) tray->setMaxFileBytes(cap);
    return true;
}

void ComposerController::retryAttachments() {
    attachments_->retryDisconnected();
}

void ComposerController::pickAttachments() {
    // Remembered, the way a file picker is expected to remember.
    QSettings settings;
    const QString start = settings.value(QStringLiteral("composer/attachDir"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();

    // Anything at all; images and videos are told apart once they are picked.
    const QStringList paths = QFileDialog::getOpenFileNames(input_->window(),
        QCoreApplication::translate("ComposerAttachments", "dialog.attachFiles.title"), start,
        QCoreApplication::translate("ComposerAttachments", "dialog.attachFiles.filterAll") + QStringLiteral(" (*);;")
            + QCoreApplication::translate("ComposerAttachments", "dialog.attachImage.filter")
            + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif);;")
            + QCoreApplication::translate("ComposerAttachments", "dialog.attachFiles.filterVideos")
            + QStringLiteral(" (*.mp4 *.m4v *.mov *.webm *.mkv *.avi *.ogv)"));

    if (paths.isEmpty()) return;

    settings.setValue(QStringLiteral("composer/attachDir"), QFileInfo(paths.first()).absolutePath());
    if (!prepareAttachTarget()) return;
    attachments_->addFiles(paths, uploadTarget());
    input_->setFocus();
}

namespace {
    /** @return An icon of the client's, painted in the theme's muted text colour, as menus show them. */
    QIcon menuIcon(const QString& svg, qreal ratio) {
        return QIcon(synapsys::ui::tintedIcon(svg, 20, synapsys::ui::token("text-muted"), ratio));
    }
}

void ComposerController::attachClicked() {
    // To someone on a linked server only while their server takes files.
    if (!prepareAttachTarget()) return;

    // A notebook's "+" is Upload a file only: kept on this device, never uploaded.
    if (inNotebook()) {
        pickAttachments();
        return;
    }

    // Where this composer may write in a channel that holds messages, or a thread of one.
    const bool writes = inChannel() && session_->canIn(channelId(), synapsys::model::SendMessages)
                     && (session_->threadParent(channelId()) != 0 || synapsys::model::takesChat(session_->channelType(channelId())));

    // Threads branch off a channel's own list, not off a thread.
    const bool threads = writes && main_ && threadStarter_ && session_->threadParent(channelId()) == 0;
    const bool cards = writes && cardStarter_;

    if (!threads && !cards) {
        pickAttachments();
        return;
    }

    QMenu menu(input_);
    menu.setObjectName(QStringLiteral("composerMenu"));
    const qreal ratio = input_->devicePixelRatioF();
    menu.addAction(menuIcon(QStringLiteral(":/icons/assets/icons/upload.svg"), ratio),
                   QCoreApplication::translate("ComposerController", "menu.uploadFile"), this, &ComposerController::pickAttachments);

    if (cards) {
        const quint64 where = channelId();
        menu.addAction(menuIcon(QStringLiteral(":/icons/assets/icons/poll.svg"), ratio),
                       QCoreApplication::translate("ComposerController", "menu.createPoll"), this,
                       [this, where] { cardStarter_(synapsys::model::cards::kPoll, where); });
        menu.addAction(menuIcon(QStringLiteral(":/icons/assets/icons/form.svg"), ratio),
                       QCoreApplication::translate("ComposerController", "menu.createForm"), this,
                       [this, where] { cardStarter_(synapsys::model::cards::kForm, where); });
    }

    if (threads)
        menu.addAction(menuIcon(QStringLiteral(":/icons/assets/icons/thread.svg"), ratio),
                       QCoreApplication::translate("ComposerController", "menu.startThread"), this, [this] { threadStarter_(); });

    QWidget* anchor = input_->attachButton();
    // Above the button, as the composer sits at the foot of the window.
    const QPoint at = anchor->mapToGlobal(QPoint(0, 0)) - QPoint(0, menu.sizeHint().height() + 4);
    menu.exec(at);
}

void ComposerController::connectSignals() {
    // inputMessage is promoted to DynQTextEdit in mainwindow.ui, so these
    // signals are reachable without a cast.
    connect(input_, &DynQTextEdit::enterPressed,
            this, &ComposerController::sendMessage);

    // Escape and the banner's close button end whichever mode is showing: an
    // edit throws its text away, a reply keeps what has been typed.
    auto endMode = [this] {
        if (isEditingMessage_) cancelMessageEdit();
        else                   cancelReply();
    };
    connect(input_, &DynQTextEdit::bannerDismissed, this, endMode);

    // With neither to end, Escape is the chat's: it marks the channel read.
    connect(input_, &DynQTextEdit::escapePressed, this, [this, endMode] {
        if (isEditingMessage_ || !replyingToId_.isEmpty()) endMode();
        else emit escapeUnused(QGuiApplication::keyboardModifiers());
    });

    input_->setMentionCandidateProvider([this] { return ownMentions() ? ownMentions()->candidates() : mentionCandidates(); });

    // Channels can be linked from a DM as well: both people are on this server.
    input_->setChannelCandidateProvider([this] {
        if (MentionCodec* own = ownMentions()) return own->channels();
        QStringList names;
        QStandardItemModel* channels = uiController_->getChannelModel();
        for (int cat = 0; cat < channels->rowCount(); ++cat)
            for (int row = 0; row < channels->item(cat)->rowCount(); ++row)
                names << channels->item(cat)->child(row)->text();
        names.removeDuplicates();
        return names;
    });

    // Looked up in an index of the roster, rebuilt only after it changed: the
    // autocomplete and the highlighter ask on every keystroke.
    if (UsersTreeModel* users = uiController_->getUsersTreeModel()) {
        const auto stale = [this] { mentionIndexStale_ = true; };
        connect(users, &UsersTreeModel::treeRebuilt, this, stale);
        connect(users, &UsersTreeModel::membersChanged, this, stale);
    }

    input_->setMentionAvatarProvider([this](const QString& name) {
        if (MentionCodec* own = ownMentions()) return own->picture(name);
        // A channel as # offers it: its kind's glyph, as the channel list shows it.
        if (name.startsWith(QLatin1Char('#'))) {
            QStandardItemModel* channels = uiController_->getChannelModel();
            for (int cat = 0; cat < channels->rowCount(); ++cat)
                for (int row = 0; row < channels->item(cat)->rowCount(); ++row)
                    if (QStandardItem* c = channels->item(cat)->child(row); c->text() == name.mid(1))
                        return ChannelItemDelegate::typeGlyph(static_cast<synapsys::model::ChannelType>(c->data(ChannelTypeRole).toInt()),
                                                              ChannelItemDelegate::kChannelGlyphSize, synapsys::ui::token("text-muted"), input_->devicePixelRatioF());
            return QPixmap();
        }
        const quint64 id = mentionIndex().idByName.value(name.toLower());
        const QModelIndex row = id ? uiController_->getUsersTreeModel()->indexOfUser(id) : QModelIndex();
        const QString avatar = row.isValid() ? row.data(UsersTreeModel::AvatarBase64Role).toString() : QString();
        const QString username = row.isValid() ? row.data(UsersTreeModel::UsernameRole).toString() : name;
        return synapsys::ui::avatar::of(username, avatar, synapsys::ui::PersonRowDelegate::kPicture);
    });

    // A member is offered under the name they are shown by, as well as their username.
    input_->setMentionLabelProvider([this](const QString& name) {
        if (MentionCodec* own = ownMentions()) return own->label(name);
        return mentionIndex().labels.value(name);
    });

    // The composer's height changes how much room the message list has, so
    // re-lay it out and keep the newest message in view; a keystroke that
    // leaves it as tall as it was changes nothing there.
    connect(input_, &DynQTextEdit::geometryAdjusted,
            view_, [this, height = -1]() mutable {
                const int now = static_cast<const QWidget*>(input_)->sizeHint().height();
                if (now == height) return;
                height = now;
                view_->doItemsLayout();
                view_->scrollToBottom();
            });

    connect(input_, &DynQTextEdit::attachButtonClicked, this, &ComposerController::attachClicked);
    connect(input_, &DynQTextEdit::filesOffered, this, [this](const QStringList& paths) {
        if (prepareAttachTarget()) attachments_->addFiles(paths, uploadTarget());
    });
    connect(input_, &DynQTextEdit::imageDataOffered, this, [this](const QByteArray& bytes, const QString& name) {
        if (prepareAttachTarget()) attachments_->addData(bytes, name, uploadTarget());
    });
    connect(input_, &DynQTextEdit::gifButtonClicked, this, &ComposerController::openGifPicker);

    // Link previews: looked at once typing pauses, fetched here, never by readers.
    connect(input_, &QTextEdit::textChanged, previewDebounce_, qOverload<>(&QTimer::start));
    connect(previewDebounce_, &QTimer::timeout, this, &ComposerController::refreshLinkPreview);
    connect(input_, &DynQTextEdit::linkPreviewDismissed, this, [this] {
        if (!previewLink_.isEmpty()) dismissedLinks_.insert(previewLink_);
        clearLinkPreview(true);
    });

    connect(previewFetcher_, &network::LinkPreviewFetcher::ready, this,
            [this](const QString& link, const MessageMarkup::LinkPreview& preview, const QByteArray& image) {
        if (link != previewLink_) return;

        preview_ = preview;

        // A picture is an attachment, which a channel may not allow; the card goes without it there.
        const bool mayAttach = (!dmPeer().isEmpty() && prepareAttachTarget())
            || (dmPeer().isEmpty() && session_->canIn(channelId(), synapsys::model::AttachFiles));
        if (!image.isEmpty() && mayAttach) previewImage_->addData(image, QStringLiteral("preview"), uploadTarget());
        showLinkPreview();
    });
    connect(previewFetcher_, &network::LinkPreviewFetcher::failed, this, [this](const QString& link) {
        if (link == previewLink_) clearLinkPreview(true);
    });

    connect(previewImage_, &ComposerAttachments::imagePrepared, this, &ComposerController::showLinkPreview);
    connect(gifSend_, &ComposerAttachments::allUploaded, this, &ComposerController::sendQueuedGifs);
    connect(gifSend_, &ComposerAttachments::uploadFailed, this, [this](const QString& error) {
        gifSend_->clear();
        prompts_->warn(QCoreApplication::translate("ComposerAttachments", "messageBox.gifNotSent.title"), error);
    });

    connect(gifs_, &network::GifService::fullReady, this, [this](const QString& id, const QByteArray& file) {
        const auto it = gifsToSend_.constFind(id);
        if (it == gifsToSend_.constEnd()) return;

        const QString name = it.value();
        gifsToSend_.remove(id);
        gifSend_->addData(file, name, uploadTarget());
    });
    connect(gifs_, &network::GifService::fullFailed, this, [this](const QString& id, const QString&) {
        if (!gifsToSend_.remove(id)) return;
        prompts_->warn(QCoreApplication::translate("ComposerAttachments", "messageBox.gifNotSent.title"),
                       QCoreApplication::translate("ComposerAttachments", "messageBox.gifNotSent.body"));
    });

    // Return pressed while the images were still going up: sent once they are.
    connect(attachments_, &ComposerAttachments::allUploaded, this, [this] {
        if (sendWhenReady_) sendMessage();
    });

    // The picker is shared: what is picked goes to the composer it was opened from.
    connect(uiController_, &UiController::emojiSelected,
            this, [this](const QString& glyph) {
                if (uiController_->emojiTarget() == input_) input_->insertEmoji(glyph);
            });

    // A sticker goes at once, a message of its own; whatever was typed stays.
    connect(uiController_, &UiController::stickerSelected, this, [this](quint64 id) {
        // This server's stickers go only where its catalog is read.
        if (uiController_->emojiTarget() == input_ && !ownMentions()) sendSticker(id);
    });

    // One of the server's shows as its picture, is sent by name and arrives by id.
    connect(uiController_, &UiController::customEmojiSelected, this, [this](quint64 id) {
            if (uiController_->emojiTarget() != input_) return;

            if (const auto e = synapsys::utils::ExpressionCatalog::instance().byId(id)) {
                input_->insertCustomEmoji(e->id, e->name);
                input_->setFocus();
            }
        });

    // Edit/delete arrive from two places: the hover buttons the delegate
    // paints, and the list's context menu (via UiController).
    auto* delegate = static_cast<UiMessageDelegate*>(view_->itemDelegate());
    connect(delegate, &UiMessageDelegate::editRequested,
            this, &ComposerController::beginMessageEdit);
    connect(delegate, &UiMessageDelegate::deleteRequested,
            this, &ComposerController::deleteMessage);
    connect(delegate, &UiMessageDelegate::replyRequested,
            this, &ComposerController::beginReply);
    connect(delegate, &UiMessageDelegate::taskToggleRequested,
            this, &ComposerController::toggleTask);
    connect(uiController_, &UiController::replyMessageRequested,
            this, &ComposerController::beginReply);

    connect(uiController_, &UiController::editMessageRequested,
            this, &ComposerController::beginMessageEdit);
    connect(uiController_, &UiController::deleteMessageRequested,
            this, &ComposerController::deleteMessage);

    if (main_) {
        // Changing channel abandons an in-progress edit, the message being
        // edited isn't on screen any more.
        connect(channelController_, &ChannelController::composerResetRequested,
                this, &ComposerController::resetComposerMode);

        // Each channel and conversation keeps what was left written in it.
        connect(session_, &session::ClientSession::currentChannelChanged, this, &ComposerController::swapDraft);
        connect(session_, &session::ClientSession::currentDmPeerChanged, this, &ComposerController::swapDraft);
        connect(session_, &session::ClientSession::currentNotebookChanged, this, &ComposerController::swapDraft);
        // A hub channel's composer is its own: what this server's place had in it (an edit, files, a reply) is left behind.
        connect(session_, &session::ClientSession::placeChanged, this, &ComposerController::placeChanged);

        // A notebook keeps its pictures and files here; what was picked for elsewhere is not carried in or out.
        connect(session_, &session::ClientSession::currentNotebookChanged, this, [this](const QString& notebookId) {
            if (attachments_->isLocal() == !notebookId.isEmpty()) return;
            resetComposerMode();
            attachments_->setLocal(!notebookId.isEmpty());
        });
    }

    // A switch keeps what was written, under the server left, for coming back; a sign-out keeps nothing.
    connect(session_, &session::ClientSession::cleared, this, [this] {
        if (keepDrafts_) swapDraft();
        else drafts_.clear();
        draftKey_.clear();
    });

    connect(input_, &DynQTextEdit::editLastRequested, this, &ComposerController::editLastOwnMessage);
}

QString ComposerController::draftKey() const {
    if (main_ && !session_->currentNotebookId().isEmpty()) return QStringLiteral("n") + session_->currentNotebookId();
    const QString server = server_ ? server_() + QLatin1Char('/') : QString();
    if (!dmPeer().isEmpty()) return server + QStringLiteral("d") + dmPeer();
    if (channelId() != 0) return server + QStringLiteral("c") + QString::number(channelId());
    const QString elsewhere = where();
    return elsewhere.isEmpty() ? QString() : QStringLiteral("h") + elsewhere;
}

quint64 ComposerController::channelId() const {
    return channel_();
}

MessageSource* ComposerController::messages() const {
    const ChannelSource* source = sources_ ? sources_->current() : nullptr;
    return source ? source->messages() : nullptr;
}

QString ComposerController::where() const {
    if (channelId() != 0) return QString::number(channelId());
    MessageSource* source = messages();
    return source ? source->target(!main_) : QString();
}

QString ComposerController::uploadTarget() const {
    if (!dmPeer().isEmpty()) return dmPeer();
    MessageSource* source = messages();
    return source ? source->uploadTarget() : QString();
}

MentionCodec* ComposerController::ownMentions() const {
    MessageSource* source = dmPeer().isEmpty() ? messages() : nullptr;
    return source ? source->mentions() : nullptr;
}

bool ComposerController::shown(const MessageSource::Outcome& outcome) const {
    if (!outcome.done && !outcome.title.isEmpty()) prompts_->warn(outcome.title, outcome.text);
    return outcome.done;
}

bool ComposerController::inNotebook() const {
    return main_ && notes_ && notes_->isOpen();
}

QString ComposerController::dmPeer() const {
    // Only the channel's composer writes to conversations.
    return main_ ? session_->currentDmPeerId() : QString();
}

void ComposerController::placeChanged() {
    resetComposerMode();
    swapDraft();
    applyPrompt();
}

void ComposerController::applyPrompt() {
    MessageSource* source = dmPeer().isEmpty() ? messages() : nullptr;
    if (source != prompting_.get()) {
        prompting_.set(source);
        if (source) connect(source, &MessageSource::promptChanged, prompting_.context(), [this] { applyPrompt(); });
    }

    const std::optional<MessageSource::Prompt> prompt = source ? source->prompt(!main_, homeMaxBytes_) : std::nullopt;
    if (!prompt) {
        // A thread's composer as a thread of ours has it; the channel's is set by the place opened.
        if (std::exchange(prompted_, false) && !main_) {
            input_->setCapLine(QString());
            input_->setGifEnabled(true);
        }
        return;
    }
    prompted_ = true;
    input_->setPlaceholderText(prompt->placeholder);
    input_->setCapLine(prompt->capLine, prompt->warn);
    input_->setEnabled(prompt->enabled);
    input_->setAttachmentsEnabled(prompt->fileCap > 0);
    // GIFs go up as files, so only while it takes them.
    input_->setGifEnabled(prompt->fileCap > 0 && gifs_);
}

void ComposerController::swapDraft() {
    const QString key = draftKey();
    if (key == draftKey_) return;

    // An edit belongs to its message, not to the place: it is dropped, not kept.
    if (isEditingMessage_) cancelMessageEdit();

    const QString written = input_->typedText();
    if (!draftKey_.isEmpty()) {
        if (written.trimmed().isEmpty()) drafts_.remove(draftKey_);
        else                             drafts_.insert(draftKey_, written);
    }

    draftKey_ = key;
    const QString draft = key.isEmpty() ? QString() : drafts_.take(key);
    if (draft != written) input_->setTextQuietly(draft);
}

void ComposerController::editLastOwnMessage() {
    if (isEditingMessage_ || !attachments_->isEmpty() || !input_->isEnabled()) return;

    MessageSource* source = dmPeer().isEmpty() ? messages() : nullptr;
    const quint64 home = static_cast<quint64>(session_->user().userId());
    const quint64 me = source ? source->selfNumber(home) : home;
    const QAbstractItemModel* model = view_->model();
    for (int row = model->rowCount() - 1; row >= 0; --row) {
        const QModelIndex index = model->index(row, 0);
        const QString id = index.data(UiMessageModel::MessageIdRole).toString();
        if (id.isEmpty() || index.data(UiMessageModel::DividerRole).toBool() || (source && !source->editable(index))) continue;
        if (index.data(UiMessageModel::UserIdRole).toULongLong() != me) continue;
        if (index.data(UiMessageModel::DeletedRole).toBool() || index.data(UiMessageModel::CardRole).isValid()
            || index.data(UiMessageModel::ForwardRole).isValid())
            continue;

        view_->scrollTo(index, QAbstractItemView::EnsureVisible);
        beginMessageEdit(index);
        return;
    }
}

bool ComposerController::inChannel() const {
    return dmPeer().isEmpty() && channelId() != 0;
}

QStringList ComposerController::mentionCandidates() const {
    if (!inChannel()) return {};

    const MentionIndex& index = mentionIndex();
    QStringList names = index.names;

    // A role named like someone is offered as them only.
    for (const auto& [name, id] : mentionableRoles()) {
        Q_UNUSED(id)
        if (!index.idByName.contains(name.toLower())) names << name;
    }

    if (session_->canIn(channelId(), synapsys::model::MentionEveryone))
        names = QStringList{ QStringLiteral("everyone"), QStringLiteral("here") } + names;

    return names;
}

const ComposerController::MentionIndex& ComposerController::mentionIndex() const {
    if (!mentionIndexStale_) return mentionIndex_;
    mentionIndexStale_ = false;

    MentionIndex index;
    if (UsersTreeModel* users = uiController_->getUsersTreeModel()) {
        const synapsys::model::Roster& members = users->members();
        index.names.reserve(members.size());
        for (const synapsys::model::RosterMember& m : members) {
            if (m.username.isEmpty()) continue;
            index.names << m.username;
            if (!m.displayName.isEmpty()) index.labels.insert(m.username, m.displayName);
            index.idByName.insert(m.username.toLower(), m.userId);
        }
    }
    mentionIndex_ = std::move(index);
    return mentionIndex_;
}

QVector<QPair<QString, quint64>> ComposerController::mentionableRoles() const {
    QVector<QPair<QString, quint64>> out;
    if (!inChannel()) return out;

    const bool any = session_->canIn(channelId(), synapsys::model::MentionEveryone);
    for (const synapsys::model::RoleDef& r : session_->roles()) {
        // Nobody holds a divider, so naming one would reach nobody.
        if (r.isEveryone() || r.divider) continue;
        if (r.mentionable || any) out.append({ r.name, r.id });
    }
    return out;
}

QString ComposerController::encodeOutgoing(const QString& typed) const {
    return composeOutgoing(typed, QString(), 0, {}, {}, {});
}

QString ComposerController::composeOutgoing(const QString& typed, const QString& replyRef, quint64 replyPing,
                                            const QVector<MessageMarkup::Attachment>& attachments,
                                            const QVector<MessageMarkup::FileAttachment>& files,
                                            const MessageMarkup::LinkPreview& preview) const {
    // A DM is only ever between two people, so there is nobody to notify.
    // Channels can be linked from a DM too: both people are on this server.
    // The server's emoji are typed as :name: and sent by id.
    // A place with its own directory writes its own tokens and none of this server's.
    if (const MentionCodec* own = ownMentions())
        return MessageMarkup::withAttachments(attachments, MessageMarkup::withFiles(files, own->encode(typed)));

    const QString linked = MessageMarkup::encodeChannelMentions(synapsys::utils::ExpressionCatalog::instance().withTokens(typed),
                                                                model_->channelList());
    if (!inChannel())
        return MessageMarkup::withReply(replyRef, MessageMarkup::withAttachments(attachments,
            MessageMarkup::withFiles(files, MessageMarkup::withLinkPreview(preview, linked))));

    const QHash<QString, quint64>& idByName = mentionIndex().idByName;

    // People first, so a user and a role of the same name resolve to the user.
    const QString people = MessageMarkup::encodeMentions(linked, [&idByName](const QString& name) {
        return idByName.value(name.toLower(), 0);
    }, session_->canIn(channelId(), synapsys::model::MentionEveryone));
    const QString encoded = MessageMarkup::encodeRoleMentions(people, mentionableRoles());

    return MessageMarkup::withReply(replyRef, MessageMarkup::withAttachments(attachments,
            MessageMarkup::withFiles(files, MessageMarkup::withLinkPreview(preview, encoded))),
                                    replyPing);
}

bool ComposerController::previewsAllowedHere() const {
    if (!utils::LinkPreviewPrefs::enabled() || isEditingMessage_) return false;

    // The fetch itself tells the site the link is being shared; an ephemeral
    // conversation is meant to leave no such trace.
    const QString peer = dmPeer();
    if (!peer.isEmpty()) return dmMessageController_->mayFetchPreviews(peer);
    return channelId() != 0;
}

void ComposerController::refreshLinkPreview() {
    const QString link = previewsAllowedHere()
        ? MessageMarkup::firstPreviewableLink(input_->typedText()) : QString();
    if (link == previewLink_) return;
    clearLinkPreview(true);
    if (link.isEmpty() || dismissedLinks_.contains(link)) return;

    previewLink_ = link;
    showLinkPreview();
    previewFetcher_->fetch(link);
}

void ComposerController::clearLinkPreview(bool releaseImage) {
    previewFetcher_->cancel();
    if (releaseImage) previewImage_->clear();
    previewLink_.clear();
    preview_ = {};
    input_->clearLinkPreview();
}

void ComposerController::showLinkPreview() {
    if (previewLink_.isEmpty()) return;

    if (!preview_.isValid()) {
        input_->setLinkPreview(QUrl(previewLink_).host(),
                                          QCoreApplication::translate("ComposerController", "label.fetchingLinkPreview"), QPixmap());
        return;
    }

    input_->setLinkPreview(MessageMarkup::previewSiteLine(preview_), preview_.title.isEmpty() ? preview_.description : preview_.title,
                                      previewImage_->firstThumb());
}

MessageMarkup::LinkPreview ComposerController::previewForSend(const QString& typed, MessageMarkup::Attachment* image) const {
    // Only while it still belongs to the text: a link edited away takes its card with it.
    if (!preview_.isValid() || MessageMarkup::firstPreviewableLink(typed) != preview_.url) return {};

    // Never at the message's expense: the server refuses one that is too long
    // once encrypted, which can double it, so a long link's card steps aside.
    const int token = static_cast<int>(MessageMarkup::withLinkPreview(preview_, QString()).size());
    if (token > 1500 || token + typed.size() > 3800) return {};

    MessageMarkup::LinkPreview out = preview_;

    // Its picture if it is up, and there is room for one more image.
    const auto ready = previewImage_->attachments();
    if (image && previewImage_->allReady() && ready.size() == 1
        && attachments_->attachmentIds().size() < ComposerAttachments::kMaxPerMessage) {
        *image = ready.first();
        out.imageId = image->id;
    }

    return out;
}

// --- Send and edit dispatch: is a DM peer selected, or are we in a channel? ---

void ComposerController::sendMessage() {
    // A notebook keeps what is written here, with or without a connection, and sends nothing.
    if (inNotebook()) {
        const QString written = input_->typedText().trimmed();
        if (isEditingMessage_) {
            // Its pictures and files stay with it; only the words change.
            if (!written.isEmpty() || !editingAttachments_.isEmpty() || !editingFiles_.isEmpty())
                notes_->editNote(editingMessageId_, MessageMarkup::withAttachments(editingAttachments_,
                                                                                   MessageMarkup::withFiles(editingFiles_, written)));
            cancelMessageEdit();
            return;
        }
        if (written.isEmpty() && attachments_->isEmpty()) return;

        // Kept once every picture and file is ready; a refused one has to be taken off first.
        sendWhenReady_ = false;
        if (!attachments_->allReady()) {
            if (attachments_->anyFailed()) {
                prompts_->warn(QCoreApplication::translate("ComposerAttachments", "messageBox.noteFileFailed.title"),
                               QCoreApplication::translate("ComposerAttachments", "messageBox.noteFileFailed.body"));
                return;
            }
            sendWhenReady_ = true;
            attachments_->setWaitingText(QCoreApplication::translate("ComposerAttachments", "label.keptWhenReady"));
            return;
        }

        const QString note = MessageMarkup::withAttachments(attachments_->attachments(), MessageMarkup::withFiles(attachments_->files(), written));
        if (!notes_->addNote(note)) return;
        attachments_->commitSent(false, true);
        model_->clearNewMessagesLine();
        input_->clear();
        cancelReply();
        return;
    }

    if (!socketManager_->isConnected()) {
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.messageSendErrorNotConnected.title"),
            QCoreApplication::translate("AppController", "messageBox.messageSendErrorNotConnected.body")
        );
        return;
    }

    const QString typed = input_->typedText().trimmed();

    if (isEditingMessage_) {
        // Its images and files stay, so an edit may take the text away and leave only them.
        if (typed.isEmpty() && editingAttachments_.isEmpty() && editingFiles_.isEmpty()) return;

        // The preview stays while its link does; gone with it, its picture goes too.
        QVector<MessageMarkup::Attachment> images = editingAttachments_;
        MessageMarkup::LinkPreview preview = editingPreview_;
        if (preview.isValid() && MessageMarkup::firstPreviewableLink(typed) != preview.url) {
            images.removeIf([&preview](const MessageMarkup::Attachment& a) { return a.id == preview.imageId; });
            preview = {};
        }

        const QString content = composeOutgoing(typed, editingReplyRef_, editingReplyPing_, images, editingFiles_, preview);
        if (!dmPeer().isEmpty())
            dmMessageController_->sendDmMessageEdit(dmPeer(), editingMessageId_, content);
        else if (MessageSource* target = messages())
            shown(target->edit(editingMessageId_, editingChannelId_, content));

        cancelMessageEdit();
        return;
    }

    if (typed.isEmpty() && attachments_->isEmpty()) return;

    // Under a slow mode the text waits in the composer until the turn comes;
    // the countdown is in the channel bar.
    if (dmPeer().isEmpty() && channelController_->slowModeWait(channelId()) > 0) return;

    // Held back while images are still uploading, and sent the moment the
    // last one is in; a failed one has to be taken off or it would go missing.
    sendWhenReady_ = false;
    if (!attachments_->allReady()) {
        if (attachments_->anyFailed()) {
            prompts_->warn(QCoreApplication::translate("ComposerAttachments", "messageBox.attachmentFailed.title"),
                           QCoreApplication::translate("ComposerAttachments", "messageBox.attachmentFailed.body"));
            return;
        }
        sendWhenReady_ = true;
        attachments_->setWaitingText(QCoreApplication::translate("ComposerAttachments", "label.sendingWhenUploaded"));
        return;
    }

    MessageMarkup::Attachment previewPicture;
    const MessageMarkup::LinkPreview preview = previewForSend(typed, &previewPicture);
    QVector<MessageMarkup::Attachment> images = attachments_->attachments();
    if (!preview.imageId.isEmpty()) images.append(previewPicture);

    const QString content = composeOutgoing(typed, replyingToId_,
        input_->replyMentionEnabled() ? replyingToAuthor_ : 0, images, attachments_->files(), preview);

    if (!deliver(content, attachments_, preview.imageId.isEmpty() ? nullptr : previewImage_)) return;

    // Answering is having read what came before.
    model_->clearNewMessagesLine();
    // A picture that did not go with it is given back.
    clearLinkPreview(preview.imageId.isEmpty());
    dismissedLinks_.clear();
    input_->clear();
    cancelReply();
}

bool ComposerController::deliver(const QString& content, ComposerAttachments* images, ComposerAttachments* previewImage) {
    if (!dmPeer().isEmpty()) {
        const QString peer = dmPeer();
        if (!dmMessageController_->sendDmMessage(peer, content)) return false;
        const bool persist = !dmMessageController_->isEphemeral(peer);
        images->commitSent(true, persist);
        if (previewImage) previewImage->commitSent(true, persist);
        return true;
    }

    MessageSource* target = messages();
    if (where().isEmpty() || !target) return false;

    QList<ComposerAttachments*> trays{ images };
    if (previewImage) trays.append(previewImage);
    return shown(target->send(where(), content, trays));
}

// --- GIFs: picked, fetched whole, sent at once as a message of their own ---

void ComposerController::openGifPicker(QWidget* anchor) {
    if (inNotebook() || !prepareAttachTarget()) return;
    if (!gifPicker_) {
        gifPicker_ = new GifPicker(gifs_, input_->window());
        connect(gifPicker_, &GifPicker::chosen, this, &ComposerController::sendGif);
    }
    gifPicker_->popUp(anchor);
}

void ComposerController::sendGif(const GifPicker::Choice& choice) {
    if (inNotebook() || !socketManager_->isConnected()) return;

    // Sent as a reply when one is being written, and
    // the reply is done with; whatever was typed stays.
    if (gifSend_->isEmpty() && gifsToSend_.isEmpty()) {
        gifReplyRef_ = replyingToId_;
        gifReplyPing_ = input_->replyMentionEnabled() ? replyingToAuthor_ : 0;
        cancelReply();
    }

    if (choice.favorite) {
        const QByteArray file = network::GifFavorites::instance().file(choice.key);
        if (!file.isEmpty()) gifSend_->addData(file, choice.name, uploadTarget());
        return;
    }

    gifsToSend_.insert(choice.key, choice.name);
    gifs_->fetchFull(choice.key);
}

void ComposerController::sendSticker(quint64 id) {
    const auto sticker = synapsys::utils::ExpressionCatalog::instance().byId(id);
    if (inNotebook() || !sticker || sticker->kind != synapsys::model::expressions::Kind::Sticker || !socketManager_->isConnected()) return;

    const QString content = synapsys::model::expressions::stickerToken(sticker->id, sticker->name);

    if (!dmPeer().isEmpty()) {
        dmMessageController_->sendDmMessage(dmPeer(), content);
        return;
    }

    if (channelId() == 0 || !channelController_->canEncryptFor(QString::number(channelId()))) return;
    if (channelController_->slowModeWait(channelId()) > 0) return;
    socketManager_->sendMessage(Message(session_->user().username(), content, QString::number(channelId())), {});
    channelController_->noteSent(channelId());
}

void ComposerController::sendQueuedGifs() {
    const QString content = composeOutgoing(QString(), gifReplyRef_, gifReplyPing_, gifSend_->attachments(), {});
    if (!deliver(content, gifSend_)) gifSend_->clear();
    gifReplyRef_.clear();
    gifReplyPing_ = 0;
}

void ComposerController::deleteMessage(const QModelIndex& index, bool confirm) {
    // Each list's own composer answers for it.
    if (index.model() != view_->model()) return;

    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();

    // A note goes from its notebook, which asks first in its own words.
    if (inNotebook()) {
        notes_->deleteNote(messageId, confirm);
        return;
    }

    MessageSource* target = dmPeer().isEmpty() ? messages() : nullptr;
    const MessageSource::Question question = target ? target->removeQuestion(index) : MessageSource::deleteQuestion();
    if ((confirm || question.always) && !question.title.isEmpty() && !prompts_->confirm(question.title, question.text)) return;

    if (!dmPeer().isEmpty())
        dmMessageController_->sendDmMessageDelete(dmPeer(), messageId);
    else if (target)
        shown(target->remove(messageId, where()));
}

// --- Edit state ---

void ComposerController::beginMessageEdit(const QModelIndex& index) {
    // A card's words are not edited.
    if (index.data(UiMessageModel::CardRole).isValid()) return;
    if (!index.isValid() || index.model() != view_->model()) return;
    if (index.data(UiMessageModel::DeletedRole).toBool()) return;

    cancelReply();

    editingMessageId_ = index.data(UiMessageModel::MessageIdRole).toString();
    editingChannelId_ = where();
    isEditingMessage_ = true;

    // Banner first: it changes the composer's viewport margins, so setting it
    // after loading the text would re-lay out content that's already in place.
    input_->setEditingIndicatorVisible(true);

    // Edited as it was typed: mentions back to names, the reply header kept
    // aside and put back on when the edit is sent.
    const QString raw = index.data(UiMessageModel::ContentRole).toString();
    editingReplyRef_ = MessageMarkup::replyRef(raw);
    editingReplyPing_ = MessageMarkup::replyPing(raw);
    editingAttachments_ = MessageMarkup::attachments(raw);
    editingFiles_ = MessageMarkup::files(raw);
    editingPreview_ = MessageMarkup::linkPreview(raw);
    clearLinkPreview(true);

    // An edit changes the text; images come with new messages.
    input_->setAttachmentsEnabled(false);
    UiMessageModel* model = model_;
    if (const MentionCodec* own = ownMentions()) input_->setPlainText(own->typed(MessageMarkup::body(raw)));
    else input_->setPlainText(MessageMarkup::decodeMentions(synapsys::utils::ExpressionCatalog::withNames(MessageMarkup::body(raw)),
        [model](quint64 id) { return model->usernameForUserId(id); },
        [model](quint64 id) { return model->nameForChannelId(id); },
        [model](quint64 id) { return model->nameForRoleId(id); }));
    input_->showCustomEmoji();

    QTextCursor cursor = input_->textCursor();
    cursor.movePosition(QTextCursor::End);
    input_->setTextCursor(cursor);
    input_->setFocus();
}

void ComposerController::cancelMessageEdit() {
    if (!isEditingMessage_) return;

    isEditingMessage_ = false;
    editingMessageId_.clear();
    editingChannelId_.clear();
    editingReplyRef_.clear();
    editingReplyPing_ = 0;
    editingAttachments_.clear();
    editingFiles_.clear();
    editingPreview_ = {};

    input_->clear();
    input_->setEditingIndicatorVisible(false);

    // Back to what the channel allows, not unconditionally on: a DM always
    // takes images, a channel only with the permission.
    const bool dm = !dmPeer().isEmpty();
    const bool remote = synapsys::network::peer::isRemote(dmPeer());
    input_->setAttachmentsEnabled(inNotebook() || (dm && (!remote || fileCapFor(dmPeer()) > 0))
                                  || (!dm && (channelId() != 0 ? session_->canIn(channelId(), synapsys::model::AttachFiles)
                                                               : sources_ && sources_->can(ChannelAction::Attach))));
}

void ComposerController::beginReply(const QModelIndex& index) {
    if (!index.isValid() || index.model() != model_ || index.data(UiMessageModel::DeletedRole).toBool()) return;
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    if (id.isEmpty() || index.data(UiMessageModel::DividerRole).toBool()) return;
    if (!input_->isEnabled()) return;

    if (isEditingMessage_) cancelMessageEdit();

    replyingToId_ = id;
    replyingToAuthor_ = index.data(UiMessageModel::UserIdRole).toULongLong();

    // Offered where it means something: in a channel, and not on your own message.
    const bool offerMention = inChannel() && replyingToAuthor_ != 0
        && replyingToAuthor_ != static_cast<quint64>(session_->user().userId())
        && replyingToAuthor_ != synapsys::model::Message::kReflexAuthorId;
    input_->setReplyIndicator(index.data(UiMessageModel::ShownNameRole).toString(), offerMention);
    input_->setFocus();
}

void ComposerController::cancelReply() {
    if (replyingToId_.isEmpty()) return;

    replyingToId_.clear();
    replyingToAuthor_ = 0;
    input_->setReplyIndicator(QString());
}

void ComposerController::toggleTask(const QModelIndex& index, int taskIndex) {
    if (!index.isValid() || index.model() != model_ || index.data(UiMessageModel::DeletedRole).toBool()) return;
    if (!socketManager_->isConnected()) return;

    const QString raw = index.data(UiMessageModel::ContentRole).toString();
    const QString toggled = MessageMarkup::toggleTask(raw, taskIndex);
    if (toggled == raw) return;

    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    if (!dmPeer().isEmpty())
        dmMessageController_->sendDmMessageEdit(dmPeer(), messageId, toggled);
    else if (MessageSource* target = messages())
        shown(target->edit(messageId, QString::number(channelId()), toggled));
}

void ComposerController::resetComposerMode() {
    cancelMessageEdit();
    cancelReply();

    // Uploaded for the conversation being left, and only fetchable there.
    sendWhenReady_ = false;
    attachments_->clear();
    clearLinkPreview(true);
    dismissedLinks_.clear();
    gifSend_->clear();
    gifsToSend_.clear();
    if (gifPicker_) gifPicker_->hide();
}

} // namespace synapsys::controller