#include "DocsEditor.h"
#include "src/theme/Typography.h"

#include "DocsPageView.h"
#include "src/model/Docs.h"
#include "src/ui/components/elements/FlowLayout/FlowRow.h"
#include "src/ui/components/elements/Markdown/MarkdownHighlighter.h"
#include "src/content/DocsText.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QSvgRenderer>
#include <QTextBlock>
#include <QTextCursor>
#include <QVBoxLayout>

namespace docs = synapsys::utils::docs;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("DocsEditor", key); }

    constexpr int kToolIcon = 18;
    // Square: the icon, the stylesheet's 5 px padding and 1 px border around it. The style would add width of its own.
    constexpr int kToolButton = kToolIcon + 2 * (5 + 1);

    /** @brief Round the editor, and in a narrow one, under this width. */
    const QMargins kMargins(30, 22, 30, 16);
    const QMargins kNarrowMargins(12, 12, 12, 12);
    constexpr int kNarrowBelow = 520;

    /** @return One of the tools' icons, in @p colour, sharp at @p ratio. */
    QIcon toolIcon(const QString& name, const QColor& colour, qreal ratio) {
        QPixmap pm(QSize(kToolIcon, kToolIcon) * ratio);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(ratio);

        QSvgRenderer renderer(QStringLiteral(":/icons/assets/icons/docs-tools/") + name + QStringLiteral(".svg"));
        if (renderer.isValid()) {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);
            renderer.render(&p, QRectF(0, 0, kToolIcon, kToolIcon));

            // The files ship their own grey; painted over so the icon follows the theme.
            p.setCompositionMode(QPainter::CompositionMode_SourceIn);
            p.fillRect(QRectF(0, 0, kToolIcon, kToolIcon), colour);
        }
        return QIcon(pm);
    }

    /** @brief A tool: its icon, its name in its tooltip; as small as the icon allows. */
    QPushButton* toolButton(const QString& icon, const QString& tip, QWidget* parent) {
        auto* b = new QPushButton(parent);
        b->setObjectName(QStringLiteral("docsTool"));
        b->setProperty("toolIcon", icon);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        b->setFixedSize(kToolButton, kToolButton);
        b->setIconSize(QSize(kToolIcon, kToolIcon));
        return b;
    }
}

DocsEditor::DocsEditor(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("docsEditor"));

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(kMargins);
    column->setSpacing(10);
    column_ = column;

    title_ = new QLineEdit(this);
    title_->setObjectName(QStringLiteral("docsEditorTitle"));
    title_->setPlaceholderText(text("placeholder.docsTitle"));
    title_->setMaxLength(synapsys::model::docs::kMaxTitleChars);

    title_->setFont(synapsys::theme::textFont(synapsys::theme::Text::Display, title_->font()));
    column->addWidget(title_);

    // Where a new page goes; a page that exists is moved in the tree.
    placeRow_ = new QWidget(this);
    placeRow_->setObjectName(QStringLiteral("docsEditorPlace"));
    auto* place = new QHBoxLayout(placeRow_);
    place->setContentsMargins(0, 0, 0, 0);
    place->setSpacing(8);

    auto* inside = new QLabel(text("label.docsInside"), placeRow_);
    inside->setObjectName(QStringLiteral("docsEditorHint"));

    // As wide as a short page name: a long one is cut off rather than widening the editor.
    parent_ = new QComboBox(placeRow_);
    parent_->setObjectName(QStringLiteral("docsEditorParent"));
    parent_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    parent_->setMinimumContentsLength(12);

    place->addWidget(inside);
    place->addWidget(parent_);
    place->addStretch(1);
    column->addWidget(placeRow_);

    // What is typed most, at a click. Beside Write and Preview, or under them in a narrow editor,
    // where the tools still fit on one line; only narrower still do they take another.
    auto* tools = new QBoxLayout(QBoxLayout::LeftToRight);
    tools->setSpacing(4);
    toolsRow_ = tools;

    auto* toolBox = new FlowRow(this, 4);
    toolBox->setObjectName(QStringLiteral("docsEditorTools"));

    QPushButton* bold = toolButton(QStringLiteral("bold"), text("tooltip.docsBold"), this);
    QPushButton* italic = toolButton(QStringLiteral("italic"), text("tooltip.docsItalic"), this);
    QPushButton* heading = toolButton(QStringLiteral("heading"), text("tooltip.docsHeading"), this);
    QPushButton* code = toolButton(QStringLiteral("code"), text("tooltip.docsCode"), this);
    QPushButton* link = toolButton(QStringLiteral("link"), text("tooltip.docsLink"), this);
    QPushButton* list = toolButton(QStringLiteral("list"), text("tooltip.docsList"), this);
    pageLink_ = toolButton(QStringLiteral("page-link"), text("tooltip.docsPageLink"), this);
    QPushButton* attach = toolButton(QStringLiteral("attach"), text("tooltip.docsAttach"), this);
    tools_ = { bold, italic, heading, code, link, list, pageLink_, attach };
    for (QPushButton* b : std::as_const(tools_)) toolBox->addWidget(b);
    tintTools();
    tools->addWidget(toolBox, 1);

    auto* modeRow = new QHBoxLayout;
    modeRow->setSpacing(4);
    modeRow->addStretch(0);

    write_ = new QPushButton(text("button.docsWrite"), this);
    read_ = new QPushButton(text("button.docsPreview"), this);
    auto* modes = new QButtonGroup(this);
    for (QPushButton* b : { write_, read_ }) {
        b->setObjectName(QStringLiteral("docsMode"));
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        b->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        modes->addButton(b);
        modeRow->addWidget(b);
    }
    write_->setChecked(true);
    tools->addLayout(modeRow);
    column->addLayout(tools);

    pages_ = new QStackedWidget(this);

    body_ = new QPlainTextEdit(this);
    body_->setObjectName(QStringLiteral("docsEditorBody"));
    body_->setPlaceholderText(text("placeholder.docsBody"));
    body_->setTabChangesFocus(false);
    highlighter_ = new MarkdownHighlighter(body_->document());
    tintSyntax();
    pages_->addWidget(body_);

    previewScroll_ = new QScrollArea(this);
    previewScroll_->setObjectName(QStringLiteral("docsPreviewScroll"));
    previewScroll_->setWidgetResizable(true);
    previewScroll_->setFrameShape(QFrame::NoFrame);

    // The frame's rounded box shows through: the viewport paints nothing of its own over its corners.
    previewScroll_->viewport()->setAutoFillBackground(false);
    preview_ = new DocsPageView(previewScroll_);
    previewScroll_->setWidget(preview_);
    pages_->addWidget(previewScroll_);
    column->addWidget(pages_, 1);

    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("docsEditorHint"));
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->hide();
    column->addWidget(status_);

    connect(bold, &QPushButton::clicked, this, [this] { wrap(QStringLiteral("**"), QStringLiteral("**")); });
    connect(italic, &QPushButton::clicked, this, [this] { wrap(QStringLiteral("_"), QStringLiteral("_")); });
    connect(heading, &QPushButton::clicked, this, [this] { prefixLines(QStringLiteral("## ")); });
    connect(list, &QPushButton::clicked, this, [this] { prefixLines(QStringLiteral("- ")); });

    connect(code, &QPushButton::clicked, this, [this] {
        // Several lines are a block; a few words are inline.
        if (body_->textCursor().selectedText().contains(QChar::ParagraphSeparator))
            wrap(QStringLiteral("```\n"), QStringLiteral("\n```"));
        else
            wrap(QStringLiteral("`"), QStringLiteral("`"));
    });

    connect(link, &QPushButton::clicked, this, [this] {
        QTextCursor cursor = body_->textCursor();
        const QString words = cursor.selectedText().isEmpty() ? text("placeholder.docsLinkWords") : cursor.selectedText();
        cursor.insertText(QStringLiteral("[%1](https://)").arg(words));
        // The cursor where the address goes.
        cursor.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor, 1);
        body_->setTextCursor(cursor);
        body_->setFocus();
    });

    connect(pageLink_, &QPushButton::clicked, this, [this] {
        emit pageLinkRequested(pageLink_->mapToGlobal(QPoint(0, pageLink_->height())));
    });

    connect(attach, &QPushButton::clicked, this, &DocsEditor::attachRequested);
    connect(write_, &QPushButton::clicked, this, [this] { showPreview(false); });
    connect(read_, &QPushButton::clicked, this, [this] { showPreview(true); });

    connect(title_, &QLineEdit::textChanged, this, &DocsEditor::changed);
    connect(body_, &QPlainTextEdit::textChanged, this, &DocsEditor::changed);
    connect(parent_, &QComboBox::currentIndexChanged, this, &DocsEditor::changed);
}

void DocsEditor::tintTools() {
    QColor muted = palette().text().color();
    muted.setAlpha(190);
    for (QPushButton* b : std::as_const(tools_))
        b->setIcon(toolIcon(b->property("toolIcon").toString(), muted, devicePixelRatioF()));
}

void DocsEditor::tintSyntax() {
    const QPalette pal = body_->palette();
    highlighter_->setColours(pal.text().color(), pal.highlight().color(), pal.base().color().lightness() < 128);
}

void DocsEditor::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() != QEvent::PaletteChange) return;
    tintTools();
    tintSyntax();
}

void DocsEditor::start(const QString& title, const QString& body, const QStringList& media, bool isNew,
                       const QVector<QPair<QString, QString>>& parents, const QString& parentId) {
    title_->setText(title);
    body_->setPlainText(body);
    media_ = media;
    newIds_.clear();
    startTitle_ = title;
    startBody_ = body;

    // Only a new page is placed here.
    placeRow_->setVisible(isNew);
    parent_->clear();
    parent_->addItem(text("label.docsTopLevel"), QStringLiteral("0"));
    for (const auto& [id, name] : parents) parent_->addItem(name, id);
    parent_->setCurrentIndex(std::max(0, parent_->findData(parentId)));

    write_->setChecked(true);
    showPreview(false);
    setStatus(QString());
    (title.isEmpty() ? static_cast<QWidget*>(title_) : static_cast<QWidget*>(body_))->setFocus();
}

QString DocsEditor::title() const { return title_->text().simplified(); }

QString DocsEditor::body() const { return body_->toPlainText(); }

QString DocsEditor::parentId() const {
    const QString id = parent_->currentData().toString();
    return id.isEmpty() ? QStringLiteral("0") : id;
}

bool DocsEditor::isModified() const {
    return title_->text() != startTitle_ || body_->toPlainText() != startBody_ || !newIds_.isEmpty();
}

void DocsEditor::addMedia(const QStringList& tokens, const QStringList& ids) {
    const QVector<docs::Media> before = docs::mediaOf(media_);
    media_ += tokens;
    newIds_ += ids;

    // Each where the cursor is, in a row of their own, by a key none before them shares.
    QStringList places;
    QVector<docs::Media> known = before;
    for (const docs::Media& m : docs::mediaOf(tokens)) {
        const QString key = docs::keyFor(m.id(), known);
        known.append(m);
        places << docs::placeText(key, QString());
    }

    if (places.isEmpty()) return;

    QTextCursor cursor = body_->textCursor();
    const bool lineStart = cursor.positionInBlock() == 0;
    cursor.insertText((lineStart ? QString() : QStringLiteral("\n\n")) + places.join(QLatin1Char(' ')) + QStringLiteral("\n\n"));
    body_->setTextCursor(cursor);
    body_->setFocus();
}

void DocsEditor::insertText(const QString& words) {
    body_->textCursor().insertText(words);
    body_->setFocus();
}

void DocsEditor::setStatus(const QString& words) {
    status_->setText(words);
    status_->setVisible(!words.isEmpty());
}

void DocsEditor::wrap(const QString& before, const QString& after) {
    QTextCursor cursor = body_->textCursor();
    if (!cursor.hasSelection()) cursor.select(QTextCursor::WordUnderCursor);

    QString selected = cursor.selectedText();
    selected.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    cursor.insertText(before + selected + after);
    if (selected.isEmpty()) cursor.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor, int(after.size()));
    body_->setTextCursor(cursor);
    body_->setFocus();
}

void DocsEditor::prefixLines(const QString& prefix) {
    QTextCursor cursor = body_->textCursor();
    QTextBlock first = body_->document()->findBlock(cursor.selectionStart());
    const QTextBlock last = body_->document()->findBlock(cursor.selectionEnd());

    bool all = true;
    for (QTextBlock b = first; b.isValid(); b = b.next()) {
        if (!b.text().startsWith(prefix)) all = false;
        if (b == last) break;
    }

    // One step to undo, whichever way it went.
    cursor.beginEditBlock();
    for (QTextBlock b = first; b.isValid(); b = b.next()) {
        QTextCursor line(b);
        if (all) {
            line.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, int(prefix.size()));
            line.removeSelectedText();
        } else if (!b.text().startsWith(prefix)) {
            line.insertText(prefix);
        }
        if (b == last) break;
    }
    cursor.endEditBlock();
    body_->setFocus();
}

void DocsEditor::showPreview(bool preview) {
    if (preview) {
        DocsPageView::Content c;
        c.title = title().isEmpty() ? text("placeholder.docsTitle") : title();
        c.body = body();
        c.media = media_;
        preview_->setContent(c);
        pages_->setCurrentWidget(previewScroll_);
    } else {
        pages_->setCurrentWidget(body_);
    }
}

void DocsEditor::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    const bool narrow = width() < kNarrowBelow;
    column_->setContentsMargins(narrow ? kNarrowMargins : kMargins);

    // Write and Preview on a line of their own, the tools under them.
    toolsRow_->setDirection(narrow ? QBoxLayout::BottomToTop : QBoxLayout::LeftToRight);
}
