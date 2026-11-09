/**
 * @file MediaController.h
 * @brief Media channels: their gallery, an item open in the viewer, albums, and adding pictures, videos, sounds and links.
 * @author SashexSRB
 *
 * An item is a message of kind "media" (model/Media.h): its title and what
 * it shows are sealed under the channel's key like any message's words, and
 * opened here. The gallery comes from the server a page at a time, of one
 * kind of item or all of them; new, changed and deleted items come as any
 * message does. Uploading goes one file at a time, each prepared, sealed and
 * sent as composer attachments are; a link's preview is fetched here, by
 * the account adding it, never by those who see it.
 */

#pragma once

#include "src/model/Message.h"
#include "src/ui/components/elements/Media/MediaAlbums.h"
#include "src/ui/components/elements/Media/MediaDialogs.h"
#include "src/ui/components/elements/Media/MediaDock.h"
#include "src/ui/components/elements/Media/SoundQueue.h"
#include "src/ui/components/elements/Media/MediaView.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

class ChatPage;
class QTimer;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; class AttachmentTransfer; class LinkPreviewFetcher; }
namespace synapsys::ui { class IUserPrompts; }
namespace synapsys::model { struct Thread; }

namespace synapsys::controller {

    class ComposerAttachments;
    class MessageController;
    class ReactionController;
    class ThreadController;
    class UiController;

    /**
     * @class MediaController
     * @brief Drives a media channel's gallery and viewer, and adding to it.
     */
    class MediaController : public QObject {
        Q_OBJECT
    public:
        MediaController(ChatPage* page, UiController* uiController, MessageController* messageController,
                        network::SocketManager* socketManager, session::ClientSession* session,
                        network::AttachmentTransfer* transfer, ThreadController* threadController,
                        ReactionController* reactions, ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

    signals:
        /** @brief The sidebar's bar was clicked: back to the channel what plays is from. */
        void openChannelRequested(const QString& channelId);

    public slots:
        /** @brief How large a file the server takes, as it said at login. */
        void setMaxFileBytes(qint64 bytes);

    private:
        /** @brief One file waiting to go up, and what it will be called. */
        struct Upload {
            QString channelId;
            QString path;
            QString title;
            QString cover;   ///< A sound's picture; empty for none.
        };

        /** @return Whether a media channel is what is open. */
        bool mediaOpen() const;

        /** @brief What is open changed: the gallery, its bar's buttons, or neither. */
        void placeChanged();

        /** @brief Asks for the gallery's first page, or the next. */
        void requestPage(bool more);

        /** @brief A page of the gallery, as the server sent it. */
        void handleFrame(quint32 magic, const QJsonObject& obj);

        /** @brief An item from its message, opened. */
        MediaView::Item itemFrom(const model::Message& sealed) const;

        /** @return The item's message as the server sent it, from the gallery or from the album open; nullptr if neither has it. */
        const model::Message* sealedFind(const QString& id) const;
        model::Message* sealedFind(const QString& id);

        /** @return A copy of it, or an empty message. */
        model::Message sealedOf(const QString& id) const;

        /** @brief Asks for the albums, and the open one again if @p reopen, once a burst of changes is over. */
        void scheduleAlbumRefresh(bool reopen);

        /** @brief Keeps an item as it stands now, and tells the view. @p front for a new one, at the top. */
        void keep(const model::Message& sealed, bool front);

        /** @brief Shows the items known, in order. */
        void refreshView();

        /** @brief Asks for the comment counts of items whose threads are not known yet. */
        void askThreads();

        /** @brief A thread as it stands: the comments of an item, perhaps. */
        void noteThread(const model::Thread& thread);

        /** @brief Opens the item's menu: its title changed, or it deleted. */
        void showMenu(const QString& itemId, const QPoint& at);

        /** @brief Pictures, videos and sounds picked from disk, titled, and queued to go up. */
        void pickFiles();

        /** @brief Starts the next file waiting, if nothing is going up. */
        void nextUpload();

        /** @brief The file going up has: it goes as an item, or is refused. */
        void finishUpload();

        /** @brief A link asked for, its preview fetched, then added. */
        void addLink();

        /** @brief Adds the pending link with nothing the site said: by its host, named as it was asked to be. */
        void sendPlainLink();

        /** @brief Sends an item: its words sealed, what it is in clear, and the files it names. */
        void sendItem(const QString& channelId, const QString& kind, const QString& title, const QString& markup,
                      const QStringList& attachmentIds);

        /** @brief Says how the uploads are going, beside the filters. */
        void refreshStatus();

        /** @brief A picture going up to be a cover: an album's, or a sound's of this account's. */
        struct CoverJob {
            QString channelId;
            QString albumId;   ///< The album it is for; empty for a sound.
            QString itemId;    ///< The sound it is for; empty for an album.
        };

        /** @brief The open album's cover menu: one of its items, a picture of the channel, one from the device, or none. */
        void showCoverMenu(const QPoint& at);

        /** @brief The channel's pictures to pick one from, as the open album's cover. */
        void pickCoverPicture();

        /** @brief Asks for a picture on the device, and sends it up as a cover. */
        void pickCoverFile(const CoverJob& job);

        /** @brief The cover uploaded: given to its album, or to its sound. */
        void finishCover();

        /**
         * @brief A sound of this account's given another cover, or none: its item's words again, with it.
         * @param blob The new cover's upload, for the server to give the item; empty for none.
         */
        void setSoundCover(const QString& itemId, const utils::MessageMarkup::Attachment& cover, const QString& blob);

        /** @return An album's cover as its summary names it: a picture uploaded for it, or its cover item's picture. */
        utils::MessageMarkup::Attachment albumCover(const QJsonObject& summary) const;

        // --- Albums ---

        /** @brief Asks for the channel's albums. */
        void askAlbums();

        /** @brief Asks for one album, to show it. */
        void openAlbum(const QString& albumId);

        /** @brief The albums as the server listed them, opened, for the cards. */
        void showAlbums(const QJsonObject& obj);

        /** @brief An album as the server sent it, its items opened. */
        void showAlbum(const QJsonObject& obj);

        /** @brief Sends a change to an album; @p request has its op. */
        void editAlbum(const QJsonObject& request);

        /** @brief The items to tick, for a new album (@p albumId empty) or to add to one. */
        void pickForAlbum(const QString& albumId, const QStringList& first = {});

        /** @brief Asks for the picker's next page of the gallery. */
        void askPickerPage();

        /** @brief An item's menu in an album: open it, make it the cover, move it, take it out. */
        void showAlbumItemMenu(const QString& itemId, const QPoint& at);

        /** @return Whether this account may change an album made by @p makerId. */
        bool mayEditAlbum(quint64 makerId) const;

        /** @return An item, for the sound queue. */
        SoundQueue::Entry entryOf(const MediaView::Item& item) const;

        /** @brief Plays an album's sounds and videos in order, from @p itemId or its start; or shuffled. */
        void playAlbum(const QString& itemId, bool shuffle = false);

        /** @brief Where the bar of what plays goes: the dock where it plays from, else the sidebar. Videos stop away from it. */
        void placeSounds();

        QString seal(const QString& channelId, const QString& plain) const;
        QString unseal(const QString& channelId, const QString& sealed) const;
        void send(quint32 magic, const QJsonObject& request);

        QPointer<ChatPage>           page_;
        UiController*                uiController_;
        MessageController*           messageController_;
        network::SocketManager*      socketManager_;
        session::ClientSession*      session_;
        network::AttachmentTransfer* transfer_;
        ThreadController*            threadController_;
        ReactionController*          reactions_;
        ui::IUserPrompts*            prompts_;

        /** @brief The gallery shown: its channel, its filter, its items in order, and how far it goes. */
        QString channel_;
        int filter_ = 0;
        QVector<QString> order_;
        QHash<QString, model::Message> sealed_;

        /** @brief The open album's items the gallery does not hold, as sent, so that they act as the gallery's do. */
        QHash<QString, model::Message> albumSealed_;

        /** @brief Items opened: their sealed words and what they came to, by id; opened again only when the words change. */
        static constexpr int kMostOpenedKept = 1000;
        mutable QHash<QString, QPair<QString, model::Message>> opened_;
        QTimer* albumRefresh_ = nullptr;
        bool albumReopen_ = false;
        QHash<QString, int> comments_;
        QSet<QString> threadsAsked_;
        bool more_ = false;
        bool loading_ = false;
        QString asked_;   ///< The page asked for: its channel, filter and cursor, so a late answer is let go.

        /** @brief The filter each gallery was left on. */
        QHash<QString, int> filters_;

        /** @brief Uploads: those waiting, the one going up, and how many there were. */
        QVector<Upload> uploads_;
        Upload current_;
        ComposerAttachments* files_ = nullptr;
        bool uploading_ = false;
        int uploadsDone_ = 0;
        int uploadsTotal_ = 0;
        qint64 maxFileBytes_ = 0;

        /** @brief A link being added: its preview fetched, then its picture uploaded. */
        network::LinkPreviewFetcher* fetcher_ = nullptr;
        ComposerAttachments* linkPicture_ = nullptr;
        struct PendingLink {
            QString channelId;
            QString link;
            QString title;
            utils::MessageMarkup::LinkPreview preview;
        };
        std::optional<PendingLink> link_;

        /** @brief The channel's albums; the one open, its items in order and whether it may be changed. */
        QVector<MediaAlbum> albums_;
        bool mayCreateAlbum_ = false;
        QString openAlbum_;
        QVector<MediaView::Item> albumItems_;
        bool albumMayEdit_ = false;

        /** @brief The picker: its dialog, the album it adds to, what it leaves out, and how far it has read. */
        QPointer<MediaAlbumPickDialog> picker_;
        QString pickerAlbum_;
        QSet<QString> pickerSkip_;
        QString pickerBefore_;
        QString pickerFilter_ = QStringLiteral("all");   ///< "picture" while it picks a cover.

        /** @brief A cover going up, and what it is for. */
        ComposerAttachments* coverPicture_ = nullptr;
        std::optional<CoverJob> coverJob_;
    };

}
