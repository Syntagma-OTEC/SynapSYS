/**
 * @file HubUiController.h
 * @brief The Plexus Hub screens (17g-5): the Hubs tab and its list, the Join pop-up, a hub channel's header, posts,
 *        composer and side panel, the host-offline page; 17g-6a: the members' menu with ranks, kick and ban, the hover
 *        bar's Reply in thread, Pin and Remove, the Pinned and Threads pages and the open thread beside the channel,
 *        Edit channels from the Hubs list, blocked people hidden; 17g-6b: files in the composer and in posts, Retry of a
 *        post with files, the Search page; 17g-6c: voice and streaming channels (HubCallUi); 17g-6d: an owner's Move hub…
 *        and Cancel move, the banner while a hub moves and the notice once it moved; 17h-fix: the composer's emoji picker,
 *        @ and # mentions, GIFs, a member's card, the posts' right-click menu, the right column's controls for a hub, a
 *        send's waiting state only after 5 s; P10d: a hub channel shows on the channel page's own list and composer (its
 *        posts as a model of the list's, the composer handed over); wired to HubController, which holds the state.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/SendWaitGate.h"
#include "src/controllers/sources/ChannelSources.h"
#include "src/controllers/sources/ComposerHandover.h"
#include "src/controllers/sources/MessageMenuRules.h"
#include "src/controllers/sources/HubMessageSource.h"
#include "src/controllers/hub/HubWire.h"
#include "src/model/Message.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QPointer>
#include <QString>

#include <functional>
#include <memory>
#include <optional>

#include "src/controllers/hub/HubController.h"
#include "src/ui/pages/server/HubDialogs.h"

class ChatPage;
class HubBanners;

class DynQTextEdit;
class GifPicker;
class MemberCard;
class HubChannelsDialog;
class SearchPanel;
class HubJoinDialog;
class UsersTreeModel;
class QMenu;
class QTimer;
class ThreadListPanel;
class ThreadPanel;
class UiMessageModel;
class UiMessageView;

namespace synapsys::network { class AttachmentTransfer; class GifService; }
namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class ComposerAttachments;
    class UiController;
    class HubCallUi;
    class HubSearchUi;
    class VoiceController;

    /**
     * @class HubUiController
     * @brief Shows HubController's state and passes on what is clicked and typed; holds only which pop-up is open,
     *        what is being edited, and whether the side panel is wanted.
     */
    class HubMenuRules;
    class HubPinSource;
    class HubMemberSource;
    class MemberSource;

    class HubUiController : public QObject, public ComposerHandover {
        Q_OBJECT
        friend class HubMenuRules;
        friend class HubPinSource;
        friend class HubMemberSource;
    public:
        HubUiController(HubController* hubs, ChatPage* page, session::ClientSession* session, ui::IUserPrompts* prompts,
                        QObject* parent = nullptr);

        /** @brief Connects everything; call once, after setMessageLists(). */
        void connectSignals();

        /** @brief The channel page's list, where an open hub channel's posts show as a model of their own. */
        void setMessageLists(UiController* lists);

        /** @return The open hub channel's rows (shown in the channel page's list), for the UI harness. */
        UiMessageModel* model() const { return model_; }

        // --- ComposerHandover: the channel page's composer while a hub channel is open ---
        bool takes(const DynQTextEdit* composer) const override;
        void send(DynQTextEdit* composer) override;
        bool escape(DynQTextEdit* composer) override;
        void attach(DynQTextEdit* composer) override;
        void offerFiles(DynQTextEdit* composer, const QStringList& paths, const QByteArray& bytes, const QString& name) override;
        void openGifs(DynQTextEdit* composer, QWidget* anchor) override;
        void editLast(DynQTextEdit* composer) override;
        QStringList mentionCandidates() const override;
        QString mentionLabel(const QString& name) const override;
        QPixmap mentionPicture(const QString& name) const override;
        QStringList channelCandidates() const override;
        QString draftKey(const DynQTextEdit* composer) const override;

        /** @brief This server's name, as its saved entry has it. */
        void setHomeName(std::function<QString()> homeName) { homeName_ = std::move(homeName); }

        /** @brief What leaves the open channel's message routing (MessageController's). */
        void setLeavePlace(std::function<void()> leave) { leavePlace_ = std::move(leave); }

        /** @brief Where something to react with is chosen (ReactionController::pick). */
        void setReactionPicker(std::function<void(const QRect&, std::function<void(const QString&)>)> pick) {
            pick_ = std::move(pick);
        }

        /** @brief Opens a joined hub's channel in the middle. */
        void openChannel(const QString& hubKey, const QString& channelId);

        /** @brief Opens the Join pop-up of a hub not joined. */
        void openJoin(const QString& hubKey);

        /** @return The open hub's members, which MemberListController lists in the members column. */
        MemberSource* memberSource() const;

        /** @brief This server's roster: its members in a hub show with their presence, status line and role color. */
        void setRoster(const UsersTreeModel* roster);

        /** @return The Join pop-up while it is open, for the UI harness. */
        HubJoinDialog* joinDialog() const;

        /** @brief Shows or hides the side panel (the Hub info button). */
        void setSideShown(bool shown);

        /** @return The explanation "Why?" opens for a quiet row, for the UI harness. */
        QString whyText(const QString& rowId) const;

        /** @brief What the right column shows beside an open hub channel (17g-6a; Search 17g-6b). */
        enum class Side { None, Members, Threads, Thread, Search };

        /** @brief Shows @p side beside the channel; Thread only while a thread is open. */
        void setSide(Side side);

        Side side() const { return side_; }

        /** @return An open hub channel's pins, which PinController lists (ChannelSources::setHubPins()). */
        PinSource* pinSource() const { return pinSource_; }

        /** @return The hub's Threads page, for the UI harness. */
        ThreadListPanel* threadListPanel() const { return threadList_; }

        /** @return The open thread's panel, for the UI harness. */
        ThreadPanel* threadPanel() const { return threadPanel_; }

        /** @return The open thread's rows, for the UI harness. */
        UiMessageModel* threadModel() const { return threadModel_; }

        /** @brief Opens a root's thread beside the channel (a post's Reply in thread, its "n replies", a Threads row). */
        void openThread(const QString& rootPostId);

        /**
         * @brief Opens the members panel's menu of a member at @p globalPos (C2): what the viewer's rank allows on theirs.
         * @return The menu, open; nullptr when nothing is offered.
         */
        QMenu* openMemberMenu(const QString& fp, const QString& userId, const QPoint& globalPos);

        /** @brief Opens "Ban <name@alias> from <hub>?" for a member (C2). */
        void confirmBan(const QString& fp, const QString& userId);

        /** @brief Opens a joined hub's Channels pop-up for signed channel acts, or the operator's own (C6). */
        void openChannels(const QString& hubKey);

        /** @return The Channels pop-up opened from the Hubs list while open, for the UI harness. */
        HubChannelsDialog* channelsDialog() const;

        /** @brief Who may keep a hub hosted here as its host's operator (Administrator or owner of this server). */
        void setOperatorTest(std::function<bool()> isOperator) { isOperator_ = std::move(isOperator); }

        /** @brief Where an operator's PLEXUS_USER_BLOCK goes (SocketManager::sendPlexusRequest). */
        void setPlexusSender(std::function<bool(quint32, const QJsonObject&)> send) { plexusSend_ = std::move(send); }

        /** @brief Opens "Block <name@alias> on <server>?" for a hub member of another server (operators only). */
        void confirmBlock(const QString& fp, const QString& userId);

        /** @brief A PLEXUS_USER_BLOCK answer: taken only while a block from here waits for it. */
        void onUserBlockAnswered(const QJsonObject& obj);

        /** @brief Where files go and come from (17g-6b): the composer's uploads, the posts' files. Call before connectSignals(). */
        void setTransfer(network::AttachmentTransfer* transfer);

        /** @brief The largest file this server takes, as it said at login. */
        void setHomeMaxBytes(qint64 bytes);

        /** @return The hub composer's files, for the UI harness; null before setTransfer(). */
        ComposerAttachments* attachments() const { return main_.files; }

        /** @return The open thread's composer's files, for the UI harness; null before setTransfer(). */
        ComposerAttachments* replyAttachments() const { return reply_.files; }

        /** @return The hub's Search page, for the UI harness. */
        SearchPanel* searchPanel() const { return searchPanel_; }

        /** @return The Search page's controller, for the UI harness. */
        HubSearchUi* searchUi() const { return search_; }

        /** @return The largest file the open hub takes from here (F5, F7): 0 for none now. */
        qint64 fileCap() const;

        /** @brief The calls (17g-6c): voice and streaming channels join through it. Call before connectSignals(). */
        void setVoice(VoiceController* voice);

        /** @brief Where the open hub channel's posts go and come from (ChannelSources::current()). */
        void setChannelSources(const ChannelSources* sources) { sources_ = sources; }

        /** @return The hub calls' screens; null before setVoice(). */
        HubCallUi* callUi() const { return calls_; }

        /** @brief Opens a hub's Move pop-up (17g-6d): its owner picks one of its servers and types its name. */
        void openMove(const QString& hubKey);

        /** @return The Move pop-up while open, for the UI harness. */
        HubMoveDialog* moveDialog() const;

        /** @brief Asks for a yes, then cancels a hub's move (its owner, until the switch). */
        void confirmCancelMove(const QString& hubKey);

        // --- 17h-fix ---

        /** @brief Where GIFs are found (the channel composer's service). Call before connectSignals(). */
        void setGifService(network::GifService* gifs) { gifs_ = gifs; }

        /** @brief What a person's card and menu do outside the hub: this server's own card, a conversation, a block. */
        struct PeopleActions {
            std::function<bool(quint64 userId, const QRect& anchor, bool leftOf)> localCard;   ///< false when the roster lacks them.
            std::function<void(const QString& peer, const QString& name)> startDm;           ///< A conversation by its key.
            std::function<void(const QString& peer, bool block)> block;                      ///< A block by its key.
            std::function<void(const QString& href, const QString& text)> openLink;          ///< A link in a post (UiController's).
        };
        void setPeopleActions(PeopleActions actions) { people_ = std::move(actions); }

        /**
         * @brief Opens a hub member's card beside @p anchor (global): this server's own card for its people, else the card
         *        with name@alias, Message (their server linked here) and Block.
         */
        void showCard(const QString& fp, const QString& userId, const QRect& anchor, bool leftOf = false);

        /** @return The hub's card of another server's person while one shows, for the UI harness. */
        MemberCard* remoteCard() const;

        /** @return Whether a waiting act shows as waiting now: failed, or old enough (SendWaitGate). */
        static bool waitShown(const hubwire::WaitingOp& op, qint64 nowMs);

    private:
        /** @return The channel page's list and composer, and what the hub says over them. */
        UiMessageView* list() const;
        DynQTextEdit* composer() const;
        HubBanners* banners() const;

        /** @brief What the composer says while the hub channel is open (its placeholder, the words at its right end). */
        void setComposer(const QString& placeholder, const QString& right, bool warn, bool enabled);

        /** @brief The posts shown in the channel page's list, or its own rows again. */
        void showRows(bool hub);

        /** @return Whether @p edit is the thread panel's composer (a reply's), not the channel's. */
        bool isReplyComposer(const DynQTextEdit* edit) const;

        /** @brief The channel page's thread panel given back: its own rows, its composer cleared. */
        void releaseThreadPanel();

        /**
         * @brief The window's page is going (the app quitting): every signal of a longer-lived object that could reach its
         *        widgets is cut, so a teardown that still emits (the connection ending a hub call) touches nothing gone.
         */
        void pageGone();

        /** @brief A hub moved (17g-6d): its notice, the open page under its new key. */
        void onHubMoved(const QString& oldKey, const QString& newKey);

        /** @brief The owner's move started: an in-app notice naming the servers that cannot follow, kept for the banner. */
        void onMoveStarted(const QString& hubKey, const QString& targetFp, const QStringList& unlinked);

        /** @return The servers a hub may move to as its owner picks: its taking-part servers, never its host. */
        QVector<HubMoveDialog::Target> moveTargets(const QString& hubKey) const;

        void refreshList();
        void refreshTab();
        void refreshOpen();
        void refreshPosts();
        void refreshPost(qint64 seq, bool added);

        /**
         * @brief The open channel's rows (and, with @p members, its header and side panel) drawn again a moment later, once
         *        for a burst of changes (17g-7, review E-M1); the next one waits at least as long as the last took.
         */
        void refreshPostsSoon(bool members = false);

        /** @return A member's number in the model, their author entry made once (names from a verified card only). */
        quint64 authorOf(const QString& hubKey, const QString& fp, const QString& userId, bool* added = nullptr);

        /** @return A post as the model shows it: the post, or its quiet row. */
        model::Message messageFor(const QString& hubKey, const hubwire::Post& post, hubwire::Check check);

        /** @brief Asks for an in-app yes, then leaves the hub (finding 11). */
        void confirmLeave(const QString& hubKey);

        /** @brief The threads page from what HubController holds. */
        void refreshThreads();

        /** @brief The open thread's rows from what HubController holds. */
        void refreshThread();

        /** @brief One reply of the open thread changed (an event). */
        void refreshReply(qint64 seq, bool added);

        /** @return A row's hub rules: Reply in thread, Pin, Remove (17g-6a). */
        UiMessageDelegate::HubRules rulesFor(const QModelIndex& index, bool inThread) const;

        /** @brief Sends what the thread's composer holds: a reply, or an edit of one. */
        void sendReply(const QString& text);

        /** @brief Wires a list's delegate for hub rows: retry, why, delete or remove, edit, reactions, cards and links. */
        void wireRows(UiMessageDelegate* delegate, bool inThread);

        /** @brief Says why an act could not be made, in an in-app notice. */
        void warnAct(HubController::ActError result);

        /** @brief Shows @p outcome's warning when it is not done. */
        void warn(const MessageSource::Outcome& outcome);

        /** @return The open hub channel's messages (its ChannelSource); nullptr when none is open. */
        MessageSource* messages() const;

        /** @brief Turns the side buttons' checks to what is shown. */
        void applySideButtons();

        /** @return Whether this account is the operator of the open or given hub's host (hosted here, Administrator or owner). */
        bool isHostOperator(const QString& hubKey) const;

        /** @return The posts or replies' words as a pin's or thread's line: one line, verified only. */
        QString excerptOf(const QString& hubKey, const hubwire::Post& post, hubwire::Check check) const;

        /** @return Whether a member is someone this account blocked (17g-3a blocks, by id or remote key; E5). */
        bool isBlocked(const QString& hubKey, const QString& fp, const QString& userId) const;
        void refreshSide();
        void applyBar();
        void send(const QString& text);
        void showWhy(const QString& rowId);
        void reactFrom(const QModelIndex& index, const QString& key);

        /**
         * @return The model's number for a member: the same for one member in every hub, never a real account's; @p salt
         *         gives another such number for the same member (a mention of another server's person, a channel).
         */
        static quint64 numberOf(const QString& fp, const QString& userId, const char* salt = nullptr);

        /** @return This server's name. */
        QString homeName() const;

        /** @return "name@alias" of a member, or just the name for this server's people. */
        QString addressOf(const QString& hubKey, const QString& fp, const QString& userId) const;

        /** @brief Names a post's files to the transfer: fetched from the hub's host, checked against their hashes. */
        void registerFiles(const QString& hubKey, const QVector<hubwire::FileRef>& files);

        /** @brief Sends the composer's words with the files attached, once all are uploaded (17g-6b). */
        void sendWithFiles(const QString& text);


        /** @brief Uploads a failed post's files again from this device's copies, then sends it again (F2: Retry). */
        void reupload(const QString& opId);

        /** @brief Opens what the Search page found: its channel, its thread, the post. */
        void openFound(const QString& channelId, const QString& postId, const QString& threadRoot);

        /** @brief Goes to a post (or its thread) that was asked for when it is there; false while it is not. */
        bool jumpTo(const QString& postId, const QString& threadRoot);

        /** @brief One composer's files: where they go (hub, channel, the thread for replies), and a send waiting for them. */
        struct Tray {
            ComposerAttachments* files = nullptr;
            QString hub;
            QString channel;
            QString thread;              ///< The thread's root for the reply composer; empty for the channel's.
            bool sendWhenReady = false;  ///< Return pressed while files were going up: sent once they are, there.
            int warnedAt = 0;            ///< How many it held when it last said the words would not fit.
        };

        /** @return Whether @p t is bound to the place open now (the open thread too for replies). */
        bool trayHere(const Tray& t, bool reply) const;

        /** @brief Empties a tray (and what the server holds of it) and unbinds it. */
        void dropTray(Tray& t);

        /** @brief Drops trays bound to a place no longer open (review 1). */
        void syncTrays();

        /** @brief Binds a tray to the place open now when it may take files there; false when not. */
        bool prepareTray(Tray& t, bool reply);

        /** @brief Files or a picture offered to a composer. */
        void offerFiles(Tray& t, bool reply, const QStringList& paths, const QByteArray& bytes = {}, const QString& name = {});

        /** @brief A composer's "+": the file picker, then offerFiles(). */
        void pickFiles(Tray& t, bool reply, DynQTextEdit* composer);

        /** @brief Says once per growth when the words and every file's token would not fit a post (review 11). */
        void checkTraySize(Tray& t, DynQTextEdit* composer);

        /** @return Whether every file of a tray is up; else a send waits for them (or a failed one is said). */
        bool trayReady(Tray& t);

        /** @brief A post's or reply's words and files as the host keeps them, and the ids this client keeps its copies by. */
        struct Composed {
            QString words;
            QVector<hubwire::FileRef> files;
            QHash<QString, QString> keepAs;   ///< Upload id -> local view id.
        };
        std::optional<Composed> composeTray(const Tray& t, const QString& typed);

        /** @brief Sends the thread composer's words with its files, once all are uploaded. */
        void sendReplyWithFiles(const QString& text);

        // --- 17h-fix ---

        /** @brief The hub's people and channels as the composers offer them and a send writes them; built when stale. */
        void buildMentionNames() const;

        /** @return What was typed with its @ and # mentions as the hub's tokens. */
        QString encodeTyped(const QString& typed) const;

        /** @return A post's words with its hub mentions as the list shows them (persons and channels registered). */
        QString showMentions(const QString& hubKey, const QString& words);


        /** @return A row's words as the composer takes them for an edit: the list's mention tokens typed again. */
        QString typedAgain(const QString& body) const;

        /** @brief A GIF picked in the picker: fetched (or taken from favorites), uploaded to the hub, then posted alone. */
        void openGifPicker(bool reply, QWidget* anchor);
        void sendGifWhenUp();

        /** @brief The right column's Search, Pinned and Threads while a hub channel is open: lit and on as it is. */
        void applyControls();

        /** @brief Schedules the rows again for when the youngest waiting send turns old enough. */
        void scheduleWaitShown(const QVector<hubwire::WaitingOp>& waiting, qint64 nowMs);

        /** @return The rows of what waits to send (a "Waiting to send" line, then each send), for the list or a thread. */
        QList<model::Message> waitingRows(const QString& key, const QVector<hubwire::WaitingOp>& waiting, qint64 nowMs);

        /** @brief A row's edit in its composer (the hover bar's Edit, the menu's). */
        void beginEdit(const QModelIndex& index, bool inThread);

        /** @brief A row deleted (one's own, a waiting send) or removed for everyone (a moderator's), asked first. */
        void deleteRow(const QModelIndex& index, bool confirm);

        /** @brief Whom a model number (an author or a mention) names. */
        struct Person { QString fp; QString userId; };

        HubController* hubs_;
        QPointer<ChatPage> page_;          ///< Gone first when the window closes: pageGone() cuts what could reach it.
        session::ClientSession* session_;
        ui::IUserPrompts* prompts_;
        std::function<QString()> homeName_;
        std::function<void()> leavePlace_;
        std::function<void(const QRect&, std::function<void(const QString&)>)> pick_;
        HubMemberSource* members_ = nullptr;   ///< See memberSource().
        PinSource* pinSource_ = nullptr;     ///< The pins PinController lists (HubPinSource).
        ThreadListPanel* threadList_ = nullptr;
        ThreadPanel* threadPanel_ = nullptr;
        UiMessageModel* threadModel_ = nullptr;
        UiMessageDelegate* threadDelegate_ = nullptr;
        QPointer<HubJoinDialog> joinDialog_;
        QPointer<HubChannelsDialog> channelsDialog_;
        QString channelsHub_;                ///< The hub the Channels pop-up keeps.
        std::function<bool()> isOperator_;
        std::function<bool(quint32, const QJsonObject&)> plexusSend_;
        QString blockPending_;               ///< "<fp>/<userId>" of a block sent from the members' menu; empty for none.
        Side side_ = Side::Members;
        Side threadFrom_ = Side::Members;    ///< Where closing the thread goes back to.
        QString threadEditing_;              ///< The reply being edited in the thread's composer; empty for none.
        QHash<quint64, QString> blockKeys_;  ///< Model number -> BlockedUsers key (user id, or r<tag>-<id>).
        bool threadFollowing_ = true;
        QHash<quint64, UiMessageDelegate::RemoteAuthor> authors_;
        QHash<quint64, QString> names_;      ///< The model's usernames by number.
        QHash<quint64, QString> shown_;      ///< The model's shown names by number.
        bool waitingShown_ = false;          ///< Waiting rows are under the posts.
        QTimer* postsTimer_ = nullptr;       ///< refreshPostsSoon()'s.
        bool membersDue_ = false;            ///< The header and side panel are drawn with the rows that are due.
        QString listShape_;                  ///< What the Hubs list was last built from, but unread counts.
        QHash<QString, QString> quietWhy_;   ///< Quiet row id -> its explanation.
        QString editing_;                    ///< The post being edited in the composer; empty for none.

        // 17g-6b:
        network::AttachmentTransfer* transfer_ = nullptr;
        Tray main_;                          ///< The channel composer's files.
        Tray reply_;                         ///< The open thread composer's files.
        qint64 homeMaxBytes_ = 25LL * 1024 * 1024;
        SearchPanel* searchPanel_ = nullptr;
        HubSearchUi* search_ = nullptr;
        /** @brief A failed post's files going up again (Retry). */
        struct Reupload {
            QString hubKey;
            QHash<QString, hubwire::FileRef> oldByRef;   ///< Upload ref -> the file it replaces.
            QHash<QString, QString> hashByRef;           ///< Upload ref -> the hash of what went.
            QHash<QString, QString> newIds;              ///< Old host id -> new host id.
            QStringList done;                            ///< Upload ids that went up, let go if it is abandoned.
        };

        /** @brief Stops a re-upload: what is going up is cancelled, what went up let go (review 10). */
        void abandon(const Reupload& r);
        QHash<QString, Reupload> reuploads_;  ///< By opId.
        HubCallUi* calls_ = nullptr;         ///< Voice and streaming channels (17g-6c).
        QString jumpPost_;                   ///< A found post to go to once its channel's posts are in.
        QString jumpRoot_;                   ///< Its thread's root, for a reply.

        // 17g-6d:
        QPointer<HubMoveDialog> moveDialog_;
        QString moveHub_;                    ///< The hub the Move pop-up moves.
        QSet<QString> movedNotices_;         ///< Hub keys whose "now lives on" notice shows until closed.
        QHash<QString, QStringList> moveLeaving_;   ///< Hub key -> servers that leave it at the switch (the owner's move answer).
        QSet<QString> movingSeen_;           ///< Open hubs shown moving: their leaving servers go when the move ends.

        // 17h-fix:
        network::GifService* gifs_ = nullptr;
        QPointer<GifPicker> gifPicker_;     ///< On the window: gone with it.
        Tray gif_;                           ///< A picked GIF going up, posted alone once it is.
        QHash<QString, QString> gifsToSend_; ///< GIF id -> its file name, while it is fetched.
        PeopleActions people_;
        QPointer<MemberCard> card_;          ///< Another server's person's card, on the window (this server's own is UiController's).
        Person cardOf_;                      ///< Whom card_ shows.
        QHash<quint64, Person> persons_;     ///< Model number -> whom it names (authors and mentions of the open lists).
        QHash<quint64, QString> typed_;      ///< Model number (person or channel) -> how it is typed ("@ada@basalt", "#lobby").
        QHash<quint64, QString> channelOf_;  ///< Channel number -> the hub channel's id.
        QHash<QString, QString> channelNames_;  ///< The models' channel names by number.
        bool namesGrew_ = false;             ///< messageFor() named someone new (refreshPost() hands the names on).
        mutable bool mentionsStale_ = true;
        mutable QStringList mentionNames_;   ///< As offered: "ada" (here), "kai@basalt" (elsewhere).
        mutable QHash<QString, QString> mentionLabels_;   ///< Offered name -> shown name.
        mutable QHash<QString, QString> mentionPictures_; ///< Offered name -> picture hash.
        mutable QVector<QPair<QString, QString>> mentionTokens_;   ///< Offered name -> token.
        mutable QVector<QPair<QString, QString>> channelTokens_;   ///< Channel name -> token.
        SendWaitGate* waitGate_ = nullptr;   ///< scheduleWaitShown()'s.
        const ChannelSources* sources_ = nullptr;   ///< See setChannelSources().

        // P10d:
        UiController* lists_ = nullptr;      ///< See setMessageLists().
        UiMessageModel* model_ = nullptr;    ///< The open channel's rows, shown in the channel page's list.
        UiMessageDelegate* rows_ = nullptr;  ///< Their delegate there.
        std::shared_ptr<HubMenuRules> menuRules_;   ///< What a post's or reply's right-click menu offers.
    };
}
