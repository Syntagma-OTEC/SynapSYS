#include "EmojiTextUtils.h"
#include "EmojiFont.h"

#include <QTextCharFormat>

namespace {

bool isEmojiCodepoint(uint cp) {
    return (cp >= 0x1F300 && cp <= 0x1FAFF) ||
           (cp >= 0x2600 && cp <= 0x27BF)   ||
           (cp >= 0x1F1E6 && cp <= 0x1F1FF) || // regional indicators (flags)
           (cp >= 0x1F3FB && cp <= 0x1F3FF) || // skin tone modifiers
           cp == 0x200D || cp == 0xFE0F;       // ZWJ, variation selector-16
}

} // namespace

QVector<QTextLayout::FormatRange> EmojiTextUtils::emojiFormatRanges(
    const QString &text, const QFont &baseFont, qreal scale, qreal overridePointSize) {
    QVector<QTextLayout::FormatRange> ranges;

    QFont emojiFont(EmojiFont::familyName());
    const qreal pointSize = (overridePointSize > 0)
       ? overridePointSize
       : EmojiFont::scaledPointSize(baseFont, scale);
    emojiFont.setPointSizeF(pointSize);

    QTextCharFormat emojiFormat;
    emojiFormat.setFont(emojiFont);

    int runStart = -1;

    auto flush = [&](int endIndex) {
        if (runStart < 0)
            return;

        QTextLayout::FormatRange fr;
        fr.start = runStart;
        fr.length = endIndex - runStart;
        fr.format = emojiFormat;
        ranges.append(fr);
        runStart = -1;
    };

    int i = 0;
    while (i < text.size()) {
        uint cp;
        int advance = 1;

        if (text.at(i).isHighSurrogate() && i + 1 < text.size() &&
            text.at(i + 1).isLowSurrogate()) {
            cp = QChar::surrogateToUcs4(text.at(i), text.at(i + 1));
            advance = 2;
        } else {
            cp = text.at(i).unicode();
        }

        if (isEmojiCodepoint(cp)) {
            if (runStart < 0)
                runStart = i;
        } else {
            flush(i);
        }
        i += advance;
    }
    flush(i);

    return ranges;
}
