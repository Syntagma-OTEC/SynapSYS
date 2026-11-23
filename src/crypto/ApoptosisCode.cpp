/**
 * @file ApoptosisCode.cpp
 * @brief Implementation of ApoptosisCode.h.
 * @author SashexSRB
 */

#include "ApoptosisCode.h"

#include <sodium.h>

#include <algorithm>
#include <cstdlib>
#include <vector>

namespace synapsys::utils {

namespace {
    // No 0, O, 1, I or l: a code is read off a screen and typed from memory.
    constexpr const char* kUpper   = "ABCDEFGHJKMNPQRSTUVWXYZ";
    constexpr const char* kLower   = "abcdefghijkmnpqrstuvwxyz";
    constexpr const char* kDigits  = "23456789";
    constexpr const char* kSymbols = "!#%&*+-=?@";

    QChar pick(const char* set) {
        const auto size = static_cast<uint32_t>(std::char_traits<char>::length(set));
        return QChar::fromLatin1(set[randombytes_uniform(size)]);
    }
}

QString newApoptosisCode() {
    const QString all = QString::fromLatin1(kUpper) + QString::fromLatin1(kLower)
                      + QString::fromLatin1(kDigits) + QString::fromLatin1(kSymbols);

    // Drawn again until it meets the rules: one of each kind, nothing that
    // reads as a common password. A few tries at most.
    for (;;) {
        QString code;
        code.reserve(kGeneratedCodeLength);
        code += pick(kUpper);
        code += pick(kLower);
        code += pick(kDigits);
        code += pick(kSymbols);
        while (code.size() < kGeneratedCodeLength)
            code += all.at(static_cast<qsizetype>(randombytes_uniform(static_cast<uint32_t>(all.size()))));

        // The four kinds were put first; shuffled, so nothing is in a known place.
        for (qsizetype i = code.size() - 1; i > 0; --i)
            std::swap(code[i], code[static_cast<qsizetype>(randombytes_uniform(static_cast<uint32_t>(i + 1)))]);

        if (checkPassword(code, QString()).passes()) return code;
    }
}

int caselessDistance(const QString& a, const QString& b, int cap) {
    const QString x = a.toCaseFolded();
    const QString y = b.toCaseFolded();

    // Already farther apart by length alone.
    if (std::abs(x.size() - y.size()) >= cap) return cap;

    // One row at a time of the usual table.
    std::vector<int> previous(static_cast<size_t>(y.size()) + 1), current(previous.size());
    for (size_t j = 0; j < previous.size(); ++j) previous[j] = static_cast<int>(j);

    for (qsizetype i = 1; i <= x.size(); ++i) {
        current[0] = static_cast<int>(i);
        int rowBest = current[0];
        for (qsizetype j = 1; j <= y.size(); ++j) {
            const int substitution = previous[static_cast<size_t>(j - 1)] + (x.at(i - 1) == y.at(j - 1) ? 0 : 1);
            current[static_cast<size_t>(j)] = std::min({ previous[static_cast<size_t>(j)] + 1,
                                                         current[static_cast<size_t>(j - 1)] + 1, substitution });
            rowBest = std::min(rowBest, current[static_cast<size_t>(j)]);
        }

        // Every way through is already at the cap.
        if (rowBest >= cap) return cap;
        std::swap(previous, current);
    }
    return std::min(previous.back(), cap);
}

CodeCheck checkApoptosisCode(const QString& code, const QString& confirm, const QString& password,
                             const QString& username, const QString& otherCode) {
    CodeCheck check;
    check.meetsRules = checkPassword(code, username).passes();

    // Compared as the person would see them: "Secret1!" and "sECRET1!" are one word.
    check.notPassword = !code.isEmpty() && code.compare(password, Qt::CaseInsensitive) != 0;
    check.farEnough = !code.isEmpty() && caselessDistance(code, password) >= kMinCodeDistance;
    check.notOtherCode = otherCode.isEmpty() || code.compare(otherCode, Qt::CaseInsensitive) != 0;
    check.matches = !code.isEmpty() && code == confirm;
    return check;
}

}
