#include "EmojiTextUtils.h"
#include "EmojiFont.h"

#include <QTextCharFormat>
#include <QTextOption>
#include <cmath>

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

QSize EmojiTextUtils::layoutText(QTextLayout &layout, const QString &text,
                                  const QFont &baseFont, int width, qreal scale, qreal overridePointSize,
                                  const QVector<QTextLayout::FormatRange> &extraFormats) {
    layout.setText(text);
    layout.setFont(baseFont);
    layout.setFormats(emojiFormatRanges(text, baseFont, scale, overridePointSize) + extraFormats);

    QTextOption opt;
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    opt.setAlignment(Qt::AlignLeft | Qt::AlignTop);
    layout.setTextOption(opt);

    qreal height = 0;

    layout.beginLayout();
    while (true) {
        QTextLine line = layout.createLine();
        if (!line.isValid())
            break;
        line.setLineWidth(width);
        line.setPosition(QPointF(0, height));
        height += line.height();
    }
    layout.endLayout();

    return QSize(width, static_cast<int>(std::ceil(height)));
}