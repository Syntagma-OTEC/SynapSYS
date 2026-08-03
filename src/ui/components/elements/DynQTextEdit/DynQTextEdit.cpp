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
    setViewportMargins(0, 0, 0, 0);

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
}

QSize DynQTextEdit::sizeHint() const {
    int h = document()->size().height() + 12;
    if (editBanner->isVisible())
        h += kEditBannerHeight;
    return QSize(width(), qBound(48, h, 300 + (editBanner->isVisible() ? kEditBannerHeight : 0)));
}
void DynQTextEdit::resizeEvent(QResizeEvent* e) {
    QTextEdit::resizeEvent(e);

    constexpr int offsetFromEdge = 0;

    int x = viewport()->geometry().right() - emojiButton->width() - offsetFromEdge;
    int y = editBanner->isVisible()
        ? kEditBannerHeight + (height() - kEditBannerHeight - emojiButton->height()) / 2
        : (height() - emojiButton->height()) / 2;

    emojiButton->move(x, y);

    if (editBanner->isVisible())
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

    // Qt continuously re-derives the cursor's "current" char format from
    // whatever character is adjacent to it any time the cursor moves, not
    // just once after an insertion. That means the cursor can end up
    // sitting next to an emoji glyph (and inherit its font/size) through
    // paths other than "just inserted an emoji" — e.g. type a space, delete
    // it, type a space again: the delete leaves the cursor immediately
    // after the emoji, and the next keystroke silently inherits its
    // format. Checking once after insertEmojiAt() doesn't cover this, so
    // instead check right before every character-producing keystroke.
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

    const QHash<QString, QString> &map = EmojiShortcodeMap::instance();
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
    if (visible) {
        setViewportMargins(0, kEditBannerHeight, 0, 0);
        editBanner->setGeometry(1, 1, width() - 2, kEditBannerHeight - 1);
        editBanner->show();
    } else {
        setViewportMargins(0, 0, 0, 0);
        editBanner->hide();
    }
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