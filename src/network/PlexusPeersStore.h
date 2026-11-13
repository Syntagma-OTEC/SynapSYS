/**
 * @file PlexusPeersStore.h
 * @brief The servers this server links with, as this device last heard them (Plexus, 17g-2).
 * @author SashexSRB
 *
 * Filled from MAGIC_PLEXUS_PEERS_FETCH_RESPONSE: each linked server's
 * identity key (pinned by the operator by its fingerprint), its alias here,
 * whether its link is up and carries DMs. A remote person's store key names
 * their server only by its tag (PeerRef.h), so this is where the tag turns
 * back into the key every signature of theirs is checked under.
 *
 * Kept sealed under the account's master key, like FirstContactStore: a server
 * no longer linked stays known (its key and last alias), so old conversations
 * still verify and still show a name; a new key for a linked server is a new
 * tag, and its people new conversations (intended: the key changed).
 *
 * Also keeps the names of people on linked servers as their server told them,
 * for "name@alias" (no profile cache before 17g-3).
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

namespace synapsys::network {

    /**
     * @class PlexusPeersStore
     * @brief Linked servers by tag, fingerprint and alias; names of their people.
     */
    class PlexusPeersStore : public QObject {
        Q_OBJECT

    public:
        /** @brief The most servers kept (linked or once linked); the oldest unlinked go first beyond it. */
        static constexpr int kMaxServers = 512;

        /** @return Whether the server tagged @p tag was replaced by a new key for the same alias (17g-2). */
        bool superseded(const QString& tag) const { return superseded_.contains(tag); }

        /** @brief The most remote names kept; the oldest go first beyond it. */
        static constexpr int kMaxNames = 5000;

        /**
         * @struct Server
         * @brief One server this one links (or linked) with.
         */
        struct Server {
            QString tag;            ///< peer::tagOfServerKey(key).
            QByteArray key;         ///< Its identity key, 32 bytes.
            QString fingerprint;    ///< 64 lower-case hex digits.
            QString alias;          ///< Its alias here (the last one heard).
            bool linked = false;    ///< In the last PEERS answer (not kept on disk: false until one comes).
            bool up = false;        ///< Its link is up now.
            bool dm = false;        ///< It carries DMs (feature dm/v1).
            bool logForked = false; ///< This server found its key log forked: no new keys from it.
        };

        /** @return The one store. */
        static PlexusPeersStore& instance();

        /**
         * @brief Reads a PEERS answer's `servers`: every entry shaped right, its key matching its fingerprint.
         * @param servers The array.
         * @return The servers, at most kMaxServers; bad entries are skipped.
         */
        static QList<Server> parsePeers(const QJsonArray& servers);

        /** @brief Opens the account's store; what it held is merged with what is in memory. */
        void open(const QString& accountId, const QByteArray& masterKey);

        /** @brief Forgets the account's state and its key (the servers in memory too). */
        void close();

        /** @brief The master key was replaced (17c): saved under the new one from now on. */
        void replaceKey(const QByteArray& newKey);

        /** @return Whether an account is open. */
        bool isOpen() const { return !accountId_.isEmpty(); }

        /**
         * @brief Takes a PEERS answer: these are linked now, every other server known is not.
         * @param linked As parsePeers() read them.
         */
        void applyPeers(const QList<Server>& linked);

        /** @return The server tagged @p tag, linked or not. */
        std::optional<Server> byTag(const QString& tag) const;

        /** @return The server with this fingerprint (any form normalFingerprint() reads), linked or not. */
        std::optional<Server> byFingerprint(const QString& fingerprint) const;

        /** @return The linked server called @p alias here. */
        std::optional<Server> byAlias(const QString& alias) const;

        /** @return The servers linked now, by alias. */
        QList<Server> linked() const;

        /** @return The identity key of the server tagged @p tag; empty when none is known. */
        QByteArray keyOfTag(const QString& tag) const;

        /** @return Whether a PEERS answer came since the store was opened or last closed. */
        bool fetched() const { return fetched_; }

        /** @return The name of a remote person as their server last told it; empty when none. */
        QString nameOf(const QString& peerKey) const { return names_.value(peerKey); }

        /**
         * @brief Notes a remote person's name.
         * @param peerKey Their remote store key.
         * @param name Their username, as utils::isValidUsername() takes it.
         */
        void noteName(const QString& peerKey, const QString& name);

        /**
         * @brief How a person is shown when they are on a linked server: "name@alias".
         * @return It, or empty for a local key.
         */
        QString shownName(const QString& peerKey) const;

        /** @return Where an account's store is kept. */
        static QString pathFor(const QString& accountId);

    signals:
        /** @brief The servers or their states changed. */
        void serversChanged();

        /** @brief A remote name was noted. */
        void namesChanged();

        /**
         * @brief A linked server now has another key than before: its people's old conversations are with the old
         *        key (old tag). Said once per old key.
         * @param oldTag The old key's tag.
         * @param alias The server's alias here.
         */
        void serverKeyChanged(const QString& oldTag, const QString& alias);

    private:
        PlexusPeersStore() = default;

        void insert(const Server& s);
        void save() const;

        QString accountId_;
        QByteArray masterKey_;
        QHash<QString, Server> servers_;   ///< By tag.
        QStringList order_;                ///< Tags, oldest heard first, for kMaxServers.
        QHash<QString, QString> names_;    ///< Remote store key -> username.
        QStringList nameOrder_;            ///< Oldest first, for kMaxNames.
        bool fetched_ = false;
        QStringList superseded_;           ///< Tags whose server took a new key for the same alias, oldest first.
    };

}
