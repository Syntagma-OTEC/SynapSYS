/**
 * @file TextSanitize.h
 * @brief Someone else's text made fit to show on one line: nothing invisible, nothing that breaks the line.
 * @author SashexSRB
 *
 * Names, titles and labels come from servers and from other people. Shown as
 * they came, a line break or a line separator could push a line of their own
 * choosing into a sentence the client wrote, a bidirectional override could
 * show "gpj.exe" as "exe.jpg", and zero-width characters could make two
 * different names look the same. Everything here works by code point, so
 * nothing is ever cut through the middle of a surrogate pair.
 */

#pragma once

#include <QChar>
#include <QString>

namespace synapsys::text {

    /**
     * @brief Whether a code point breaks or controls a line.
     *
     * The C0 and C1 controls (CR, LF, tab and U+0085 among them), and the
     * line and paragraph separators U+2028 and U+2029.
     *
     * @param c The code point.
     * @return true for a control.
     */
    inline bool isLineControl(char32_t c) {
        return c < 0x20 || (c >= 0x7F && c <= 0x9F) || c == 0x2028 || c == 0x2029;
    }

    /**
     * @brief Whether a code point is an invisible format character.
     *
     * Unicode category Cf: the bidirectional embeddings, overrides and
     * isolates, U+061C, the zero-width space and joiners, U+2060 to U+2064
     * and the byte order mark.
     *
     * @param c The code point.
     * @return true for a format character.
     */
    inline bool isFormatChar(char32_t c) {
        return QChar::category(c) == QChar::Other_Format;
    }

    /**
     * @brief Cuts text to at most a number of code points, never through a surrogate pair.
     * @param text The text.
     * @param maxCodePoints The most it may hold.
     * @param truncated Set to true if anything was cut; may be null.
     * @return The text, or as much of it as fits.
     */
    inline QString leftCodePoints(const QString& text, qsizetype maxCodePoints, bool* truncated = nullptr) {
        if (truncated) *truncated = false;
        qsizetype units = 0, points = 0;

        while (units < text.size()) {
            if (points == maxCodePoints) {
                if (truncated) *truncated = true;
                return text.left(units);
            }
            units += text.at(units).isHighSurrogate() && units + 1 < text.size() && text.at(units + 1).isLowSurrogate() ? 2 : 1;
            ++points;
        }
        return text;
    }

    /**
     * @brief Text as one line: controls and separators become a space, format characters go.
     *
     * Nothing else changes; spaces are kept as they are.
     *
     * @param text The text as it came.
     * @return The same text with every control replaced and every format character removed.
     */
    inline QString withoutControls(const QString& text) {
        QString out;
        out.reserve(text.size());

        for (qsizetype i = 0; i < text.size(); ++i) {
            char32_t c = text.at(i).unicode();
            const bool pair = text.at(i).isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate();
            if (pair) c = QChar::surrogateToUcs4(text.at(i), text.at(i + 1));

            if (isLineControl(c)) out += QLatin1Char(' ');
            else if (!isFormatChar(c)) {
                out += text.at(i);
                if (pair) out += text.at(i + 1);
            }
            if (pair) ++i;
        }
        return out;
    }

    /**
     * @brief A name as it may be shown: one line, nothing invisible, runs of space as one, trimmed and capped.
     * @param text The name as a server or a person sent it.
     * @param maxCodePoints The most it may hold once cleaned.
     * @return The cleaned name, possibly empty.
     */
    inline QString displayName(const QString& text, qsizetype maxCodePoints) {
        return leftCodePoints(withoutControls(text).simplified(), maxCodePoints).trimmed();
    }

    /**
     * @brief Text of several lines as it may be shown: its own line breaks kept, nothing else that breaks or hides.
     *
     * For a bio and the like, where a line break is the writer's. Every
     * line is cleaned as withoutControls() cleans one, and the whole is
     * capped.
     *
     * @param text The text as a server or a person sent it.
     * @param maxCodePoints The most it may hold once cleaned.
     * @return The cleaned text, lines joined by '\n'.
     */
    inline QString withoutControlsKeepingLines(const QString& text, qsizetype maxCodePoints) {
        QString unified = text;
        unified.replace(QLatin1String("\r\n"), QLatin1String("\n"));

        QString out;
        out.reserve(unified.size());
        for (qsizetype start = 0; start <= unified.size();) {
            qsizetype end = unified.indexOf(QLatin1Char('\n'), start);
            if (end < 0) end = unified.size();

            if (start > 0) out += QLatin1Char('\n');
            out += withoutControls(unified.mid(start, end - start));
            start = end + 1;
        }
        return leftCodePoints(out, maxCodePoints);
    }

    /** @brief The longest server name shown anywhere, in code points. */
    inline constexpr qsizetype kServerNameMax = 64;

    /**
     * @brief A server's name as it may be shown or kept.
     * @param name As the server advertised it, or as it was saved.
     * @return The name, cleaned and capped at kServerNameMax.
     */
    inline QString serverName(const QString& name) {
        return displayName(name, kServerNameMax);
    }

}
