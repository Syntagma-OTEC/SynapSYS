/**
 * @file ContactLink.h
 * @brief Contact links, identity fingerprints and safety words (Phase 17b-1).
 * @author SashexSRB
 *
 * A first conversation cannot be verified from nothing: the server hands
 * out the keys, and could hand out its own. A contact link closes that for
 * people who can reach each other some other way. It names where the person
 * is and pins both their DM identity and the server's identity. Two forms,
 * both read forever:
 *
 *     synapsys://<host[:port]>/u/<username>#<identity fp>.<server fp>     (17b: by address)
 *     synapsys://dm/<username>@<label>#<identity fp>.<server fp>          (17g-3b: by server key)
 *
 * The second is what is made since 17g-3b. Its label is only a hint for
 * people reading it (alias rules: PeerRef.h isAlias()); which server the
 * person is on is the server fingerprint alone: this client's home server,
 * or a server it links with, under whatever alias it has here.
 *
 * Both fingerprints are 16 bytes as 32 lower-case hex digits:
 *   identity fp = BLAKE2b-128("SynapSYS/contact/ik/v1" || 0x00 || dhPub || signPub)
 *   server fp   = the first 16 bytes of BLAKE2b-256(server identity key), the
 *                 hash the server fingerprint of a trust prompt shows
 * The link holds no secret.
 *
 * Safety words are the safety number (DmPeerIdentityStore::safetyNumber) as
 * eight BIP39 words, easier to read over a phone line: the first 88 bits of
 * BLAKE2b-128("SynapSYS/safety-words/v1" || 0x00 || the number's 32 bytes),
 * eleven bits a word. The same on both sides and on every device.
 *
 * Pure functions, no state: everything here is unit tested.
 */

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <optional>

namespace synapsys::network {

    /**
     * @struct ContactLink
     * @brief A parsed contact link.
     */
    struct ContactLink {
        /** @brief Bytes in each fingerprint. */
        static constexpr int kFingerprintBytes = 16;

        /** @brief How many safety words there are. */
        static constexpr int kSafetyWords = 8;

        /** @brief The longest link read; a full one is about 140 characters. */
        static constexpr int kMaxChars = 400;

        /** @brief Which form a link has. */
        enum class Form {
            Address,  ///< synapsys://<host[:port]>/u/<username>#… (17b).
            Server    ///< synapsys://dm/<username>@<label>#… (17g-3b).
        };

        Form form = Form::Address; ///< Its form; text() writes it back in the same one.
        QString host;              ///< Lower-case host name or IP address, without brackets (Address form).
        quint16 port = 0;          ///< The port, or 0 for automatic (Address form).
        QString label;             ///< The server's name as a hint, alias rules (Server form); never decides anything.
        QString username;          ///< The person's username on that server.
        QByteArray identityFp;     ///< 16 bytes.
        QByteArray serverFp;       ///< 16 bytes.

        /**
         * @brief Reads a link, strictly: the scheme, an address in its canonical form, a valid username, both fingerprints.
         * @param text What was pasted, typed or handed over; surrounding white space is ignored.
         * @return The link, or nothing when any part is off.
         */
        static std::optional<ContactLink> parse(const QString& text);

        /** @return The link as text, as parse() reads it back. */
        QString text() const;

        /** @return The address part: host, "[v6]", with ":port" when there is one; the label for the Server form. */
        QString authority() const;
    };

    namespace contact {

        /** @return 16 bytes: the fingerprint of a DM identity (its X25519 and Ed25519 public keys). */
        QByteArray identityFingerprint(const QByteArray& dhPublicKey, const QByteArray& signPublicKey);

        /** @return 16 bytes: the fingerprint of a server identity key. */
        QByteArray serverFingerprint(const QByteArray& serverIdentityKey);

        /**
         * @brief A server's name made into a link's label: lower case, letters and digits kept, anything else a '-'
         *        (never two, none at either end), a letter first, at most 32 (PeerRef.h isAlias()).
         * @return It; "server" when nothing of the name is left.
         */
        QString labelFor(const QString& serverName);

        /**
         * @brief Whether a link's server part is the first half of a server's 64-hex fingerprint (BLAKE2b-256 of its
         *        key, as PEERS names it), compared in constant time.
         */
        bool serverPartIs(const QByteArray& serverFp, const QString& fingerprintHex);

        /** @brief A server the link's server part may name: one this server links with, as PEERS said it. */
        struct KnownServer {
            QString fingerprint;     ///< 64 lower-case hex digits.
            QString tag;             ///< Its tag (PeerRef.h).
            QString alias;           ///< Its alias here.
            bool linked = false;     ///< In the last PEERS answer.
            bool dm = false;         ///< It carries DMs.
            bool logForked = false;  ///< Its key log forked: no new keys from it.
        };

        /** @brief Where a link's person is, by its server part alone. */
        enum class LinkRoute {
            Home,       ///< This client's home server: the 17b flow.
            Linked,     ///< A server this one links with (dm, log not forked): the remote flow under its alias.
            NotLinked   ///< Neither: "<home> isn't linked with a server called <label>."
        };

        /** @brief The answer of resolveServer(). */
        struct LinkResolution {
            LinkRoute route = LinkRoute::NotLinked;
            QString tag;     ///< Linked: the server's tag.
            QString alias;   ///< Linked: its alias here (whatever the link's label says).
        };

        /**
         * @brief Which server a link names: its server part against the home server's pinned key, then each linked
         *        server that carries DMs and whose key log did not fork (every comparison constant time).
         * @param link The link.
         * @param homeServerKey The identity key pinned for the server this client is on; empty when none.
         * @param servers The servers PEERS named.
         */
        LinkResolution resolveServer(const ContactLink& link, const QByteArray& homeServerKey, const QList<KnownServer>& servers);

        /** @brief What a lookup of a link's person on a linked server came to. */
        enum class RemoteLinkOutcome {
            Match,        ///< Their server signed keys whose fingerprint is the link's: pin, verified by the link.
            KeyMismatch,  ///< Their server signed other keys: the red pop-up, nothing pinned, nothing sent.
            NoKeys,       ///< No keys came (their server says nothing of the name): nothing pinned, nothing sent.
            Failed        ///< The keys could not be checked under that server's key, or the lookup failed.
        };

        /**
         * @brief The remote flow's decision.
         * @param found The lookup found someone and handed keys.
         * @param verified Their keys are signed by and logged under the linked server's key.
         * @param identityFp What the link pins (16 bytes).
         * @param dhPublicKey The X25519 key handed.
         * @param signPublicKey The Ed25519 key handed.
         */
        RemoteLinkOutcome remoteLinkOutcome(bool found, bool verified, const QByteArray& identityFp, const QByteArray& dhPublicKey,
                                            const QByteArray& signPublicKey);

        /** @return A fingerprint as hex groups of four: "a3f9-5c21-…". */
        QString groups(const QByteArray& fingerprint);

        /** @return The 32 bytes a safety number ("a1b2:c3d4:…") stands for; empty when it is not one. */
        QByteArray safetyNumberBytes(const QString& safetyNumber);

        /** @return The eight safety words of a safety number; empty when it is not one. */
        QStringList safetyWords(const QString& safetyNumber);

        /** @brief What a contact link's server part says, against the server one is on. */
        enum class ServerCheck {
            Same,          ///< The server one is on, with the key pinned for it.
            OtherServer,   ///< Another address: sign in there first.
            WrongKey       ///< This address, but its pinned key is not the one in the link.
        };

        /**
         * @brief Compares a link with the server this client is on.
         * @param link The link.
         * @param host The host of the current server, as saved.
         * @param port Its port as saved, 0 for automatic.
         * @param pinnedServerKey The identity key pinned for it.
         */
        ServerCheck checkServer(const ContactLink& link, const QString& host, quint16 port, const QByteArray& pinnedServerKey);

        /** @return Whether an identity fetched from the server is the one the link pins. */
        bool identityMatches(const ContactLink& link, const QByteArray& dhPublicKey, const QByteArray& signPublicKey);

        /** @brief What becomes of a person's DM request when it comes in. */
        enum class RequestGate {
            Ask,   ///< Asked about, as always.
            Hold   ///< Held under Requests until verified ("Only accept direct messages from verified contacts").
        };

        /**
         * @brief Whether a request is asked about or held.
         * @param verifiedOnly The setting.
         * @param pinnedVerified Whether an identity is pinned for the sender and marked verified.
         */
        RequestGate gateRequest(bool verifiedOnly, bool pinnedVerified);

        /** @brief What a contact link that matches the server's key does to the key pinned for that person. */
        enum class LinkPin {
            Pin,              ///< Nothing pinned: the key is pinned, verified by the link.
            MarkVerified,     ///< The same key pinned, not verified yet: verified by the link.
            AlreadyVerified,  ///< The same key pinned and verified (words, call or link): left as it is.
            SavedKeyDiffers   ///< Another key pinned: nothing changes, the user compares safety words.
        };

        /**
         * @brief Never a pinned key replaced by a link, never a verification by words or call made one by link.
         * @param pinned Whether a key is pinned for the person.
         * @param sameKey Whether it is the key the link and the server agree on.
         * @param verified Whether it is marked verified.
         */
        LinkPin linkPin(bool pinned, bool sameKey, bool verified);
    }

}
