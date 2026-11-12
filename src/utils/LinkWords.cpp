#include "LinkWords.h"

#include "Bip39.h"

#include <sodium.h>

#include <QRegularExpression>

namespace synapsys::crypto {

namespace {
    /** @brief The first index whose word is not below @p prefix (lower bound in the sorted list). */
    int lowerBound(const QString& prefix) {
        int lo = 0, hi = kBip39WordCount;
        while (lo < hi) {
            const int mid = (lo + hi) / 2;
            if (bip39Word(mid) < prefix) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }
}

QStringList LinkWords::generate() {
    QStringList words;
    words.reserve(kWordCount);
    for (int i = 0; i < kWordCount; ++i)
        words << bip39Word(static_cast<int>(randombytes_uniform(kBip39WordCount)));
    return words;
}

QString LinkWords::normalizeWord(const QString& typed) {
    return typed.trimmed().toLower();
}

QStringList LinkWords::normalize(const QStringList& typed) {
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    QStringList out;
    for (const QString& entry : typed)
        for (const QString& part : entry.split(spaces, Qt::SkipEmptyParts))
            out << part.toLower();
    return out;
}

bool LinkWords::isWord(const QString& word) {
    return bip39Index(normalizeWord(word)) >= 0;
}

bool LinkWords::isValid(const QStringList& typed) {
    const QStringList words = normalize(typed);
    if (words.size() != kWordCount) return false;
    for (const QString& word : words)
        if (bip39Index(word) < 0) return false;
    return true;
}

QStringList LinkWords::completions(const QString& prefix, int max) {
    const QString p = normalizeWord(prefix);
    QStringList out;
    if (p.isEmpty() || max <= 0) return out;

    for (int i = lowerBound(p); i < kBip39WordCount && out.size() < max; ++i) {
        const QString word = bip39Word(i);
        if (!word.startsWith(p)) break;
        out << word;
    }
    return out;
}

QString LinkWords::uniqueCompletion(const QString& prefix) {
    const QStringList found = completions(prefix, 2);
    if (found.size() == 1) return found.first();
    return {};
}

QByteArray LinkWords::secret(const QStringList& typed) {
    if (!isValid(typed)) return {};
    return normalize(typed).join(QLatin1Char(' ')).toUtf8();
}

} // namespace synapsys::crypto
