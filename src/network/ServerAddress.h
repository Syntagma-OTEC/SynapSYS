/**
 * @file ServerAddress.h
 * @brief A server's address as the user types it, and the order its DNS service records are tried in.
 * @author SashexSRB
 *
 * One field holds the whole address: a name or an IP address, with a port or
 * without one. Without one, the port is automatic: a name is looked up for a
 * _synapsys._tcp service record, which names the host and port to use, and
 * falls back to the name itself on kDefaultPort; an IP address goes straight
 * to kDefaultPort. With one, the address is used as it is, as before.
 *
 * DNS is not trusted for who the server is: the identity key pinned for the
 * saved server is checked on every connection, wherever DNS pointed it.
 */

#pragma once

#include <QList>
#include <QString>

#include <functional>
#include <optional>

namespace synapsys::network {

    /** @brief One host and port to try. */
    struct Endpoint {
        QString host;     ///< Hostname or IP address.
        quint16 port = 0; ///< Port, never 0.

        bool operator==(const Endpoint& other) const { return host == other.host && port == other.port; }
    };

    /** @brief One service record as DNS answered it, before anything was checked. */
    struct ServiceRecord {
        QString target;        ///< The host it names, "." for no service.
        quint16 port = 0;      ///< Its port.
        quint16 priority = 0;  ///< Lower is tried first.
        quint16 weight = 0;    ///< Share among records of the same priority.
    };

    /** @brief What the service records of a name came to. */
    struct ServiceAnswer {
        QList<Endpoint> endpoints; ///< In the order to try them.
        bool declined = false;     ///< The domain says it has no such service: nothing to fall back to.
    };

    /**
     * @struct ServerAddress
     * @brief A host and a port, 0 meaning automatic.
     */
    struct ServerAddress {
        /** @brief The port used when nothing names another. */
        static constexpr quint16 kDefaultPort = 1644;

        /** @brief Longest text taken as an address: a full DNS name, a port and room for brackets. */
        static constexpr int kMaxChars = 262;

        QString host;     ///< A hostname in lower case ASCII, or an IP address without brackets.
        quint16 port = 0; ///< The port, or 0 for automatic.

        /**
         * @brief Reads what the user typed.
         *
         * Takes `name`, `name:port`, `1.2.3.4`, `1.2.3.4:port`, `::1` and
         * `[::1]:port`. A name in another script is turned into its ASCII
         * form. Anything else, a scheme, a path or a space included, is not an
         * address.
         *
         * @param text The text, from the user.
         * @return The address, or nothing when the text is not one.
         */
        static std::optional<ServerAddress> parse(const QString& text);

        /**
         * @brief The address as the user would type it.
         * @return `host`, `host:port`, or `[v6]:port`.
         */
        QString text() const;

        /** @return Whether the host is an IP address rather than a name. */
        bool isIpAddress() const;
    };

    /**
     * @brief A hostname checked and in the form it is looked up in.
     *
     * Labels of letters, digits, '-' and '_', 63 bytes at most each and 253
     * in all, the last not all digits (that would be a mistyped IP address).
     * One trailing dot is dropped.
     *
     * @param name The name, from the user or from DNS.
     * @return The name in lower case ASCII, or nothing when it is not one.
     */
    std::optional<QString> normalizedHostName(const QString& name);

    /**
     * @brief The name a server's service record is published under.
     * @param host The name the user typed.
     * @return `_synapsys._tcp.` followed by @p host.
     */
    QString serviceRecordName(const QString& host);

    /**
     * @brief Puts service records in the order they are tried.
     *
     * Lowest priority first; within one priority, an order drawn by weight
     * as RFC 2782 describes, so the load spreads as the domain asked. A record
     * whose port is 0 or whose target is not a hostname is left out. Only the
     * first kMaxServiceRecords records are read and kMaxEndpoints kept, so a
     * hostile answer cannot make the client try addresses without end.
     *
     * @param records The records as DNS answered them.
     * @param uniform A random number in [0, bound) for a bound given; QRandomGenerator when empty.
     * @return The endpoints in order, or declined when the only answer was ".".
     */
    ServiceAnswer orderServiceRecords(const QList<ServiceRecord>& records,
                                      const std::function<quint32(quint32)>& uniform = {});

    /** @brief Most service records read from one answer. */
    inline constexpr int kMaxServiceRecords = 32;

    /** @brief Most endpoints tried for one connection. */
    inline constexpr int kMaxEndpoints = 8;
}
