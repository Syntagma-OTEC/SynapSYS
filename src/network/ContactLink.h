/**
 * @file ContactLink.h
 * @brief Contact links, identity fingerprints and safety words (Phase 17b-1).
 * @author SashexSRB
 *
 * A first conversation cannot be verified from nothing: the server hands
 * out the keys, and could hand out its own. A contact link closes that for
 * people who can reach each other some other way. It names where the person
 * is and pins both their DM identity and the server's identity:
 *
 *     synapsys://<host[:port]>/u/<username>#<identity fp>.<server fp>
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

        QString host;              ///< Lower-case host name or IP address, without brackets.
        quint16 port = 0;          ///< The port, or 0 for automatic.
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

        /** @return The address part: host, "[v6]", with ":port" when there is one. */
        QString authority() const;
    };

    namespace contact {

        /** @return 16 bytes: the fingerprint of a DM identity (its X25519 and Ed25519 public keys). */
        QByteArray identityFingerprint(const QByteArray& dhPublicKey, const QByteArray& signPublicKey);

        /** @return 16 bytes: the fingerprint of a server identity key. */
        QByteArray serverFingerprint(const QByteArray& serverIdentityKey);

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
