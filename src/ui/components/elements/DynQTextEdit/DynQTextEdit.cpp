#include "DynQTextEdit.h"
#include "src/ui/components/elements/EmojiPicker/EmojiFont.h"
#include "src/ui/components/elements/EmojiPicker/EmojiShortcodeMap.h"
#include "src/ui/components/elements/Markdown/MarkdownHighlighter.h"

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
#include <QListWidget>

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

    bannerClose = new QToolButton(this);
    bannerClose->setObjectName("bannerClose");
    bannerClose->setText(QStringLiteral("\u2715"));
    bannerClose->setToolTip(tr("tooltip.cancelBanner"));
    bannerClose->setAutoRaise(true);
    bannerClose->setFocusPolicy(Qt::NoFocus);
    bannerClose->setCursor(Qt::PointingHandCursor);
    // The banner sits on the accent colour in every theme, so the cross takes
    // the accent's own foreground rather than the ordinary text colour.
    bannerClose->setStyleSheet(
        "QToolButton { color: palette(highlighted-text); background: transparent; border: none; }"
        "QToolButton:hover { background: rgba(255, 255, 255, 40); border-radius: 3px; }");
    bannerClose->hide();
    connect(bannerClose, &QToolButton::clicked, this, &DynQTextEdit::bannerDismissed);

    replyMentionToggle = new QToolButton(this);
    replyMentionToggle->setObjectName("replyMentionToggle");
    replyMentionToggle->setCheckable(true);
    replyMentionToggle->setChecked(true);
    replyMentionToggle->setAutoRaise(true);
    replyMentionToggle->setFocusPolicy(Qt::NoFocus);
    replyMentionToggle->setCursor(Qt::PointingHandCursor);
    replyMentionToggle->setToolTip(tr("tooltip.replyMention"));
    replyMentionToggle->setStyleSheet(
        "QToolButton { color: palette(highlighted-text); background: transparent; border: none;"
        "              font-weight: bold; padding: 0 4px; }"
        "QToolButton:!checked { color: rgba(255, 255, 255, 140); font-weight: normal; }"
        "QToolButton:hover { background: rgba(255, 255, 255, 40); border-radius: 3px; }");
    replyMentionToggle->hide();
    auto updateToggleText = [this] {
        replyMentionToggle->setText(replyMentionToggle->isChecked() ? tr("label.replyMentionOn")
                                                                    : tr("label.replyMentionOff"));
        layoutOverlays();
    };
    connect(replyMentionToggle, &QToolButton::toggled, this, updateToggleText);
    updateToggleText();

    connect(this, &QTextEdit::textChanged, this, [this] {
        updateGeometry();
        emit geometryAdjusted();
    });

    highlighter_ = new MarkdownHighlighter(document());
    applyHighlighterColours();

    connect(this, &QTextEdit::textChanged, this, &DynQTextEdit::checkForShortcodeCompletion);
    connect(this, &QTextEdit::textChanged, this, &DynQTextEdit::updateMentionPopup);
    connect(this, &QTextEdit::cursorPositionChanged, this, &DynQTextEdit::updateMentionPopup);

    layoutOverlays();
}

QSize DynQTextEdit::sizeHint() const {
    // The banner is added to every bound, the floor included. Leaving it out of
    // the floor let the text area collapse to a fraction of a line while an edit
    // was in progress, which is the one time the box has the least room anyway.
    const int banner = bannerShown() ? kEditBannerHeight : 0;
    const int h = document()->size().height() + 12 + banner;
    return QSize(width(), qBound(kCollapsedHeight + banner, h, 300 + banner));
}
void DynQTextEdit::resizeEvent(QResizeEvent* e) {
    QTextEdit::resizeEvent(e);
    layoutOverlays();
    positionMentionPopup();
}

void DynQTextEdit::layoutOverlays() {
    const int top = bannerShown() ? kEditBannerHeight : 0;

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

    if (bannerShown()) {
        const int closeSize = kEditBannerHeight - 4;
        editBanner->setGeometry(1, 1, width() - 2, kEditBannerHeight - 1);
        bannerClose->setGeometry(width() - closeSize - 4, 2, closeSize, closeSize);
        bannerClose->raise();

        if (replyMentionToggle->isVisible()) {
            const int w = replyMentionToggle->sizeHint().width();
            replyMentionToggle->setGeometry(width() - closeSize - 4 - w - 6, 2, w, closeSize);
            replyMentionToggle->raise();
        }
    }
}
void DynQTextEdit::keyPressEvent(QKeyEvent* e) {
    // While the autocomplete is open it owns the navigation keys, so Return
    // picks a name rather than sending half a message.
    if (mentionPopup_ && mentionPopup_->isVisible()) {
        switch (e->key()) {
            case Qt::Key_Up:
            case Qt::Key_Down: {
                const int step  = e->key() == Qt::Key_Down ? 1 : -1;
                const int count = mentionPopup_->count();
                mentionPopup_->setCurrentRow((mentionPopup_->currentRow() + step + count) % count);
                e->accept();
                return;
            }
            case Qt::Key_Tab:
            case Qt::Key_Return:
            case Qt::Key_Enter:
                acceptMention();
                e->accept();
                return;
            case Qt::Key_Escape:
                hideMentionPopup();
                e->accept();
                return;
            default:
                break;
        }
    }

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
    refreshBanner();
}

void DynQTextEdit::setReplyIndicator(const QString& author, bool offerMention) {
    replyAuthor_ = author;
    replyMentionOffered_ = !author.isEmpty() && offerMention;
    replyMentionToggle->setChecked(true);
    refreshBanner();
}

bool DynQTextEdit::replyMentionEnabled() const {
    return replyMentionOffered_ && replyMentionToggle->isChecked();
}

void DynQTextEdit::refreshBanner() {
    // An edit and a reply never overlap: starting one ends the other.
    editBanner->setText(editing_ ? tr("label.editingIndicatorText")
                                 : tr("label.replyingTo").arg(replyAuthor_));
    editBanner->setVisible(bannerShown());
    bannerClose->setVisible(bannerShown());
    replyMentionToggle->setVisible(!editing_ && replyMentionOffered_);

    layoutOverlays();
    updateGeometry();
    emit geometryAdjusted();
}

void DynQTextEdit::setMentionCandidateProvider(std::function<QStringList()> provider) {
    mentionCandidates_ = std::move(provider);
    highlighter_->setMentionNames(mentionCandidates_);
}

void DynQTextEdit::applyHighlighterColours() {
    const QPalette pal = palette();
    highlighter_->setColours(pal.text().color(), pal.highlight().color(), pal.base().color().lightness() < 128);
}

void DynQTextEdit::changeEvent(QEvent* e) {
    QTextEdit::changeEvent(e);
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange)
        applyHighlighterColours();
}

void DynQTextEdit::updateMentionPopup() {
    if (!mentionCandidates_ || !hasFocus()) { hideMentionPopup(); return; }

    const QTextCursor cursor = textCursor();
    if (cursor.hasSelection()) { hideMentionPopup(); return; }

    const QString before = cursor.block().text().left(cursor.positionInBlock());
    static const QRegularExpression partial(QStringLiteral("(?:^|(?<=\\s))@([A-Za-z0-9._-]{0,32})$"));
    const QRegularExpressionMatch m = partial.match(before);
    if (!m.hasMatch()) { hideMentionPopup(); return; }

    const QString typed = m.captured(1);
    QStringList matches;
    for (const QString& name : mentionCandidates_())
        if (name.startsWith(typed, Qt::CaseInsensitive)) matches << name;
    if (matches.isEmpty()) { hideMentionPopup(); return; }

    matches.sort(Qt::CaseInsensitive);
    if (matches.size() > 8) matches = matches.mid(0, 8);

    if (!mentionPopup_) {
        mentionPopup_ = new QListWidget(window());
        mentionPopup_->setObjectName("mentionPopup");
        mentionPopup_->setFocusPolicy(Qt::NoFocus);
        mentionPopup_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        mentionPopup_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        connect(mentionPopup_, &QListWidget::itemClicked, this, [this] { acceptMention(); });
    }

    const QString previous = mentionPopup_->currentItem() ? mentionPopup_->currentItem()->text() : QString();
    mentionPopup_->clear();
    mentionPopup_->addItems(matches);
    const int keep = matches.indexOf(previous);
    mentionPopup_->setCurrentRow(keep >= 0 ? keep : 0);

    // The lookbehind takes no width, so the match starts on the '@' itself.
    mentionStart_ = cursor.block().position() + m.capturedStart(0);
    positionMentionPopup();
    mentionPopup_->show();
    mentionPopup_->raise();
}

void DynQTextEdit::positionMentionPopup() {
    if (!mentionPopup_) return;
    const int rowHeight = mentionPopup_->count() > 0 ? mentionPopup_->sizeHintForRow(0) : fontMetrics().height() + 8;
    const int rows = std::max(1, mentionPopup_->count());
    const QSize size(240, rows * rowHeight + 4);
    const QPoint topLeft = mapTo(window(), QPoint(0, 0));
    mentionPopup_->setGeometry(topLeft.x(), topLeft.y() - size.height() - 2, size.width(), size.height());
}

void DynQTextEdit::acceptMention() {
    if (!mentionPopup_ || !mentionPopup_->currentItem() || mentionStart_ < 0) { hideMentionPopup(); return; }

    const QString name = mentionPopup_->currentItem()->text();
    QTextCursor cursor = textCursor();
    cursor.setPosition(mentionStart_);
    cursor.setPosition(textCursor().position(), QTextCursor::KeepAnchor);
    cursor.insertText(QLatin1Char('@') + name + QLatin1Char(' '), normalCharFormat());
    setTextCursor(cursor);
    hideMentionPopup();
}

void DynQTextEdit::hideMentionPopup() {
    mentionStart_ = -1;
    if (mentionPopup_) mentionPopup_->hide();
}

QSize DynQTextEdit::minimumSizeHint() const {
    return sizeHint();
}

QTextCharFormat DynQTextEdit::normalCharFormat() const {
    QTextCharFormat fmt;
    fmt.setFont(font());
    return fmt;
}