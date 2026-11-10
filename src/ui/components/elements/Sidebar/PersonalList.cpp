/**
 * @file PersonalList.cpp
 * @brief Implementation of PersonalList.h.
 * @author SashexSRB
 */

#include "PersonalList.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/ChosenRow.h"
#include "src/ui/Icons.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

namespace {

    /** @brief A notebook's row, as the board draws it: 32 px, its icon, its name, its count at the end. */
    constexpr int kRowHeight = 32;
    /** @brief A heading as a channel category's row: its height, and its name's way in. */
    constexpr int kCategoryHeight = 24;
    constexpr int kCategoryInset = 8;
    constexpr int kGlyph = 16;
    constexpr int kInset = 12;   // a channel row's glyph: its padding past the chosen mark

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
            paintRow(p, option, index, u"notebook");
        }

    protected:
        /** @brief A row: chosen as the channel list marks its channel, its glyph and name, its count at the end if it has one. */
        void paintRow(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index, QStringView glyphName) const {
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
            p->drawPixmap(glyph, synapsys::ui::iconPixmap(glyphName, kGlyph, ink, p->device()->devicePixelRatioF()));

            // The count first, so the name gives way to it.
            QFont meta = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, option.font);
            const QVariant counted = index.data(PersonalList::CountRole);
            const QString count = counted.isValid() ? QString::number(counted.toInt()) : QString();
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

    /** @brief The calendar's rows, a little shorter than a notebook's: "My calendar", then the next few. */
    constexpr int kUpcomingHeight = 26;

    /**
     * @class CalendarDelegate
     * @brief Paints My calendar's row as a notebook's, and each next event under it: its dot, when, and title.
     */
    class CalendarDelegate : public NotebookDelegate {
    public:
        using NotebookDelegate::NotebookDelegate;

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            if (index.row() == 0) return NotebookDelegate::sizeHint(option, index);
            return QSize(option.rect.width(), std::max(kUpcomingHeight, option.fontMetrics.height() + 6));
        }

        void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            if (index.row() == 0) {
                // My calendar: the calendar glyph in place of the notebook's, no count.
                QStyleOptionViewItem row = option;
                paintRow(p, row, index, u"calendar");
                return;
            }

            const auto& theme = synapsys::theme::ThemeColors::instance();
            const bool pointed = option.state & QStyle::State_MouseOver;
            const QRect r = option.rect.adjusted(2, 0, -2, 0);
            p->save();
            p->setRenderHint(QPainter::Antialiasing, true);
            if (pointed) {
                p->setPen(Qt::NoPen);
                p->setBrush(theme.color(QStringLiteral("hover-surface")));
                p->drawRoundedRect(QRectF(r), 6, 6);
            }

            // Its dot, under the glyph above; when, then what.
            const QRect dot(r.left() + kInset + (kGlyph - 8) / 2, r.center().y() - 3, 8, 8);
            p->setPen(Qt::NoPen);
            p->setBrush(index.data(PersonalList::ColourRole).value<QColor>());
            p->drawEllipse(dot);

            const QFont meta = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, option.font);
            const QFontMetrics fm(meta);
            p->setFont(meta);
            const int whenLeft = r.left() + kInset + kGlyph + 8;
            const int whenWidth = std::min(56, std::max(0, r.width() / 3));
            p->setPen(theme.color(index.data(PersonalList::TodayRole).toBool() ? QStringLiteral("accent") : QStringLiteral("text-faint")));
            p->drawText(QRect(whenLeft, r.top(), whenWidth, r.height()), Qt::AlignVCenter | Qt::AlignLeft,
                        fm.elidedText(index.data(PersonalList::WhenRole).toString(), Qt::ElideRight, whenWidth));

            const QRect what(whenLeft + whenWidth + 6, r.top(), std::max(0, r.right() - kInset - whenLeft - whenWidth - 6), r.height());
            p->setPen(theme.color(pointed ? QStringLiteral("text-primary") : QStringLiteral("text-muted")));
            p->drawText(what, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, what.width()));
            p->restore();
        }
    };
}

PersonalList::PersonalList(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("personalList"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* v = new QVBoxLayout(this);
    // As the channel list's: its padding, a row's mark 2 in from it, a heading a category's row.
    v->setContentsMargins(4, 4, 4, 8);
    v->setSpacing(2);

    // NOTEBOOKS, and the way to make one.
    auto* head = new QHBoxLayout;
    head->setContentsMargins(kCategoryInset, 0, 4, 0);
    head->setSpacing(4);
    heading_ = new QLabel(this);
    heading_->setObjectName(QStringLiteral("personalHeading"));
    heading_->setFixedHeight(synapsys::theme::DisplayPrefs::textPx(kCategoryHeight));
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
    // It scrolls: on a short window it gives way to the calendar under it, down to a row.
    view_->setMinimumHeight(kRowHeight);
    view_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    v->addWidget(view_, 1);

    empty_ = new QLabel(this);
    empty_->setObjectName(QStringLiteral("personalEmpty"));
    empty_->setWordWrap(true);
    empty_->setContentsMargins(kCategoryInset, 0, kCategoryInset, 0);
    v->addWidget(empty_);

    // CALENDAR: My calendar, and the next few events under it.
    calendarHeading_ = new QLabel(this);
    calendarHeading_->setObjectName(QStringLiteral("personalHeading"));
    calendarHeading_->setContentsMargins(kCategoryInset, 0, 0, 0);
    calendarHeading_->setFixedHeight(synapsys::theme::DisplayPrefs::textPx(kCategoryHeight));
    v->addWidget(calendarHeading_);

    calendarModel_ = new QStandardItemModel(this);
    calendarModel_->appendRow(new QStandardItem);
    calendarView_ = new QTreeView(this);
    calendarView_->setObjectName(QStringLiteral("personalCalendar"));
    calendarView_->setModel(calendarModel_);
    calendarView_->setHeaderHidden(true);
    calendarView_->setRootIsDecorated(false);
    calendarView_->setIndentation(0);
    calendarView_->setMouseTracking(true);
    calendarView_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    calendarView_->setSelectionMode(QAbstractItemView::SingleSelection);
    calendarView_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    calendarView_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    calendarView_->setProperty("chosenMark", true);
    calendarView_->setItemDelegate(new CalendarDelegate(calendarView_));
    v->addWidget(calendarView_);

    // CALENDAR right under the notebooks, as the board has it; what is left over goes under both.
    v->addStretch(1);

    // CALENDAR: My calendar, and the next few events under it.
    calendarHeading_ = new QLabel(this);
    calendarHeading_->setObjectName(QStringLiteral("personalHeading"));
    calendarHeading_->setContentsMargins(4, 10, 0, 2);
    v->addWidget(calendarHeading_);

    calendarModel_ = new QStandardItemModel(this);
    calendarModel_->appendRow(new QStandardItem);
    calendarView_ = new QTreeView(this);
    calendarView_->setObjectName(QStringLiteral("personalCalendar"));
    calendarView_->setModel(calendarModel_);
    calendarView_->setHeaderHidden(true);
    calendarView_->setRootIsDecorated(false);
    calendarView_->setIndentation(0);
    calendarView_->setMouseTracking(true);
    calendarView_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    calendarView_->setSelectionMode(QAbstractItemView::SingleSelection);
    calendarView_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    calendarView_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    calendarView_->setProperty("chosenMark", true);
    calendarView_->setItemDelegate(new CalendarDelegate(calendarView_));
    v->addWidget(calendarView_);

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

    connect(add_, &QToolButton::clicked, this, [this] { emit addMenuRequested(add_->mapToGlobal(QPoint(0, add_->height()))); });
    connect(view_, &QTreeView::clicked, this, [this](const QModelIndex& index) {
        emit notebookActivated(index.data(IdRole).toString());
    });
    connect(view_, &QTreeView::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex index = view_->indexAt(pos);
        if (!index.isValid()) return;
        emit notebookMenuRequested(index.data(IdRole).toString(), view_->viewport()->mapToGlobal(pos));
    });
    connect(calendarView_, &QTreeView::clicked, this, [this](const QModelIndex& index) {
        if (index.row() == 0) emit myCalendarActivated();
        else emit upcomingActivated(index.data(IdRole).toString(), index.data(OccurrenceRole).toLongLong());
    });
    connect(model_, &QStandardItemModel::rowsInserted, this, &PersonalList::refreshEmpty);
    connect(model_, &QStandardItemModel::rowsRemoved, this, &PersonalList::refreshEmpty);
    connect(model_, &QStandardItemModel::modelReset, this, &PersonalList::refreshEmpty);

    retranslate();
    setUpcoming({});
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
    // My calendar is sealed with the notes: shut with them.
    calendarHeading_->setVisible(!locked);
    calendarView_->setVisible(!locked);
    refreshEmpty();
}

void PersonalList::setCalendarChosen(bool chosen) {
    const QSignalBlocker hold(calendarView_->selectionModel());
    if (chosen) calendarView_->setCurrentIndex(calendarModel_->index(0, 0));
    else {
        calendarView_->clearSelection();
        calendarView_->selectionModel()->clearCurrentIndex();
    }
    calendarView_->viewport()->update();
}

void PersonalList::setUpcoming(const QVector<Upcoming>& upcoming) {
    while (calendarModel_->rowCount() > 1) calendarModel_->removeRow(calendarModel_->rowCount() - 1);
    for (qsizetype i = 0; i < std::min<qsizetype>(3, upcoming.size()); ++i) {
        const Upcoming& u = upcoming.at(i);
        auto* item = new QStandardItem(u.title);
        item->setData(u.eventId, IdRole);
        item->setData(u.occurrence, OccurrenceRole);
        item->setData(u.when, WhenRole);
        item->setData(u.colour, ColourRole);
        item->setData(u.today, TodayRole);
        item->setSelectable(false);
        item->setToolTip(QString());
        calendarModel_->appendRow(item);
    }

    // As tall as its rows: it never scrolls.
    int height = 2;
    for (int r = 0; r < calendarModel_->rowCount(); ++r) height += calendarView_->sizeHintForRow(r);
    calendarView_->setFixedHeight(height);
}

void PersonalList::retranslate() {
    heading_->setText(tr("label.notebooksHeading"));
    calendarHeading_->setText(tr("label.calendarHeading"));
    calendarModel_->item(0)->setText(tr("label.myCalendar"));
    calendarModel_->item(0)->setToolTip(QString());
    add_->setToolTip(tr("button.newNotebook"));
    add_->setAccessibleName(tr("button.newNotebook"));
    note_->setText(tr("label.personalOnDevice"));
    refreshEmpty();
}

void PersonalList::refitNotebooks() {
    // As tall as its rows, no taller; on a short window it gives way and scrolls, down to a row.
    int height = 2;
    for (int r = 0; r < model_->rowCount(); ++r) height += view_->sizeHintForRow(r);
    view_->setMaximumHeight(std::max(kRowHeight, height));
}

void PersonalList::refreshEmpty() {
    refitNotebooks();
    const bool none = model_->rowCount() == 0;
    view_->setVisible(!none);
    empty_->setVisible(none);
    empty_->setText(locked_ ? tr("label.notesLockedElsewhere") : tr("label.noNotebooks"));
}
