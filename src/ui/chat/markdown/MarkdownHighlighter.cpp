#include "MarkdownHighlighter.h"
#include "src/theme/Typography.h"

#include <algorithm>

#include <QHash>
#include <QPair>
#include <QRegularExpression>
#include <QTextDocument>

MarkdownHighlighter::MarkdownHighlighter(QTextDocument* document)
    : QSyntaxHighlighter(document)
{
    setColours(Qt::black, Qt::blue, false);
}

void MarkdownHighlighter::setColours(const QColor& text, const QColor& accent, bool darkBackground) {
    QColor faded = text;
    faded.setAlpha(110);
    marker_ = QTextCharFormat();
    marker_.setForeground(faded);

    QColor tint = text;
    tint.setAlpha(26);
    code_ = QTextCharFormat();
    code_.setFontFixedPitch(true);
    code_.setFontFamilies(synapsys::theme::monospaceFont().families());
    code_.setBackground(tint);

    link_ = QTextCharFormat();
    link_.setForeground(darkBackground ? QColor(0, 168, 252) : QColor(0, 103, 224));
    link_.setFontUnderline(true);

    QColor wash = accent;
    wash.setAlpha(80);
    mention_ = QTextCharFormat();
    mention_.setBackground(wash);
    mention_.setFontWeight(QFont::DemiBold);

    // Legible while writing, but marked, so it is clear what will be hidden.
    QColor cover = text;
    cover.setAlpha(45);
    spoiler_ = QTextCharFormat();
    spoiler_.setBackground(cover);

    QColor muted = text;
    muted.setAlpha(190);
    quote_ = QTextCharFormat();
    quote_.setForeground(muted);

    dark_ = darkBackground;

    rehighlight();
}

void MarkdownHighlighter::setChannelNames(std::function<QStringList()> provider) {
    channelNames_ = std::move(provider);
    rehighlight();
}

void MarkdownHighlighter::setMentionNames(std::function<QStringList()> provider) {
    mentionNames_ = std::move(provider);
    rehighlight();
}

void MarkdownHighlighter::addFormat(int start, int length, const QTextCharFormat& format) {
    // Each character keeps what earlier rules gave it; a later rule only adds.
    for (int i = start; i < start + length; ++i) {
        QTextCharFormat merged = this->format(i);
        merged.merge(format);
        setFormat(i, 1, merged);
    }
}

void MarkdownHighlighter::highlightBlock(const QString& text) {
    static const QRegularExpression fence(QStringLiteral("\\A {0,3}(`{3,}|~{3,})"));
    static const QRegularExpression heading(QStringLiteral("\\A(#{1,6})(\\s+)"));
    static const QRegularExpression quote(QStringLiteral("\\A( {0,3}>\\s?)+"));
    static const QRegularExpression listMarker(QStringLiteral("\\A(\\s*(?:[-*+]|[0-9]{1,9}[.)])\\s+)(\\[[ xX]\\]\\s)?"));
    static const QRegularExpression inlineCode(QStringLiteral("(`+)(.+?)\\1"));
    static const QRegularExpression strong(QStringLiteral("(\\*\\*|__)(?=\\S)(.+?)(?<=\\S)\\1"));
    // Single markers only: one sitting against another is half of a bold pair.
    static const QRegularExpression emphasis(QStringLiteral("(?<![*_\\w])([*_])(?![\\s*_])(.+?)(?<![\\s*_])\\1(?![*_\\w])"));
    static const QRegularExpression strike(QStringLiteral("(~~)(?=\\S)(.+?)(?<=\\S)~~"));
    static const QRegularExpression spoiler(QStringLiteral("(\\|\\|)(.+?)\\|\\|"));
    static const QRegularExpression link(QStringLiteral("(\\[)([^\\]]+)(\\]\\()([^)\\s]+)(\\))"));
    static const QRegularExpression bareUrl(QStringLiteral("(?<![(<\\w])(?:https?://|www\\.)[^\\s<>()]+"));
    static const QRegularExpression typedMention(QStringLiteral("(?<![A-Za-z0-9._@<-])@([A-Za-z0-9](?:[A-Za-z0-9._-]{0,30}[A-Za-z0-9])?)"));

    // Fenced code: the fence lines and everything between them, nothing else.
    const bool wasInFence = previousBlockState() == kInFence;
    if (fence.match(text).hasMatch()) {
        setCurrentBlockState(wasInFence ? 0 : kInFence);
        setFormat(0, text.size(), marker_);
        return;
    }

    setCurrentBlockState(wasInFence ? kInFence : 0);
    if (wasInFence) {
        setFormat(0, text.size(), code_);
        return;
    }

    // Inline code first: nothing inside it is Markdown, so it is masked out
    // of every rule that follows.
    QVector<bool> literal(text.size(), false);
    for (auto it = inlineCode.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        addFormat(m.capturedStart(0), m.capturedLength(0), code_);
        addFormat(m.capturedStart(1), m.capturedLength(1), marker_);
        addFormat(m.capturedEnd(2), m.capturedLength(1), marker_);
        for (int i = m.capturedStart(0); i < m.capturedEnd(0); ++i) literal[i] = true;
    }

    auto isLiteral = [&literal](int pos) { return pos >= 0 && pos < literal.size() && literal[pos]; };

    // Line-level syntax.
    int bodyStart = 0;
    if (const auto m = heading.match(text); m.hasMatch()) {
        static const qreal scale[] = { 1.0, 1.3, 1.2, 1.1, 1.05, 1.0, 1.0 };
        QTextCharFormat title;
        title.setFontWeight(QFont::Bold);

        const qreal base = document()->defaultFont().pointSizeF();
        if (base > 0) title.setFontPointSize(base * scale[m.captured(1).size()]);
        addFormat(0, text.size(), title);
        addFormat(0, m.capturedLength(0), marker_);
        bodyStart = m.capturedEnd(0);
    } else if (const auto q = quote.match(text); q.hasMatch()) {
        addFormat(q.capturedEnd(0), text.size() - q.capturedEnd(0), quote_);
        addFormat(0, q.capturedLength(0), marker_);
        bodyStart = q.capturedEnd(0);

        // An alert marker, in the alert's own colour, as the message will show it.
        static const QRegularExpression alert(QStringLiteral("\\A\\[!(NOTE|TIP|IMPORTANT|WARNING|CAUTION)\\]\\s*\\z"),
                                              QRegularExpression::CaseInsensitiveOption);
        if (const auto a = alert.match(text.mid(bodyStart)); a.hasMatch()) {
            static const QHash<QString, QPair<QColor, QColor>> colours = {
                { "NOTE",      { QColor(0x44, 0x93, 0xf8), QColor(0x09, 0x69, 0xda) } },
                { "TIP",       { QColor(0x3f, 0xb9, 0x50), QColor(0x1a, 0x7f, 0x37) } },
                { "IMPORTANT", { QColor(0xab, 0x7d, 0xf8), QColor(0x82, 0x50, 0xdf) } },
                { "WARNING",   { QColor(0xd2, 0x99, 0x22), QColor(0x9a, 0x67, 0x00) } },
                { "CAUTION",   { QColor(0xf8, 0x51, 0x49), QColor(0xd1, 0x24, 0x2f) } },
            };

            const auto pair = colours.value(a.captured(1).toUpper());
            QTextCharFormat f;
            f.setForeground(dark_ ? pair.first : pair.second);
            f.setFontWeight(QFont::DemiBold);
            addFormat(bodyStart, a.capturedLength(0), f);
            return;
        }
    }

    if (const auto l = listMarker.match(text, bodyStart); l.hasMatch() && l.capturedStart(0) == bodyStart) {
        addFormat(l.capturedStart(0), l.capturedLength(0), marker_);

        if (l.capturedLength(2) > 0 && l.captured(2).contains(QRegularExpression(QStringLiteral("[xX]")))) {
            QTextCharFormat done;
            done.setFontStrikeOut(true);
            addFormat(l.capturedEnd(0), text.size() - l.capturedEnd(0), done);
        }
    }

    // Spans. Each styles its content and dims its delimiters.
    auto span = [&](const QRegularExpression& re, const QTextCharFormat& content, int delimiterLength) {
        for (auto it = re.globalMatch(text, bodyStart); it.hasNext();) {
            const auto m = it.next();
            if (isLiteral(m.capturedStart(0))) continue;

            const int open  = delimiterLength > 0 ? delimiterLength : m.capturedLength(1);
            const int inner = m.capturedLength(2);
            addFormat(m.capturedStart(0) + open, inner, content);
            addFormat(m.capturedStart(0), open, marker_);
            addFormat(m.capturedStart(0) + open + inner, m.capturedLength(0) - open - inner, marker_);
        }
    };

    QTextCharFormat bold;
    bold.setFontWeight(QFont::Bold);
    QTextCharFormat italic;
    italic.setFontItalic(true);
    QTextCharFormat struck;
    struck.setFontStrikeOut(true);

    span(strong, bold, 0);
    span(emphasis, italic, 1);
    span(strike, struck, 2);
    span(spoiler, spoiler_, 2);

    for (auto it = link.globalMatch(text, bodyStart); it.hasNext();) {
        const auto m = it.next();
        if (isLiteral(m.capturedStart(0))) continue;
        addFormat(m.capturedStart(2), m.capturedLength(2), link_);
        addFormat(m.capturedStart(1), 1, marker_);
        addFormat(m.capturedStart(3), m.capturedEnd(5) - m.capturedStart(3), marker_);
    }

    for (auto it = bareUrl.globalMatch(text, bodyStart); it.hasNext();) {
        const auto m = it.next();
        if (!isLiteral(m.capturedStart(0))) addFormat(m.capturedStart(0), m.capturedLength(0), link_);
    }

    // A typed #name likewise, when it is a channel: the longest name that
    // follows the '#', the same rule the message is sent by.
    QStringList channels = channelNames_ ? channelNames_() : QStringList();
    std::sort(channels.begin(), channels.end(), [](const QString& a, const QString& b) { return a.size() > b.size(); });
    auto isNameChar = [](QChar c) { return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'); };

    for (int pos = text.indexOf(QLatin1Char('#'), bodyStart); !channels.isEmpty() && pos >= 0;
         pos = text.indexOf(QLatin1Char('#'), pos + 1)) {
        if (isLiteral(pos) || (pos > 0 && (isNameChar(text[pos - 1]) || text[pos - 1] == QLatin1Char('&')))) continue;

        for (const QString& name : channels) {
            if (name.isEmpty() || text.mid(pos + 1, name.size()).compare(name, Qt::CaseInsensitive) != 0) continue;
            const int end = pos + 1 + int(name.size());
            if (end < text.size() && isNameChar(text[end])) continue;
            addFormat(pos, end - pos, mention_);
            break;
        }
    }

    // A typed @name is marked only if it is someone on the roster, which is
    // exactly when it will be sent as a mention.
    const QStringList names = mentionNames_ ? mentionNames_() : QStringList();
    if (names.isEmpty()) return;

    for (auto it = typedMention.globalMatch(text, bodyStart); it.hasNext();) {
        const auto m = it.next();
        if (isLiteral(m.capturedStart(0))) continue;
        if (names.contains(m.captured(1), Qt::CaseInsensitive))
            addFormat(m.capturedStart(0), m.capturedLength(0), mention_);
    }
}
