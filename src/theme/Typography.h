/**
 * @file Typography.h
 * @brief The client's text styles: every piece of text is one of them, never a size of its own.
 * @author SashexSRB
 *
 * Eight styles, from a page's heading down to a badge: each says its size,
 * its weight, its color and whether it is fine print, the smallest a
 * sentence may be. Code asks for a style's font and color; the stylesheet
 * names a style through its tokens, @type-<style>-size@ and
 * @type-<style>-weight@. Both follow the text size set in the settings,
 * the stylesheet's sizes as ThemeManager scales them, code's through
 * DisplayPrefs::textPx(). Body is the app's own font.
 */

#pragma once

#include <QColor>
#include <QFont>
#include <QHash>
#include <QString>

namespace synapsys::theme {

    /** @brief What a piece of text is. */
    enum class Text {
        Display,    ///< A page's own heading: an album's name, the welcome, a post's title.
        Title,      ///< A dialog's or a page's title.
        Heading,    ///< A panel's title, a section's, a name that leads its row.
        Body,       ///< What is read: messages, the channel tree, names, rows, a panel's words.
        Meta,       ///< A second line: who added it, when, how many.
        Label,      ///< Over a part of a panel, or a field.
        FinePrint,  ///< Hints and notes: the smallest a sentence may be.
        Badge       ///< Pills, chips and counts: a word or two, never a sentence.
    };

    /** @brief A style as it is at 100 % text size. */
    struct TextStyle {
        int px = 16;
        QFont::Weight weight = QFont::Normal;
        const char* color = "text-primary";   ///< A palette role.
        bool finePrint = false;               ///< Whether it is the smallest kind: notes, hints, footers.
    };

    /** @return The style of @p text: plain data, so what only needs the sizes needs nothing else. */
    inline TextStyle textStyle(Text text) {
        switch (text) {
            case Text::Display:   return { 24, QFont::DemiBold, "text-bright", false };
            case Text::Title:     return { 20, QFont::DemiBold, "text-bright", false };
            case Text::Heading:   return { 16, QFont::DemiBold, "text-bright", false };
            case Text::Body:      return { 16, QFont::Normal, "text-primary", false };
            case Text::Meta:      return { 14, QFont::Normal, "text-muted", false };
            case Text::Label:     return { 13, QFont::DemiBold, "text-muted", false };
            case Text::FinePrint: return { 12, QFont::Normal, "text-faint", true };
            case Text::Badge:     return { 11, QFont::Bold, "text-muted", false };
        }
        return {};
    }

    /** @return Its size at the text size set, in pixels. */
    int textSize(Text text);

    /**
     * @return @p base in @p text's size and weight: the family and everything else of @p base kept.
     *         Body keeps @p base's own size, the app's.
     */
    QFont textFont(Text text, const QFont& base);

    /** @return The system's fixed-width face at @p text's size and @p weight: for what is copied letter for letter. */
    QFont monospaceFont(Text text = Text::Body, QFont::Weight weight = QFont::Normal);

    /** @return The palette color @p text is drawn in where nothing else is asked for. */
    QColor textColor(Text text);

    /** @return Whether @p text is fine print. */
    inline bool isFinePrint(Text text) { return textStyle(text).finePrint; }

    /** @brief Adds @type-<style>-size@ and @type-<style>-weight@ for every style, at 100 %, for the stylesheet. */
    void addTypographyTokens(QHash<QString, QString>& tokens);
}
