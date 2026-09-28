#include "MessageMarkup.h"

#include <QRegularExpression>

namespace synapsys::utils::MessageMarkup {

namespace {
    const QRegularExpression& replyHeader() {
        static const QRegularExpression re(QStringLiteral("\\A<reply:([0-9]{1,20})(?:@([0-9]{1,20}))?>"));
        return re;
    }

    const QRegularExpression& mentionToken() {
        static const QRegularExpression re(QStringLiteral("<@([0-9]{1,20})>"));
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

QString encodeMentions(const QString& text, const IdForName& idForName) {
    QString out;
    int last = 0;
    auto it = typedMention().globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const quint64 id = idForName ? idForName(m.captured(1)) : 0;
        if (id == 0) continue;
        out += text.mid(last, m.capturedStart(0) - last);
        out += QStringLiteral("<@") + QString::number(id) + QLatin1Char('>');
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
        bool ok = false;
        const quint64 id = m.captured(1).toULongLong(&ok);
        if (!ok || id == 0) continue;

        r.text += body.mid(last, m.capturedStart(0) - last);
        const QString shown = QLatin1Char('@') + (nameForId ? nameForId(id) : QString());
        r.mentions.append({ static_cast<int>(r.text.size()), static_cast<int>(shown.size()), id });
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

QString excerpt(const QString& text, const NameForId& nameForId, int maxChars) {
    QString shown = render(body(text), nameForId).text.simplified();
    if (maxChars > 0 && shown.size() > maxChars)
        shown = shown.left(maxChars).trimmed() + QChar(0x2026);
    return shown;
}

}
