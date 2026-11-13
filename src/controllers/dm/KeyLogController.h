/**
 * @file KeyLogController.h
 * @brief The key log checks over time (17b-2): heads kept, consistency asked, heads swapped, the alarm.
 * @author SashexSRB
 *
 * Inclusion is checked where each key and list is accepted (DmWire.h,
 * DmSessionController, DmIdentityController, DevicesController): one without a
 * proof is refused like a wrong key. This controller follows the heads those
 * proofs lead to:
 *
 * - Every head the server signs that reaches this device (with a key, a list,
 *   or as KEYLOG_HEAD's answer once a connection is named) is checked under the
 *   pinned key and compared with the one held (KeyLogStore): one of another size
 *   must be proven consistent with it (KEYLOG_CONSISTENCY, one at a time), and a
 *   larger one is then held instead. Until then it is kept, sealed, and never
 *   dropped (KeyLogStore::addUnproven); a key or list whose head cannot be kept
 *   is refused (keylog::headAdmission()). A check that fails or is not answered
 *   in 30 s is asked again after 1 min, doubling to 1 h; RATE_LIMITED waits as
 *   told, at most 10 min; every head waiting is asked again on each connection.
 * - A head not proven for a day, or after 12 failed checks: the amber "cannot
 *   verify" banner over the conversations, until it is proven.
 * - Verified conversations swap heads: the DM control "log-head:" when the head
 *   held changed, at most once a day each; a head heard is checked the same way.
 * - A contradiction (two roots for one size, a proof refused, OUT_OF_RANGE for a
 *   head the server signed) is kept once, and raises the red alarm over every
 *   conversation; Details shows both heads and copies the proof. Nothing is
 *   sent anywhere on its own. The user may mark one as resolved once the
 *   server's owner explained it; the same two heads never raise it again.
 */

#pragma once

#include "src/network/KeyLog.h"
#include "src/network/KeyLogStore.h"

#include <QHash>
#include <QSet>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

#include <optional>

class ChatPage;
class UsersTreeModel;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

namespace synapsys::controller {

    class MessageController;
    class DmMessageController;
    class DmConversationController;

    /**
     * @class KeyLogController
     * @brief Follows the server's key log heads and raises the alarm on a contradiction.
     */
    class KeyLogController : public QObject {
        Q_OBJECT
    public:
        /** @brief The most consistency checks waiting; beyond it the oldest goes. */
        static constexpr int kMaxQueue = 16;

        /** @brief The most heads kept while the store is not open yet; past it, keys and lists are refused. */
        static constexpr int kMaxPending = 16;

        /** @brief The most conversations told the head in one go; the rest a minute later. */
        static constexpr int kMaxGossipPerPass = 16;

        /** @brief How long a conversation's next heads are not looked at after these. */
        static constexpr qint64 kHeardIntervalMs = 60 * 1000;

        /** @brief The most heads a conversation is heard from in kHeardIntervalMs: the head held, one not proven yet. */
        static constexpr int kHeardPerInterval = 2;

        KeyLogController(session::ClientSession* session, network::SocketManager* socket, MessageController* messages,
                         DmMessageController* dmMessages, DmConversationController* conversations, UsersTreeModel* members,
                         ChatPage* page, QObject* parent = nullptr);
        ~KeyLogController() override;

        /** @brief Wires the frames, the controls, the banner and the store. */
        void connectSignals();

        /** @brief The account's store was opened (AppController, once the DM identity is known): heads that waited count now. */
        void storeOpened();

        /** @brief The sign-in ended: nothing waits, nothing is asked. */
        void reset();

        /** @return Whether a contradiction of the current server stands. */
        bool alarmStanding() const;

        /** @return Whether a head of the current server has waited too long for its proof (the amber banner). */
        bool cannotVerify() const;

        /** @brief Shows the alarm over the open conversation, or takes it down. */
        void refresh();

        /** @brief Opens Details: the newest contradiction standing, else the head waiting too long. */
        void showDetails();

        /**
         * @brief A head of the current server, verified under its pinned key, to compare with the one held.
         * @param head The head.
         * @param viaUserId The verified conversation it was heard in; empty for the server's own answers.
         */
        void observe(const network::keylog::SignedHead& head, const QString& viaUserId = QString());

        /**
         * @brief A conversation told its head (the "log-head:" control).
         * @param peerUserId Who.
         * @param payload What the control carried.
         */
        void onHeard(const QString& peerUserId, const QString& payload);

        /** @brief Tells the verified conversations the head held (and the newest one not proven), where it is due. */
        void gossipPass();

        /**
         * @brief A server's head as a linked server's person holds it (17g-2b, "peer-head:"): checked against the head
         *        held for that server (keylog::onPeerHeard()); a contradiction raises that server's alarm.
         */
        void onPeerHeard(const QString& peerUserId, const QString& payload);

        /** @brief A linked server's consistency answer (KEYLOG_CONSISTENCY with `server`), asked by onPeerHeard(). */
        void onRemoteConsistency(const QByteArray& serverKey, const QJsonObject& answer);

        /**
         * @brief Tells @p peerUserId's conversation this device's heads now, outside the daily gossip (17g-2b): the
         *        log head, or for a linked server's person the two peer heads.
         */
        void tellNow(const QString& peerUserId);

        /** @brief The most consistency questions about linked servers' heads waiting at once. */
        static constexpr int kMaxRemoteAsks = 16;

        /**
         * @brief Whether a key or list proven under @p head may be taken (keylog::headAdmission()).
         * @return True when the head is held, waits for its proof, or is a contradiction already; false when it
         *         cannot be kept (too many waiting).
         */
        bool admitHead(const network::keylog::SignedHead& head, const QByteArray& serverKey);

        /**
         * @brief Checks an answer about someone on a linked server (17g-2a decision 9): its head against the one held
         *        for that server and the home server's view; holds the head when it passes.
         * @param serverKey The linked server's identity key.
         * @param answer The answer, as it came.
         * @return Whether its keys may be taken (under the head now held); a contradiction is kept as evidence.
         */
        bool takeRemote(const QByteArray& serverKey, const QJsonObject& answer);

    signals:
        /** @brief Whether a contradiction stands changed. */
        void alarmChanged(bool standing);

        /** @brief A contradiction was found and kept, for the log and the harness. */
        void contradictionFound(const QString& id);

    private:
        /** @brief A consistency check: the head held (or kept in a contradiction) and another of another size. */
        struct Ask {
            network::keylog::SignedHead held;
            network::keylog::SignedHead other;
            QString viaUserId;
            QString recheck;   ///< A contradiction this is to clear, if it verifies.
            bool unproven = false;  ///< Other is a head waiting in KeyLogStore (not in queue_).

            const network::keylog::SignedHead& older() const { return held.size < other.size ? held : other; }
            const network::keylog::SignedHead& newer() const { return held.size < other.size ? other : held; }
        };

        void onKeyLogFrame(quint32 magic, const QJsonObject& obj);
        void onHeadSeen(const QJsonObject& sth);
        void onConnectionNamed();
        void enqueue(const Ask& ask);
        void pump();
        void tidyUnproven();
        void proven(const Ask& ask);
        void failed(const Ask& ask);
        void resolveByUser(const QString& id);
        void contradict(const network::keylog::SignedHead& held, const network::keylog::SignedHead& other,
                        network::KeyLogStore::Reason reason, const QList<QByteArray>& proof, const QString& viaUserId);
        void recheckStanding();
        void gossipSoon(int delayMs = 3000);
        bool ready() const;
        QByteArray serverKey() const;
        QString shownName(const QString& userId) const;
        QByteArray linkedKeyOfOpen() const;                  ///< The open conversation's linked server key (17g-2); empty for a local one.
        QString serverLabel(const QByteArray& key) const;    ///< A linked server as the alarm names it: its alias here.

        session::ClientSession* session_;
        network::SocketManager* socket_;
        MessageController* messages_;
        DmMessageController* dmMessages_;
        DmConversationController* conversations_;
        QPointer<UsersTreeModel> members_;
        QPointer<ChatPage> page_;

        QList<QPair<network::keylog::SignedHead, QString>> pending_;  ///< Heads verified before the store opened.
        QList<Ask> queue_;                  ///< Checks waiting, oldest first.
        std::optional<Ask> inFlight_;       ///< The check asked, until its answer.
        QTimer retry_;                      ///< Waits out RATE_LIMITED before the next ask.
        QTimer answer_;                     ///< The answer to the check in flight, waited for at most 30 s.
        QTimer due_;                        ///< The next head waiting for its proof that is due.
        QTimer gossip_;                     ///< The next gossip pass.
        QTimer daily_;                      ///< Looks again every hour: a day may have passed for some.
        QHash<QString, QPair<qint64, int>> heard_;  ///< Each conversation's interval: when it began, heads looked at in it.

        /** @brief A consistency question about a linked server's heads, until its answer. */
        struct RemoteAsk {
            QByteArray serverKey;
            network::keylog::SignedHead held;    ///< The head held here.
            network::keylog::SignedHead heard;   ///< The one a conversation told.
            QString viaUserId;
            qint64 askedMs = 0;                  ///< When it was asked; unanswered after kRemoteAskTimeoutMs it may be asked again.
        };
        QHash<QString, RemoteAsk> remoteAsks_;       ///< By "<fingerprint>/<from>/<to>".
        static constexpr qint64 kRemoteAskTimeoutMs = 60 * 1000;

        QHash<QString, bool> verifiedSeen_;          ///< Each conversation's verified state as last seen (tellOnVerified()).
        QSet<QString> replied_;                      ///< Conversations answered with heads since this side verified them.

        /** @brief A conversation's verified state as its row shows it: told at once when it just became verified. */
        void noteVerified(const QString& peerUserId, bool verified);

        /** @brief A head from @p peerUserId's conversation was taken: answered once with this device's heads. */
        void replyOnce(const QString& peerUserId);

        /** @return Whether one more head may be looked at from @p peerUserId's conversation now (two a minute). */
        bool mayHear(const QString& peerUserId);

        /** @brief Keeps a linked server's contradiction as evidence and raises its alarm in that server's conversations. */
        void contradictRemote(const QByteArray& serverKey, const network::keylog::SignedHead& held, const network::keylog::SignedHead& other,
                              network::KeyLogStore::Reason reason, const QList<QByteArray>& proof, const QString& viaUserId);
        bool headAsked_ = false;            ///< KEYLOG_HEAD asked on this connection.
        bool rechecked_ = false;            ///< Standing contradictions asked about again on this connection.
        bool dueMade_ = false;              ///< Heads waiting made due on this connection.
        bool standing_ = false;             ///< What alarmChanged() last said.
        bool fullWarned_ = false;           ///< "Too many heads waiting" said once.
    };

}
