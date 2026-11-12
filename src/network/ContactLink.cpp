/**
 * @file ContactLink.cpp
 * @brief Implementation of ContactLink.h.
 * @author SashexSRB
 */

#include "ContactLink.h"

#include "ServerAddress.h"
#include "src/utils/Bip39.h"
#include "src/utils/UsernamePolicy.h"

#include <sodium.h>

namespace synapsys::network {

namespace {
    const QString kScheme = QStringLiteral("synapsys://");
    const QString kPath = QStringLiteral("/u/");

    /** @return BLAKE2b of @p data with @p outLen bytes of output, after the label and a NUL. */
    QByteArray labelled(const char* label, const QByteArray& data, int outLen) {
        QByteArray in(label);
        in.append('\0');
        in.append(data);

        QByteArray out(outLen, '\0');
        crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), static_cast<size_t>(out.size()),
                           reinterpret_cast<const unsigned char*>(in.constData()), static_cast<unsigned long long>(in.size()),
                           nullptr, 0);
        return out;
    }

    /** @return 16 bytes from exactly 32 lower-case hex digits; empty otherwise. */
    QByteArray fingerprintFromHex(const QString& hex) {
        if (hex.size() != 2 * ContactLink::kFingerprintBytes) return {};
        for (QChar c : hex)
            if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f')))) return {};
        return QByteArray::fromHex(hex.toLatin1());
    }

    /** @return The address as a link writes it: an IPv6 address always in brackets, so the port cannot be misread. */
    QString linkAuthority(const QString& host, quint16 port) {
        if (!host.contains(QLatin1Char(':'))) return ServerAddress{ host, port }.text();
        const QString bracketed = QLatin1Char('[') + host + QLatin1Char(']');
        return port == 0 ? bracketed : bracketed + QLatin1Char(':') + QString::number(port);
    }
}

// --- The link ---------------------------------------------------------------------

std::optional<ContactLink> ContactLink::parse(const QString& text) {
    const QString t = text.trimmed();
    if (t.isEmpty() || t.size() > kMaxChars) return std::nullopt;

    // The scheme in any case (some systems hand it over upper-cased); everything after it as written.
    if (!t.startsWith(kScheme, Qt::CaseInsensitive)) return std::nullopt;
    const QString rest = t.mid(kScheme.size());

    // <authority>/u/<username>#<identity>.<server>, nothing before, between or after.
    const qsizetype path = rest.indexOf(kPath);
    const qsizetype hash = rest.indexOf(QLatin1Char('#'));
    if (path <= 0 || hash < 0 || hash < path) return std::nullopt;
    if (rest.indexOf(QLatin1Char('#'), hash + 1) >= 0) return std::nullopt;

    // The address, only in the form this client would write it.
    const QString authority = rest.left(path);
    const std::optional<ServerAddress> address = ServerAddress::parse(authority);
    if (!address || linkAuthority(address->host, address->port) != authority) return std::nullopt;

    // The username by the server's rules: no other character, no other length.
    const QString username = rest.mid(path + kPath.size(), hash - path - kPath.size());
    if (!utils::isValidUsername(username)) return std::nullopt;

    // Two fingerprints, 32 lower-case hex digits each.
    const QString fragment = rest.mid(hash + 1);
    const qsizetype dot = fragment.indexOf(QLatin1Char('.'));
    if (dot < 0) return std::nullopt;
    const QByteArray identity = fingerprintFromHex(fragment.left(dot));
    const QByteArray server = fingerprintFromHex(fragment.mid(dot + 1));
    if (identity.isEmpty() || server.isEmpty()) return std::nullopt;

    ContactLink out;
    out.host = address->host;
    out.port = address->port;
    out.username = username;
    out.identityFp = identity;
    out.serverFp = server;
    return out;
}

QString ContactLink::authority() const {
    return linkAuthority(host, port);
}

QString ContactLink::text() const {
    return kScheme + authority() + kPath + username + QLatin1Char('#') + QString::fromLatin1(identityFp.toHex())
         + QLatin1Char('.') + QString::fromLatin1(serverFp.toHex());
}

// --- Fingerprints --------------------------------------------------------------------

namespace contact {

QByteArray identityFingerprint(const QByteArray& dhPublicKey, const QByteArray& signPublicKey) {
    if (dhPublicKey.isEmpty() || signPublicKey.isEmpty()) return {};
    return labelled("SynapSYS/contact/ik/v1", dhPublicKey + signPublicKey, ContactLink::kFingerprintBytes);
}

QByteArray serverFingerprint(const QByteArray& serverIdentityKey) {
    if (serverIdentityKey.isEmpty()) return {};

    // The first half of the hash the server fingerprint shows (IdentityFingerprint.h): what a
    // trust prompt read out is what the link pins.
    QByteArray full(32, '\0');
    crypto_generichash(reinterpret_cast<unsigned char*>(full.data()), static_cast<size_t>(full.size()),
                       reinterpret_cast<const unsigned char*>(serverIdentityKey.constData()),
                       static_cast<unsigned long long>(serverIdentityKey.size()), nullptr, 0);
    return full.left(ContactLink::kFingerprintBytes);
}

QString groups(const QByteArray& fingerprint) {
    const QString hex = QString::fromLatin1(fingerprint.toHex());
    QStringList parts;
    for (qsizetype i = 0; i < hex.size(); i += 4) parts << hex.mid(i, 4);
    return parts.join(QLatin1Char('-'));
}

// --- Safety words ----------------------------------------------------------------------

QByteArray safetyNumberBytes(const QString& safetyNumber) {
    // Sixteen groups of four hex digits, as identityFingerprint() writes them.
    const QStringList parts = safetyNumber.split(QLatin1Char(':'));
    if (parts.size() != 16) return {};
    QString hex;
    for (const QString& part : parts) {
        if (part.size() != 4) return {};
        hex += part;
    }
    for (QChar c : hex)
        if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f')))) return {};
    return QByteArray::fromHex(hex.toLatin1());
}

QStringList safetyWords(const QString& safetyNumber) {
    const QByteArray number = safetyNumberBytes(safetyNumber);
    if (number.size() != 32) return {};

    // libsodium's BLAKE2b gives no fewer than 16 bytes: its first 11 (88 bits) are the words.
    const QByteArray hash = labelled("SynapSYS/safety-words/v1", number, 16);

    // Eight words of eleven bits each, most significant bit first.
    QStringList words;
    int bit = 0;
    for (int w = 0; w < ContactLink::kSafetyWords; ++w) {
        int index = 0;
        for (int i = 0; i < 11; ++i, ++bit) {
            const int byte = static_cast<unsigned char>(hash.at(bit / 8));
            index = (index << 1) | ((byte >> (7 - bit % 8)) & 1);
        }
        words << crypto::bip39Word(index);
    }
    return words;
}

// --- Decisions -----------------------------------------------------------------------

ServerCheck checkServer(const ContactLink& link, const QString& host, quint16 port, const QByteArray& pinnedServerKey) {
    // The same address, as saved: a port left automatic on either side is no difference.
    const bool sameHost = link.host.compare(host, Qt::CaseInsensitive) == 0;
    const bool samePort = link.port == port || link.port == 0 || port == 0;
    if (!sameHost || !samePort) return ServerCheck::OtherServer;

    const QByteArray pinned = serverFingerprint(pinnedServerKey);
    if (pinned.isEmpty() || link.serverFp.size() != pinned.size()
        || sodium_memcmp(pinned.constData(), link.serverFp.constData(), static_cast<size_t>(pinned.size())) != 0)
        return ServerCheck::WrongKey;
    return ServerCheck::Same;
}

bool identityMatches(const ContactLink& link, const QByteArray& dhPublicKey, const QByteArray& signPublicKey) {
    const QByteArray fetched = identityFingerprint(dhPublicKey, signPublicKey);
    return fetched.size() == ContactLink::kFingerprintBytes && link.identityFp.size() == fetched.size()
        && sodium_memcmp(fetched.constData(), link.identityFp.constData(), static_cast<size_t>(fetched.size())) == 0;
}

RequestGate gateRequest(bool verifiedOnly, bool pinnedVerified) {
    return verifiedOnly && !pinnedVerified ? RequestGate::Hold : RequestGate::Ask;
}

LinkPin linkPin(bool pinned, bool sameKey, bool verified) {
    if (!pinned) return LinkPin::Pin;
    if (!sameKey) return LinkPin::SavedKeyDiffers;
    return verified ? LinkPin::AlreadyVerified : LinkPin::MarkVerified;
}

}

}
