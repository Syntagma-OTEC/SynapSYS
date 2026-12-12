#include "DynQTextEdit.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/Style.h"
#include "src/ui/base/widgets/BoldSafe.h"
#include "CommandPopup.h"
#include <QStyle>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFrame>
#include "AttachmentTray.h"
#include "src/content/EmojiFont.h"
#include "src/content/EmojiShortcodeMap.h"
#include "src/ui/chat/markdown/MarkdownHighlighter.h"
#include "src/ui/chat/markdown/MessageDocument.h"
#include "src/media/ExpressionCatalog.h"
#include "src/ui/sidebar/ChannelItemDelegate.h"
#include "src/media/AvatarCache.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/rows/PersonRowDelegate.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"

#include <QTextCursor>
#include <QTextCharFormat>
#include <QRegularExpression>
#include <QApplication>
#include <QPainter>
#include <QResizeEvent>
#include <QKeyEvent>
#include <QDebug>
#include <QTextBlock>
#include <QListWidget>
#include <QMimeData>
#include <QBuffer>
#include <QFileInfo>
#include <QImage>
#include <QUrl>

#include <QTextDocument>

#include <algorithm>

namespace {
    /** @brief Marks a # row of the autocomplete: drawn as the channel list draws a channel. */
    constexpr int kChannelRowRole = Qt::UserRole + 2;

    /** @brief The autocomplete's rows as the lists draw them: a member as in the member list, a channel as in the channel list. */
    class MentionRowDelegate : public synapsys::ui::PersonRowDelegate {
    public:
        using PersonRowDelegate::PersonRowDelegate;

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            if (!index.data(kChannelRowRole).toBool()) return PersonRowDelegate::sizeHint(option, index);
            return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(ChannelItemDelegate::kChannelRowHeight));
        }

    protected:
        void paintRow(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            const auto& colors = synapsys::theme::ThemeColors::instance();
            const QColor ink = colors.color(option.state & QStyle::State_Selected ? QStringLiteral("text-bright") : QStringLiteral("text-primary"));
            const QIcon picture = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
            const QString name = index.data(Qt::UserRole).toString(), label = index.data(Qt::UserRole + 1).toString();
            if (index.data(kChannelRowRole).toBool()) {
                const QRect box = option.rect.adjusted(ChannelItemDelegate::kRowInset, 0, -ChannelItemDelegate::kRowInset, 0);
                const int size = ChannelItemDelegate::kChannelGlyphSize;
                QPixmap glyph = picture.pixmap(QSize(size, size), p->device()->devicePixelRatioF());
                // Chosen, the glyph is as bright as the name, as in the channel list.
                if (option.state & QStyle::State_Selected) {
                    QPainter tint(&glyph);
                    tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
                    tint.fillRect(glyph.rect(), ink);
                }
                ChannelItemDelegate::paintChannelRow(p, box, glyph, name, option.font, ink, 0);
                return;
            }
            const QRect at = pictureRect(option.rect);
            p->drawPixmap(at, picture.pixmap(at.size(), p->device()->devicePixelRatioF()));
            paintLines(p, option.rect, at.right() + 11, option.rect.right() - 10 - at.right() - 11, label.isEmpty() ? name : label, option.font, ink,
                       label.isEmpty() ? QString() : name, colors.color(QStringLiteral("text-faint")));
        }
    };

    /** @brief The :name: a picture of the server's emoji stands for, kept on its character. */
    constexpr int kTypedNameProperty = QTextFormat::UserProperty + 20;
}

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

    const int buttonSize = 30;

    emojiButton->setFixedSize(buttonSize, buttonSize);
    emojiButton->setIconSize(QSize(kGlyphSize, kGlyphSize));
    emojiButton->setFocusPolicy(Qt::NoFocus);
    emojiButton->setToolTip(tr("tooltip.emojiPicker"));
    emojiButton->setIcon(glyphIcon(QStringLiteral(":/icons/assets/icons/react.svg")));

    connect(emojiButton, &QPushButton::clicked, this, [this] {
        emit emojiButtonClicked(this);
    });

    attachButton_ = new QToolButton(this);
    attachButton_->setObjectName("attachButton");
    attachButton_->setAutoRaise(true);
    attachButton_->setFocusPolicy(Qt::NoFocus);
    attachButton_->setCursor(Qt::PointingHandCursor);

    // No tooltip: it opens a menu that says what each choice does.
    attachButton_->setAccessibleName(tr("tooltip.attachImage"));
    attachButton_->setFixedSize(buttonSize, buttonSize);
    attachButton_->setIconSize(QSize(kGlyphSize, kGlyphSize));
    attachButton_->setStyleSheet(emojiButton->styleSheet().replace(QLatin1String("QPushButton"), QLatin1String("QToolButton")));
    attachButton_->setIcon(glyphIcon(QStringLiteral(":/icons/assets/icons/attach.svg")));

    connect(attachButton_, &QToolButton::clicked, this, &DynQTextEdit::attachButtonClicked);

    tray_ = new AttachmentTray(this);

    gifButton_ = new QToolButton(this);
    gifButton_->setObjectName("gifButton");
    gifButton_->setAutoRaise(true);
    gifButton_->setFocusPolicy(Qt::NoFocus);
    gifButton_->setCursor(Qt::PointingHandCursor);
    gifButton_->setToolTip(tr("tooltip.gifPicker"));
    gifButton_->setFixedSize(buttonSize + 4, buttonSize);
    gifButton_->setIconSize(QSize(kGlyphSize, kGlyphSize));
    gifButton_->setStyleSheet(attachButton_->styleSheet());
    applyGifIcon();

    connect(gifButton_, &QToolButton::clicked, this, [this] { emit gifButtonClicked(this); });

    // What a conversation takes, before the buttons: fine print, out of the text's way.
    capLine_ = synapsys::ui::plainLabel(new QLabel(this));
    capLine_->setObjectName(QStringLiteral("composerCapLine"));
    capLine_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    capLine_->hide();

    // Names whom a reply goes to: shown as text, never as markup.
    editBanner = synapsys::ui::plainLabel(new QLabel(this));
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
    // Coloured by the theme (QToolButton#bannerClose), like the banner it sits on.
    bannerClose->hide();

    connect(bannerClose, &QToolButton::clicked, this, &DynQTextEdit::bannerDismissed);

    // The link preview card: what the message will show for its link, removable.
    previewBar_ = new QFrame(this);
    previewBar_->setObjectName("linkPreviewBar");
    previewBar_->setAttribute(Qt::WA_StyledBackground, true);

    auto* previewRow = new QHBoxLayout(previewBar_);
    previewRow->setContentsMargins(10, 4, 4, 4);
    previewRow->setSpacing(8);

    previewThumb_ = new QLabel(previewBar_);
    previewThumb_->setFixedSize(kLinkPreviewHeight - 10, kLinkPreviewHeight - 10);
    previewThumb_->setScaledContents(true);

    auto* previewText = new QVBoxLayout;
    previewText->setSpacing(0);

    // What a web page says about itself: shown as text, never as markup.
    previewSite_ = synapsys::ui::plainLabel(new QLabel(previewBar_));
    previewSite_->setObjectName("linkPreviewSite");
    previewTitle_ = synapsys::ui::plainLabel(new QLabel(previewBar_));
    previewTitle_->setObjectName("linkPreviewTitle");

    previewText->addWidget(previewSite_);
    previewText->addWidget(previewTitle_);

    previewClose_ = new QToolButton(previewBar_);
    previewClose_->setObjectName("linkPreviewClose");
    previewClose_->setText(QStringLiteral("\u2715"));
    previewClose_->setToolTip(tr("tooltip.removeLinkPreview"));
    previewClose_->setAutoRaise(true);
    previewClose_->setFocusPolicy(Qt::NoFocus);
    previewClose_->setCursor(Qt::PointingHandCursor);

    previewRow->addWidget(previewThumb_);
    previewRow->addLayout(previewText, 1);
    previewRow->addWidget(previewClose_, 0, Qt::AlignTop);
    previewBar_->hide();
    connect(previewClose_, &QToolButton::clicked, this, &DynQTextEdit::linkPreviewDismissed);

    replyMentionToggle = new synapsys::ui::BoldSafe<QToolButton>(this);
    replyMentionToggle->setObjectName("replyMentionToggle");
    replyMentionToggle->setCheckable(true);
    replyMentionToggle->setChecked(true);
    replyMentionToggle->setAutoRaise(true);
    replyMentionToggle->setFocusPolicy(Qt::NoFocus);
    replyMentionToggle->setCursor(Qt::PointingHandCursor);
    replyMentionToggle->setToolTip(tr("tooltip.replyMention"));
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

    // The server's emoji, shown as they are typed; an animated one moves.
    MessageDocument::registerCustomEmoji(document());
    connect(&synapsys::utils::ExpressionCatalog::instance(), &synapsys::utils::ExpressionCatalog::framesAdvanced,
            viewport(), [this] { if (isVisible()) viewport()->update(); });

    // Both fire for one keystroke; the second finds nothing changed and stops there.
    connect(this, &QTextEdit::textChanged, this, &DynQTextEdit::mentionContextChanged);
    connect(this, &QTextEdit::cursorPositionChanged, this, &DynQTextEdit::mentionContextChanged);

    // Avatars decode off the UI thread; an open list picks them up as they
    // arrive, the picture on its row and nothing else.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString& key) {
        if (!mentionPopup_ || !mentionPopup_->isVisible() || mentionTrigger_ != QLatin1Char('@') || !mentionAvatar_) return;
        for (int row = 0; row < mentionPopup_->count(); ++row) {
            QListWidgetItem* item = mentionPopup_->item(row);
            if (item->data(Qt::UserRole).toString() != key) continue;
            const QPixmap avatar = mentionAvatar_(key);
            if (!avatar.isNull()) item->setIcon(QIcon(avatar));
        }
    });

    layoutOverlays();
}

int DynQTextEdit::oneLineHeight() const {
    QTextDocument line;
    line.setDefaultFont(document()->defaultFont());
    line.setDocumentMargin(document()->documentMargin());
    line.setPlainText(QStringLiteral(" "));
    return std::max(kCollapsedHeight, int(line.size().height()) + kTextPad);
}

QSize DynQTextEdit::sizeHint() const {
    // The banner is added to every bound, the floor included. Leaving it out of
    // the floor let the text area collapse to a fraction of a line while an edit
    // was in progress, which is the one time the box has the least room anyway.
    // No width of its own: it takes what the row leaves it. Its current width here made the row
    // squeeze the side columns to keep it, and kept the window from getting narrower.
    const int banner = overlayHeight();
    const int h = document()->size().height() + kTextPad + banner;
    return QSize(kMinimumWidth, qBound(kCollapsedHeight + banner, h, 300 + banner));
}

void DynQTextEdit::resizeEvent(QResizeEvent* e) {
    QTextEdit::resizeEvent(e);
    layoutOverlays();
    positionMentionPopup();
}

bool DynQTextEdit::trayShown() const {
    return tray_ && !tray_->isEmpty();
}

int DynQTextEdit::overlayHeight() const {
    return (bannerShown() ? kEditBannerHeight : 0) + (trayShown() ? AttachmentTray::kHeight : 0)
         + (previewShown_ ? kLinkPreviewHeight : 0);
}

void DynQTextEdit::setLinkPreview(const QString& site, const QString& title, const QPixmap& thumb) {
    previewSite_->setText(site);
    previewTitleText_ = title;
    previewTitle_->setToolTip(synapsys::ui::plainToolTip(title));
    previewThumb_->setPixmap(thumb);
    previewThumb_->setVisible(!thumb.isNull());

    previewShown_ = true;
    previewBar_->show();
    layoutOverlays();
    updateGeometry();
    emit geometryAdjusted();
}

void DynQTextEdit::clearLinkPreview() {
    if (!previewShown_) return;

    previewShown_ = false;
    previewBar_->hide();
    layoutOverlays();
    updateGeometry();
    emit geometryAdjusted();
}

void DynQTextEdit::layoutOverlays() {
    const int bannerTop = bannerShown() ? kEditBannerHeight : 0;
    const int trayBottom = bannerTop + (trayShown() ? AttachmentTray::kHeight : 0);
    const int top = overlayHeight();
    const int left = attachButton_->isHidden() ? 0 : attachButton_->width() + kEmojiGap * 2;

    // Compared before setting: setViewportMargins relays out the scroll area,
    // and this runs from resizeEvent, so setting it unconditionally recurses.
    const int cap = capLine_->isHidden() ? 0 : capLine_->sizeHint().width() + kEmojiGap * 2;
    const QMargins wanted(left, top, emojiButton->width() + gifButton_->width() + kEmojiGap * 3 + cap, 0);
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

    attachButton_->move(inner.left() + kEmojiGap, areaTop + qMax(0, (band - attachButton_->height()) / 2));
    gifButton_->move(emojiButton->x() - gifButton_->width() - kEmojiGap,
                     areaTop + qMax(0, (band - gifButton_->height()) / 2));

    // The cap line before whichever button comes first, level with them.
    if (!capLine_->isHidden()) {
        const int rightEdge = (gifButton_->isHidden() ? emojiButton->x() : gifButton_->x()) - kEmojiGap * 2;
        const QSize hint = capLine_->sizeHint();
        capLine_->setGeometry(rightEdge - hint.width(), areaTop + qMax(0, (band - hint.height()) / 2), hint.width(), hint.height());
    }

    tray_->setVisible(trayShown());
    if (trayShown()) tray_->setGeometry(1, bannerTop + 1, width() - 2, AttachmentTray::kHeight - 1);

    if (previewShown_) {
        previewBar_->setGeometry(1, trayBottom + 1, width() - 2, kLinkPreviewHeight - 1);
        // Elided to what is left beside the picture and the close button.
        const int room = width() - 2 - 14 - (previewThumb_->isHidden() ? 0 : previewThumb_->width() + 8) - previewClose_->sizeHint().width() - 8;
        previewTitle_->setText(previewTitle_->fontMetrics().elidedText(previewTitleText_, Qt::ElideRight, std::max(40, room)));
    }

    if (bannerShown()) {
        const int closeSize = kEditBannerHeight - 4;
        editBanner->setGeometry(1, 1, width() - 2, kEditBannerHeight - 1);
        bannerClose->setGeometry(width() - closeSize - 4, 2, closeSize, closeSize);
        bannerClose->raise();

        // isHidden, not isVisible: before the window is first shown every child
        // reports itself invisible, and the switch would never be placed.
        if (!replyMentionToggle->isHidden()) {
            const int w = replyMentionToggle->sizeHint().width();
            replyMentionToggle->setGeometry(width() - closeSize - 4 - w - 6, 2, w, closeSize);
            replyMentionToggle->raise();
        }
    }
}

void DynQTextEdit::setTextQuietly(const QString& text) {
    settingQuietly_ = true;
    setPlainText(text);
    showCustomEmoji();

    QTextCursor cursor = textCursor();
    cursor.movePosition(QTextCursor::End);
    setTextCursor(cursor);

    settingQuietly_ = false;
}

void DynQTextEdit::keyPressEvent(QKeyEvent* e) {
    // The "/" list, likewise: Tab or Return picks a command rather than sending a slash.
    if (commandPopup_ && commandPopup_->isVisible()) {
        switch (e->key()) {
            case Qt::Key_Up:
            case Qt::Key_Down:
                commandPopup_->move(e->key() == Qt::Key_Down ? 1 : -1);
                e->accept();
                return;
            case Qt::Key_Tab:
            case Qt::Key_Return:
            case Qt::Key_Enter:
                acceptCommand();
                e->accept();
                return;
            case Qt::Key_Escape:
                commandPopup_->hide();
                e->accept();
                return;
            default:
                break;
        }
    }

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

    // A new paragraph, never Qt's soft break: the message would carry it as U+2028, one line to Markdown.
    if (e->matches(QKeySequence::InsertLineSeparator)) {
        insertPlainText(QStringLiteral("\n"));
        e->accept();
        return;
    }

    if (e->key() == Qt::Key_Escape) {
        emit escapePressed();
        e->accept();
        return;
    }

    if (e->key() == Qt::Key_Up && e->modifiers() == Qt::NoModifier && document()->isEmpty()) {
        emit editLastRequested();
        e->accept();
        return;
    }

    // Checked before every character-producing keystroke: Qt re-derives the cursor's char format from the adjacent
    // character whenever it moves, so the cursor can inherit an emoji's font by paths other than inserting one.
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

void DynQTextEdit::insertCustomEmoji(quint64 id, const QString &name) {
    suppressShortcodeCheck = true;
    insertCustomEmojiAt(textCursor(), id, name);
    suppressShortcodeCheck = false;
}

void DynQTextEdit::insertCustomEmojiAt(QTextCursor cursor, quint64 id, const QString &name) {
    const QTextCharFormat previousFormat = cursor.charFormat();
    QTextCharFormat format = MessageDocument::customEmojiFormat(previousFormat, id, font());
    format.setProperty(kTypedNameProperty, name);
    cursor.insertText(QString(QChar::ObjectReplacementCharacter), format);

    setTextCursor(cursor);
    setCurrentCharFormat(previousFormat);
}

QString DynQTextEdit::typedText() const {
    return textBetween(0, document()->characterCount() - 1);
}

QString DynQTextEdit::textBetween(int from, int to) const {
    QString out;
    for (QTextBlock block = document()->findBlock(from); block.isValid() && block.position() <= to; block = block.next()) {
        // The break between two paragraphs, where it is in the range.
        if (block.position() > from) out += QLatin1Char('\n');

        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            const int start = std::max(from, fragment.position());
            const int end = std::min(to, fragment.position() + fragment.length());
            if (start >= end) continue;
            const QString name = fragment.charFormat().property(kTypedNameProperty).toString();
            if (!name.isEmpty()) {
                // One picture to a character; the same emoji twice in a row is one fragment.
                for (int i = start; i < end; ++i) out += QLatin1Char(':') + name + QLatin1Char(':');
            } else {
                out += fragment.text().mid(start - fragment.position(), end - start);
            }
        }
    }

    out.replace(QChar::Nbsp, QLatin1Char(' '));
    out.replace(QChar::LineSeparator, QLatin1Char('\n'));
    return out;
}

bool DynQTextEdit::inCode(int position) const {
    // As the text is sent: whatever follows an odd number of backticks is code.
    return document()->toPlainText().left(position).count(QLatin1Char('`')) % 2 == 1;
}

void DynQTextEdit::showCustomEmoji() {
    static const QRegularExpression named(QStringLiteral(":([A-Za-z0-9_]{2,32}):"));
    const auto& catalog = synapsys::utils::ExpressionCatalog::instance();
    const QString text = document()->toPlainText();

    QVector<QRegularExpressionMatch> found;
    for (auto it = named.globalMatch(text); it.hasNext();) found.append(it.next());
    if (found.isEmpty()) return;

    const bool wasSuppressed = suppressShortcodeCheck;
    suppressShortcodeCheck = true;
    const QTextCursor kept = textCursor();
    const int keptPosition = kept.position();
    int shift = 0;

    // From the end, so the positions before each stay where they were.
    for (int i = static_cast<int>(found.size()) - 1; i >= 0; --i) {
        const auto& m = found[i];
        const auto e = catalog.emojiNamed(m.captured(1));
        if (!e || inCode(static_cast<int>(m.capturedStart(0)))) continue;
        QTextCursor c(document());
        c.setPosition(static_cast<int>(m.capturedStart(0)));
        c.setPosition(static_cast<int>(m.capturedEnd(0)), QTextCursor::KeepAnchor);

        QTextCharFormat format = MessageDocument::customEmojiFormat(c.charFormat(), e->id, font());
        format.setProperty(kTypedNameProperty, e->name);
        c.insertText(QString(QChar::ObjectReplacementCharacter), format);

        if (m.capturedEnd(0) <= keptPosition) shift += static_cast<int>(m.capturedLength(0)) - 1;
    }

    QTextCursor cursor = textCursor();
    cursor.setPosition(std::max(0, keptPosition - shift));
    setTextCursor(cursor);
    suppressShortcodeCheck = wasSuppressed;
}

void DynQTextEdit::checkForShortcodeCompletion() {
    if (suppressShortcodeCheck)
        return;

    QTextCursor cursor = textCursor();
    const QString blockText = cursor.block().text();
    const int posInBlock = cursor.positionInBlock();
    const QString prefix = blockText.left(posInBlock);

    // The server's own first: a message takes its :name: for the server's
    // emoji before a written one, so it shows here the same way. Not in code.
    static const QRegularExpression customPattern(QStringLiteral(":([A-Za-z0-9_]{2,32}):$"));
    if (const QRegularExpressionMatch custom = customPattern.match(prefix); custom.hasMatch()) {
        const int start = cursor.block().position() + static_cast<int>(custom.capturedStart(0));
        const auto e = synapsys::utils::ExpressionCatalog::instance().emojiNamed(custom.captured(1));
        if (e && !inCode(start)) {
            QTextCursor replaceCursor(document());
            replaceCursor.setPosition(start);
            replaceCursor.setPosition(start + static_cast<int>(custom.capturedLength(0)), QTextCursor::KeepAnchor);
            suppressShortcodeCheck = true;
            insertCustomEmojiAt(replaceCursor, e->id, e->name);
            suppressShortcodeCheck = false;
            return;
        }
    }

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

void DynQTextEdit::setChannelCandidateProvider(std::function<QStringList()> provider) {
    channelCandidates_ = std::move(provider);
    highlighter_->setChannelNames(channelCandidates_);
}

void DynQTextEdit::setMentionAvatarProvider(std::function<QPixmap(const QString&)> provider) {
    mentionAvatar_ = std::move(provider);
}

void DynQTextEdit::setMentionLabelProvider(std::function<QString(const QString&)> provider) {
    mentionLabel_ = std::move(provider);
}

bool DynQTextEdit::focusNextPrevChild(bool next) {
    if (mentionPopup_ && mentionPopup_->isVisible()) return false;
    if (commandPopup_ && commandPopup_->isVisible()) return false;
    return QTextEdit::focusNextPrevChild(next);
}

void DynQTextEdit::refreshAttachmentTray() {
    layoutOverlays();
    updateGeometry();
    emit geometryAdjusted();
}

QWidget* DynQTextEdit::attachButton() const {
    return attachButton_;
}

void DynQTextEdit::setCapLine(const QString& text, bool warn) {
    if (capLine_->property("warn").toBool() != warn) {
        synapsys::ui::setStyleProperty(capLine_, "warn", warn);
    }
    if (capLine_->text() == text && capLine_->isHidden() == text.isEmpty()) return;
    capLine_->setText(text);
    capLine_->setVisible(!text.isEmpty());
    layoutOverlays();
}

QString DynQTextEdit::capLine() const {
    return capLine_->isHidden() ? QString() : capLine_->text();
}

void DynQTextEdit::setGifEnabled(bool enabled) {
    if (gifButton_->isHidden() == !enabled) return;

    gifButton_->setVisible(enabled);
    layoutOverlays();
}

void DynQTextEdit::setAttachmentsEnabled(bool enabled) {
    if (attachButton_->isHidden() == !enabled) return;

    attachButton_->setVisible(enabled);
    layoutOverlays();
}

QIcon DynQTextEdit::glyphIcon(const QString& resource) const {
    // The glyph in the text colour, softened, so it sits with the theme.
    QColor tint = palette().text().color();
    tint.setAlpha(170);
    return QIcon(synapsys::ui::tintedIcon(resource, kGlyphSize, tint, devicePixelRatioF()));
}

void DynQTextEdit::applyGifIcon() {
    // The letters, stroked like the other glyphs beside it.
    gifButton_->setIcon(glyphIcon(QStringLiteral(":/icons/assets/icons/gif.svg")));
}

bool DynQTextEdit::canInsertFromMimeData(const QMimeData* source) const {
    return source->hasImage() || source->hasUrls() || QTextEdit::canInsertFromMimeData(source);
}

void DynQTextEdit::insertFromMimeData(const QMimeData* source) {
    // Files first: a file manager offers its files as text too, and nobody
    // wants their paths pasted into the message.
    if (source->hasUrls()) {
        QStringList paths;
        for (const QUrl& url : source->urls())
            if (url.isLocalFile()) paths << url.toLocalFile();
        if (!paths.isEmpty()) {
            if (!attachButton_->isHidden()) emit filesOffered(paths);
            return;
        }
    }

    if (source->hasImage()) {
        if (attachButton_->isHidden()) return;

        // The file itself when there is one, so nothing is re-encoded on the way.
        for (const char* type : { "image/png", "image/jpeg", "image/webp", "image/gif" }) {
            const QByteArray bytes = source->data(QLatin1String(type));
            if (!bytes.isEmpty()) {
                emit imageDataOffered(bytes, tr("label.pastedImageName") + QLatin1Char('.')
                                                 + QString::fromLatin1(type).section(QLatin1Char('/'), 1));
                return;
            }
        }

        const QImage image = qvariant_cast<QImage>(source->imageData());
        if (image.isNull()) return;

        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        emit imageDataOffered(png, tr("label.pastedImageName") + QStringLiteral(".png"));
        return;
    }

    // Plain text only, the way the composer has always taken it; the
    // server's emoji in it shown as they would be typed.
    if (source->hasText()) {
        insertPlainText(source->text());
        showCustomEmoji();
    }
}

QMimeData* DynQTextEdit::createMimeDataFromSelection() const {
    const QTextCursor cursor = textCursor();
    auto* data = new QMimeData;
    data->setText(textBetween(cursor.selectionStart(), cursor.selectionEnd()));
    return data;
}

void DynQTextEdit::applyHighlighterColours() {
    const QPalette pal = palette();
    highlighter_->setColours(pal.text().color(), pal.highlight().color(), pal.base().color().lightness() < 128);
}

void DynQTextEdit::changeEvent(QEvent* e) {
    QTextEdit::changeEvent(e);
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) {
        applyHighlighterColours();
        if (attachButton_) attachButton_->setIcon(glyphIcon(QStringLiteral(":/icons/assets/icons/attach.svg")));
        if (emojiButton) emojiButton->setIcon(glyphIcon(QStringLiteral(":/icons/assets/icons/react.svg")));
        if (gifButton_) applyGifIcon();
    }
}

void DynQTextEdit::setCommandProvider(std::function<QJsonArray()> provider) {
    commandCandidates_ = std::move(provider);
}

void DynQTextEdit::refreshCommands() {
    if (commandPopup_ && commandPopup_->isVisible()) updateCommandPopup();
    else if (hasFocus()) updateMentionPopup();
}

bool DynQTextEdit::updateCommandPopup() {
    // Only a message that is nothing yet but "/" and the start of a name.
    static const QRegularExpression typed(QStringLiteral("\\A/([a-z0-9_-]{0,32})\\z"));
    const QString text = document()->toPlainText();
    const QRegularExpressionMatch m = commandCandidates_ && hasFocus() && !textCursor().hasSelection()
                                    && textCursor().position() == text.size() ? typed.match(text) : QRegularExpressionMatch();
    if (!m.hasMatch()) {
        if (commandPopup_) commandPopup_->hide();
        return false;
    }

    QJsonArray matches;
    for (const QJsonValue& v : commandCandidates_())
        if (v.toObject().value("name").toString().startsWith(m.captured(1))) matches.append(v);
    if (matches.isEmpty()) {
        if (commandPopup_) commandPopup_->hide();
        return false;
    }

    if (!commandPopup_) {
        commandPopup_ = new CommandPopup(window());
        connect(commandPopup_, &CommandPopup::picked, this, [this](const QString&) { acceptCommand(); });
    }
    commandPopup_->setCommands(matches);

    // Over the composer, as wide as it.
    const QPoint topLeft = mapTo(window(), QPoint(0, 0));
    const int height = commandPopup_->sizeHint().height();
    commandPopup_->setGeometry(topLeft.x(), topLeft.y() - height - 6, width(), height);
    commandPopup_->show();
    commandPopup_->raise();
    return true;
}

void DynQTextEdit::acceptCommand() {
    const QString name = commandPopup_ ? commandPopup_->current() : QString();
    if (commandPopup_) commandPopup_->hide();
    if (name.isEmpty()) return;
    clear();
    emit commandChosen(name);
}

void DynQTextEdit::mentionContextChanged() {
    // What the lists depend on: focus, where the cursor is, what is before it,
    // and how long the text is (a "/" command is offered only at its end).
    const QTextCursor cursor = textCursor();
    const QString key = QStringLiteral("%1|%2|%3|%4|%5")
        .arg(hasFocus() ? 1 : 0).arg(cursor.position()).arg(cursor.hasSelection() ? cursor.anchor() : -1)
        .arg(document()->characterCount()).arg(cursor.block().text().left(cursor.positionInBlock()));
    if (key == lastMentionContext_) return;
    lastMentionContext_ = key;
    updateMentionPopup();
}

void DynQTextEdit::updateMentionPopup() {
    if (!hasFocus()) {
        hideMentionPopup();
        if (commandPopup_) commandPopup_->hide();
        return;
    }
    if (updateCommandPopup()) {
        hideMentionPopup();
        return;
    }

    const QTextCursor cursor = textCursor();
    if (cursor.hasSelection()) { hideMentionPopup(); return; }

    // '@' and a name so far, or '#' and a channel's name so far, which may
    // have spaces in it; either only at the start or after a space.
    const QString before = cursor.block().text().left(cursor.positionInBlock());
    static const QRegularExpression person(QStringLiteral("(?:^|(?<=\\s))@([A-Za-z0-9._-]{0,32})$"));
    static const QRegularExpression channel(QStringLiteral("(?:^|(?<=\\s))#([^#\\n]{0,64})$"));

    QRegularExpressionMatch m;
    QChar trigger;
    QStringList candidates;
    if (mentionCandidates_ && (m = person.match(before)).hasMatch()) {
        trigger = QLatin1Char('@');
        candidates = mentionCandidates_();
    } else if (channelCandidates_ && (m = channel.match(before)).hasMatch()) {
        trigger = QLatin1Char('#');
        candidates = channelCandidates_();
    } else {
        hideMentionPopup();
        return;
    }

    // A member is found by their username, or by any word of the name they are shown by.
    const QString typed = m.captured(1);
    const auto labelOf = [this, trigger](const QString& name) {
        return trigger == QLatin1Char('@') && mentionLabel_ ? mentionLabel_(name) : QString();
    };
    const auto found = [this, &typed](const QString& name, const QString& label) {
        if (name.startsWith(typed, Qt::CaseInsensitive)) return true;
        if (label.isEmpty()) return false;

        // Words are whatever letters and digits stand together; split once per name.
        auto words = labelWords_.constFind(label);
        if (words == labelWords_.constEnd()) {
            static const QRegularExpression between(QStringLiteral("[^\\p{L}\\p{N}]+"));
            if (labelWords_.size() >= kMaxLabelWords) labelWords_.clear();
            words = labelWords_.insert(label, label.split(between, Qt::SkipEmptyParts));
        }
        for (const QString& word : *words)
            if (word.startsWith(typed, Qt::CaseInsensitive)) return true;
        return false;
    };

    // Each candidate's label asked for once, then only the first few put in order.
    struct Match { QString name, label; };
    QVector<Match> matches;
    for (const QString& name : candidates) {
        QString label = labelOf(name);
        if (found(name, label)) matches.append({ name, std::move(label) });
    }
    if (matches.isEmpty()) { hideMentionPopup(); return; }

    // In the order they are read: by the name shown.
    const auto shownFirst = [](const Match& a, const Match& b) {
        return (a.label.isEmpty() ? a.name : a.label).compare(b.label.isEmpty() ? b.name : b.label, Qt::CaseInsensitive) < 0;
    };
    constexpr int kShown = 8;
    const auto shownEnd = matches.size() > kShown ? matches.begin() + kShown : matches.end();
    std::partial_sort(matches.begin(), shownEnd, matches.end(), shownFirst);
    matches.erase(shownEnd, matches.end());

    if (!mentionPopup_) {
        mentionPopup_ = new QListWidget(window());
        mentionPopup_->setObjectName("mentionPopup");
        mentionPopup_->setFocusPolicy(Qt::NoFocus);
        mentionPopup_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        mentionPopup_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        mentionPopup_->setItemDelegate(new MentionRowDelegate(mentionPopup_));
        connect(mentionPopup_, &QListWidget::itemClicked, this, [this] { acceptMention(); });
    }

    const QString previous = mentionPopup_->currentItem() ? mentionPopup_->currentItem()->data(Qt::UserRole).toString() : QString();
    mentionPopup_->clear();

    QStringList names;
    for (const auto& [name, label] : std::as_const(matches)) {
        names << name;
        // The name it is shown by first, then the username a mention writes, quieter.
        auto* item = new QListWidgetItem(label.isEmpty() ? name : label + QStringLiteral("   ") + name, mentionPopup_);
        item->setData(Qt::UserRole, name);
        item->setData(Qt::UserRole + 1, label);
        item->setData(kChannelRowRole, trigger == QLatin1Char('#'));
        const QPixmap picture = mentionAvatar_ ? mentionAvatar_(trigger == QLatin1Char('#') ? QLatin1Char('#') + name : name) : QPixmap();
        if (!picture.isNull()) item->setIcon(QIcon(picture));
    }

    const int keep = names.indexOf(previous);
    mentionPopup_->setCurrentRow(keep >= 0 ? keep : 0);

    // The lookbehind takes no width, so the match starts on the '@' or '#' itself.
    mentionStart_ = cursor.block().position() + m.capturedStart(0);
    mentionTrigger_ = trigger;
    positionMentionPopup();
    mentionPopup_->show();
    mentionPopup_->raise();
}

void DynQTextEdit::positionMentionPopup() {
    if (!mentionPopup_) return;

    const int rowHeight = mentionPopup_->count() > 0 ? mentionPopup_->sizeHintForRow(0) : fontMetrics().height() + 8;
    const int rows = std::max(1, mentionPopup_->count());
    const QSize size(std::clamp(width(), 240, 360), rows * rowHeight + 4);

    const QPoint topLeft = mapTo(window(), QPoint(0, 0));
    mentionPopup_->setGeometry(topLeft.x(), topLeft.y() - size.height() - 2, size.width(), size.height());
}

void DynQTextEdit::acceptMention() {
    if (!mentionPopup_ || !mentionPopup_->currentItem() || mentionStart_ < 0) { hideMentionPopup(); return; }

    const QString name = mentionPopup_->currentItem()->data(Qt::UserRole).toString();
    QTextCursor cursor = textCursor();
    cursor.setPosition(mentionStart_);
    cursor.setPosition(textCursor().position(), QTextCursor::KeepAnchor);
    cursor.insertText(mentionTrigger_ + name + QLatin1Char(' '), normalCharFormat());

    setTextCursor(cursor);
    hideMentionPopup();
}

void DynQTextEdit::hideMentionPopup() {
    mentionStart_ = -1;
    if (mentionPopup_) mentionPopup_->hide();
}

QSize DynQTextEdit::minimumSizeHint() const {
    // Never its own width: that kept the window from ever getting narrower than it was.
    return QSize(kMinimumWidth, sizeHint().height());
}

QTextCharFormat DynQTextEdit::normalCharFormat() const {
    QTextCharFormat fmt;
    fmt.setFont(font());
    return fmt;
}