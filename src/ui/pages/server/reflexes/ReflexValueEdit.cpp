#include "ReflexValueEdit.h"

#include <QAbstractTextDocumentLayout>
#include <algorithm>
#include <QContextMenuEvent>
#include <QInputDialog>
#include <QMenu>
#include <QRegularExpression>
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

int ReflexValueEdit::chipAt(const QPoint& pos, QString* key) const {
    // The character the pointer is on: a chip is one character, read at its start.
    const QTextCursor at = cursorForPosition(pos);
    for (int p : { at.position(), at.position() - 1 }) {
        if (p < 0) continue;
        QTextCursor c(document());
        c.setPosition(p);
        c.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
        const QTextCharFormat format = c.charFormat();
        if (!format.isImageFormat() || !format.toImageFormat().name().startsWith(kChipScheme)) continue;

        // Only on the chip itself, not on words beside it.
        QTextCursor from(document()), to(document());
        from.setPosition(p);
        to.setPosition(p + 1);
        const int left = cursorRect(from).left(), right = cursorRect(to).left();
        if (pos.x() < std::min(left, right) - 1 || pos.x() > std::max(left, right) + 1) continue;
        if (key) *key = format.toImageFormat().name().mid(kChipScheme.size());
        return p;
    }
    return -1;
}

void ReflexValueEdit::contextMenuEvent(QContextMenuEvent* event) {
    QString key;
    const int at = chipAt(event->pos(), &key);
    if (at < 0 || key.startsWith(QLatin1String("channel:"))) {
        QTextEdit::contextMenuEvent(event);
        return;
    }

    // The value as it is, or in one of its formats; the chip says which.
    const QString current = key.contains(QLatin1Char('|')) ? key.section(QLatin1Char('|'), 1) : QString();

    // On the heap and shown without waiting: a menu or dialog on the stack under a widget the editor can lose
    // (the connection drops and the pop-up closes) would be deleted by its parent while it is still running.
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addSection(rx::text("menu.showValueAs"));
    const auto add = [&](const char* label, const QString& format) {
        QAction* a = menu->addAction(rx::text(label));
        a->setCheckable(true);
        a->setChecked(format == current || (format == QLatin1String("plural:") && current.startsWith(QLatin1String("plural:"))));
        a->setData(format);
    };
    add("format.asIs", QString());
    add("format.upper", QStringLiteral("upper"));
    add("format.lower", QStringLiteral("lower"));
    add("format.thousands", QStringLiteral("thousands"));
    add("format.ordinal", QStringLiteral("ordinal"));
    add("format.plural", QStringLiteral("plural:"));

    connect(menu, &QMenu::triggered, this, [this, at, key, current](QAction* picked) {
        const QString format = picked->data().toString();

        // A count names what it counts: one word for one, another for more.
        if (format != QLatin1String("plural:")) {
            applyFormat(at, key, format);
            return;
        }

        const QString was = current.startsWith(QLatin1String("plural:")) ? current.mid(7).replace(QLatin1Char(':'), QLatin1Char('/')) : QString();
        auto* ask = new QInputDialog(this);
        ask->setAttribute(Qt::WA_DeleteOnClose);
        ask->setWindowTitle(rx::text("dialog.plural.title"));
        ask->setLabelText(rx::text("dialog.plural.label"));
        ask->setTextValue(was);
        connect(ask, &QInputDialog::textValueSelected, this, [this, at, key](const QString& typed) {
            static const QRegularExpression word(QStringLiteral("\\A[A-Za-z0-9 ]{1,20}\\z"));
            const QStringList pair = typed.trimmed().split(QLatin1Char('/'));
            if (pair.size() != 2 || !word.match(pair[0].trimmed()).hasMatch() || !word.match(pair[1].trimmed()).hasMatch()) return;
            applyFormat(at, key, QStringLiteral("plural:%1:%2").arg(pair[0].trimmed(), pair[1].trimmed()));
        });
        ask->open();
    });
    menu->popup(event->globalPos());
}

void ReflexValueEdit::applyFormat(int at, const QString& key, const QString& format) {
    // The chip is taken out and put back in its new form, if it is still where the menu found it.
    QTextCursor chip(document());
    chip.setPosition(std::clamp(at, 0, std::max(0, document()->characterCount() - 1)));
    chip.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
    const QTextCharFormat shown = chip.charFormat();
    if (!shown.isImageFormat() || shown.toImageFormat().name() != kChipScheme + key) return;

    const QString value = key.section(QLatin1Char('|'), 0, 0);
    chip.removeSelectedText();
    setTextCursor(chip);
    insertValue(format.isEmpty() ? value : value + QLatin1Char('|') + format);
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
