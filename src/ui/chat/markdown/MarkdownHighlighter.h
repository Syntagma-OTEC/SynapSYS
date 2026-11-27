/**
 * @file MarkdownHighlighter.h
 * @brief Styles Markdown in the composer as it is typed.
 * @author SashexSRB
 */

#pragma once

#include <QColor>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <functional>

/** @brief Line-by-line Markdown styling for a plain-text editor. */
class MarkdownHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    /** @brief Attaches to a document. */
    explicit MarkdownHighlighter(QTextDocument* document);

    /** @brief Sets the colours, from the composer's palette. */
    void setColours(const QColor& text, const QColor& accent, bool darkBackground);

    /** @brief Supplies the names that count as mentions when typed after '@'. */
    void setMentionNames(std::function<QStringList()> provider);

    /** @brief Supplies the channel names that count as links when typed after '#'. */
    void setChannelNames(std::function<QStringList()> provider);

protected:
    /** @brief Styles one line. */
    void highlightBlock(const QString& text) override;

private:
    /** @brief Block state for a line inside a fenced code block. */
    static constexpr int kInFence = 1;

    QTextCharFormat marker_;   ///< Markdown syntax: dimmed.
    QTextCharFormat code_;     ///< Inline code and fenced blocks.
    QTextCharFormat link_;     ///< Link text and bare addresses.
    QTextCharFormat mention_;  ///< A name that is on the roster.
    QTextCharFormat spoiler_;  ///< Spoiler text.
    QTextCharFormat quote_;    ///< The text of a quoted line.

    /** @brief Whether the colours are the dark set, for the alert markers. */
    bool dark_ = false;

    /** @brief See setMentionNames(). */
    std::function<QStringList()> mentionNames_;

    /** @brief See setChannelNames(). */
    std::function<QStringList()> channelNames_;

    /** @brief Merges a format into a range, on top of what is already there. */
    void addFormat(int start, int length, const QTextCharFormat& format);
};
