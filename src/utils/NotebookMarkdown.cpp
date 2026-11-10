/**
 * @file NotebookMarkdown.cpp
 * @brief Implementation of NotebookMarkdown.h.
 * @author SashexSRB
 */

#include "NotebookMarkdown.h"

#include <algorithm>
#include <QDateTime>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimeZone>
#include <QStringList>

namespace synapsys::utils::notebookmd {

namespace {

    const QString kMarker = QStringLiteral("<!-- synapsys-note ");
    const QString kMarkerEnd = QStringLiteral(" -->");

    /** @brief Longest a marker's JSON is read; anything longer is a line of text. */
    constexpr int kMaxMarkerChars = 64 * 1024;

    /** @return The note's text, cut into pieces no longer than a note: at blank lines first, then anywhere. */
    QStringList pieces(const QString& text) {
        if (text.size() <= kMaxNoteChars) return { text };

        QStringList out;
        QString current;
        for (const QString& paragraph : text.split(QStringLiteral("\n\n"))) {
            const QString joined = current.isEmpty() ? paragraph : current + QStringLiteral("\n\n") + paragraph;
            if (joined.size() <= kMaxNoteChars) {
                current = joined;
                continue;
            }
            if (!current.isEmpty()) out << current;

            // Walked through by place: cutting the rest off each time would copy it again and again.
            qsizetype at = 0;
            while (paragraph.size() - at > kMaxNoteChars) {
                out << paragraph.mid(at, kMaxNoteChars);
                at += kMaxNoteChars;
            }
            current = paragraph.mid(at);
        }
        if (!current.isEmpty()) out << current;
        return out;
    }

    /** @return Whether a line would be taken for a marker, with any backslashes before it left off. */
    bool looksLikeMarker(const QString& line) {
        qsizetype i = 0;
        while (i < line.size() && line.at(i) == QLatin1Char('\\')) ++i;
        return QStringView(line).mid(i).startsWith(kMarker);
    }

    /** @brief A link line: "![name](<path>)" for a picture, "[name](<path>)" for a file. */
    const QRegularExpression& linkLine() {
        static const QRegularExpression re(QStringLiteral("\\A(!?)\\[((?:[^\\]\\\\]|\\\\.){0,300})\\]\\(<?([^<>()]{1,400}?)>?\\)\\s*\\z"));
        return re;
    }

    /** @return A link's name as written: its brackets and backslashes kept from ending it. */
    QString escapedName(const QString& name) {
        QString out = name;
        out.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        out.replace(QLatin1Char('['), QStringLiteral("\\["));
        out.replace(QLatin1Char(']'), QStringLiteral("\\]"));
        out.replace(QLatin1Char('\n'), QLatin1Char(' '));
        return out;
    }

    QString unescapedName(const QString& name) {
        QString out;
        for (qsizetype i = 0; i < name.size(); ++i) {
            if (name.at(i) == QLatin1Char('\\') && i + 1 < name.size()) ++i;
            out += name.at(i);
        }
        return out;
    }

    /** @return @p lines joined, the blank ones at either end left off. */
    QString joined(QStringList lines) {
        while (!lines.isEmpty() && lines.first().trimmed().isEmpty()) lines.removeFirst();
        while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) lines.removeLast();
        return lines.join(QLatin1Char('\n'));
    }
}

bool isSafeLinkPath(const QString& path) {
    if (!path.startsWith(QStringLiteral("files/")) || path.contains(QLatin1Char('\\')) || path.contains(QLatin1Char(':'))) return false;
    for (const QString& part : path.split(QLatin1Char('/')))
        if (part.isEmpty() || part == QLatin1String(".") || part == QLatin1String("..")) return false;
    return true;
}

QString write(const QString& name, const QVector<Note>& notes) {
    QString out = QStringLiteral("# ") + QString(name).replace(QLatin1Char('\n'), QLatin1Char(' ')) + QStringLiteral("\n");
    for (const Note& note : notes) {
        QJsonObject meta{ { "t", QDateTime::fromMSecsSinceEpoch(note.timestampMs, QTimeZone::UTC).toString(Qt::ISODateWithMs) } };
        if (note.pinned) meta.insert("pin", true);
        if (!note.source.isEmpty()) meta.insert("src", note.source);

        out += QStringLiteral("\n") + kMarker + QString::fromUtf8(QJsonDocument(meta).toJson(QJsonDocument::Compact))
             // A marker's end inside its JSON would end it early.
             .replace(QStringLiteral("--"), QStringLiteral("-\\u002d")) + kMarkerEnd + QStringLiteral("\n");
        if (!note.quote.isEmpty()) out += QStringLiteral("> ") + QString(note.quote).replace(QLatin1Char('\n'), QLatin1Char(' ')) + QStringLiteral("\n\n");

        // A line of the note that reads as a marker is kept from being taken for one: a backslash more before it.
        if (!note.text.isEmpty()) {
            for (const QString& line : note.text.split(QLatin1Char('\n'))) {
                if (looksLikeMarker(line)) out += QLatin1Char('\\');
                out += line + QLatin1Char('\n');
            }
        }

        // Its pictures and files, a line each, after its words.
        if (!note.files.isEmpty()) {
            if (!note.text.isEmpty()) out += QLatin1Char('\n');
            for (const Link& link : note.files)
                out += (link.image ? QStringLiteral("![") : QStringLiteral("[")) + escapedName(link.name) + QStringLiteral("](<")
                     + link.path + QStringLiteral(">)\n");
        }
    }
    return out;
}

Read read(const QByteArray& bytes) {
    Read result;
    if (bytes.size() > kMaxFileBytes) {
        result.tooLarge = true;
        return result;
    }

    QString text = QString::fromUtf8(bytes);
    if (text.startsWith(QChar(0xFEFF))) text.remove(0, 1);
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QStringList lines = text.split(QLatin1Char('\n'));

    // Its heading, if it opens with one.
    while (!lines.isEmpty() && lines.first().trimmed().isEmpty()) lines.removeFirst();
    if (!lines.isEmpty() && lines.first().startsWith(QStringLiteral("# "))) result.title = lines.takeFirst().mid(2).trimmed();

    bool marked = false;
    for (const QString& line : std::as_const(lines))
        if (line.startsWith(kMarker) && line.endsWith(kMarkerEnd)) { marked = true; break; }

    // Each note: its lines, and what its marker said of it.
    struct Pending { QStringList lines; Note note; };
    QVector<Pending> found;
    Pending current;
    bool started = !marked;
    // A piece with no words in it is no note: a file of nothing but "---" lines makes none.
    auto close = [&] {
        const bool words = std::any_of(current.lines.cbegin(), current.lines.cend(), [](const QString& l) { return !l.trimmed().isEmpty(); });
        if (started && words) found.append(current);
        current = Pending{};
    };
    for (const QString& line : std::as_const(lines)) {
        if (marked && line.startsWith(kMarker) && line.endsWith(kMarkerEnd) && line.size() <= kMaxMarkerChars) {
            close();
            started = true;
            const QString json = line.mid(kMarker.size(), line.size() - kMarker.size() - kMarkerEnd.size());
            const QJsonObject meta = QJsonDocument::fromJson(json.toUtf8()).object();
            const QDateTime when = QDateTime::fromString(meta.value("t").toString(), Qt::ISODateWithMs);
            current.note.timestampMs = when.isValid() ? when.toMSecsSinceEpoch() : 0;
            current.note.pinned = meta.value("pin").toBool();
            current.note.source = meta.value("src").toObject();
            continue;
        }
        if (!marked && line.trimmed() == QLatin1String("---")) {
            close();
            started = true;
            continue;
        }
        // A line kept from being taken for a marker, as it was written.
        if (marked && line.startsWith(QLatin1Char('\\')) && looksLikeMarker(line))
            current.lines << line.mid(1);
        else
            current.lines << line;
    }
    close();

    for (Pending& p : found) {
        // A saved note's line saying where from is the file's, not the note's.
        if (!p.note.source.isEmpty()) {
            while (!p.lines.isEmpty() && p.lines.first().trimmed().isEmpty()) p.lines.removeFirst();
            if (!p.lines.isEmpty() && p.lines.first().startsWith(QStringLiteral("> "))) p.lines.removeFirst();
        }
        // Its pictures and files: the link lines at its end, to what lies under files/.
        QVector<Link> links;
        while (!p.lines.isEmpty()) {
            if (p.lines.last().trimmed().isEmpty()) {
                p.lines.removeLast();
                continue;
            }
            const QRegularExpressionMatch m = linkLine().match(p.lines.last().trimmed());
            if (!m.hasMatch() || !isSafeLinkPath(m.captured(3)) || links.size() >= kMaxLinksPerNote) break;
            links.prepend({ unescapedName(m.captured(2)), m.captured(3), !m.captured(1).isEmpty() });
            p.lines.removeLast();
        }

        const QString body = joined(p.lines);
        if (!links.isEmpty()) {
            if (result.notes.size() >= kMaxNotes) {
                ++result.skipped;
                continue;
            }
            Note note = p.note;
            note.text = body;
            note.files = links;
            result.notes.append(note);
            continue;
        }
        if (body.trimmed().isEmpty()) {
            if (marked) ++result.skipped;
            continue;
        }
        for (const QString& piece : pieces(body)) {
            if (result.notes.size() >= kMaxNotes) {
                ++result.skipped;
                continue;
            }
            Note note = p.note;
            note.text = piece;
            result.notes.append(note);
        }
    }
    return result;
}

}
