#include "SearchQuery.h"

#include "src/model/SearchText.h"

#include <QDate>
#include <QDateTime>
#include <QLocale>

namespace synapsys::utils {

namespace {
    namespace search = synapsys::model::search;

    struct Token {
        QString text;
        int start = 0;
        int end = 0;
    };

    /** @brief Splits on spaces, keeping what is in quotes together. */
    QVector<Token> tokens(const QString& input) {
        QVector<Token> out;
        const int n = static_cast<int>(input.size());
        int i = 0;

        while (i < n) {
            while (i < n && input.at(i).isSpace()) ++i;
            if (i >= n) break;

            const int start = i;
            bool quoted = false;
            while (i < n && (quoted || !input.at(i).isSpace())) {
                if (input.at(i) == QLatin1Char('"')) quoted = !quoted;
                ++i;
            }

            out.append({ input.mid(start, i - start), start, i });
        }
        return out;
    }

    QString unquoted(QString v) {
        if (v.startsWith(QLatin1Char('"'))) v.remove(0, 1);
        if (v.endsWith(QLatin1Char('"'))) v.chop(1);
        return v.trimmed();
    }

    /** @brief Whole name first, then the start of exactly one. */
    template <typename Id>
    QVector<Id> named(const QVector<QPair<Id, QString>>& all, QString name) {
        if (name.startsWith(QLatin1Char('@')) || name.startsWith(QLatin1Char('#'))) name.remove(0, 1);
        if (name.isEmpty()) return {};

        QVector<Id> exact, starts;
        for (const auto& [id, n] : all) {
            if (n.compare(name, Qt::CaseInsensitive) == 0) exact.append(id);
            else if (n.startsWith(name, Qt::CaseInsensitive)) starts.append(id);
        }

        if (!exact.isEmpty()) return exact;
        return starts.size() == 1 ? starts : QVector<Id>{};
    }

    std::optional<QDate> dateOf(const QString& v) {
        QDate d = QDate::fromString(v, Qt::ISODate);
        if (!d.isValid()) d = QLocale().toDate(v, QLocale::ShortFormat);
        if (!d.isValid()) d = QDate::fromString(v, QStringLiteral("d.M.yyyy"));
        if (!d.isValid()) d = QDate::fromString(v, QStringLiteral("M/d/yyyy"));
        if (!d.isValid()) return std::nullopt;
        return d;
    }

    qint64 startOf(const QDate& d) {
        return QDateTime(d, QTime(0, 0)).toMSecsSinceEpoch();
    }

    std::optional<quint8> hasOf(const QString& v) {
        const QString s = v.toLower();
        if (s == QLatin1String("link") || s == QLatin1String("links"))   return search::HasLink;
        if (s == QLatin1String("image") || s == QLatin1String("images")) return search::HasImage;
        if (s == QLatin1String("file") || s == QLatin1String("files"))   return search::HasFile;
        if (s == QLatin1String("video") || s == QLatin1String("videos")) return search::HasVideo;
        return std::nullopt;
    }
}

bool SearchQuery::isEmpty() const {
    return search::terms(text).isEmpty() && authorIds.isEmpty() && mentionIds.isEmpty() && channelIds.isEmpty()
        && has == 0 && !pinned && !afterMs && !beforeMs;
}

QStringList searchFilterKeys() {
    return { QStringLiteral("from"), QStringLiteral("mentions"), QStringLiteral("in"), QStringLiteral("has"),
             QStringLiteral("pinned"), QStringLiteral("before"), QStringLiteral("after"), QStringLiteral("during") };
}

SearchQuery parseSearchQuery(const QString& input, const SearchNames& names) {
    SearchQuery q;
    QStringList words;
    const QStringList keys = searchFilterKeys();

    for (const Token& t : tokens(input.left(search::kMaxQueryChars * 2))) {
        const int colon = static_cast<int>(t.text.indexOf(QLatin1Char(':')));
        const QString key = colon > 0 ? t.text.left(colon).toLower() : QString();
        if (!keys.contains(key)) { words << t.text; continue; }
        const QString value = unquoted(t.text.mid(colon + 1));
        if (value.isEmpty()) continue;   // still being typed

        bool understood = true;
        if (key == QLatin1String("from") || key == QLatin1String("mentions")) {
            const QVector<quint64> ids = named(names.members, value);
            understood = !ids.isEmpty();
            QVector<quint64>& into = key == QLatin1String("from") ? q.authorIds : q.mentionIds;
            for (quint64 id : ids) if (!into.contains(id)) into.append(id);
        } else if (key == QLatin1String("in")) {
            const QVector<QString> ids = named(names.channels, value);
            understood = !ids.isEmpty();
            for (const QString& id : ids) if (!q.channelIds.contains(id)) q.channelIds.append(id);
        } else if (key == QLatin1String("has")) {
            const auto bit = hasOf(value);
            understood = bit.has_value();
            if (bit) q.has |= *bit;
        } else if (key == QLatin1String("pinned")) {
            const QString v = value.toLower();
            understood = v == QLatin1String("yes") || v == QLatin1String("true") || v == QLatin1String("no")
                      || v == QLatin1String("false");
            if (understood) q.pinned = v == QLatin1String("yes") || v == QLatin1String("true");
        } else {
            const auto day = dateOf(value);
            understood = day.has_value();
            if (day) {
                // The whole day, in this device's time; the tightest of several wins.
                const qint64 dayStart = startOf(*day), dayEnd = startOf(day->addDays(1));
                auto after = [&](qint64 ms) { q.afterMs = q.afterMs ? std::max(*q.afterMs, ms) : ms; };
                auto before = [&](qint64 ms) { q.beforeMs = q.beforeMs ? std::min(*q.beforeMs, ms) : ms; };

                if (key == QLatin1String("before")) before(dayStart);
                else if (key == QLatin1String("after")) after(dayEnd - 1);
                else { after(dayStart - 1); before(dayEnd); }
            }
        }

        if (!understood) q.problems << t.text;
    }

    q.text = words.join(QLatin1Char(' '));
    return q;
}

std::optional<TypedFilter> typedFilterAt(const QString& input, int cursor) {
    for (const Token& t : tokens(input)) {
        if (cursor < t.start || cursor > t.end) continue;

        const int colon = static_cast<int>(t.text.indexOf(QLatin1Char(':')));
        if (colon > 0) {
            const QString key = t.text.left(colon).toLower();
            if (!searchFilterKeys().contains(key)) return std::nullopt;
            QString value = t.text.mid(colon + 1);
            if (value.startsWith(QLatin1Char('"'))) value.remove(0, 1);
            if (value.endsWith(QLatin1Char('"'))) value.chop(1);
            return TypedFilter{ key, value, t.start, t.end };
        }

        // The start of a key, perhaps.
        for (const QString& key : searchFilterKeys())
            if (key.startsWith(t.text, Qt::CaseInsensitive)) return TypedFilter{ QString(), t.text, t.start, t.end };
        return std::nullopt;
    }

    // Between words: anything may come next.
    return TypedFilter{ QString(), QString(), cursor, cursor };
}

QString completeTypedFilter(const QString& input, const TypedFilter& at, const QString& key, const QString& value,
                            int* newCursor) {
    QString filled = key + QLatin1Char(':');
    if (!value.isEmpty()) {
        filled += value.contains(QLatin1Char(' ')) ? QLatin1Char('"') + value + QLatin1Char('"') : value;
        filled += QLatin1Char(' ');
    }

    QString out = input;
    out.replace(at.start, at.end - at.start, filled);
    if (newCursor) *newCursor = at.start + static_cast<int>(filled.size());
    return out;
}

}
