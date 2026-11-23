/**
 * @file PlexusPeopleController.h
 * @brief Linked servers' people's profiles (17g-3a): asked for after every PEERS answer and for each new remote
 *        conversation, once per connection; PROFILE_CHANGED keeps them current between.
 * @author SashexSRB
 */

#pragma once

#include <QObject>
#include <QPointer>
#include <QHash>
#include <QString>
#include <QStringList>

class QTimer;
class DmConversationsModel;

namespace synapsys::network { class SocketManager; }

namespace synapsys::controller {

    class MessageController;

    /**
     * @class PlexusPeopleController
     * @brief Sends PLEXUS_PROFILES_FETCH for the remote people one has a conversation or a held request with; the
     *        answers go into PlexusPeersStore through MessageController.
     */
    class PlexusPeopleController : public QObject {
        Q_OBJECT
    public:
        PlexusPeopleController(network::SocketManager* socket, MessageController* messages, DmConversationsModel* conversations,
                               QObject* parent = nullptr);

        /** @brief Connects everything; call once. */
        void connectSignals();

        /** @return Who was asked about on this connection, with the row state then (for tests and the harness). */
        const QHash<QString, int>& asked() const { return asked_; }

        /**
         * @brief Whether a profile of @p peer is taken (MessageController::setPlexusProfileFilter): a push only for
         *        someone with a conversation row, a fetch's answer also for someone asked about.
         */
        bool wants(const QString& peer, bool pushed) const;

    private:
        /** @brief Every remote person in the conversation list not asked about yet on this connection. */
        void askAll();

        /** @brief Asks about these (their servers linked and carrying DMs), in batches of at most 100 per server. */
        void ask(const QStringList& peers, const QHash<QString, int>& states);

        /** @brief A fetch to the server tagged @p tag was refused: RATE_LIMITED / NOT_LINKED asked again later (backoff). */
        void onRefused(const QString& tag, const QString& error);

        /** @return Whether @p peer has a row in the conversation list (held requests included). */
        bool hasRow(const QString& peer) const;

        /** @brief First wait after a refusal; doubled per refusal in a row, at most kMaxBackoffMs. */
        static constexpr int kFirstBackoffMs = 30 * 1000;
        static constexpr int kMaxBackoffMs = 10 * 60 * 1000;

        QPointer<network::SocketManager> socket_;
        QPointer<MessageController> messages_;
        QPointer<DmConversationsModel> conversations_;
        QTimer* soon_ = nullptr;       ///< New rows gathered a moment, then asked about together.
        QHash<QString, int> asked_;    ///< Store key -> its row's state when asked on this connection: asked again on a change.
        QHash<QString, int> refusals_; ///< Server tag -> refusals in a row, for the backoff.
        QTimer* again_ = nullptr;      ///< Asks again after a refusal.
    };
}
