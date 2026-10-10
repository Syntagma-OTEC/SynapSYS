#include "ReflexValueEdit.h"

#include <QAbstractTextDocumentLayout>
#include <QMimeData>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QTextImageFormat>
#include <QUrl>

namespace rx = synapsys::ui::reflexes;

namespace {
    /** @brief A value's chip is an image named after the value. */
    const QString kChipScheme = QStringLiteral("reflexvalue:");

    /** @brief What the clipboard carries between two message boxes: the template, values whole. */
    const QString kTemplateMime = QStringLiteral("application/x-synapsys-reflex-template");

    /** @return Literal words written as a template: braces doubled. */
    QString escaped(const QString& words) {
        QString out = words;
        out.replace(QLatin1Char('{'), QStringLiteral("{{"));
        out.replace(QLatin1Char('}'), QStringLiteral("}}"));
        return out;
    }
}

ReflexValueEdit::ReflexValueEdit(QWidget* parent) : QTextEdit(parent) {
    setObjectName(QStringLiteral("reflexText"));
    setAcceptRichText(false);
    setTabChangesFocus(true);
    setLineWrapMode(QTextEdit::WidgetWidth);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(document(), &QTextDocument::contentsChanged, this, &ReflexValueEdit::fitHeight);
    fitHeight();
}

QTextCharFormat ReflexValueEdit::wordsFormat() const {
    QTextCharFormat words;
    words.setFont(font());
    return words;
}

void ReflexValueEdit::spaceLines() {
    // A fixed height, the text's and as much again as a chip needs; a new line keeps the one before's.
    QTextBlockFormat spaced;
    spaced.setLineHeight(fontMetrics().height() + 7, QTextBlockFormat::FixedHeight);
    QTextCursor all(document());
    all.select(QTextCursor::Document);
    all.mergeBlockFormat(spaced);
}

void ReflexValueEdit::setTemplate(const QString& text) {
    clear();
    spaceLines();
    setCurrentCharFormat(wordsFormat());
    insertTemplate(text);
    document()->clearUndoRedoStacks();
    moveCursor(QTextCursor::End);
}

void ReflexValueEdit::insertTemplate(const QString& text) {
    QTextCursor cursor = textCursor();

    // Words up to a value, the value as its chip, and on; doubled braces are braces.
    QString words;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if ((c == QLatin1Char('{') || c == QLatin1Char('}')) && i + 1 < text.size() && text.at(i + 1) == c) {
            words += c;
            ++i;
            continue;
        }
        const int close = c == QLatin1Char('{') ? text.indexOf(QLatin1Char('}'), i + 1) : -1;
        if (close < 0) {
            words += c;
            continue;
        }
        cursor.insertText(words, wordsFormat());
        words.clear();
        setTextCursor(cursor);
        insertValue(text.mid(i + 1, close - i - 1));
        cursor = textCursor();
        i = close;
    }
    cursor.insertText(words, wordsFormat());
    setTextCursor(cursor);
    setCurrentCharFormat(wordsFormat());
}

void ReflexValueEdit::insertValue(const QString& key) {
    // The chip is drawn once per value and kept with the document.
    const QString name = kChipScheme + key;
    const qreal ratio = devicePixelRatioF();
    chipFont_ = font();
    const QPixmap chip = rx::valueChip(rx::valueLabel(key, names_), font(), ratio, true);
    document()->addResource(QTextDocument::ImageResource, QUrl(name), chip);

    QTextImageFormat image;
    image.setName(name);
    image.setWidth(chip.width() / ratio);
    image.setHeight(chip.height() / ratio);
    image.setVerticalAlignment(QTextCharFormat::AlignMiddle);
    image.setFont(font());   // the layout places it by this font's x-height, as the chip was drawn for

    // What is typed next is words again, in the box's font, not more of the chip's format.
    QTextCursor cursor = textCursor();
    cursor.insertImage(image);
    setTextCursor(cursor);
    setCurrentCharFormat(wordsFormat());
}

QString ReflexValueEdit::templateOf(const QTextCursor& range) const {
    QString out;
    const int from = range.selectionStart(), to = range.selectionEnd();
    for (QTextBlock block = document()->findBlock(from); block.isValid() && block.position() <= to; block = block.next()) {
        if (block.position() > from && !out.isEmpty()) out += QLatin1Char('\n');
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            const int start = std::max(from, fragment.position());
            const int end = std::min(to, fragment.position() + fragment.length());
            if (start >= end) continue;

            const QString piece = fragment.text().mid(start - fragment.position(), end - start);
            const QTextCharFormat format = fragment.charFormat();
            if (format.isImageFormat() && format.toImageFormat().name().startsWith(kChipScheme)) {
                // One character per chip: as many values as characters.
                const QString key = format.toImageFormat().name().mid(kChipScheme.size());
                for (int n = 0; n < piece.size(); ++n) out += QLatin1Char('{') + key + QLatin1Char('}');
                continue;
            }
            out += escaped(QString(piece).remove(QChar::ObjectReplacementCharacter));
        }
    }
    return out;
}

QString ReflexValueEdit::templateText() const {
    QTextCursor all(document());
    all.select(QTextCursor::Document);
    return templateOf(all);
}

QMimeData* ReflexValueEdit::createMimeDataFromSelection() const {
    // Plain words for anywhere else, and the template for another message box.
    auto* data = new QMimeData;
    data->setText(textCursor().selection().toPlainText().remove(QChar::ObjectReplacementCharacter));
    data->setData(kTemplateMime, templateOf(textCursor()).toUtf8());
    return data;
}

bool ReflexValueEdit::canInsertFromMimeData(const QMimeData* source) const {
    return source->hasFormat(kTemplateMime) || source->hasText();
}

void ReflexValueEdit::insertFromMimeData(const QMimeData* source) {
    // From another message box, values come along as values; from anywhere else, words are words.
    if (source->hasFormat(kTemplateMime)) {
        insertTemplate(QString::fromUtf8(source->data(kTemplateMime)));
        return;
    }
    textCursor().insertText(source->text(), wordsFormat());
}

void ReflexValueEdit::changeEvent(QEvent* event) {
    QTextEdit::changeEvent(event);

    // The style sheet sets the font once the box is shown: its chips follow it, the template unchanged.
    if (event->type() == QEvent::FontChange && font() != chipFont_ && !document()->isEmpty()) {
        const QString kept = templateText();
        const bool modified = document()->isModified();
        setTemplate(kept);
        document()->setModified(modified);
    }
}

void ReflexValueEdit::resizeEvent(QResizeEvent* event) {
    QTextEdit::resizeEvent(event);
    // Its lines rewrap at the new width, and its height follows them.
    fitHeight();
}

void ReflexValueEdit::focusInEvent(QFocusEvent* event) {
    QTextEdit::focusInEvent(event);
    emit focused();
}

QSize ReflexValueEdit::sizeHint() const {
    return { 300, height() };
}

void ReflexValueEdit::fitHeight() {
    // Three lines at least, eight at most; past that it scrolls.
    const int line = fontMetrics().lineSpacing();
    const int content = static_cast<int>(document()->documentLayout()->documentSize().height());
    const int margins = contentsMargins().top() + contentsMargins().bottom() + 2 * static_cast<int>(document()->documentMargin());
    setFixedHeight(std::clamp(content + margins, 3 * line + margins, 8 * line + margins));
}
