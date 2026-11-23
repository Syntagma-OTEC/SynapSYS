#include "DocsView.h"
#include "src/theme/DisplayPrefs.h"

#include "DocsEditor.h"
#include "DocsPageView.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/widgets/CurrentPageStack.h"
#include "src/ui/base/PlainText.h"

#include <QCoreApplication>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {
    /** @brief The pages' column: its usual width, the narrower one, and the view's width it changes at. */
    constexpr int kNavWidth = 210;
    constexpr int kNavNarrowWidth = 150;
    constexpr int kNarrowBelow = 600;

    QString text(const char* key) { return QCoreApplication::translate("DocsView", key); }

    constexpr int kIdRole = Qt::UserRole + 1;

    /** @brief A row's height, and how far in each level of nesting starts. */
    constexpr int kRowHeight = 30;
    constexpr int kLevelIndent = 16;
    constexpr int kTextInset = 8;

    /**
     * @class PageRowDelegate
     * @brief A page's row as the board draws it: lit across its whole width, its title in by its depth.
     *
     * The tree itself indents nothing, so nothing is drawn beside a row but the row.
     */
    class PageRowDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            return QSize(QStyledItemDelegate::sizeHint(option, index).width(), synapsys::theme::DisplayPrefs::textPx(kRowHeight));
        }

        void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            const auto& theme = synapsys::theme::ThemeColors::instance();
            const bool chosen = option.state & QStyle::State_Selected;
            const bool pointed = option.state & QStyle::State_MouseOver;
            auto colour = [&](const char* role, const QColor& fallback) {
                const QColor c = theme.color(QLatin1String(role));
                return c.isValid() ? c : fallback;
            };

            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            if (chosen || pointed) {
                painter->setPen(Qt::NoPen);
                painter->setBrush(colour("hover-surface", option.palette.alternateBase().color()));
                painter->drawRoundedRect(QRectF(option.rect).adjusted(0, 1, 0, -1), 6, 6);
            }

            int depth = 0;
            for (QModelIndex up = index.parent(); up.isValid() && depth < 8; up = up.parent()) ++depth;

            QFont font = option.font;
            if (const QVariant f = index.data(Qt::FontRole); f.isValid()) font = f.value<QFont>();
            painter->setFont(font);
            painter->setPen(chosen ? colour("text-bright", option.palette.text().color())
                          : pointed ? colour("text-primary", option.palette.text().color())
                                    : colour("text-muted", option.palette.text().color()));

            const QRect words = option.rect.adjusted(kTextInset + depth * kLevelIndent, 0, -kTextInset, 0);
            painter->drawText(words, Qt::AlignLeft | Qt::AlignVCenter,
                              QFontMetrics(font).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, words.width()));
            painter->restore();
        }
    };
}

/**
 * @class DocsTree
 * @brief The tree of pages: a drop says where a page was dragged, and the tree waits to be told it moved.
 */
class DocsTree : public QTreeWidget {
public:
    explicit DocsTree(QWidget* parent) : QTreeWidget(parent) {}

    /** @brief Where a page was dropped: its id, its new parent ("0" for the top), its index there without it. */
    std::function<void(const QString&, const QString&, int)> onMove;

protected:
    void dropEvent(QDropEvent* event) override {
        QTreeWidgetItem* moved = currentItem();
        QTreeWidgetItem* target = itemAt(event->position().toPoint());

        // Nothing moves here: the server says where it went, and the tree is drawn again from that.
        event->setDropAction(Qt::IgnoreAction);
        event->accept();
        if (!moved || !onMove) return;

        QTreeWidgetItem* parent = nullptr;
        int index = 0;
        switch (target ? dropIndicatorPosition() : QAbstractItemView::OnViewport) {
            case QAbstractItemView::OnItem:
                parent = target;
                index = target->childCount();
                break;

            case QAbstractItemView::AboveItem:
                parent = target->parent();
                index = parent ? parent->indexOfChild(target) : indexOfTopLevelItem(target);
                break;

            case QAbstractItemView::BelowItem:
                parent = target->parent();
                index = (parent ? parent->indexOfChild(target) : indexOfTopLevelItem(target)) + 1;
                break;

            case QAbstractItemView::OnViewport:
                index = topLevelItemCount();
                break;
        }

        // Counted without the page itself, where it was before the place it goes.
        const int from = moved->parent() == parent
            ? (parent ? parent->indexOfChild(moved) : indexOfTopLevelItem(moved)) : -1;
        if (from >= 0 && from < index) --index;
        if (from == index) return;

        onMove(moved->data(0, kIdRole).toString(), parent ? parent->data(0, kIdRole).toString() : QStringLiteral("0"), index);
    }
};

QSize DocsView::minimumSizeHint() const {
    // Asked for as if the column were narrow already: a window snapped smaller in one step gets all the way there.
    const QSize laidOut = QWidget::minimumSizeHint();
    return QSize(laidOut.width() - nav_->width() + kNavNarrowWidth, laidOut.height());
}

void DocsView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);

    // Narrower only when the page beside it would be left too little room.
    const int width = event->size().width() < kNarrowBelow ? kNavNarrowWidth : kNavWidth;
    if (nav_->width() != width) nav_->setFixedWidth(width);
}

DocsView::DocsView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("docsView"));
    setAttribute(Qt::WA_StyledBackground, true);

    // A panel: with a wallpaper, it lets it through at the chosen opacity.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);

    // The pages, on the inner left.
    auto* nav = new QWidget(this);
    nav->setObjectName(QStringLiteral("docsNav"));
    nav->setAttribute(Qt::WA_StyledBackground, true);
    nav->setFixedWidth(kNavWidth);
    nav_ = nav;

    auto* navColumn = new QVBoxLayout(nav);
    navColumn->setContentsMargins(8, 12, 8, 12);
    navColumn->setSpacing(6);

    tree_ = new DocsTree(nav);
    tree_->setObjectName(QStringLiteral("docsTree"));
    tree_->setHeaderHidden(true);
    tree_->setRootIsDecorated(false);
    tree_->setItemsExpandable(false);
    tree_->setIndentation(0);
    tree_->setItemDelegate(new PageRowDelegate(tree_));
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setDragDropMode(QAbstractItemView::NoDragDrop);
    tree_->setDefaultDropAction(Qt::MoveAction);
    tree_->setTextElideMode(Qt::ElideRight);
    navColumn->addWidget(tree_, 1);

    newPage_ = new QPushButton(text("button.docsNewPage"), nav);
    newPage_->setObjectName(QStringLiteral("docsNewPage"));
    newPage_->setCursor(Qt::PointingHandCursor);
    newPage_->hide();
    navColumn->addWidget(newPage_);
    row->addWidget(nav);

    // The page: read, written, or what stands in for it.
    // As tall as the page it shows: the editor nobody has open asks nothing of the window.
    pages_ = new synapsys::ui::CurrentPageStack(this);
    pages_->setObjectName(QStringLiteral("docsPages"));

    pageScroll_ = new QScrollArea(pages_);
    pageScroll_->setObjectName(QStringLiteral("docsPageScroll"));
    pageScroll_->setWidgetResizable(true);
    pageScroll_->setFrameShape(QFrame::NoFrame);

    // Nothing of its own over the rounded panel behind it.
    pageScroll_->viewport()->setAutoFillBackground(false);
    page_ = new DocsPageView(pageScroll_);
    pageScroll_->setWidget(page_);
    pages_->addWidget(pageScroll_);

    editor_ = new DocsEditor(pages_);
    pages_->addWidget(editor_);

    empty_ = new QWidget(pages_);
    empty_->setObjectName(QStringLiteral("docsEmpty"));
    auto* emptyColumn = new QVBoxLayout(empty_);
    emptyColumn->addStretch(1);

    emptyTitle_ = new QLabel(empty_);
    emptyTitle_->setObjectName(QStringLiteral("docsEmptyTitle"));
    emptyTitle_->setAlignment(Qt::AlignCenter);

    emptyHint_ = new QLabel(empty_);
    emptyHint_->setObjectName(QStringLiteral("docsEmptyHint"));
    emptyHint_->setAlignment(Qt::AlignCenter);
    emptyHint_->setWordWrap(true);

    emptyColumn->addWidget(emptyTitle_);
    emptyColumn->addWidget(emptyHint_);
    emptyColumn->addStretch(2);
    pages_->addWidget(empty_);

    message_ = new QLabel(pages_);
    message_->setObjectName(QStringLiteral("docsEmptyHint"));
    message_->setAlignment(Qt::AlignCenter);
    message_->setWordWrap(true);
    message_->setTextFormat(Qt::PlainText);
    pages_->addWidget(message_);
    row->addWidget(pages_, 1);

    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
        const QString id = item->data(0, kIdRole).toString();
        if (!id.isEmpty()) emit pageActivated(id);
    });

    connect(tree_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        if (QTreeWidgetItem* item = tree_->itemAt(pos))
            emit pageMenuRequested(item->data(0, kIdRole).toString(), tree_->viewport()->mapToGlobal(pos));
    });

    connect(newPage_, &QPushButton::clicked, this, [this] { emit newPageRequested(QStringLiteral("0")); });
    tree_->onMove = [this](const QString& id, const QString& parentId, int index) { emit pageMoved(id, parentId, index); };

    showEmpty(true);
}

void DocsView::setRows(const QVector<Row>& rows) {
    const int scrolled = tree_->verticalScrollBar()->value();
    tree_->clear();

    // Each page under its parent, in order; one whose parent is gone, at the top.
    QHash<QString, QVector<const Row*>> children;
    QHash<QString, bool> known;
    for (const Row& r : rows) known.insert(r.id, true);
    for (const Row& r : rows) children[known.contains(r.parentId) ? r.parentId : QStringLiteral("0")].append(&r);

    for (auto it = children.begin(); it != children.end(); ++it)
        std::sort(it->begin(), it->end(), [](const Row* a, const Row* b) {
            return a->position != b->position ? a->position < b->position : a->id < b->id;
        });

    QTreeWidgetItem* current = nullptr;
    std::function<void(const QString&, QTreeWidgetItem*, int)> add = [&](const QString& parentId, QTreeWidgetItem* under, int depth) {
        if (depth > 8) return;

        for (const Row* r : children.value(parentId)) {
            auto* item = under ? new QTreeWidgetItem(under) : new QTreeWidgetItem(tree_);
            item->setText(0, r->title);
            item->setData(0, kIdRole, r->id);

            // Plain: titles and names are other people's words.
            item->setToolTip(0, synapsys::ui::plainToolTip(r->editingBy.isEmpty() ? r->title
                                                                                  : text("tooltip.docsBeingEdited").arg(r->title, r->editingBy)));

            if (!r->editingBy.isEmpty()) {
                QFont f = tree_->font();
                f.setItalic(true);
                item->setFont(0, f);
            }

            if (r->id == current_) current = item;
            add(r->id, item, depth + 1);
        }
    };
    add(QStringLiteral("0"), nullptr, 0);

    tree_->expandAll();
    if (current) tree_->setCurrentItem(current);
    tree_->verticalScrollBar()->setValue(scrolled);
}

void DocsView::setCurrent(const QString& pageId) {
    current_ = pageId;
    tree_->clearSelection();
    tree_->setCurrentItem(nullptr);

    QTreeWidgetItemIterator it(tree_);
    for (; *it; ++it)
        if ((*it)->data(0, kIdRole).toString() == pageId) {
            tree_->setCurrentItem(*it);
            tree_->scrollToItem(*it);
            break;
        }
}

void DocsView::setCanWrite(bool canWrite) {
    canWrite_ = canWrite;
    newPage_->setVisible(canWrite);
    tree_->setDragDropMode(canWrite ? QAbstractItemView::InternalMove : QAbstractItemView::NoDragDrop);
}

void DocsView::showPage() { pages_->setCurrentWidget(pageScroll_); }

void DocsView::showEditor() { pages_->setCurrentWidget(editor_); }

void DocsView::showEmpty(bool noPages) {
    emptyTitle_->setText(noPages ? text("label.docsNoPages") : text("label.docsPickPage"));
    emptyHint_->setText(noPages ? (canWrite_ ? text("label.docsNoPagesWriter") : text("label.docsNoPagesReader")) : QString());
    emptyHint_->setVisible(!emptyHint_->text().isEmpty());
    pages_->setCurrentWidget(empty_);
}

void DocsView::showLoading() {
    message_->setText(text("label.docsLoading"));
    pages_->setCurrentWidget(message_);
}

void DocsView::showProblem(const QString& why) {
    message_->setText(why);
    pages_->setCurrentWidget(message_);
}

void DocsView::scrollPageTo(int y) {
    pageScroll_->verticalScrollBar()->setValue(std::max(0, y - 8));
}

void DocsView::scrollPageToTop() {
    pageScroll_->verticalScrollBar()->setValue(0);
}
