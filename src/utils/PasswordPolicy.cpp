#include "PasswordPolicy.h"

#include <QSet>
#include <QStringList>

#include <algorithm>

namespace synapsys::utils {

namespace {
    /**
     * @brief The words common passwords are made of, lower case, letters only.
     *
     * What remains of the passwords at the top of every published list once
     * capitals, digits and symbols are set aside: "Password1!" is "password".
     * English and German, with the names of this app and its kind.
     */
    const QSet<QString>& commonWords() {
        static const QSet<QString> words = [] {
            const QStringList list = {
                // The classics.
                "password", "passwort", "passwd", "pass", "secret", "geheim", "letmein", "welcome", "willkommen",
                "admin", "administrator", "root", "user", "login", "default", "changeme", "test", "testing", "guest",
                "master", "access", "temp", "nothing", "whatever", "trustno", "trustnoone", "iloveyou", "ichliebedich",
                "loveyou", "love", "liebe", "lovely", "hello", "hallo", "hellothere", "goodbye", "freedom", "secure",
                "security", "private", "unknown", "abc", "abcd", "abcde", "abcdef", "xyz",

                // Rows of keys, and walks across them.
                "qwerty", "qwertz", "qwer", "qwert", "asdf", "asdfgh", "asdfghjkl", "zxcv", "zxcvbn", "zxcvbnm",
                "yxcv", "yxcvbnm", "qaz", "qazwsx", "qazwsxedc", "wsx", "edc", "qwe", "asd", "zxc", "poiuy", "lkjh",
                "mnbv", "qweasd", "qweasdzxc", "azerty", "uiop", "jkl", "ytrewq", "qwertyuiop",

                // Animals, food, colours, seasons and places.
                "monkey", "dragon", "tiger", "lion", "bear", "wolf", "eagle", "falcon", "horse", "dolphin", "kitten",
                "puppy", "doggy", "dog", "cat", "katze", "hund", "maus", "mouse", "bunny", "hase", "schatz", "schatzi",
                "baby", "babe", "honey", "sugar", "candy", "cookie", "cheese", "pepper", "ginger", "banana", "apple",
                "orange", "lemon", "cherry", "chocolate", "pizza", "coffee", "summer", "winter", "spring", "autumn",
                "sommer", "fruehling", "herbst", "sunshine", "sonne", "rainbow", "blue", "red", "green", "black",
                "white", "purple", "yellow", "silver", "golden", "gold", "diamond", "berlin", "london", "paris",
                "hamburg", "munich", "muenchen", "deutschland", "germany", "america", "europe",

                // Sports.
                "football", "fussball", "soccer", "baseball", "basketball", "hockey", "tennis", "golf", "united",

                // First names that top the lists.
                "michael", "michelle", "jennifer", "jessica", "ashley", "daniel", "thomas", "andrew", "joshua",
                "matthew", "robert", "charlie", "jordan", "hunter", "taylor", "maggie", "buster", "anna", "julia",
                "lukas", "maria", "peter", "alexander", "sabine", "andreas",

                // Everyday words people reach for.
                "shadow", "killer", "hacker", "warrior", "knight", "wizard", "ninja", "angel", "angels", "devil",
                "heaven", "god", "gott", "lucky", "luck", "princess", "prince", "king", "queen", "boss", "chief",
                "captain", "soldier", "player", "gamer", "music", "guitar", "rock", "metal", "computer", "internet",
                "phone", "money", "family", "friend", "friends", "forever", "starlight", "superstar", "flower",
                "butterfly", "beautiful", "pretty", "cool", "awesome",

                // This app, and the words a server of it is made of.
                "synapsys", "synapse", "syntagma", "server", "chat", "message", "account", "member", "moderator",
                "owner", "invite",
            };
            return QSet<QString>(list.cbegin(), list.cend());
        }();
        return words;
    }

    /** @brief Letters people write as digits or symbols, read back as the letter. */
    QChar unleet(QChar c) {
        switch (c.unicode()) {
            case '@': case '4': return QLatin1Char('a');
            case '8':           return QLatin1Char('b');
            case '3':           return QLatin1Char('e');
            case '6': case '9': return QLatin1Char('g');
            case '1': case '!': case '|': return QLatin1Char('i');
            case '0':           return QLatin1Char('o');
            case '$': case '5': return QLatin1Char('s');
            case '7': case '+': return QLatin1Char('t');
            case '2':           return QLatin1Char('z');
            default:            return c;
        }
    }

    /** @brief The password without the digits and symbols at its ends, lower case. */
    QString trimmedCore(const QString& password) {
        const QString lower = password.toLower();
        int from = 0, to = lower.size();
        while (from < to && !lower.at(from).isLetter()) ++from;
        while (to > from && !lower.at(to - 1).isLetter()) --to;
        return lower.mid(from, to - from);
    }

    /** @brief Only the letters of a text. */
    QString lettersOf(const QString& text) {
        QString out;
        for (const QChar c : text)
            if (c.isLetter()) out += c;
        return out;
    }

    /** @brief Whether a part of a word makes up most of it: three fifths or more. */
    bool mostOf(qsizetype part, qsizetype whole) {
        return part * 5 >= whole * 3;
    }

    /** @brief The longest stretch of a word that runs along the alphabet or a row of keys, forwards or back. */
    qsizetype longestRun(const QString& word) {
        static const QStringList runs = [] {
            QStringList forwards = { QStringLiteral("abcdefghijklmnopqrstuvwxyz"), QStringLiteral("qwertyuiopasdfghjklzxcvbnm"),
                                     QStringLiteral("qwertzuiopasdfghjklyxcvbnm"), QStringLiteral("azertyuiopqsdfghjklmwxcvbn") };
            QStringList both = forwards;
            for (QString run : forwards) {
                std::reverse(run.begin(), run.end());
                both << run;
            }
            return both;
        }();

        qsizetype longest = 0;
        for (qsizetype from = 0; from < word.size(); ++from)
            for (qsizetype length = word.size() - from; length > longest && length >= 4; --length)
                for (const QString& run : runs)
                    if (run.contains(QStringView(word).mid(from, length))) { longest = length; break; }
        return longest;
    }

    /** @brief Whether a word is a common one, a run of keys, or mostly one of those with a little around it. */
    bool isCommonWord(const QString& word) {
        if (word.isEmpty()) return false;
        if (commonWords().contains(word)) return true;

        // "qwerx", "abcdef": mostly a run along the keys or the alphabet.
        const qsizetype run = longestRun(word);
        if (run >= 4 && mostOf(run, word.size())) return true;

        // "mypassword", "superdragon": a common word making up most of it.
        for (const QString& common : commonWords())
            if (common.size() >= 4 && word.contains(common) && mostOf(common.size(), word.size())) return true;
        return false;
    }
}

bool isCommonPassword(const QString& password) {
    // Too few different characters is a pattern, whatever it spells.
    QSet<QChar> distinct;
    for (const QChar c : password) distinct.insert(c.toLower());
    if (distinct.size() < 5) return true;

    // As written, with the digits and symbols at its ends set aside: "Summer2024!".
    const QString core = trimmedCore(password);
    if (isCommonWord(lettersOf(core))) return true;

    // With letters written as digits or symbols read back: "P@ssw0rd!", "W3lc0m3".
    QString read;
    for (const QChar c : password.toLower()) read += unleet(c);
    if (isCommonWord(lettersOf(trimmedCore(read)))) return true;

    // Every letter in it, wherever it stands: "1q2w3e4r" is "qwer".
    return isCommonWord(lettersOf(password.toLower()));
}

PasswordCheck checkPassword(const QString& password, const QString& username) {
    PasswordCheck check;

    // Characters as a person counts them, not UTF-16 units.
    const qsizetype length = password.toUcs4().size();
    check.longEnough = length >= kPasswordMinLength && length <= kPasswordMaxLength;

    bool upper = false, lower = false;
    for (const char32_t c : password.toUcs4()) {
        if (QChar::isUpper(c)) upper = true;
        if (QChar::isLower(c)) lower = true;
        if (QChar::isDigit(c)) check.digit = true;
        if (!QChar::isLetterOrNumber(c)) check.special = true;
    }
    check.mixedCase = upper && lower;

    // A username of a few letters would be found inside too many passwords to mean anything.
    const QString name = username.trimmed().toLower();
    check.notUsername = name.size() < 3 || !password.toLower().contains(name);

    check.notCommon = !password.isEmpty() && !isCommonPassword(password);
    return check;
}

}
