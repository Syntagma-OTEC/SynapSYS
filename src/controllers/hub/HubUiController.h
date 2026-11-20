/**
 * @file HubUiController.h
 * @brief The Plexus Hub screens: the Hubs tab and its list, the Join pop-up, a hub channel's header, posts,
 *        composer and side panel, the host-offline page; wired to HubController, which holds the state.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/sources/ChannelSources.h"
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
class MemberCard;
class HubChannelsDialog;
class SearchPanel;
class HubJoinDialog;
class UsersTreeModel;
class QMenu;
class QTimer;
class ThreadPanel;
class UiMessageModel;
class UiMessageView;

namespace synapsys::network { class AttachmentTransfer; class GifService; }
namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class UiController;
    class HubCallSource;
    class HubSearchSource;
    class SearchSource;
    class VoiceController;

    /**
     * @class HubUiController
     * @brief Shows HubController's state and passes on what is clicked and typed; holds only which pop-up is open,
     *        what is being edited, and whether the side panel is wanted.
     */
    class HubMessageSource;
    class HubPinSource;
    class HubMemberSource;
    class MemberSource;

    class HubUiController : public QObject {
        Q_OBJECT
        friend class HubPinSource;
        friend class HubMemberSource;
        friend class HubSearchSource;
    public:
        HubUiController(HubController* hubs, ChatPage* page, session::ClientSession* session, ui::IUserPrompts* prompts,
                        QObject* parent = nullptr);

        /** @brief Connects everything; call once, after setMessageLists(). */
        void connectSignals();

        /** @brief The channel page's lists and the posts they show while a hub channel is open. */
        void setMessageLists(UiController* lists, HubMessageSource* messages);

        /** @brief This server's name, as its saved entry has it. */
        void setHomeName(std::function<QString()> homeName) { homeName_ = std::move(homeName); }

        /** @brief What leaves the open channel's message routing (MessageController's). */
        void setLeavePlace(std::function<void()> leave) { leavePlace_ = std::move(leave); }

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

        /** @brief What the right column shows beside an open hub channel. */
        enum class Side { None, Members, Thread };

        /** @brief Shows @p side beside the channel; Thread only while a thread is open. */
        void setSide(Side side);

        Side side() const { return side_; }

        /** @return An open hub channel's pins, which PinController lists (ChannelSources::setHubPins()). */
        PinSource* pinSource() const { return pinSource_; }

        /** @return The open thread's panel, for the UI harness. */
        ThreadPanel* threadPanel() const { return threadPanel_; }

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

        /** @brief Where a failed post's files go up again. Call before connectSignals(). */
        void setTransfer(network::AttachmentTransfer* transfer);

        /** @brief The largest file this server takes, as it said at login. */
        void setHomeMaxBytes(qint64 bytes) { homeMaxBytes_ = bytes; }

        /** @return The open hub's search, which SearchController runs in the channel page's Search panel. */
        SearchSource* searchSource() const;

        /** @brief The calls: voice and streaming channels join through it. Call before connectSignals(). */
        void setVoice(VoiceController* voice);

        /** @brief Where the open hub channel's posts go and come from (ChannelSources::current()). */
        void setChannelSources(const ChannelSources* sources) { sources_ = sources; }

        /** @return The hub calls' source; null before setVoice(). */
        HubCallSource* calls() const { return calls_; }

        /** @brief Opens a hub's Move pop-up: its owner picks one of its servers and types its name. */
        void openMove(const QString& hubKey);

        /** @return The Move pop-up while open, for the UI harness. */
        HubMoveDialog* moveDialog() const;

        /** @brief Asks for a yes, then cancels a hub's move (its owner, until the switch). */
        void confirmCancelMove(const QString& hubKey);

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

    signals:
        /** @brief The open hub channel's bar was set: what the call views put in it goes back. */
        void barApplied();

    private:
        /** @return The channel page's list and composer, and what the hub says over them. */
        UiMessageView* list() const;
        DynQTextEdit* composer() const;
        HubBanners* banners() const;

        /** @brief What the composer says while the hub channel is open (its placeholder, the words at its right end). */
        void setComposer(const QString& placeholder, const QString& right, bool warn, bool enabled);

        /** @brief The posts shown in the channel page's list, or its own rows again. */
        void showRows(bool hub);

        /** @brief The channel page's thread panel given back: its own rows, its composer cleared. */
        void releaseThreadPanel();

        /**
         * @brief The window's page is going (the app quitting): every signal of a longer-lived object that could reach its
         *        widgets is cut, so a teardown that still emits (the connection ending a hub call) touches nothing gone.
         */
        void pageGone();

        /** @brief A hub moved: its notice, the open page under its new key. */
        void onHubMoved(const QString& oldKey, const QString& newKey);

        /** @brief The owner's move started: an in-app notice naming the servers that cannot follow, kept for the banner. */
        void onMoveStarted(const QString& hubKey, const QString& targetFp, const QStringList& unlinked);

        /** @return The servers a hub may move to as its owner picks: its taking-part servers, never its host. */
        QVector<HubMoveDialog::Target> moveTargets(const QString& hubKey) const;

        void refreshList();
        void refreshTab();
        void refreshOpen();

        /** @brief The channel's rows were drawn anew: the host-away banner, a found post to go to. */
        void onRowsShown();

        /** @brief Asks for an in-app yes, then leaves the hub (finding 11). */
        void confirmLeave(const QString& hubKey);

        /** @brief The open thread's rows from what HubController holds. */
        void refreshThread();

        /** @brief Says why an act could not be made, in an in-app notice. */
        void warnAct(HubController::ActError result);

        /** @brief Shows @p outcome's warning when it is not done. */
        void warn(const MessageSource::Outcome& outcome);

        /** @return Whether this account is the operator of the open or given hub's host (hosted here, Administrator or owner). */
        bool isHostOperator(const QString& hubKey) const;

        void refreshSide();
        void applyBar();

        /** @return This server's name. */
        QString homeName() const;

        /** @brief Uploads a failed post's files again from this device's copies, then sends it again (F2: Retry). */
        void reupload(const QString& opId);

        /** @brief Opens what the Search page found: its channel, its thread, the post. */
        void openFound(const QString& channelId, const QString& postId, const QString& threadRoot);

        /** @brief Goes to a post (or its thread) that was asked for when it is there; false while it is not. */
        bool jumpTo(const QString& postId, const QString& threadRoot);

        /** @brief Whom a model number (an author or a mention) names. */
        struct Person { QString fp; QString userId; };

        HubController* hubs_;
        QPointer<ChatPage> page_;          ///< Gone first when the window closes: pageGone() cuts what could reach it.
        session::ClientSession* session_;
        ui::IUserPrompts* prompts_;
        std::function<QString()> homeName_;
        std::function<void()> leavePlace_;
        HubMemberSource* members_ = nullptr;   ///< See memberSource().
        PinSource* pinSource_ = nullptr;     ///< The pins PinController lists (HubPinSource).
        ThreadPanel* threadPanel_ = nullptr;
        QPointer<HubJoinDialog> joinDialog_;
        QPointer<HubChannelsDialog> channelsDialog_;
        QString channelsHub_;                ///< The hub the Channels pop-up keeps.
        std::function<bool()> isOperator_;
        std::function<bool(quint32, const QJsonObject&)> plexusSend_;
        QString blockPending_;               ///< "<fp>/<userId>" of a block sent from the members' menu; empty for none.
        Side side_ = Side::Members;
        QTimer* postsTimer_ = nullptr;       ///< Draws the header and side panel again after member changes.
        qint64 homeMaxBytes_ = 25LL * 1024 * 1024;   ///< This server's file cap, for the hub composer's cap line.
        QString listShape_;                  ///< What the Hubs list was last built from, but unread counts.

        network::AttachmentTransfer* transfer_ = nullptr;
        HubSearchSource* searchSource_ = nullptr;   ///< See searchSource().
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
        HubCallSource* calls_ = nullptr;     ///< Voice and streaming channels.
        QString jumpPost_;                   ///< A found post to go to once its channel's posts are in.
        QString jumpRoot_;                   ///< Its thread's root, for a reply.

        QPointer<HubMoveDialog> moveDialog_;
        QString moveHub_;                    ///< The hub the Move pop-up moves.
        QSet<QString> movedNotices_;         ///< Hub keys whose "now lives on" notice shows until closed.
        QHash<QString, QStringList> moveLeaving_;   ///< Hub key -> servers that leave it at the switch (the owner's move answer).
        QSet<QString> movingSeen_;           ///< Open hubs shown moving: their leaving servers go when the move ends.

        network::GifService* gifs_ = nullptr;
        PeopleActions people_;
        QPointer<MemberCard> card_;          ///< Another server's person's card, on the window (this server's own is UiController's).
        Person cardOf_;                      ///< Whom card_ shows.
        const ChannelSources* sources_ = nullptr;   ///< See setChannelSources().

        UiController* lists_ = nullptr;      ///< See setMessageLists().
        HubMessageSource* messages_ = nullptr;   ///< The open channel's posts and thread's replies.
    };
}
