/**
 * @file CodeHighlighter.h
 * @brief Syntax colouring for the code blocks in messages.
 * @author SashexSRB
 *
 * A small tokenizer, not a parser: comments, strings, numbers, keywords,
 * types, function names and C preprocessor lines, for the languages people
 * paste most. It errs towards leaving text uncoloured rather than colouring
 * it wrongly. KSyntaxHighlighting would cover far more languages exactly,
 * at the price of a dependency; this covers the common ones with none.
 */

#pragma once

#include <QString>
#include <QVector>

namespace CodeHighlighter {

    /** @brief What a run of code is. */
    enum class Kind { Keyword, Type, String, Comment, Number, Function, Preprocessor, Literal, Inserted, Deleted };

    /**
     * @struct Token
     * @brief One coloured run.
     */
    struct Token {
        int  start  = 0;             ///< Offset of the first character.
        int  length = 0;             ///< How many characters.
        Kind kind   = Kind::Keyword; ///< What it is.
    };

    /**
     * @brief Whether a fence's language is one this highlights.
     * @param language The info string after the fence, such as "cpp" or "py".
     * @return true if tokenize() will colour it.
     */
    bool supports(const QString& language);

    /**
     * @brief Colours a piece of code.
     * @param code The code, lines separated by '\n'.
     * @param language The info string after the fence.
     * @return The coloured runs, in order and not overlapping; empty for a language it does not know.
     */
    QVector<Token> tokenize(const QString& code, const QString& language);

}
