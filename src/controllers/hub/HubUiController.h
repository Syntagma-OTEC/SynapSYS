/**
 * @file HubUiController.h
 * @brief The Plexus Hub screens (17g-5): the Hubs tab and its list, the Join pop-up, a hub channel's header, posts,
 *        composer and side panel, the host-offline page; 17g-6a: the members' menu with ranks, kick and ban, the hover
 *        bar's Reply in thread, Pin and Remove, the Pinned and Threads pages and the open thread beside the channel,
 *        Edit channels from the Hubs list, blocked people hidden; wired to HubController, which holds the state.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/hub/HubWire.h"
#include "src/model/Message.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

#include "src/controllers/hub/HubController.h"

class ChatPage;
class HubChannelsDialog;
class HubJoinDialog;
class HubSidePanel;
class PinsPanel;
class QMenu;
class ThreadListPanel;
class ThreadPanel;
class UiMessageModel;

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    /**
     * @class HubUiController
     * @brief Shows HubController's state and passes on what is clicked and typed; holds only which pop-up is open,
     *        what is being edited, and whether the side panel is wanted.
     */
    class HubUiController : public QObject {
        Q_OBJECT
    public:
        HubUiController(HubController* hubs, ChatPage* page, session::ClientSession* session, ui::IUserPrompts* prompts,
                        QObject* parent = nullptr);

        /** @brief Connects everything; call once. */
        void connectSignals();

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

        /** @return The side panel, for the UI harness. */
        HubSidePanel* sidePanel() const { return panel_; }

        /** @return The Join pop-up while it is open, for the UI harness. */
        HubJoinDialog* joinDialog() const;

        /** @brief Shows or hides the side panel (the Hub info button). */
        void setSideShown(bool shown);

        /** @return The explanation "Why?" opens for a quiet row, for the UI harness. */
        QString whyText(const QString& rowId) const;

        /** @brief What the right column shows beside an open hub channel (17g-6a). */
        enum class Side { None, Members, Pins, Threads, Thread };

        /** @brief Shows @p side beside the channel; Thread only while a thread is open. */
        void setSide(Side side);

        Side side() const { return side_; }

        /** @return The hub's Pinned page, for the UI harness. */
        PinsPanel* pinsPanel() const { return pinsPanel_; }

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

    private:
        void refreshList();
        void refreshTab();
        void refreshOpen();
        void refreshPosts();
        void refreshPost(qint64 seq, bool added);

        /** @return A member's number in the model, their author entry made once (names from a verified card only). */
        quint64 authorOf(const QString& hubKey, const QString& fp, const QString& userId, bool* added = nullptr);

        /** @return A post as the model shows it: the post, or its quiet row. */
        model::Message messageFor(const QString& hubKey, const hubwire::Post& post, hubwire::Check check);

        /** @brief Asks for an in-app yes, then leaves the hub (finding 11). */
        void confirmLeave(const QString& hubKey);

        /** @brief The pins page from what HubController holds. */
        void refreshPins();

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

        /** @brief Wires a list's delegate for hub rows: retry, why, delete or remove, edit, reactions. */
        void wireRows(UiMessageDelegate* delegate, bool inThread);

        /** @brief Says why an act could not be made, in an in-app notice. */
        void warnAct(HubController::ActError result);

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

        /** @return The model's number for a member: the same for one member in every hub, never a real account's. */
        static quint64 numberOf(const QString& fp, const QString& userId);

        /** @return This server's name. */
        QString homeName() const;

        /** @return "name@alias" of a member, or just the name for this server's people. */
        QString addressOf(const QString& hubKey, const QString& fp, const QString& userId) const;

        HubController* hubs_;
        ChatPage* page_;
        session::ClientSession* session_;
        ui::IUserPrompts* prompts_;
        std::function<QString()> homeName_;
        std::function<void()> leavePlace_;
        std::function<void(const QRect&, std::function<void(const QString&)>)> pick_;
        HubSidePanel* panel_ = nullptr;
        PinsPanel* pinsPanel_ = nullptr;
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
        QString listShape_;                  ///< What the Hubs list was last built from, but unread counts.
        QHash<QString, QString> quietWhy_;   ///< Quiet row id -> its explanation.
        QString editing_;                    ///< The post being edited in the composer; empty for none.
        bool loadingOlder_ = false;
    };
}
