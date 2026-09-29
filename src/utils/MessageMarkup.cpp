#include "MessageMarkup.h"
#include "src/model/Role.h"

#include <QRegularExpression>

namespace synapsys::utils::MessageMarkup {

namespace {
    const QRegularExpression& replyHeader() {
        static const QRegularExpression re(QStringLiteral("\\A<reply:([0-9]{1,20})(?:@([0-9]{1,20}))?>"));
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
    const QRegularExpressionMatch m = replyHeader().match(text);
    return m.hasMatch() ? text.mid(m.capturedEnd(0)) : text;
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

QString decodeMentions(const QString& body, const NameForId& nameForId) {
    return render(body, nameForId).text;
}

Rendered render(const QString& body, const NameForId& nameForId) {
    Rendered r;
    int last = 0;
    auto it = mentionToken().globalMatch(body);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const QString target = m.captured(1);

        Mention mention;
        QString shown;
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

bool mayMentionEveryone(const QString& authorRole) {
    using namespace synapsys::model;
    return roleAtLeast(roleFromString(authorRole), Role::Moderator);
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

int taskCount(const QString& text) {
    int count = 0;
    eachLine(text, [&count](QString& line, bool inFence) {
        if (!inFence && taskLine().match(line).hasMatch()) ++count;
    });
    return count;
}

QString toggleTask(const QString& text, int taskIndex) {
    if (taskIndex < 0) return text;
    int seen = 0;
    bool changed = false;
    QStringList lines = eachLine(text, [&](QString& line, bool inFence) {
        if (inFence || changed) return;
        const QRegularExpressionMatch m = taskLine().match(line);
        if (!m.hasMatch()) return;
        if (seen++ != taskIndex) return;
        const bool ticked = m.captured(2) != QLatin1String(" ");
        line.replace(m.capturedStart(2), 1, ticked ? QStringLiteral(" ") : QStringLiteral("x"));
        changed = true;
    });
    return changed ? lines.join(QLatin1Char('\n')) : text;
}

}
