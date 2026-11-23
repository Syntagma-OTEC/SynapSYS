/**
 * @file PresenceController.h
 * @brief This account's presence: what it chose, and whether this device has been left alone.
 * @author SashexSRB
 *
 * The choice is the server's to keep, so every device and every login has
 * the same one; this side asks for a change and takes whatever the server
 * says it is now. Away is this session's own: once nobody has touched the
 * computer for model::kIdleAfterSeconds the server is told, and told again
 * at the first touch after. Under Online that shows as Idle, once every
 * session of the account is away.
 */

#pragma once

#include <QElapsedTimer>
#include <QObject>

#include <functional>

#include "src/model/Presence.h"

class QTimer;

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class MessageController;

    /**
     * @class PresenceController
     * @brief Sends the presence chosen, and notices this device being left alone.
     */
    class PresenceController : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Builds the controller; it starts watching for input at once.
         * @param messageController Where the server's word on the choice arrives.
         * @param socketManager The connection to the server.
         * @param session Where this account's presence is kept.
         * @param parent Qt parent object.
         */
        PresenceController(MessageController* messageController, network::SocketManager* socketManager,
                           session::ClientSession* session, QObject* parent = nullptr);

        /** @brief Connects to the message controller. Call once. */
        void connectSignals();

        /**
         * @brief Replaces where the idle time is read from, for tests.
         * @param source Milliseconds since the computer was last touched; -1 for unknown.
         */
        void setIdleSource(std::function<qint64()> source) { idleSource_ = std::move(source); }

        /**
         * @brief Replaces how long untouched counts as away, for tests.
         * @param ms The threshold.
         */
        void setIdleThresholdMs(qint64 ms) { thresholdMs_ = ms; }

    public slots:
        /**
         * @brief Asks for a presence; the session shows it at once.
         * @param choice Online, Idle, Do Not Disturb or Invisible.
         */
        void choose(synapsys::model::Presence choice);

        /** @brief Reads the idle time and tells the server if this device went away or came back. */
        void checkIdle();

    protected:
        /** @brief Notes the time of any key, click or movement in this application. */
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        /** @return Milliseconds since this computer, or failing that this application, was last touched. */
        qint64 idleMs() const;

        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;

        /** @brief Reads the idle time every little while. */
        QTimer* timer_ = nullptr;

        /** @brief Since the last input this application saw. */
        QElapsedTimer sinceInput_;

        /** @brief See setIdleSource(); the system's idle time unless replaced. */
        std::function<qint64()> idleSource_;

        /** @brief True while a reading asked for by input is waiting to run. */
        bool recheckQueued_ = false;

        /** @brief See setIdleThresholdMs(). */
        qint64 thresholdMs_ = qint64(model::kIdleAfterSeconds) * 1000;
    };

}
