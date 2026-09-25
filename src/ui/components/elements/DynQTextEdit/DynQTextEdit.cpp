#include "DynQTextEdit.h"
#include "src/ui/components/elements/EmojiPicker/EmojiFont.h"
#include "src/ui/components/elements/EmojiPicker/EmojiShortcodeMap.h"

#include <QTextCursor>
#include <QTextCharFormat>
#include <QRegularExpression>
#include <QApplication>
#include <QPainter>
#include <QSvgRenderer>
#include <QResizeEvent>
#include <QKeyEvent>
#include <QDebug>
#include <QTextBlock>

DynQTextEdit::DynQTextEdit(QWidget* parent)
    : QTextEdit(parent), emojiButton(new QPushButton(this)) {
    setAcceptRichText(false);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setTabChangesFocus(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    emojiButton->setFlat(true);
    emojiButton->setStyleSheet(
        "QPushButton {"
        "    background: transparent;"
        "    border: none;"
        "    padding: 0px;"
        "}"
        "QPushButton:hover {"
        "    background: rgba(100, 100, 100, 30);"
        "    border-radius: 4px;"
        "}"
        "QPushButton:pressed {"
        "    background: rgba(80, 80, 80, 60);"
        "}"
    );

    const int iconSize = 26;
    const int buttonSize = iconSize + 4;

    emojiButton->setFixedSize(buttonSize, buttonSize);
    emojiButton->setIconSize(QSize(iconSize, iconSize));
    emojiButton->setFocusPolicy(Qt::NoFocus);

    QPixmap pixmap(iconSize, iconSize);
    pixmap.fill(Qt::transparent);

    QSvgRenderer renderer(QLatin1String(":/emojiIcon/assets/smile.svg"));
    if (renderer.isValid()) {
        QPainter painter(&pixmap);
        renderer.render(&painter, pixmap.rect());
    } else {
        qWarning() << "Failed to load SVG emoji icon";
    }

    emojiButton->setIcon(QIcon(pixmap));

    connect(emojiButton, &QPushButton::clicked, this, [this] {
        emit emojiButtonClicked(this);
    });

    editBanner = new QLabel(this);
    editBanner->setText(tr("label.editingIndicatorText"));
    editBanner->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    editBanner->setObjectName("editBanner");
    editBanner->hide();

    connect(this, &QTextEdit::textChanged, this, [this] {
        updateGeometry();
        emit geometryAdjusted();
    });

    connect(this, &QTextEdit::textChanged, this, &DynQTextEdit::checkForShortcodeCompletion);

    layoutOverlays();
}

QSize DynQTextEdit::sizeHint() const {
    // The banner is added to every bound, the floor included. Leaving it out of
    // the floor let the text area collapse to a fraction of a line while an edit
    // was in progress, which is the one time the box has the least room anyway.
    const int banner = editing_ ? kEditBannerHeight : 0;
    const int h = document()->size().height() + 12 + banner;
    return QSize(width(), qBound(kCollapsedHeight + banner, h, 300 + banner));
}
void DynQTextEdit::resizeEvent(QResizeEvent* e) {
    QTextEdit::resizeEvent(e);
    layoutOverlays();
}

void DynQTextEdit::layoutOverlays() {
    const int top = editing_ ? kEditBannerHeight : 0;

    // Compared before setting: setViewportMargins relays out the scroll area,
    // and this runs from resizeEvent, so setting it unconditionally recurses.
    const QMargins wanted(0, top, emojiButton->width() + kEmojiGap * 2, 0);
    if (viewportMargins() != wanted)
        setViewportMargins(wanted);

    // Centred in the first line's worth of box, not in the whole of it. At one
    // line those are the same thing, so it sits centred; once the message wraps
    // the band stops growing and the button stays level with the first line
    // instead of drifting down the middle of what is being typed.
    const QRect inner  = contentsRect();
    const int areaTop  = inner.top() + top;
    const int oneLine  = kCollapsedHeight - (height() - inner.height());
    const int band     = qMin(inner.height() - top, oneLine);

    emojiButton->move(inner.right() - emojiButton->width() - kEmojiGap + 1,
                      areaTop + qMax(0, (band - emojiButton->height()) / 2));

    if (editing_)
        editBanner->setGeometry(1, 1, width() - 2, kEditBannerHeight - 1);
}
void DynQTextEdit::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Return && !(e->modifiers() & Qt::ShiftModifier)) {
        emit enterPressed();
        e->accept();
        return;
    }
    if (e->key() == Qt::Key_Escape) {
        emit escapePressed();
        e->accept();
        return;
    }

    // Checked before every character-producing keystroke, not once after an
    // insertion: Qt re-derives the cursor's char format from whatever character
    // is adjacent whenever it moves, so the cursor can inherit an emoji's font
    // through paths other than having just inserted one.
    if (!e->text().isEmpty()) {
        const QTextCharFormat cur = textCursor().charFormat();
        const QStringList families = cur.fontFamilies().toStringList();
        if (families.contains(EmojiFont::familyName())) {
            setCurrentCharFormat(normalCharFormat());
        }
    }

    QTextEdit::keyPressEvent(e);
}

void DynQTextEdit::insertEmojiAt(QTextCursor cursor, const QString &glyph) {
    const QTextCharFormat previousFormat = cursor.charFormat();

    QTextCharFormat emojiFormat = previousFormat;
    emojiFormat.setFontFamilies({EmojiFont::familyName()});
    emojiFormat.setFontPointSize(EmojiFont::scaledPointSize(font(), EmojiFont::defaultScale()));

    cursor.insertText(glyph, emojiFormat);
    setTextCursor(cursor);

    setCurrentCharFormat(previousFormat);
}

void DynQTextEdit::insertEmoji(const QString &glyph) {
    suppressShortcodeCheck = true;
    insertEmojiAt(textCursor(), glyph);
    suppressShortcodeCheck = false;
}

void DynQTextEdit::checkForShortcodeCompletion() {
    if (suppressShortcodeCheck)
        return;

    QTextCursor cursor = textCursor();
    const QString blockText = cursor.block().text();
    const int posInBlock = cursor.positionInBlock();
    const QString prefix = blockText.left(posInBlock);

    static const QRegularExpression shortcodePattern(":([a-zA-Z0-9_+\\-]{2,64}):$");
    const QRegularExpressionMatch match = shortcodePattern.match(prefix);
    if (!match.hasMatch())
        return;

    QString slug = match.captured(1).toLower();
    slug.replace(' ', '_');

    const QHash<QString, QString> map = EmojiShortcodeMap::instance();
    const auto it = map.constFind(slug);
    if (it == map.constEnd())
        return;

    const int matchStart = cursor.block().position() + match.capturedStart(0);
    const int matchEnd = matchStart + match.capturedLength(0);

    QTextCursor replaceCursor(document());
    replaceCursor.setPosition(matchStart);
    replaceCursor.setPosition(matchEnd, QTextCursor::KeepAnchor);

    suppressShortcodeCheck = true;
    replaceCursor.removeSelectedText();
    insertEmojiAt(replaceCursor, it.value());
    suppressShortcodeCheck = false;
}

void DynQTextEdit::setEditingIndicatorVisible(bool visible) {
    editing_ = visible;
    editBanner->setVisible(visible);

    layoutOverlays();
    updateGeometry();
    emit geometryAdjusted();
}

QSize DynQTextEdit::minimumSizeHint() const {
    return sizeHint();
}

QTextCharFormat DynQTextEdit::normalCharFormat() const {
    QTextCharFormat fmt;
    fmt.setFont(font());
    return fmt;
}