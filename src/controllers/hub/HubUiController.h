/**
 * @file HubUiController.h
 * @brief The Plexus Hub screens (17g-5): the Hubs tab and its list, the Join pop-up, a hub channel's header, posts,
 *        composer and side panel, the host-offline page; wired to HubController, which holds the state.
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

class ChatPage;
class HubJoinDialog;
class HubSidePanel;

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {
    class HubController;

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
        QPointer<HubJoinDialog> joinDialog_;
        QHash<quint64, UiMessageDelegate::RemoteAuthor> authors_;
        QHash<quint64, QString> names_;      ///< The model's usernames by number.
        QHash<quint64, QString> shown_;      ///< The model's shown names by number.
        bool waitingShown_ = false;          ///< Waiting rows are under the posts.
        QString listShape_;                  ///< What the Hubs list was last built from, but unread counts.
        QHash<QString, QString> quietWhy_;   ///< Quiet row id -> its explanation.
        QString editing_;                    ///< The post being edited in the composer; empty for none.
        bool sideShown_ = true;
        bool loadingOlder_ = false;
    };
}
