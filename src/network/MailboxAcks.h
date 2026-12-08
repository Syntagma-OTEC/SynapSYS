/**
 * @file MailboxAcks.h
 * @brief Tells the server which frames from its mailbox are handled, so it deletes their rows.
 * @author SashexSRB
 */
#pragma once

#include <functional>
#include <set>

#include <QElapsedTimer>
#include <QObject>
#include <QSet>
#include <QTimer>

enum class Magic : quint32;

namespace synapsys::controller { class MessageController; }

namespace synapsys::network {

    class SocketManager;

    /** The mailbox rows handled on one connection and their acknowledgement; cleared with the connection. */
    class MailboxAcks : public QObject {
    public:
        explicit MailboxAcks(SocketManager& socket) : socket_(socket) {}

        /** @brief Hands a queued frame to @p messages under its mailbox mark and counts it as handled; a row seen already is skipped. */
        void handle(Magic magic, const QByteArray& body, controller::MessageController& messages);

        /** @brief Keeps the frame being handled (one waiting for the user) from being acknowledged until release(). @return Its token; 0 for no mailbox. */
        quint64 hold();

        /** @brief The frame held by hold() is handled now: it may be acknowledged. */
        void release(quint64 token);

        /** @brief Runs @p handle for a frame kept aside under its token's mark. @return Whether a handler held it; then it is not released. */
        bool replay(quint64 token, const std::function<void()>& handle);

        /** @brief Whether the DM identity is open: without it a mailbox frame is a no-op and acknowledging it would lose it. */
        void setIdentityOpen(bool open) { identityOpen_ = open; }

        /** @brief Acknowledges what is handled, now or at most every kAckMs. */
        void kick();

        /** @brief Forgets what was handled on the connection that ended. */
        void reset();

    private:
        enum class Table { Messages = 0, Controls = 1 };

        /** @brief The mailbox row a frame came from; id 0 for a frame that came from none. */
        struct Mark {
            Table table = Table::Messages;
            quint64 id = 0;
        };

        /** @brief What of one table is handled and acknowledged on this connection. */
        struct Ack {
            quint64 handled = 0;      ///< The highest id handled.
            quint64 acked = 0;        ///< The highest id the server was told of.
            QSet<quint64> held;       ///< Ids not yet handled for good; see hold().
            std::set<quint64> seen;   ///< Ids handled on this connection, the newest kSeenIds.
        };

        /** @return The row a frame came from, read from its body; id 0 if it came from none or says so wrongly. */
        static Mark markOf(Magic magic, const QByteArray& body);

        /** @brief A token's mark: the top bit is the table. */
        static Mark markOf(quint64 token);

        /** @brief The frame being handled has been; it counts towards the next acknowledgement. */
        void noteHandled(const Mark& mark);

        /** @return The highest id of a table that may be acknowledged: handled, and below every one held. */
        quint64 level(Table table) const;

        /** @brief Waits until what the handled frames changed is on disk, then tells the server. */
        void send();

        SocketManager& socket_;
        Ack acks_[2];
        Mark current_;
        quint64 epoch_ = 0;       ///< Bumped by reset(): an acknowledgement in flight for an ended connection is dropped.
        bool identityOpen_ = false;
        bool blocked_ = false;    ///< A mailbox frame came with no identity: nothing more is acknowledged on this connection.
        bool replayHeld_ = false; ///< hold() was called during replay().
        bool inFlight_ = false;
        QElapsedTimer since_;
        QTimer* timer_ = nullptr;
    };

}
