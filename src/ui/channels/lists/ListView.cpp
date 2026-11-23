#include "ListView.h"
#include "src/ui/base/Avatars.h"
#include "src/theme/Typography.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/media/AvatarCache.h"

#include <QCoreApplication>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("ListView", key); }

    constexpr int kIdRole = Qt::UserRole + 1;
    constexpr int kColumnMinWidth = 140;
    constexpr int kCardPadX = 12;
    constexpr int kCardPadY = 10;
    constexpr int kCardGap = 8;
    constexpr int kAvatar = 22;

    QColor themed(const char* role, const QColor& fallback) {
        const QColor c = synapsys::theme::ThemeColors::instance().color(QLatin1String(role));
        return c.isValid() ? c : fallback;
    }

    /** @brief The vote mark: a triangle drawn, not a glyph, so it sits on the text's middle in any font. */
    void paintVoteMark(QPainter* painter, const QRectF& box, const QColor& colour) {
        QPainterPath mark;
        mark.moveTo(box.center().x(), box.top());
        mark.lineTo(box.right(), box.bottom());
        mark.lineTo(box.left(), box.bottom());
        mark.closeSubpath();

        painter->save();
        painter->setPen(Qt::NoPen);
        painter->setBrush(colour);
        painter->drawPath(mark);
        painter->restore();
    }

    /** @brief Draws the cards of one column, each as the board has them. */
    class CardDelegate : public QStyledItemDelegate {
    public:
        CardDelegate(const QHash<QString, ListView::Card>* cards, const QHash<QString, QString>* pictures, const QString* open,
                     QObject* parent)
            : QStyledItemDelegate(parent), cards_(cards), pictures_(pictures), open_(open) {}

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            const auto it = cards_->constFind(index.data(kIdRole).toString());
            if (it == cards_->constEnd()) return QSize(0, 0);

            // As wide as the column is now: the view lays its cards out again when it changes.
            const auto* view = qobject_cast<const QAbstractItemView*>(option.widget);
            const int width = std::max(80, view ? view->viewport()->width() : kColumnMinWidth);
            const QFontMetrics title(option.font);
            const QRect words = title.boundingRect(QRect(0, 0, width - 2 * kCardPadX, 10000), Qt::TextWordWrap, it->title);
            return QSize(width, kCardPadY + words.height() + 8 + kAvatar + kCardPadY + kCardGap);
        }

        void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            const auto it = cards_->constFind(index.data(kIdRole).toString());
            if (it == cards_->constEnd()) return;
            const ListView::Card& c = *it;

            const QColor ink = option.palette.text().color();
            const QColor muted = themed("text-muted", ink);
            const bool open = c.id == *open_;
            const bool pointed = option.state & QStyle::State_MouseOver;

            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);

            // The card, outlined in the accent while it is the one open.
            const QRectF card = QRectF(option.rect).adjusted(open ? 1 : 0.5, open ? 1 : 0.5, open ? -1 : -0.5, -kCardGap - (open ? 1 : 0.5));
            painter->setPen(open ? QPen(themed("accent", ink), 2) : QPen(themed(pointed ? "border-hover" : "border", muted), 1));
            painter->setBrush(themed("bg-elevated", option.palette.base().color()));
            painter->drawRoundedRect(card, 8, 8);

            // Its title, as many lines as it takes.
            const QRect inner = option.rect.adjusted(kCardPadX, kCardPadY, -kCardPadX, -kCardGap - kCardPadY);
            painter->setFont(option.font);
            painter->setPen(themed("text-bright", ink));
            const QRect titleBox = QFontMetrics(option.font).boundingRect(QRect(inner.left(), inner.top(), inner.width(), 10000),
                                                                           Qt::TextWordWrap, c.title);
            painter->drawText(QRect(inner.left(), inner.top(), inner.width(), titleBox.height()), Qt::TextWordWrap, c.title);

            // Under it: its label, its votes, when it is due or how far its checklist is, who has it.
            const QFont small = synapsys::theme::textFont(synapsys::theme::Text::Meta, option.font);
            const QFontMetrics sm(small);
            painter->setFont(small);
            const int rowTop = inner.top() + titleBox.height() + 8;
            const int mid = rowTop + kAvatar / 2;
            int x = inner.left();

            if (!c.label.isEmpty()) {
                const QString name = sm.elidedText(c.label, Qt::ElideRight, inner.width() / 2);
                const QRectF pill(x, mid - sm.height() / 2.0 - 1, sm.horizontalAdvance(name) + 16, sm.height() + 2);
                painter->setPen(QPen(c.labelColour.isValid() ? c.labelColour : themed("border", muted), 1));
                painter->setBrush(Qt::NoBrush);
                painter->drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), pill.height() / 2, pill.height() / 2);
                painter->setPen(muted);
                painter->drawText(pill, Qt::AlignCenter, name);
                x = int(pill.right()) + 8;
            }

            // The votes: the mark as tall as the digits, centred on them.
            const QColor voteColour = c.voted ? themed("accent", ink) : muted;
            // The digits' middle, not the line's: half their height above the baseline the line centres.
            const QFontMetricsF smf(small);
            const qreal digitsMid = mid - smf.height() / 2.0 + smf.ascent() - smf.capHeight() / 2.0;
            const qreal markHeight = std::round(smf.capHeight() * 0.9);
            const qreal markWidth = std::round(markHeight * 1.15);
            paintVoteMark(painter, QRectF(x, digitsMid - markHeight / 2.0, markWidth, markHeight), voteColour);
            const QString votes = QString::number(c.votes);
            const int votesX = x + int(markWidth) + 4;
            painter->setPen(voteColour);
            painter->drawText(QRect(votesX, rowTop, sm.horizontalAdvance(votes) + 2, kAvatar), Qt::AlignLeft | Qt::AlignVCenter, votes);
            const int votesEnd = votesX + sm.horizontalAdvance(votes) + 8;

            // The meta and the assignee, from the right.
            int right = inner.right();
            if (!c.assignee.isEmpty()) {
                const QRect dot(right - kAvatar + 1, rowTop, kAvatar, kAvatar);

                // Their picture, still, or the one made for them: an animated one shows its first frame and never plays here.
                const QString username = c.assigneeUsername.isEmpty() ? c.assignee : c.assigneeUsername;
                painter->drawPixmap(dot, synapsys::ui::avatar::of(username, pictures_->value(c.assignee), kAvatar, true, c.assignee));
                right = dot.left() - 8;
            }

            // Only in the room the votes leave it: all of it, else the due date, else the subtasks, shorter and
            // shorter, else none. A repeating item's due date has the repeat mark before it where there is room.
            const QString subtasks = c.checksTotal > 0 ? text("label.listSubtasksOf").arg(c.checksDone).arg(c.checksTotal) : QString();
            const QString subtasksShort = c.checksTotal > 0 ? QStringLiteral("%1/%2").arg(c.checksDone).arg(c.checksTotal) : QString();
            struct Try { QString words; bool marked; };
            QVector<Try> tries;
            const bool repeats = c.repeats && !c.due.isEmpty();
            if (!subtasks.isEmpty() && !c.due.isEmpty()) tries.append({ subtasks + QStringLiteral(" · ") + c.due, repeats });
            if (!subtasksShort.isEmpty() && !c.due.isEmpty()) tries.append({ subtasksShort + QStringLiteral(" · ") + c.due, repeats });
            if (!c.due.isEmpty()) tries.append({ c.due, repeats });
            if (repeats) tries.append({ c.due, false });
            if (!subtasks.isEmpty()) tries.append({ subtasks, false });
            if (!subtasksShort.isEmpty()) tries.append({ subtasksShort, false });

            const int room = right - votesEnd;
            const int mark = sm.height() - 2;
            for (const Try& t : std::as_const(tries)) {
                const int width = sm.horizontalAdvance(t.words) + (t.marked ? mark + 8 : 0);
                if (width > room) continue;
                painter->setPen(muted);
                if (!t.marked) {
                    painter->drawText(QRect(right - room, rowTop, room + 1, kAvatar), Qt::AlignRight | Qt::AlignVCenter, t.words);
                    break;
                }

                // The due date at the right, the mark before it, and whatever comes first before the mark.
                const int dueLeft = right - sm.horizontalAdvance(c.due);
                painter->drawText(QRect(dueLeft, rowTop, right - dueLeft + 1, kAvatar), Qt::AlignRight | Qt::AlignVCenter, c.due);
                const QRect at(dueLeft - mark - 4, rowTop + (kAvatar - mark) / 2, mark, mark);
                painter->drawPixmap(at, synapsys::ui::iconPixmap(u"repeat", mark, muted, painter->device()->devicePixelRatioF()));
                const QString before = t.words.chopped(c.due.size());
                if (!before.isEmpty())
                    painter->drawText(QRect(right - room, rowTop, at.left() - 4 - (right - room), kAvatar), Qt::AlignRight | Qt::AlignVCenter, before);
                break;
            }

            painter->restore();
        }

    private:
        const QHash<QString, ListView::Card>* cards_;
        const QHash<QString, QString>* pictures_;
        const QString* open_;
    };
}

/**
 * @class CardList
 * @brief A column's cards: a drop says where a card went, and the column waits to be told it moved.
 */
class CardList : public QListWidget {
public:
    explicit CardList(const QString& column, QWidget* parent) : QListWidget(parent), column_(column) {
        setObjectName(QStringLiteral("listCards"));
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        setResizeMode(QListView::Adjust);
        // Something selected is what a drag carries; the cards draw no selection of their own.
        setSelectionMode(QAbstractItemView::SingleSelection);
        setMouseTracking(true);
        setDefaultDropAction(Qt::MoveAction);
    }

    /** @brief Where a card was dropped: its id, this column, its index here without it. */
    std::function<void(const QString&, const QString&, int)> onDrop;

protected:
    void dragEnterEvent(QDragEnterEvent* event) override {
        if (dynamic_cast<CardList*>(event->source())) event->acceptProposedAction();
        else event->ignore();
    }

    void dragMoveEvent(QDragMoveEvent* event) override {
        QListWidget::dragMoveEvent(event);
        if (dynamic_cast<CardList*>(event->source())) event->acceptProposedAction();
    }

    void dropEvent(QDropEvent* event) override {
        auto* from = dynamic_cast<CardList*>(event->source());
        // Nothing moves here: the server says where it went, and the board is drawn again from that.
        event->setDropAction(Qt::IgnoreAction);
        event->accept();
        if (!from || !from->currentItem() || !onDrop) return;

        const QString id = from->currentItem()->data(kIdRole).toString();
        QListWidgetItem* target = itemAt(event->position().toPoint());
        int index = target ? row(target) : count();
        if (target && event->position().toPoint().y() > visualItemRect(target).center().y()) ++index;

        // Counted without the card itself, where it was before the place it goes.
        if (from == this) {
            const int was = row(from->currentItem());
            if (was < index) --index;
            if (was == index) return;
        }

        onDrop(id, column_, index);
    }

    bool viewportEvent(QEvent* event) override {
        // The cards are as tall as their titles wrap to at this width: laid out again when it changes.
        if (event->type() == QEvent::Resize) {
            const auto* resize = static_cast<QResizeEvent*>(event);
            if (resize->size().width() != resize->oldSize().width()) scheduleDelayedItemsLayout();
        }
        return QListWidget::viewportEvent(event);
    }

private:
    QString column_;
};

/**
 * @class ListColumnWidget
 * @brief One column of the board: its name and count over its cards, "+ Add" under them.
 */
class ListColumnWidget : public QWidget {
public:
    ListColumnWidget(const ListView::Column& column, QWidget* parent) : QWidget(parent), id_(column.id) {
        setObjectName(QStringLiteral("listColumn"));
        setMinimumWidth(kColumnMinWidth);

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(8);

        auto* head = new QHBoxLayout;
        head->setContentsMargins(4, 4, 4, 2);
        head->setSpacing(8);

        dot_ = new QLabel(this);
        dot_->setFixedSize(8, 8);

        name_ = new QLabel(this);
        name_->setObjectName(QStringLiteral("listColumnName"));
        name_->setTextFormat(Qt::PlainText);

        count_ = new QLabel(this);
        count_->setObjectName(QStringLiteral("listColumnCount"));
        head->addWidget(dot_, 0, Qt::AlignVCenter);
        head->addWidget(name_, 1);
        head->addWidget(count_);
        layout->addLayout(head);

        cards_ = new CardList(column.id, this);
        layout->addWidget(cards_, 1);

        add_ = new QPushButton(text("button.listAdd"), this);
        add_->setObjectName(QStringLiteral("listAdd"));
        add_->setCursor(Qt::PointingHandCursor);
        layout->addWidget(add_);

        setColumn(column);
    }

    void setColumn(const ListView::Column& column) {
        name_->setText(column.name);

        // A dot in its colour.
        QPixmap pm(QSize(8, 8) * devicePixelRatioF());
        pm.setDevicePixelRatio(devicePixelRatioF());
        pm.fill(Qt::transparent);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(column.colour);
        p.drawEllipse(QRectF(0, 0, 8, 8));

        dot_->setPixmap(pm);
    }

    const QString& id() const { return id_; }
    CardList* cards() const { return cards_; }
    QPushButton* add() const { return add_; }
    void setCount(int n) { count_->setText(QString::number(n)); }

private:
    QString id_;
    QLabel* dot_ = nullptr;
    QLabel* name_ = nullptr;
    QLabel* count_ = nullptr;
    CardList* cards_ = nullptr;
    QPushButton* add_ = nullptr;
};

ListView::ListView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("listView"));
    setAttribute(Qt::WA_StyledBackground, true);
    // A panel: with a wallpaper, it lets it through at the chosen opacity.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("listPages"));
    layout->addWidget(pages_);

    // The board: its columns side by side, scrolled across when there are more than fit.
    boardScroll_ = new QScrollArea(pages_);
    boardScroll_->setObjectName(QStringLiteral("listBoardScroll"));
    boardScroll_->setWidgetResizable(true);
    boardScroll_->setFrameShape(QFrame::NoFrame);
    boardScroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    boardScroll_->viewport()->setAutoFillBackground(false);

    board_ = new QWidget(boardScroll_);
    board_->setObjectName(QStringLiteral("listBoard"));
    boardRow_ = new QHBoxLayout(board_);
    boardRow_->setContentsMargins(0, 0, 0, 0);
    boardRow_->setSpacing(10);
    boardScroll_->setWidget(board_);
    pages_->addWidget(boardScroll_);

    // The table: a row each, sorted by any heading.
    table_ = new QTableWidget(pages_);
    table_->setObjectName(QStringLiteral("listTable"));
    table_->setColumnCount(7);
    table_->setHorizontalHeaderLabels({ text("label.listTitle"), text("label.listStatus"), text("label.listLabel"),
                                        text("label.listAssignee"), text("label.listDue"), text("label.listVotes"),
                                        text("label.listChecklist") });
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 7; ++c) table_->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setShowGrid(false);
    table_->setSortingEnabled(true);
    table_->setWordWrap(false);
    pages_->addWidget(table_);

    // The checklist: every item, ticked when it is in the last column.
    checklist_ = new QListWidget(pages_);
    checklist_->setObjectName(QStringLiteral("listChecklist"));
    checklist_->setFrameShape(QFrame::NoFrame);
    pages_->addWidget(checklist_);

    message_ = new QLabel(pages_);
    message_->setObjectName(QStringLiteral("listMessage"));
    message_->setAlignment(Qt::AlignCenter);
    message_->setWordWrap(true);
    message_->setTextFormat(Qt::PlainText);
    pages_->addWidget(message_);

    // A picture decoded since the cards were drawn.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString& key) {
        if (!pictures_.contains(key)) return;
        for (ListColumnWidget* column : std::as_const(columnWidgets_)) column->cards()->viewport()->update();
    });

    connect(table_, &QTableWidget::cellClicked, this, [this](int row, int) {
        if (QTableWidgetItem* item = table_->item(row, 0)) emit itemActivated(item->data(kIdRole).toString());
    });
    connect(checklist_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        emit itemActivated(item->data(kIdRole).toString());
    });
    connect(checklist_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (filling_ || !canWrite_) return;
        emit checkToggled(item->data(kIdRole).toString(), item->checkState() == Qt::Checked);
    });
}

void ListView::setItems(const QVector<Column>& columns, const QVector<Card>& cards) {
    columns_ = columns;
    cards_.clear();
    for (const Card& c : cards) cards_.insert(c.id, c);

    boardStale_ = tableStale_ = checklistStale_ = true;
    setMode(mode_);
}

bool ListView::updateCard(const Card& card) {
    const auto it = cards_.find(card.id);
    if (it == cards_.end() || it->column != card.column || it->position != card.position) return false;

    // The board's delegate reads the card from here: it is drawn again, and laid out again for a title that wraps differently.
    const bool retitled = it->title != card.title;
    *it = card;
    if (!boardStale_) {
        for (ListColumnWidget* column : std::as_const(columnWidgets_)) {
            if (retitled) column->cards()->doItemsLayout();
            column->cards()->viewport()->update();
        }
    }

    if (!tableStale_) {
        QString columnName;
        for (const Column& c : std::as_const(columns_)) if (c.id == card.column) columnName = c.name;

        // Not sorted while its cells change, or the row would move under them.
        const bool sorting = table_->isSortingEnabled();
        table_->setSortingEnabled(false);
        for (int row = 0; row < table_->rowCount(); ++row) {
            QTableWidgetItem* title = table_->item(row, 0);
            if (!title || title->data(kIdRole).toString() != card.id) continue;

            title->setText(card.title);
            title->setToolTip(synapsys::ui::plainToolTip(card.title));
            table_->item(row, 1)->setText(columnName);
            table_->item(row, 2)->setText(card.label);
            table_->item(row, 3)->setText(card.assignee);
            table_->item(row, 4)->setText(card.due);
            table_->item(row, 4)->setData(Qt::UserRole, card.dueSort);
            table_->item(row, 5)->setData(Qt::DisplayRole, card.votes);
            table_->item(row, 6)->setText(card.checksTotal > 0 ? QStringLiteral("%1/%2").arg(card.checksDone).arg(card.checksTotal) : QString());
            break;
        }
        table_->setSortingEnabled(sorting);
    }

    if (!checklistStale_) {
        const QSignalBlocker hold(checklist_);
        for (int row = 0; row < checklist_->count(); ++row) {
            QListWidgetItem* item = checklist_->item(row);
            if (item->data(kIdRole).toString() == card.id) {
                item->setText(card.title);
                break;
            }
        }
    }
    return true;
}

void ListView::setOpenItem(const QString& itemId) {
    open_ = itemId;
    for (ListColumnWidget* column : std::as_const(columnWidgets_)) column->cards()->viewport()->update();
}

void ListView::setPictures(const QHash<QString, QString>& pictures) {
    if (pictures == pictures_) return;

    pictures_ = pictures;
    for (ListColumnWidget* column : std::as_const(columnWidgets_)) column->cards()->viewport()->update();
}

void ListView::build(Mode mode) {
    if (mode == Mode::Board && boardStale_) {
        rebuildBoard();
        boardStale_ = false;
    } else if (mode == Mode::Table && tableStale_) {
        rebuildTable();
        tableStale_ = false;
    } else if (mode == Mode::Checklist && checklistStale_) {
        rebuildChecklist();
        checklistStale_ = false;
    }
}

void ListView::setMode(Mode mode) {
    mode_ = mode;
    build(mode);
    switch (mode) {
        case Mode::Board:     pages_->setCurrentWidget(boardScroll_); break;
        case Mode::Table:     pages_->setCurrentWidget(table_); break;
        case Mode::Checklist: pages_->setCurrentWidget(checklist_); break;
    }
}

void ListView::setCanWrite(bool canWrite) {
    canWrite_ = canWrite;

    for (ListColumnWidget* column : std::as_const(columnWidgets_)) {
        column->add()->setVisible(canWrite);
        column->cards()->setDragDropMode(canWrite ? QAbstractItemView::DragDrop : QAbstractItemView::NoDragDrop);
    }

    checklistStale_ = true;
    build(mode_);
}

void ListView::showMessage(const QString& words) {
    message_->setText(words);
    pages_->setCurrentWidget(message_);
}

void ListView::rebuildBoard() {
    // Kept where they are across a change, so a board being scrolled stays put.
    const int across = boardScroll_->horizontalScrollBar()->value();
    QHash<QString, int> scrolled;
    for (ListColumnWidget* column : std::as_const(columnWidgets_))
        scrolled.insert(column->id(), column->cards()->verticalScrollBar()->value());

    // Later, not now: this can run from inside one of their own clicks or drops.
    for (ListColumnWidget* column : std::as_const(columnWidgets_)) {
        column->hide();
        column->deleteLater();
    }
    columnWidgets_.clear();
    while (QLayoutItem* item = boardRow_->takeAt(0)) delete item;

    for (const Column& c : std::as_const(columns_)) {
        auto* column = new ListColumnWidget(c, board_);
        column->cards()->setItemDelegate(new CardDelegate(&cards_, &pictures_, &open_, column->cards()));

        QVector<Card> in;
        for (const Card& card : std::as_const(cards_))
            if (card.column == c.id) in.append(card);
        std::sort(in.begin(), in.end(), [](const Card& a, const Card& b) {
            return a.position != b.position ? a.position < b.position : a.id < b.id;
        });

        for (const Card& card : in) {
            auto* item = new QListWidgetItem(column->cards());
            item->setData(kIdRole, card.id);
            item->setToolTip(QString());
        }

        column->setCount(int(in.size()));
        column->add()->setVisible(canWrite_);
        column->cards()->setDragDropMode(canWrite_ ? QAbstractItemView::DragDrop : QAbstractItemView::NoDragDrop);

        connect(column->cards(), &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
            emit itemActivated(item->data(kIdRole).toString());
        });
        connect(column->add(), &QPushButton::clicked, this, [this, id = c.id] { emit addRequested(id); });
        column->cards()->onDrop = [this](const QString& id, const QString& columnId, int index) {
            emit moveRequested(id, columnId, index);
        };

        boardRow_->addWidget(column, 1);
        columnWidgets_.append(column);
        column->cards()->verticalScrollBar()->setValue(scrolled.value(c.id));
    }

    boardScroll_->horizontalScrollBar()->setValue(across);
}

void ListView::rebuildTable() {
    QHash<QString, Column> byId;
    for (const Column& c : std::as_const(columns_)) byId.insert(c.id, c);

    table_->setSortingEnabled(false);
    table_->setRowCount(0);

    for (const Card& c : std::as_const(cards_)) {
        const int row = table_->rowCount();
        table_->insertRow(row);

        auto* title = new QTableWidgetItem(c.title);
        title->setData(kIdRole, c.id);
        title->setToolTip(synapsys::ui::plainToolTip(c.title));
        table_->setItem(row, 0, title);
        table_->setItem(row, 1, new QTableWidgetItem(byId.value(c.column).name));
        table_->setItem(row, 2, new QTableWidgetItem(c.label));
        table_->setItem(row, 3, new QTableWidgetItem(c.assignee));

        auto* due = new QTableWidgetItem(c.due);
        due->setData(Qt::UserRole, c.dueSort);
        table_->setItem(row, 4, due);

        auto* votes = new QTableWidgetItem;
        votes->setData(Qt::DisplayRole, c.votes);
        table_->setItem(row, 5, votes);
        table_->setItem(row, 6, new QTableWidgetItem(c.checksTotal > 0 ? QStringLiteral("%1/%2").arg(c.checksDone).arg(c.checksTotal)
                                                                        : QString()));
    }

    table_->setSortingEnabled(true);
}

void ListView::rebuildChecklist() {
    filling_ = true;
    checklist_->clear();

    // In the board's order: column by column, each in its own.
    QHash<QString, int> place;
    for (int i = 0; i < columns_.size(); ++i) place.insert(columns_[i].id, i);
    QVector<Card> all(cards_.begin(), cards_.end());
    std::sort(all.begin(), all.end(), [&place](const Card& a, const Card& b) {
        const int pa = place.value(a.column), pb = place.value(b.column);
        return pa != pb ? pa < pb : a.position != b.position ? a.position < b.position : a.id < b.id;
    });

    const QString last = columns_.isEmpty() ? QString() : columns_.last().id;
    for (const Card& c : all) {
        auto* item = new QListWidgetItem(c.title, checklist_);
        item->setData(kIdRole, c.id);

        Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        if (canWrite_) flags |= Qt::ItemIsUserCheckable;
        item->setFlags(flags);
        item->setCheckState(c.column == last ? Qt::Checked : Qt::Unchecked);
    }

    filling_ = false;
}
