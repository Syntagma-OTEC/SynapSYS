/**
 * @file EndpointResolver.h
 * @brief Turns a saved server's host and port into the endpoints a connection tries.
 * @author SashexSRB
 *
 * A port given is used as it is. Without one, an IP address goes to the
 * default port, and a name is looked up for its _synapsys._tcp service
 * record: the endpoints it names, in the order RFC 2782 gives them, or the
 * name itself on the default port when it has none. The lookup is bounded in
 * time; a resolver that does not answer counts as no record.
 *
 * Only the name typed is asked about, never a domain above it.
 */

#pragma once

#include "ServerAddress.h"

#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>

class QDnsLookup;

namespace synapsys::network {

    /**
     * @class EndpointResolver
     * @brief One resolution at a time; a new one drops the one before it.
     */
    class EndpointResolver : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief How long a service record lookup may take, in milliseconds.
         *
         * Past the system resolver's own retry, which comes after 5 seconds:
         * one lost packet must not send a server on another port to the default.
         */
        static constexpr int kLookupTimeoutMs = 8000;

        /** @brief Called once with the endpoints to try, empty when the domain has no such service. */
        using Done = std::function<void(const QList<Endpoint>&)>;

        explicit EndpointResolver(QObject* parent = nullptr);
        ~EndpointResolver() override;

        /**
         * @brief Works out where to connect.
         *
         * With a port, or for an IP address, @p done is called before this
         * returns; for a name without one, once DNS has answered.
         *
         * @param host The saved host.
         * @param port The saved port, 0 for automatic.
         * @param done Called with the endpoints.
         */
        void resolve(const QString& host, quint16 port, Done done);

        /** @brief Drops the resolution under way; its @p done is never called. */
        void cancel();

    protected:
        /**
         * @brief Asks DNS for the service records of a name.
         *
         * Answers by calling serviceAnswered() with the same @p ticket. A test
         * overrides this to answer from a table instead.
         *
         * @param name The record's name, from serviceRecordName().
         * @param ticket Which resolution is asking.
         */
        virtual void lookUpService(const QString& name, quint64 ticket);

        /**
         * @brief Hands in what a lookup found.
         * @param ticket The resolution it was for; an older one's answer is dropped.
         * @param records The records, empty when there were none or the lookup failed.
         */
        void serviceAnswered(quint64 ticket, const QList<ServiceRecord>& records);

    private:
        /** @brief Stops and forgets the lookup under way, without a word to anyone. */
        void dropLookup();

        /** @brief Ends the resolution under way with @p endpoints. */
        void finish(const QList<Endpoint>& endpoints);

        /** @brief The name being resolved. */
        QString host_;

        /** @brief Who is waiting on the resolution under way. */
        Done done_;

        /** @brief Moves on with every resolution, so a late answer finds itself outdated. */
        quint64 ticket_ = 0;

        /** @brief The lookup under way, if DNS is being asked. */
        QPointer<QDnsLookup> lookup_;

        /** @brief Gives up on a lookup that takes too long. */
        QTimer timeout_;
    };
}
