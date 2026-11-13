/**
 * @file FirstContactStore.h
 * @brief What first contact (Phase 17b-1) keeps on the device: dismissed banners, the verified-only setting, held requests.
 * @author SashexSRB
 *
 * Sealed under the account's master key, like the other small stores
 * (FavouriteChannels, MemberNotes). The banners dismissed and the setting go
 * to one's other devices through the sync log (items "hint:<userId>" and
 * "pref:verifiedOnly", SyncAdapters.h); the server never learns either.
 *
 * Held requests stay on this device: a person's request reaches every device
 * of the account on its own, and each holds its own. Holding one here lets the
 * server forget the frame (a mailbox frame held unanswered would keep every
 * later one from being acknowledged), and keeps it across restarts until it
 * is verified, declined or answered on another own device.
 */

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>

#include <optional>

namespace synapsys::network {

    /**
     * @class FirstContactStore
     * @brief The account's first-contact state on this device.
     */
    class FirstContactStore : public QObject {
        Q_OBJECT

    public:
        /** @brief The most conversations whose banner is kept dismissed; the oldest go first beyond it. */
        static constexpr int kMaxHints = 2000;

        /** @brief The most requests held at once; a new one beyond it pushes out the oldest. */
        static constexpr int kMaxHeld = 32;

        /**
         * @struct HeldRequest
         * @brief A person's DM request held until they are verified.
         *
         * Only public values of the request: which of this device's prekeys
         * it was made with, the sender's ephemeral key. Answering it later
         * needs those prekeys still held (DmSessionController).
         */
        struct HeldRequest {
            QString fromUserId;           ///< Who asked.
            QString fromDeviceId;         ///< Their device that asked.
            QByteArray ephemeralPublicKey;///< Their X3DH ephemeral key.
            qint64 spkKeyId = 0;          ///< Which of our signed prekeys they used.
            bool hasOpk = false;          ///< Whether they used a one-time prekey.
            qint64 opkKeyId = 0;          ///< Which one, if any.
            qint64 receivedMs = 0;        ///< When it came.
            bool ephemeral = false;       ///< They asked for no history: kept when it is accepted.
            bool replaces = false;        ///< It replaces a session its sender dropped (carried as it came).
            QJsonObject first;            ///< From a linked server (17g-2): the first message as it came (dmwire::keptFirst()).
            QString preview;              ///< Its text, opened with this device's signed prekey alone; empty until then.
            bool firstTooLarge = false;   ///< It carried a first message too large to keep: the row says so.
        };

        /** @brief The largest first message kept with a held request, in bytes of its JSON. */
        static constexpr int kMaxFirstBytes = 96 * 1024;

        /** @brief The longest preview kept, in characters. */
        static constexpr int kMaxPreviewChars = 2000;

        /** @return The one store. */
        static FirstContactStore& instance();

        /** @brief Opens the account's store; what it held is read once. */
        void open(const QString& accountId, const QByteArray& masterKey);

        /** @brief Forgets the account's state and its key. */
        void close();

        /** @brief The master key was replaced (17c): saved under the new one from now on. */
        void replaceKey(const QByteArray& newKey);

        /** @return Whether an account is open. */
        bool isOpen() const { return !accountId_.isEmpty(); }

        /** @return Whether the unverified banner was dismissed for a conversation. */
        bool hintDismissed(const QString& peerUserId) const { return hints_.contains(peerUserId); }

        /** @return Every conversation whose banner is dismissed. */
        const QSet<QString>& dismissedHints() const { return hints_; }

        /**
         * @brief Dismisses the banner of a conversation, or shows it again.
         * @return Whether anything changed.
         */
        bool setHintDismissed(const QString& peerUserId, bool dismissed);

        /** @return Whether requests from people not verified are held. */
        bool verifiedOnly() const { return verifiedOnly_; }

        /**
         * @brief Sets "Only accept direct messages from verified contacts".
         * @return Whether it changed.
         */
        bool setVerifiedOnly(bool on);

        /** @return The requests held, oldest first. */
        const QList<HeldRequest>& held() const { return held_; }

        /** @return The request held from a person, if there is one. */
        std::optional<HeldRequest> heldFrom(const QString& userId) const;

        /** @brief Holds a request, in place of one held from the same person. */
        void hold(const HeldRequest& request);

        /**
         * @brief Keeps the preview of a held request's first message (17g-2).
         * @return Whether a request with a first message was held from them.
         */
        bool setPreview(const QString& userId, const QString& preview);

        /** @brief Marks a held request whose accept did not go through (17g-2): its row says to try again. In memory. */
        void setAcceptFailed(const QString& userId, bool failed);

        /** @return Whether accepting the request held from @p userId failed the last time. */
        bool acceptFailed(const QString& userId) const { return acceptFailed_.contains(userId); }

        /**
         * @brief Lets the request held from a person go.
         * @return Whether one was held.
         */
        bool drop(const QString& userId);

        /** @return Where an account's store is kept. */
        static QString pathFor(const QString& accountId);

    signals:
        /** @brief A banner was dismissed or shown again. */
        void hintsChanged();

        /** @brief The verified-only setting changed. */
        void verifiedOnlyChanged(bool on);

        /** @brief A request was held or let go. */
        void heldChanged();

    private:
        FirstContactStore() = default;

        void save() const;

        QString accountId_;
        QByteArray masterKey_;
        QSet<QString> hints_;
        QList<QString> hintOrder_;   ///< Dismissal order, for kMaxHints.
        bool verifiedOnly_ = false;
        QList<HeldRequest> held_;
        QSet<QString> acceptFailed_;
    };

}
