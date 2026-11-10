/**
 * @file PersonalList.cpp
 * @brief Implementation of PersonalList.h.
 * @author SashexSRB
 */

#include "PersonalList.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/ChosenRow.h"
#include "src/ui/Icons.h"
#include "src/ui/Menu.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

namespace {

    /** @brief A notebook's row, as the board draws it: 32 px, its icon, its name, its count at the end. */
    constexpr int kRowHeight = 32;
    constexpr int kGlyph = 16;
    constexpr int kInset = 8;

    /**
     * @class NotebookDelegate
     * @brief Paints a notebook's row: the chosen one marked as the channel list marks its channel.
     */
    class NotebookDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
            return QSize(option.rect.width(), std::max(kRowHeight, option.fontMetrics.height() + 12));
        }

        void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            const auto& theme = synapsys::theme::ThemeColors::instance();
            const bool chosen = option.state & QStyle::State_Selected;
            const bool pointed = option.state & QStyle::State_MouseOver;
            const QRect r = option.rect.adjusted(2, 1, -2, -1);

            p->save();
            p->setRenderHint(QPainter::Antialiasing, true);
            if (chosen) synapsys::ui::paintChosenRow(p, QRectF(r));
            else if (pointed) {
                p->setPen(Qt::NoPen);
                p->setBrush(theme.color(QStringLiteral("hover-surface")));
                p->drawRoundedRect(QRectF(r), 6, 6);
            }

            const QColor ink = theme.color(chosen ? QStringLiteral("text-bright") : pointed ? QStringLiteral("text-primary")
                                                                                           : QStringLiteral("text-muted"));
            const QRect glyph(r.left() + kInset, r.center().y() - kGlyph / 2 + 1, kGlyph, kGlyph);
            p->drawPixmap(glyph, synapsys::ui::iconPixmap(u"notebook", kGlyph, ink, p->device()->devicePixelRatioF()));

            // The count first, so the name gives way to it.
            QFont meta = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, option.font);
            const QString count = QString::number(index.data(PersonalList::CountRole).toInt());
            const int countWidth = QFontMetrics(meta).horizontalAdvance(count);
            p->setFont(meta);
            p->setPen(theme.color(QStringLiteral("text-faint")));
            const QRect countRect(r.right() - kInset - countWidth, r.top(), countWidth, r.height());
            p->drawText(countRect, Qt::AlignVCenter | Qt::AlignRight, count);

            p->setFont(option.font);
            p->setPen(ink);
            const QRect name(glyph.right() + 8, r.top(), std::max(0, countRect.left() - 8 - glyph.right() - 8), r.height());
            p->drawText(name, Qt::AlignVCenter | Qt::AlignLeft,
                        option.fontMetrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, name.width()));
            p->restore();
        }
    };
}

PersonalList::PersonalList(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("personalList"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 4, 8, 8);
    v->setSpacing(2);

    // NOTEBOOKS, and the way to make one.
    auto* head = new QHBoxLayout;
    head->setContentsMargins(4, 8, 0, 2);
    head->setSpacing(4);
    heading_ = new QLabel(this);
    heading_->setObjectName(QStringLiteral("personalHeading"));
    add_ = new QToolButton(this);
    add_->setObjectName(QStringLiteral("personalAdd"));
    add_->setIcon(synapsys::ui::themedIcon(u"plus"));
    add_->setIconSize(QSize(14, 14));
    add_->setAutoRaise(true);
    add_->setCursor(Qt::PointingHandCursor);
    head->addWidget(heading_, 1);
    head->addWidget(add_);
    v->addLayout(head);

    model_ = new QStandardItemModel(this);
    view_ = new QTreeView(this);
    view_->setObjectName(QStringLiteral("personalNotebooks"));
    view_->setModel(model_);
    view_->setHeaderHidden(true);
    view_->setRootIsDecorated(false);
    view_->setIndentation(0);
    view_->setUniformRowHeights(true);
    view_->setMouseTracking(true);
    view_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view_->setSelectionMode(QAbstractItemView::SingleSelection);
    view_->setContextMenuPolicy(Qt::CustomContextMenu);
    view_->setProperty("chosenMark", true);
    view_->setItemDelegate(new NotebookDelegate(view_));
    v->addWidget(view_, 1);

    empty_ = new QLabel(this);
    empty_->setObjectName(QStringLiteral("personalEmpty"));
    empty_->setWordWrap(true);
    empty_->setContentsMargins(4, 0, 4, 0);
    v->addWidget(empty_);
    v->addStretch(0);

    // What every note on this tab is: here only.
    auto* foot = new QWidget(this);
    foot->setObjectName(QStringLiteral("personalFoot"));
    auto* footRow = new QHBoxLayout(foot);
    footRow->setContentsMargins(6, 10, 6, 2);
    footRow->setSpacing(8);
    auto* lock = new QLabel(foot);
    lock->setPixmap(synapsys::ui::iconPixmap(u"lock", 14, synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")),
                                            devicePixelRatioF()));
    lock->setAlignment(Qt::AlignTop);
    note_ = new QLabel(foot);
    note_->setObjectName(QStringLiteral("personalNote"));
    note_->setWordWrap(true);
    footRow->addWidget(lock, 0, Qt::AlignTop);
    footRow->addWidget(note_, 1);
    v->addWidget(foot);

    connect(add_, &QToolButton::clicked, this, &PersonalList::createRequested);
    connect(view_, &QTreeView::clicked, this, [this](const QModelIndex& index) {
        emit notebookActivated(index.data(IdRole).toString());
    });
    connect(view_, &QTreeView::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex index = view_->indexAt(pos);
        if (!index.isValid()) return;
        const QString id = index.data(IdRole).toString();
        QMenu menu(this);
        menu.addAction(synapsys::ui::themedIcon(u"edit"), tr("action.renameNotebook"), this, [this, id] { emit renameRequested(id); });
        menu.addSeparator();
        synapsys::ui::Menu::markDanger(menu.addAction(tr("action.deleteNotebook"), this, [this, id] { emit deleteRequested(id); }), u"del");
        menu.exec(view_->viewport()->mapToGlobal(pos));
    });
    connect(model_, &QStandardItemModel::rowsInserted, this, &PersonalList::refreshEmpty);
    connect(model_, &QStandardItemModel::rowsRemoved, this, &PersonalList::refreshEmpty);
    connect(model_, &QStandardItemModel::modelReset, this, &PersonalList::refreshEmpty);

    retranslate();
}

void PersonalList::setCurrent(const QString& notebookId) {
    const QSignalBlocker hold(view_->selectionModel());
    for (int i = 0; i < model_->rowCount(); ++i) {
        if (model_->item(i)->data(IdRole).toString() != notebookId) continue;
        view_->setCurrentIndex(model_->index(i, 0));
        view_->viewport()->update();
        return;
    }
    view_->clearSelection();
    view_->selectionModel()->clearCurrentIndex();
    view_->viewport()->update();
}

void PersonalList::setState(bool locked) {
    locked_ = locked;
    add_->setEnabled(!locked);
    refreshEmpty();
}

void PersonalList::retranslate() {
    heading_->setText(tr("label.notebooksHeading"));
    add_->setToolTip(tr("button.newNotebook"));
    add_->setAccessibleName(tr("button.newNotebook"));
    note_->setText(tr("label.personalOnDevice"));
    refreshEmpty();
}

void PersonalList::refreshEmpty() {
    const bool none = model_->rowCount() == 0;
    view_->setVisible(!none);
    empty_->setVisible(none);
    empty_->setText(locked_ ? tr("label.notesLockedElsewhere") : tr("label.noNotebooks"));
}
