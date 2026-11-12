/**
 * @file LinkWords.h
 * @brief The six words a new device shows to be linked (17d).
 * @author SashexSRB
 *
 * Six words from the BIP39 English list (Bip39.h): 66 bits, good for one
 * try of the link exchange (CPace.h) within ten minutes. Typed on a device
 * already linked, one field per word, with completion: every BIP39 word is
 * known by its first four letters.
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace synapsys::crypto {

    /**
     * @class LinkWords
     * @brief Makes, reads and checks link words.
     */
    class LinkWords {
    public:
        /** @brief How many words make one set. */
        static constexpr int kWordCount = 6;

        /** @return A fresh set of kWordCount random words. */
        static QStringList generate();

        /**
         * @brief One word however it was typed: trimmed and in lower case.
         */
        static QString normalizeWord(const QString& typed);

        /**
         * @brief Words however they were typed: trimmed, lower case, one word per entry
         *        however the spaces fell, empty entries dropped.
         */
        static QStringList normalize(const QStringList& typed);

        /** @return Whether @p word (normalized first) is on the BIP39 English list. */
        static bool isWord(const QString& word);

        /** @return Whether @p typed reads (normalized) as exactly kWordCount BIP39 words. */
        static bool isValid(const QStringList& typed);

        /**
         * @brief The words that start with what was typed, for a field's completion list.
         * @param prefix As typed (normalized first); nothing for an empty one.
         * @param max At most this many, in list order.
         */
        static QStringList completions(const QString& prefix, int max = 8);

        /**
         * @brief The one word @p prefix can only be, for completing a field as it is typed.
         * @return The word when exactly one starts with @p prefix, else empty.
         */
        static QString uniqueCompletion(const QString& prefix);

        /**
         * @brief The bytes the link exchange is keyed with: the normalized words, one space between.
         * @return Them, or empty when @p typed is not a valid set.
         */
        static QByteArray secret(const QStringList& typed);
    };

}
