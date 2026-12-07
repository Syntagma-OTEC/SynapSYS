/**
 * @file DmHistoryAgreement.h
 * @brief Whether a conversation keeps history: one side asks, the other agrees, each direction switches at a marker.
 * @author SashexSRB
 */
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QSet>

#include "src/controllers/dm/DmHistoryMode.h"
#include "src/store/dm/DmConversationState.h"

namespace synapsys::controller {

class DmMessageController;

/** The history switch of each conversation, its questions and markers; one part of DmMessageController, reached by its history(). */
class DmHistoryAgreement : public QObject {
    Q_OBJECT
public:
    explicit DmHistoryAgreement(DmMessageController& owner) : owner_(owner) {}

    /** @brief Asks the other person to keep history from here (@p keep) or stop; nothing changes until they agree. */
    void request(const QString& peerUserId, bool keep);

    /** @brief Tells the other person the conversation was saved elsewhere. @return false if the notice could not be sent. */
    bool sendExportNotice(const QString& peerUserId);

signals:
    /** @brief A conversation's history mode changed; @p ephemeral: whether any of it is now kept off disk. */
    void modeChanged(const QString& peerUserId, bool ephemeral);

private:
    friend class DmMessageController;

    /** @brief Acts on a history marker that arrived from the peer. */
    void onMarker(const QString& fromUserId, utils::DmControl::Kind kind);

    /** @brief Another device of one's own sent a history marker or an export notice: this one now says the same. */
    void takeOwn(const QString& peerUserId, utils::DmControl::Kind kind);

    /** @brief Notes, once per change, a peer whose keep bit says other than this side agreed to keep. */
    void noteKeepBit(const QString& peerUserId, bool peerKeeps, bool keepIncoming);

    /** @brief Carries out one step of a switch: its marker, state and event. @return false if its marker could not be sent. */
    bool applyStep(const QString& peerUserId, const utils::DmHistoryMode::Step& step);

    /** @brief Asks whether to switch as the peer asked, held while the app lock is up (a question it closes is no answer). */
    void ask(const QString& peerUserId, bool keep);

    /** @brief Writes a conversation's agreement; a failure is only logged. */
    void write(const QString& peerUserId, const network::DmConversationState::State& state);

    /** @return The key of asked_ and declined_ for a peer, and a mode when it is about one. */
    static QString keyOf(const QString& accountId, const QString& peerUserId, const QString& mode = QString()) {
        return accountId + QLatin1Char('|') + peerUserId + QLatin1Char('|') + mode;
    }

    /** @brief A question held back by the app lock. */
    struct HeldQuestion {
        QString accountId;  ///< The account it came to.
        bool keep = false;  ///< Whether the peer asked to keep history.
    };

    /** @brief How long a "no" to a history request is remembered, in milliseconds. */
    static constexpr qint64 kDeclinedAskedAgainMs = 10 * 60 * 1000;

    DmMessageController& owner_;
    QHash<QString, int> keepNotices_;              ///< Per peer, the last keep-bit disagreement: 0 none, 1 they keep more, 2 they keep nothing.
    QHash<QString, HeldQuestion> held_;            ///< Per peer, the question waiting for the lock to close (the last one wins).
    QSet<QString> asked_;                          ///< Peers whose question is queued, open or held: one at a time.
    QHash<QString, QElapsedTimer> declined_;       ///< Per peer and mode, when the user last said no.
};

}
