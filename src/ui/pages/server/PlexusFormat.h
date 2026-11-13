/**
 * @file PlexusFormat.h
 * @brief How Server Settings › Plexus reads and writes what a link is made of: names, addresses, fingerprints.
 * @author SashexSRB
 *
 * A server's fingerprint is 32 bytes, printed by the server as sixteen groups
 * of four hex digits. Operators pass it to each other by hand, so it is read
 * here in any case, with spaces, colons or dashes between the groups, and
 * shown in groups of four with spaces, as the board draws it.
 */

#pragma once

#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace synapsys::ui::plexus {

    /** @brief A fingerprint's length: 32 bytes in hex. */
    inline constexpr int kFingerprintHexLength = 64;

    /** @brief The longest name for a link, as the server takes it. */
    inline constexpr int kAliasMaxLength = 32;

    /** @brief The longest address: a host name of 253 characters, a colon and a port. */
    inline constexpr int kAddressMaxLength = 253 + 6;

    /**
     * @return The 64 hex digits of a fingerprint, lower case; empty when @p text is not one whole fingerprint.
     * @param text As typed or pasted: any case, groups apart by spaces, colons or dashes, or none.
     */
    inline QString fingerprintHex(const QString& text) {
        QString hex;
        hex.reserve(kFingerprintHexLength);
        for (const QChar c : text) {
            if (c == QLatin1Char(' ') || c == QLatin1Char(':') || c == QLatin1Char('-') || c == QLatin1Char('\t')) continue;

            const char16_t u = c.unicode();
            const bool digit = u >= u'0' && u <= u'9';
            const bool letter = (u >= u'a' && u <= u'f') || (u >= u'A' && u <= u'F');
            if (!digit && !letter) return {};
            if (hex.size() == kFingerprintHexLength) return {};
            hex.append(c.toLower());
        }
        return hex.size() == kFingerprintHexLength ? hex : QString();
    }

    /** @return The sixteen groups of four of a fingerprint; empty when it is not one. */
    inline QStringList fingerprintGroups(const QString& text) {
        const QString hex = fingerprintHex(text);
        QStringList groups;
        for (int i = 0; i < hex.size(); i += 4) groups.append(hex.mid(i, 4));
        return groups;
    }

    /**
     * @return A fingerprint as it is shown: groups of four apart by spaces, the first @p groups of them and an
     *         ellipsis, or all of them for -1; empty when it is not one.
     */
    inline QString fingerprintShown(const QString& text, int groups = -1) {
        const QStringList all = fingerprintGroups(text);
        if (all.isEmpty()) return {};
        if (groups < 0 || groups >= all.size()) return all.join(QLatin1Char(' '));
        return all.mid(0, groups).join(QLatin1Char(' ')) + QStringLiteral(" …");
    }

    /** @return A fingerprint as the server prints it, groups apart by colons; empty when it is not one. */
    inline QString fingerprintWire(const QString& text) {
        return fingerprintGroups(text).join(QLatin1Char(':'));
    }

    /** @return Whether @p alias is a name the server takes: 1–32 of a–z, 0–9 and dashes, a letter first. */
    inline bool validAlias(const QString& alias) {
        static const QRegularExpression pattern(QStringLiteral("^[a-z][a-z0-9-]{0,31}$"));
        return pattern.match(alias).hasMatch();
    }

    /**
     * @return Whether @p address looks like host[:port] before the server checks it properly: no spaces, no
     *         scheme or path, a port from 1 to 65535 if there is one, an IPv6 address in brackets.
     */
    inline bool plausibleAddress(const QString& address) {
        if (address.isEmpty() || address.size() > kAddressMaxLength) return false;

        static const QRegularExpression pattern(
            QStringLiteral("^(\\[[0-9A-Fa-f:.]+\\]|[A-Za-z0-9](?:[A-Za-z0-9.-]*[A-Za-z0-9])?)(?::([0-9]{1,5}))?$"));
        const QRegularExpressionMatch match = pattern.match(address);
        if (!match.hasMatch()) return false;

        const QString port = match.captured(2);
        if (port.isEmpty()) return true;
        const int number = port.toInt();
        return number >= 1 && number <= 65535;
    }

}
