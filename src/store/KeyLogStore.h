/**
 * @file KeyLogStore.h
 * @brief What the key log checks (17b-2) keep on the device: the latest head, contradictions, heads told.
 * @author SashexSRB
 *
 * Sealed under the account's master key like the other small stores
 * (FirstContactStore). Nothing in it goes anywhere: not to the server, not to
 * one's other devices; each device keeps its own view of the log.
 *
 * - The latest head this device verified for its server, and the server's
 *   identity key it was verified under: a head of another key starts over.
 * - Contradictions: two heads the server signed that cannot both be true, kept
 *   once each (by keylog::contradictionId()) with the proof that was refused,
 *   if any. They stand until a valid consistency proof between the same two
 *   heads comes (only possible for heads of different sizes).
 * - Which head each verified conversation was last told, and when, so a head
 *   goes to each at most once a day.
 * - Heads not proven yet: every head a key or list was taken under that does
 *   not equal the one held, until a consistency proof settles it. Never
 *   dropped to make room: at the cap, further keys and lists of that server
 *   are refused instead (KeyLogController). Each keeps when it came, how many
 *   checks failed and when it is asked again.
 * - Contradictions marked as resolved by the user (after the server's owner
 *   explained them): the same two heads do not raise the alarm again.
 */

#pragma once

#include "src/crypto/KeyLog.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

namespace synapsys::network {

    /**
     * @class KeyLogStore
     * @brief The account's key log state on this device.
     */
    class KeyLogStore : public QObject {
        Q_OBJECT

    public:
        /** @brief The most contradictions kept; beyond it the oldest goes (any one left still raises the alarm). */
        static constexpr int kMaxContradictions = 16;

        /** @brief The most conversations whose last head told is kept; beyond it the oldest goes. */
        static constexpr int kMaxGossip = 2000;

        /** @brief The most heads waiting for their proof; at it, no further key or list of that server is taken. */
        static constexpr int kMaxUnproven = 64;

        /** @brief The most kept at all: heads keys were taken under before the store opened may go past kMaxUnproven. */
        static constexpr int kMaxUnprovenKept = kMaxUnproven + 16;

        /** @brief The most contradictions marked as resolved that are remembered; beyond it the oldest goes. */
        static constexpr int kMaxResolved = 64;

        /** @brief The most linked servers whose head is held (17g-2); the oldest heard goes first beyond it. */
        static constexpr int kMaxRemote = 128;

        /** @brief The last proven heads kept per linked server: answers to fetches asked at once prove from any of them. */
        static constexpr int kMaxRemoteHeads = 8;

        /** @brief Why two heads contradict each other. */
        enum class Reason {
            Fork,   ///< The same size, two roots.
            Proof,  ///< The server's consistency proof between them did not verify.
            Range,  ///< The server said the larger one is beyond its log (OUT_OF_RANGE), though it signed it.
        };

        /**
         * @struct Contradiction
         * @brief Two signed heads that cannot both be true, and how it was found.
         */
        struct Contradiction {
            QString id;                       ///< keylog::contradictionId() of the two heads.
            QByteArray serverKey;             ///< The identity key both verify under.
            keylog::SignedHead held;          ///< The head this device held.
            keylog::SignedHead other;         ///< The one that disagrees.
            Reason reason = Reason::Fork;
            QList<QByteArray> proof;          ///< The consistency proof refused, if any.
            QString viaUserId;                ///< The verified conversation whose head it was; empty when the server's own.
            qint64 foundMs = 0;               ///< When this device found it.

            /** @return The evidence as "Copy proof" puts it: both heads, the server's key, the proof. */
            QJsonObject toEvidence() const;
        };

        /**
         * @struct Unproven
         * @brief A head a key or list was taken under, not proven consistent with the one held yet.
         */
        struct Unproven {
            keylog::SignedHead head;
            qint64 firstMs = 0;   ///< When it was first kept.
            int failures = 0;     ///< Checks that failed (an error, no answer); RATE_LIMITED does not count.
            qint64 nextMs = 0;    ///< Not asked about again before this.
        };

        /** @return The one store. */
        static KeyLogStore& instance();

        /** @brief Opens the account's store; what it held is read once. */
        void open(const QString& accountId, const QByteArray& masterKey);

        /** @brief Forgets the account's state and its key. */
        void close();

        /** @brief The master key was replaced (17c): saved under the new one from now on. */
        void replaceKey(const QByteArray& newKey);

        /** @return Whether an account is open. */
        bool isOpen() const { return !accountId_.isEmpty(); }

        /** @return The latest head held for @p serverKey, if any. */
        std::optional<keylog::SignedHead> head(const QByteArray& serverKey) const;

        /** @brief Holds @p head as the latest of @p serverKey (verified by the caller), in place of any other. */
        void setHead(const QByteArray& serverKey, const keylog::SignedHead& head);

        /**
         * @brief The head held for a linked server (17g-2): the largest one its answers proved, checked by
         *        keylog::checkRemote() against the one before and the home server's view.
         * @param serverKey That server's identity key.
         */
        std::optional<keylog::SignedHead> remoteHead(const QByteArray& serverKey) const;

        /** @return The last proven heads of a linked server (at most kMaxRemoteHeads), for keylog::checkRemote(). */
        QList<keylog::SignedHead> remoteHeads(const QByteArray& serverKey) const { return remote_.value(serverKey); }

        /**
         * @brief Keeps a linked server's head once checkRemote() took it, among its last kMaxRemoteHeads (the largest
         *        is never dropped; remoteHead() is the largest).
         * @param serverKey That server's identity key (never this connection's: that one is head()).
         * @param head The head.
         */
        void setRemoteHead(const QByteArray& serverKey, const keylog::SignedHead& head);

        /**
         * @brief Follows a linked server's log from @p head on, smaller or not: a contradiction the user marked as
         *        resolved, against the head held (else every later answer would contradict the old head again).
         */
        void rebaseRemoteHead(const QByteArray& serverKey, const keylog::SignedHead& head);

        /** @return Every contradiction kept, oldest first. */
        const QList<Contradiction>& contradictions() const { return contradictions_; }

        /** @return Those of @p serverKey: they stand, and raise the alarm. */
        QList<Contradiction> standing(const QByteArray& serverKey) const;

        /**
         * @brief Keeps a contradiction, once.
         * @return Whether it is new.
         */
        bool addContradiction(const Contradiction& c);

        /**
         * @brief A contradiction no longer stands: a valid proof between its heads came.
         * @return Whether one was kept under that id.
         */
        bool resolve(const QString& id);

        /**
         * @brief Marks a contradiction as resolved by the user: it goes, and the same two heads never raise it again.
         * @return Whether one was kept under that id.
         */
        bool acknowledge(const QString& id);

        /** @return Whether the user marked the contradiction @p id as resolved. */
        bool acknowledged(const QString& id) const { return resolved_.contains(id); }

        /** @return Which head a conversation was last told, and when. */
        std::optional<keylog::GossipSent> gossipSent(const QString& peerUserId) const;

        /**
         * @brief Notes that @p peers were told @p head (and @p extra, a head waiting for its proof) at @p atMs;
         *        saved once for all of them.
         */
        void noteGossip(const QStringList& peers, const keylog::SignedHead& head, qint64 atMs,
                        const std::optional<keylog::SignedHead>& extra = std::nullopt);

        /** @return The heads of @p serverKey waiting for their proof, oldest first. */
        QList<Unproven> unproven(const QByteArray& serverKey) const;

        /**
         * @brief Keeps a head of @p serverKey (verified by the caller) until a proof settles it; only while a head
         *        of that key is held.
         * @param force Past kMaxUnproven, up to kMaxUnprovenKept: for heads keys were taken under already.
         * @return Whether it is kept (now or before); false at the cap, never by dropping another.
         */
        bool addUnproven(const QByteArray& serverKey, const keylog::SignedHead& head, qint64 nowMs, bool force = false);

        /**
         * @brief A head no longer waits: proven, the head held now, or kept as a contradiction.
         * @return Whether it waited.
         */
        bool settle(const keylog::SignedHead& head);

        /** @brief A check of @p head failed: counted, and not asked again before keylog::retryDelayMs() is over. */
        void noteFailure(const keylog::SignedHead& head, qint64 nowMs);

        /** @brief Every head waiting is asked about at once (a new connection, the start). */
        void makeDue();

        /** @return Where an account's store is kept. */
        static QString pathFor(const QString& accountId);

    signals:
        /** @brief The latest head changed. */
        void headChanged();

        /** @brief A contradiction was kept or resolved. */
        void contradictionsChanged();

        /** @brief A head started or stopped waiting for its proof, or a check of one failed. */
        void unprovenChanged();

    private:
        KeyLogStore() = default;

        void save() const;

        QString accountId_;
        QByteArray masterKey_;
        QByteArray serverKey_;                         ///< What head_ was verified under.
        std::optional<keylog::SignedHead> head_;
        QList<Contradiction> contradictions_;
        QHash<QString, keylog::GossipSent> gossip_;
        QStringList gossipOrder_;                      ///< Oldest told first, for kMaxGossip.
        QList<Unproven> unproven_;                     ///< Heads of serverKey_ waiting for their proof, oldest first.
        QStringList resolved_;                         ///< Contradictions marked as resolved, oldest first.
        QHash<QByteArray, QList<keylog::SignedHead>> remote_; ///< Linked servers' last proven heads, by identity key (17g-2).
        QList<QByteArray> remoteOrder_;                ///< Oldest heard first, for kMaxRemote.
    };

}
