/**
 * @file InboxPanel.cpp
 * @brief Implementation of InboxPanel.h.
 * @author SashexSRB
 */

#include "InboxPanel.h"
#include "src/ui/base/widgets/BoldSafe.h"
#include "src/theme/Typography.h"
#include "SavedPanel.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/widgets/BusyOverlay.h"
#include "src/prefs/DateTimeFormat.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTextLayout>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("InboxPanel", key); }

    constexpr int kPadX = 10;      ///< Either side of a row's words, where the dot for new sits.
    constexpr int kPadY = 10;      ///< Over and under them.
    constexpr int kMaxLines = 2;   ///< Of a message's text.

    /** @brief When, short: the time today, "Yesterday", else the date. */
    QString whenOf(const QDateTime& sent) {
        const QDateTime local = sent.toLocalTime();
        const QDate today = QDate::currentDate();
        if (local.date() == today) return DateTimeFormat::instance().formatTime(local.time());
        if (local.date() == today.addDays(-1)) return text("label.yesterday");
        return DateTimeFormat::instance().formatDate(local.date());
    }

    QString kindText(InboxPanel::Kind kind) {
        switch (kind) {
            case InboxPanel::Kind::Reply:    return text("label.kindReply");
            case InboxPanel::Kind::Role:     return text("label.kindRole");
            case InboxPanel::Kind::Everyone: return text("label.kindEveryone");
            case InboxPanel::Kind::Reminder: return text("label.kindReminder");
            default:                         return text("label.kindYou");
        }
    }

    /**
     * @brief Lays out at most kMaxLines lines of @p layout; the last leaves room for an ellipsis when text is left over.
     * @return Whether text is left over.
     */
    bool layOut(QTextLayout& layout, int width, int ellipsis) {
        auto run = [&](bool roomForEllipsis) {
            layout.clearLayout();
            layout.beginLayout();
            int y = 0, end = 0;
            for (int lines = 0; lines < kMaxLines; ++lines) {
                QTextLine line = layout.createLine();
                if (!line.isValid()) break;
                line.setLineWidth(roomForEllipsis && lines == kMaxLines - 1 ? std::max(10, width - ellipsis) : width);
                line.setPosition(QPointF(0, y));
                y += qRound(line.height());
                end = line.textStart() + line.textLength();
            }
            layout.endLayout();
            return end < layout.text().size();
        };

        if (!run(false)) return false;
        run(true);
        return true;
    }
}

/**
 * @class InboxCardDelegate
 * @brief A row: where and when, and what kind of ping; who and what they said. A hairline between rows.
 */
class InboxCardDelegate : public QStyledItemDelegate {
public:
    explicit InboxCardDelegate(InboxPanel* panel) : QStyledItemDelegate(panel), panel_(panel) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->items_.size()) return QSize(0, 0);
        const int width = std::max(80, option.rect.width() > 0 ? option.rect.width() : panel_->list_->viewport()->width());

        QTextLayout layout(lineOf(panel_->items_.at(i)), option.font);
        layOut(layout, width - 2 * kPadX, QFontMetrics(option.font).horizontalAdvance(QStringLiteral("…")));
        const int lines = std::max(1, layout.lineCount());
        return QSize(width, kPadY + headHeight(option.font) + 4 + lines * QFontMetrics(option.font).lineSpacing() + kPadY + 1);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->items_.size()) return;
        const InboxPanel::Item& item = panel_->items_.at(i);
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const bool hover = option.state & QStyle::State_MouseOver;

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);

        // Lit while pointed at; otherwise a hairline under it.
        if (hover) {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.color(QStringLiteral("hover-surface")));
            p->drawRoundedRect(QRectF(option.rect).adjusted(0, 1, 0, -1), 8, 8);
        } else {
            p->setPen(colors.color(QStringLiteral("border-subtle")));
            p->drawLine(option.rect.left() + kPadX, option.rect.bottom(), option.rect.right() - kPadX, option.rect.bottom());
        }

        const QRect area = option.rect.adjusted(kPadX, kPadY, -kPadX, -kPadY - 1);
        QFont small = option.font;
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        const QFontMetrics smallMetrics(small);
        const int head = headHeight(option.font);

        // A dot for new, in the gutter beside the words.
        if (item.fresh) {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.color(QStringLiteral("accent")));
            p->drawEllipse(QPointF(option.rect.left() + kPadX / 2.0, area.top() + head / 2.0), 3, 3);
        }

        // The kind of ping at the right, as plain words.
        const QString tag = kindText(item.kind);
        const int tagWidth = smallMetrics.horizontalAdvance(tag);
        p->setFont(small);
        p->setPen(colors.color(QStringLiteral("text-faint")));
        p->drawText(QRect(area.right() - tagWidth + 1, area.top(), tagWidth, head), Qt::AlignRight | Qt::AlignVCenter, tag);

        // Where and when, cut to what is left of the line.
        QFont where = small;
        where.setBold(true);
        const QString when = QStringLiteral(" · ") + whenOf(item.sent);
        const int room = std::max(0, area.width() - tagWidth - 8 - smallMetrics.horizontalAdvance(when));
        const QString place = QFontMetrics(where).elidedText(item.where, Qt::ElideRight, room);
        p->setFont(where);
        p->setPen(colors.color(QStringLiteral("text-primary")));
        p->drawText(QRect(area.left(), area.top(), room, head), Qt::AlignLeft | Qt::AlignVCenter, place);
        p->setFont(small);
        p->setPen(colors.color(QStringLiteral("text-muted")));
        p->drawText(QRect(area.left() + QFontMetrics(where).horizontalAdvance(place), area.top(), area.width(), head),
                    Qt::AlignLeft | Qt::AlignVCenter, when);

        // Who and what: the name bold, then the words, two lines at most.
        QTextLayout layout(lineOf(item), option.font);
        QTextCharFormat bold;
        bold.setFontWeight(QFont::Bold);
        bold.setForeground(colors.color(QStringLiteral("text-bright")));
        layout.setFormats({ QTextLayout::FormatRange{ 0, static_cast<int>(item.author.size()), bold } });
        const bool cut = layOut(layout, area.width(), QFontMetrics(option.font).horizontalAdvance(QStringLiteral("…")));
        p->setPen(colors.color(QStringLiteral("text-primary")));
        const QPointF origin(area.left(), area.top() + head + 4);
        layout.draw(p, origin);
        if (cut && layout.lineCount() > 0) {
            const QTextLine last = layout.lineAt(layout.lineCount() - 1);
            p->setFont(option.font);
            p->drawText(QPointF(origin.x() + last.naturalTextWidth(), origin.y() + last.y() + last.ascent()),
                        QStringLiteral("…"));
        }
        p->restore();
    }

private:
    static int headHeight(const QFont& font) {
        QFont small = font;
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        return std::max(16, QFontMetrics(small).height());
    }

    static QString lineOf(const InboxPanel::Item& item) { return item.author + QLatin1Char(' ') + item.text; }

    InboxPanel* panel_;
};

InboxPanel::InboxPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("inboxPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(12, 10, 12, 10);
    column->setSpacing(8);

    // Inbox, Mark all read, close.
    auto* top = new QHBoxLayout;
    top->setSpacing(6);
    title_ = synapsys::ui::plainLabel(new QLabel(this));
    title_->setObjectName(QStringLiteral("inboxTitle"));
    markRead_ = new QPushButton(this);
    markRead_->setObjectName(QStringLiteral("inboxMarkRead"));
    markRead_->setProperty("class", "link");
    markRead_->setCursor(Qt::PointingHandCursor);
    close_ = new QToolButton(this);
    close_->setObjectName(QStringLiteral("searchPanelClose"));
    close_->setIcon(synapsys::ui::themedIcon(u"close"));
    close_->setAutoRaise(true);
    close_->setCursor(Qt::PointingHandCursor);
    top->addWidget(title_, 1);
    top->addWidget(markRead_);
    top->addWidget(close_);
    column->addLayout(top);

    // Mentions and Saved, one page at a time: words over a line, the one shown underscored.
    auto* tabBar = new QWidget(this);
    tabBar->setObjectName(QStringLiteral("inboxTabs"));
    auto* tabs = new QHBoxLayout(tabBar);
    tabs->setContentsMargins(0, 0, 0, 0);
    tabs->setSpacing(18);
    tabs_ = new QButtonGroup(this);
    tabs_->setExclusive(true);
    for (Tab t : { Tab::Mentions, Tab::Saved }) {
        auto* tab = new synapsys::ui::BoldSafe<QPushButton>(tabBar);
        tab->setObjectName(QStringLiteral("inboxTab"));
        tab->setCheckable(true);
        tab->setCursor(Qt::PointingHandCursor);
        tabs_->addButton(tab, static_cast<int>(t));
        tabs->addWidget(tab);
    }
    tabs->addStretch(1);
    column->addWidget(tabBar);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("inboxPages"));
    auto* mentions = new QWidget(pages_);
    mentions->setObjectName(QStringLiteral("inboxMentions"));
    auto* mentionsColumn = new QVBoxLayout(mentions);
    mentionsColumn->setContentsMargins(0, 0, 0, 0);
    mentionsColumn->setSpacing(8);
    saved_ = new SavedPanel(pages_);
    pages_->addWidget(mentions);
    pages_->addWidget(saved_);
    column->addWidget(pages_, 1);

    connect(tabs_, &QButtonGroup::idToggled, this, [this](int id, bool on) {
        if (!on) return;
        pages_->setCurrentIndex(id);
        markRead_->setVisible(id == static_cast<int>(Tab::Mentions));
        emit tabChanged();
    });

    // Which pings: one at a time, picked from a list that takes the width of the column.
    filter_ = new QComboBox(mentions);
    filter_->setObjectName(QStringLiteral("inboxFilter"));
    filter_->setCursor(Qt::PointingHandCursor);
    for (Filter f : { Filter::All, Filter::You, Filter::Roles, Filter::Everyone }) filter_->addItem(QString(), static_cast<int>(f));
    mentionsColumn->addWidget(filter_);
    connect(filter_, &QComboBox::activated, this, [this] { emit filterChanged(); });

    stack_ = new QStackedWidget(mentions);
    stack_->setObjectName(QStringLiteral("inboxPages"));
    list_ = new QListWidget(stack_);
    list_->setObjectName(QStringLiteral("inboxCards"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setResizeMode(QListView::Adjust);
    list_->setCursor(Qt::PointingHandCursor);
    list_->setItemDelegate(new InboxCardDelegate(this));

    message_ = synapsys::ui::plainLabel(new QLabel(stack_));
    message_->setObjectName(QStringLiteral("inboxMessage"));
    message_->setWordWrap(true);
    message_->setAlignment(Qt::AlignCenter);
    message_->setContentsMargins(16, 24, 16, 24);

    stack_->addWidget(list_);
    stack_->addWidget(message_);
    mentionsColumn->addWidget(stack_, 1);

    spinner_ = new BusyOverlay(stack_, BusyOverlay::Backdrop::Panel);

    connect(markRead_, &QPushButton::clicked, this, &InboxPanel::markAllReadRequested);
    connect(close_, &QToolButton::clicked, this, &InboxPanel::closeRequested);
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { emit itemActivated(list_->row(item)); });
    connect(list_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (!more_ || loadingMore_ || value < list_->verticalScrollBar()->maximum() - 40) return;
        loadingMore_ = true;
        emit moreWanted();
    });

    setFilter(Filter::You);
    tabs_->button(static_cast<int>(Tab::Mentions))->setChecked(true);
    retranslate();
}

InboxPanel::Tab InboxPanel::tab() const {
    return tabs_->checkedId() == static_cast<int>(Tab::Saved) ? Tab::Saved : Tab::Mentions;
}

void InboxPanel::setTab(Tab tab) {
    if (QAbstractButton* button = tabs_->button(static_cast<int>(tab))) button->setChecked(true);
}

void InboxPanel::setSavedCount(int count) {
    savedCount_ = std::max(0, count);
    tabs_->button(static_cast<int>(Tab::Saved))->setText(savedCount_ > 0 ? text("tab.savedCount").arg(savedCount_)
                                                                          : text("tab.saved"));
}

InboxPanel::Filter InboxPanel::filter() const {
    return static_cast<Filter>(std::max(0, filter_->currentData().toInt()));
}

void InboxPanel::setFilter(Filter filter) {
    const int row = filter_->findData(static_cast<int>(filter));
    if (row >= 0) filter_->setCurrentIndex(row);
}

void InboxPanel::setNewCount(int count) {
    newCount_ = std::max(0, count);
    tabs_->button(static_cast<int>(Tab::Mentions))->setText(newCount_ > 0 ? text("label.mentionsNew").arg(newCount_)
                                                                            : text("label.mentions"));
}

void InboxPanel::setLoading() {
    items_.clear();
    list_->clear();
    more_ = false;
    loadingMore_ = false;
    stack_->setCurrentWidget(list_);
    spinner_->start(QString(), 200, true);
}

void InboxPanel::setItems(const QVector<Item>& items, bool more, bool append) {
    spinner_->stop();
    if (!append) {
        items_.clear();
        list_->clear();
    }

    for (const Item& item : items) {
        items_.append(item);
        auto* row = new QListWidgetItem(list_);
        row->setData(Qt::AccessibleTextRole, item.where + QStringLiteral(": ") + item.author + QLatin1Char(' ') + item.text);
    }

    more_ = more;
    loadingMore_ = false;
    if (items_.isEmpty()) {
        setMessage(text("label.inboxEmpty"));
        return;
    }
    stack_->setCurrentWidget(list_);
}

void InboxPanel::setMessage(const QString& words) {
    spinner_->stop();
    loadingMore_ = false;
    message_->setText(words);
    stack_->setCurrentWidget(message_);
}

void InboxPanel::clearFresh() {
    for (Item& item : items_) item.fresh = false;
    list_->viewport()->update();
}

void InboxPanel::retranslate() {
    title_->setText(text("label.inbox"));
    markRead_->setText(text("button.markAllRead"));
    close_->setToolTip(text("tooltip.closeInbox"));
    close_->setAccessibleName(text("tooltip.closeInbox"));
    const char* filters[] = { "chip.all", "chip.you", "chip.roles", "chip.everyone" };
    for (int i = 0; i < 4; ++i) filter_->setItemText(i, text(filters[i]));
    setNewCount(newCount_);
    setSavedCount(savedCount_);
}

void InboxPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(event);
}
