#include "MessageMarkup.h"

#include <QRegularExpression>
#include <QUrl>
#include <algorithm>

namespace synapsys::utils::MessageMarkup {

namespace {
    const QRegularExpression& replyHeader() {
        static const QRegularExpression re(QStringLiteral("\\A<reply:([0-9]{1,20})(?:@([0-9]{1,20}))?>"));
        return re;
    }

    // <img:id:key:type:WxH:bytes:name>, the key base64url without padding and
    // the name percent-encoded, so neither can contain ':' or '>'.
    const QRegularExpression& imageToken() {
        static const QRegularExpression re(QStringLiteral(
            "<img:([0-9a-f]{32}):([A-Za-z0-9_-]{43}):(png|jpeg|webp|gif):([0-9]{1,5})x([0-9]{1,5}):([0-9]{1,9}):([A-Za-z0-9%._~-]{0,300})>"));
        return re;
    }

    // Where the image tokens start, and every token from there on.
    int imagesStart(const QString& text) {
        const QRegularExpressionMatch m = replyHeader().match(text);
        return m.hasMatch() ? static_cast<int>(m.capturedEnd(0)) : 0;
    }

    template <typename F>
    int eachImageToken(const QString& text, F&& visit) {
        int pos = imagesStart(text);
        while (true) {
            const QRegularExpressionMatch m = imageToken().match(text, pos, QRegularExpression::NormalMatch,
                                                                 QRegularExpression::AnchorAtOffsetMatchOption);
            if (!m.hasMatch()) return pos;
            visit(m);
            pos = static_cast<int>(m.capturedEnd(0));
        }
    }

    // A mention, a channel or a role: one pass over all three keeps their spans in order.
    const QRegularExpression& anyToken() {
        static const QRegularExpression re(QStringLiteral("<@([0-9]{1,20}|everyone|here)>|<#([0-9]{1,20})>|<@&([0-9]{1,20})>"));
        return re;
    }

    const QRegularExpression& roleToken() {
        static const QRegularExpression re(QStringLiteral("<@&([0-9]{1,20})>"));
        return re;
    }

    const QRegularExpression& mentionToken() {
        static const QRegularExpression re(QStringLiteral("<@([0-9]{1,20}|everyone|here)>"));
        return re;
    }

    // The username policy's shape: letters, digits, dot, underscore and hyphen,
    // starting and ending on a letter or digit. Not preceded by a name
    // character, so an address like a@b.c is left alone.
    const QRegularExpression& typedMention() {
        static const QRegularExpression re(QStringLiteral(
            "(?<![A-Za-z0-9._@<-])@([A-Za-z0-9](?:[A-Za-z0-9._-]{0,30}[A-Za-z0-9])?)"));
        return re;
    }
}

QString replyRef(const QString& text) {
    const QRegularExpressionMatch m = replyHeader().match(text);
    return m.hasMatch() ? m.captured(1) : QString();
}

quint64 replyPing(const QString& text) {
    const QRegularExpressionMatch m = replyHeader().match(text);
    return m.hasMatch() ? m.captured(2).toULongLong() : 0;
}

QString body(const QString& text) {
    return text.mid(eachImageToken(text, [](const QRegularExpressionMatch&) {}));
}

QString safeFileName(const QString& name) {
    // The last path component only, so a name cannot reach outside whatever
    // folder it is saved into; and nothing a shell or a file browser treats
    // specially at the front.
    QString out = name;
    out.replace(QLatin1Char('\\'), QLatin1Char('/'));
    out = out.section(QLatin1Char('/'), -1);
    out.remove(QRegularExpression(QStringLiteral("[\\x00-\\x1f\\x7f]")));
    while (out.startsWith(QLatin1Char('.')) || out.startsWith(QLatin1Char('-')) || out.startsWith(QLatin1Char('~')))
        out.remove(0, 1);
    return out.trimmed().left(64);
}

QVector<Attachment> attachments(const QString& text) {
    QVector<Attachment> out;
    eachImageToken(text, [&out](const QRegularExpressionMatch& m) {
        Attachment a;
        a.id     = m.captured(1);
        a.key    = QByteArray::fromBase64(m.captured(2).toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        a.type   = m.captured(3);
        a.width  = m.captured(4).toInt();
        a.height = m.captured(5).toInt();
        a.bytes  = m.captured(6).toLongLong();
        a.name   = safeFileName(QUrl::fromPercentEncoding(m.captured(7).toLatin1()));
        if (a.key.size() == 32 && a.width > 0 && a.height > 0) out.append(a);
    });
    return out;
}

QString withAttachments(const QVector<Attachment>& attachments, const QString& body) {
    QString tokens;
    for (const Attachment& a : attachments) {
        tokens += QStringLiteral("<img:%1:%2:%3:%4x%5:%6:%7>")
            .arg(a.id,
                 QString::fromLatin1(a.key.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)),
                 a.type)
            .arg(a.width).arg(a.height).arg(a.bytes)
            .arg(QString::fromLatin1(QUrl::toPercentEncoding(a.name.left(64))));
    }
    return tokens + body;
}

QString withReply(const QString& ref, const QString& body, quint64 pingUserId) {
    if (ref.isEmpty()) return body;
    QString header = QStringLiteral("<reply:") + ref;
    if (pingUserId != 0) header += QLatin1Char('@') + QString::number(pingUserId);
    return header + QLatin1Char('>') + body;
}

bool mentions(const QString& text, quint64 userId) {
    if (userId == 0) return false;
    return replyPing(text) == userId || mentionedUsers(body(text)).contains(userId);
}

QString encodeMentions(const QString& text, const IdForName& idForName, bool allowEveryone) {
    QString out;
    int last = 0;
    auto it = typedMention().globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const QString word = m.captured(1);

        QString token;
        if (allowEveryone && (word == QLatin1String("everyone") || word == QLatin1String("here"))) {
            token = QStringLiteral("<@") + word + QLatin1Char('>');
        } else {
            const quint64 id = idForName ? idForName(word) : 0;
            if (id == 0) continue;
            token = QStringLiteral("<@") + QString::number(id) + QLatin1Char('>');
        }

        out += text.mid(last, m.capturedStart(0) - last);
        out += token;
        last = m.capturedEnd(0);
    }
    out += text.mid(last);
    return out;
}

QString decodeMentions(const QString& body, const NameForId& nameForId, const NameForId& nameForChannel,
                       const NameForId& nameForRole) {
    return render(body, nameForId, nameForChannel, nameForRole).text;
}

Rendered render(const QString& body, const NameForId& nameForId, const NameForId& nameForChannel,
                const NameForId& nameForRole) {
    Rendered r;
    int last = 0;
    auto it = anyToken().globalMatch(body);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        QString shown;

        if (m.capturedLength(3) > 0) {
            // A role, shown only when it can be named; otherwise as it is.
            if (!nameForRole) continue;
            Mention mention;
            mention.kind = Mention::Kind::Role;
            mention.userId = m.captured(3).toULongLong();
            shown = QLatin1Char('@') + nameForRole(mention.userId);
            r.text += body.mid(last, m.capturedStart(0) - last);
            mention.start  = static_cast<int>(r.text.size());
            mention.length = static_cast<int>(shown.size());
            r.mentions.append(mention);
            r.text += shown;
            last = m.capturedEnd(0);
            continue;
        }

        if (m.capturedLength(2) > 0) {
            // A channel, shown only when it can be named; otherwise as it is.
            if (!nameForChannel) continue;
            shown = QLatin1Char('#') + nameForChannel(m.captured(2).toULongLong());
            r.text += body.mid(last, m.capturedStart(0) - last);
            r.text += shown;
            last = m.capturedEnd(0);
            continue;
        }

        const QString target = m.captured(1);
        Mention mention;
        if (target == QLatin1String("everyone") || target == QLatin1String("here")) {
            mention.kind = target == QLatin1String("everyone") ? Mention::Kind::Everyone : Mention::Kind::Here;
            shown = QLatin1Char('@') + target;
        } else {
            bool ok = false;
            mention.userId = target.toULongLong(&ok);
            if (!ok || mention.userId == 0) continue;
            shown = QLatin1Char('@') + (nameForId ? nameForId(mention.userId) : QString());
        }

        r.text += body.mid(last, m.capturedStart(0) - last);
        mention.start  = static_cast<int>(r.text.size());
        mention.length = static_cast<int>(shown.size());
        r.mentions.append(mention);
        r.text += shown;
        last = m.capturedEnd(0);
    }
    r.text += body.mid(last);
    return r;
}

QString encodeChannelMentions(const QString& text, const QVector<QPair<QString, quint64>>& channels) {
    QVector<QPair<QString, quint64>> byLength = channels;
    std::sort(byLength.begin(), byLength.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
    auto isNameChar = [](QChar c) { return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'); };

    QString out;
    int last = 0;
    for (int pos = text.indexOf(QLatin1Char('#')); pos >= 0; pos = text.indexOf(QLatin1Char('#'), pos + 1)) {
        // Not in the middle of a word, a token ("<#1>") or an entity ("&#39;").
        if (pos > 0 && (isNameChar(text[pos - 1]) || text[pos - 1] == QLatin1Char('&')
                        || text[pos - 1] == QLatin1Char('<') || text[pos - 1] == QLatin1Char('#')))
            continue;
        for (const auto& [name, id] : byLength) {
            if (name.isEmpty() || id == 0) continue;
            if (text.mid(pos + 1, name.size()).compare(name, Qt::CaseInsensitive) != 0) continue;
            const int end = pos + 1 + static_cast<int>(name.size());
            if (end < text.size() && isNameChar(text[end])) continue;
            out += text.mid(last, pos - last);
            out += QStringLiteral("<#") + QString::number(id) + QLatin1Char('>');
            last = end;
            pos = end - 1;
            break;
        }
    }
    out += text.mid(last);
    return out;
}

QString encodeRoleMentions(const QString& text, const QVector<QPair<QString, quint64>>& roles) {
    QVector<QPair<QString, quint64>> byLength = roles;
    std::sort(byLength.begin(), byLength.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
    auto isNameChar = [](QChar c) { return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-') || c == QLatin1Char('.'); };

    QString out;
    int last = 0;
    for (int pos = text.indexOf(QLatin1Char('@')); pos >= 0; pos = text.indexOf(QLatin1Char('@'), pos + 1)) {
        // Not in the middle of a word or an address, and not a token's own '@' ("<@1>").
        if (pos > 0 && (isNameChar(text[pos - 1]) || text[pos - 1] == QLatin1Char('<') || text[pos - 1] == QLatin1Char('@')))
            continue;
        for (const auto& [name, id] : byLength) {
            if (name.isEmpty() || id == 0) continue;
            if (text.mid(pos + 1, name.size()).compare(name, Qt::CaseInsensitive) != 0) continue;
            const int end = pos + 1 + static_cast<int>(name.size());
            // A full stop ends the name unless a name character follows it, as in "@team.lead".
            const bool continues = end < text.size() && isNameChar(text[end])
                && !(text[end] == QLatin1Char('.') && (end + 1 >= text.size() || !isNameChar(text[end + 1])));
            if (continues) continue;
            out += text.mid(last, pos - last);
            out += QStringLiteral("<@&") + QString::number(id) + QLatin1Char('>');
            last = end;
            pos = end - 1;
            break;
        }
    }
    out += text.mid(last);
    return out;
}

QVector<quint64> mentionedRoles(const QString& body) {
    QVector<quint64> ids;
    auto it = roleToken().globalMatch(body);
    while (it.hasNext()) {
        bool ok = false;
        const quint64 id = it.next().captured(1).toULongLong(&ok);
        if (ok && id != 0 && !ids.contains(id)) ids.append(id);
    }
    return ids;
}

QSet<quint64> mentionedUsers(const QString& body) {
    QSet<quint64> ids;
    auto it = mentionToken().globalMatch(body);
    while (it.hasNext()) {
        bool ok = false;
        const quint64 id = it.next().captured(1).toULongLong(&ok);
        if (ok && id != 0) ids.insert(id);
    }
    return ids;
}

bool mentionsEveryone(const QString& body) {
    return body.contains(QLatin1String("<@everyone>"));
}

bool mentionsHere(const QString& body) {
    return body.contains(QLatin1String("<@here>"));
}

namespace {
    // A fence opens with three or more backticks or tildes and closes with the
    // same character, at least as many times.
    const QRegularExpression& fenceLine() {
        static const QRegularExpression re(QStringLiteral("\\A {0,3}(`{3,}|~{3,})"));
        return re;
    }

    // "- [ ] ", "* [x] ", "1. [X] ", also inside quotes.
    const QRegularExpression& taskLine() {
        static const QRegularExpression re(QStringLiteral("\\A(\\s*(?:>\\s*)*(?:[-*+]|[0-9]{1,9}[.)])\\s+\\[)([ xX])(\\](?:\\s|\\z))"));
        return re;
    }

    // Calls visit(line, inFence) for every line; returns the lines, possibly changed.
    template <typename F>
    QStringList eachLine(const QString& text, F&& visit) {
        QStringList lines = text.split(QLatin1Char('\n'));
        QString fence;
        for (QString& line : lines) {
            const QRegularExpressionMatch m = fenceLine().match(line);
            if (m.hasMatch()) {
                const QString marker = m.captured(1);
                if (fence.isEmpty())                                           fence = marker;
                else if (marker[0] == fence[0] && marker.size() >= fence.size()) fence.clear();
                continue;
            }
            visit(line, !fence.isEmpty());
        }
        return lines;
    }
}

QString withHardLineBreaks(const QString& body) {
    static const QRegularExpression quoted(QStringLiteral("\\A {0,3}>"));

    bool previousQuoted = false;
    QStringList lines = eachLine(body, [&previousQuoted](QString& line, bool inFence) {
        const bool isQuoted = !inFence && quoted.match(line).hasMatch();
        const bool blank = line.trimmed().isEmpty();

        // Chat quotes what starts with '>', and only that: a blank line after
        // the quote stops Markdown's lazy continuation pulling the next line in.
        if (previousQuoted && !isQuoted && !blank) line.prepend(QLatin1Char('\n'));
        // The importer puts two quotes' paragraphs side by side with nothing
        // between; a paragraph holding a zero-width space keeps them apart.
        if (previousQuoted && blank && !inFence) line = QStringLiteral("\n\u200B\n");
        previousQuoted = isQuoted;

        if (inFence || blank || line.endsWith(QLatin1String("  "))) return;
        line += QLatin1String("  ");
    });
    return lines.join(QLatin1Char('\n'));
}

// Both over the body only: the reply header and image tokens sit on its first
// line, where they would stop a task there from being seen as one.
int taskCount(const QString& text) {
    int count = 0;
    eachLine(body(text), [&count](QString& line, bool inFence) {
        if (!inFence && taskLine().match(line).hasMatch()) ++count;
    });
    return count;
}

QString toggleTask(const QString& text, int taskIndex) {
    if (taskIndex < 0) return text;
    const QString typed = body(text);
    const QString header = text.left(text.size() - typed.size());
    int seen = 0;
    bool changed = false;
    QStringList lines = eachLine(typed, [&](QString& line, bool inFence) {
        if (inFence || changed) return;
        const QRegularExpressionMatch m = taskLine().match(line);
        if (!m.hasMatch()) return;
        if (seen++ != taskIndex) return;
        const bool ticked = m.captured(2) != QLatin1String(" ");
        line.replace(m.capturedStart(2), 1, ticked ? QStringLiteral(" ") : QStringLiteral("x"));
        changed = true;
    });
    return changed ? header + lines.join(QLatin1Char('\n')) : text;
}

}
