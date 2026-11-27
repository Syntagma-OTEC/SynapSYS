/**
 * @file SingleInstance.h
 * @brief Hands a synapsys:// link from a second start of the app to the one already running.
 * @author SashexSRB
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QStringList>

class QLocalServer;
class QLocalSocket;

namespace synapsys::utils {

    /** @brief The running app's end of the channel, and the second start's hand-over. */
    class SingleInstance : public QObject {
        Q_OBJECT
    public:
        /** @brief The most links read from one connection or one command line. */
        static constexpr int kMaxLinks = 4;

        /** @brief The most bytes read from one connection. */
        static constexpr int kMaxBytes = 2048;

        explicit SingleInstance(QObject* parent = nullptr);
        ~SingleInstance() override;

        /** @brief Starts listening; call only while holding the app's lock file. @return Whether it listens. */
        bool listen();

        /** @brief Gives links to the running app, from a second start. @return Whether they were written to it. */
        static bool handOver(const QStringList& links, int timeoutMs = 2000);

        /** @return The synapsys:// links among command-line arguments, at most kMaxLinks. */
        static QStringList linksFrom(const QStringList& arguments);

        /**
         * @return The channel's name: a socket path in the user's runtime folder named after the data folder (Unix),
         *         a pipe name made from the user's SID and the data folder (Windows); empty when there is no
         *         private place for it.
         */
        static QString serverName();

    signals:
        /** @brief A second start handed over a link. */
        void linkReceived(const QString& link);

    private:
        void onConnection();
        void read(QLocalSocket* socket, bool finished);

        QLocalServer* server_ = nullptr;
        QHash<QLocalSocket*, QByteArray> buffers_;
    };

}
