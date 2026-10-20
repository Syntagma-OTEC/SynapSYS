/**
 * @file InboxPanel.cpp
 * @brief Implementation of InboxPanel.h.
 * @author SashexSRB
 */

#include "InboxPanel.h"
#include "SavedPanel.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/BusyOverlay/BusyOverlay.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/utils/DateTimeFormat.h"

#include <QButtonGroup>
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

    constexpr int kPad = 10;       ///< Inside a card.
    constexpr int kGap = 8;        ///< Between cards.
    constexpr int kMaxLines = 2;   ///< Of a message's text.
    constexpr int kJumpHeight = 22;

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
 * @brief A card: where and when, with what kind of ping; who and what they said; Jump.
 */
class InboxCardDelegate : public QStyledItemDelegate {
public:
    explicit InboxCardDelegate(InboxPanel* panel) : QStyledItemDelegate(panel), panel_(panel) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->items_.size()) return QSize(0, 0);
        const int width = std::max(80, option.rect.width() > 0 ? option.rect.width() : panel_->list_->viewport()->width());

        QTextLayout layout(lineOf(panel_->items_.at(i)), option.font);
        layOut(layout, width - 2 * kPad, QFontMetrics(option.font).horizontalAdvance(QStringLiteral("…")));
        const int lines = std::max(1, layout.lineCount());
        return QSize(width, kGap + kPad + headHeight(option.font) + 6 + lines * QFontMetrics(option.font).lineSpacing()
                            + 6 + kJumpHeight + kPad);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->items_.size()) return;
        const InboxPanel::Item& item = panel_->items_.at(i);
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const bool hover = option.state & QStyle::State_MouseOver;

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);

        // The card, its edge warmer while it is new.
        const QRectF card = QRectF(option.rect).adjusted(0.5, kGap + 0.5, -0.5, -0.5);
        p->setBrush(colors.color(hover ? QStringLiteral("hover-surface") : QStringLiteral("bg-elevated")));
        p->setPen(QPen(colors.color(item.fresh ? QStringLiteral("accent") : QStringLiteral("border")), 1));
        p->drawRoundedRect(card, 8, 8);

        const QRect area = option.rect.adjusted(kPad, kGap + kPad, -kPad, -kPad);
        QFont small = option.font;
        small.setPointSizeF(std::max(7.0, option.font.pointSizeF() - 1.5));
        const QFontMetrics smallMetrics(small);
        const int head = headHeight(option.font);
        int x = area.left();

        // A dot for new, where and when; the kind of ping at the right.
        if (item.fresh) {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.color(QStringLiteral("danger")));
            p->drawEllipse(QPointF(x + 3.5, area.top() + head / 2.0), 3.5, 3.5);
            x += 13;
        }

        QFont tagFont = small;
        tagFont.setBold(true);
        const QString tag = kindText(item.kind);
        const int tagWidth = QFontMetrics(tagFont).horizontalAdvance(tag) + 12;
        const QRectF tagRect(area.right() - tagWidth, area.top() + (head - 18) / 2.0, tagWidth, 18);
        p->setPen(Qt::NoPen);
        p->setBrush(colors.surface(QStringLiteral("hover-surface")));
        p->drawRoundedRect(tagRect, 4, 4);
        p->setFont(tagFont);
        p->setPen(colors.color(QStringLiteral("text-muted")));
        p->drawText(tagRect, Qt::AlignCenter, tag);

        QFont where = small;
        where.setBold(true);
        const QString when = QStringLiteral(" · ") + whenOf(item.sent);
        const int room = std::max(0, int(tagRect.left()) - 8 - x - smallMetrics.horizontalAdvance(when));
        const QString place = QFontMetrics(where).elidedText(item.where, Qt::ElideRight, room);
        p->setFont(where);
        p->setPen(colors.color(QStringLiteral("text-primary")));
        p->drawText(QRect(x, area.top(), room, head), Qt::AlignLeft | Qt::AlignVCenter, place);
        p->setFont(small);
        p->setPen(colors.color(QStringLiteral("text-muted")));
        p->drawText(QRect(x + QFontMetrics(where).horizontalAdvance(place), area.top(), area.width(), head),
                    Qt::AlignLeft | Qt::AlignVCenter, when);

        // Who and what: the name bold, then the words, two lines at most.
        QTextLayout layout(lineOf(item), option.font);
        QTextCharFormat bold;
        bold.setFontWeight(QFont::Bold);
        bold.setForeground(colors.color(QStringLiteral("text-bright")));
        layout.setFormats({ QTextLayout::FormatRange{ 0, static_cast<int>(item.author.size()), bold } });
        const bool cut = layOut(layout, area.width(), QFontMetrics(option.font).horizontalAdvance(QStringLiteral("…")));
        p->setPen(colors.color(QStringLiteral("text-primary")));
        const QPointF origin(area.left(), area.top() + head + 6);
        layout.draw(p, origin);
        if (cut && layout.lineCount() > 0) {
            const QTextLine last = layout.lineAt(layout.lineCount() - 1);
            p->setFont(option.font);
            p->drawText(QPointF(origin.x() + last.naturalTextWidth(), origin.y() + last.y() + last.ascent()),
                        QStringLiteral("…"));
        }

        // Jump, drawn: the whole card is what a click takes.
        p->setFont(small);
        const QString jump = text("button.jump");
        const int jumpWidth = smallMetrics.horizontalAdvance(jump) + 20;
        const QRectF jumpRect(area.right() - jumpWidth, area.bottom() - kJumpHeight + 1, jumpWidth, kJumpHeight);
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(colors.color(hover ? QStringLiteral("accent") : QStringLiteral("border")), 1));
        p->drawRoundedRect(jumpRect.adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        p->setPen(colors.color(QStringLiteral("text-bright")));
        p->drawText(jumpRect, Qt::AlignCenter, jump);
        p->restore();
    }

private:
    static int headHeight(const QFont& font) {
        QFont small = font;
        small.setPointSizeF(std::max(7.0, font.pointSizeF() - 1.5));
        return std::max(18, QFontMetrics(small).height());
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
    markRead_->setProperty("class", "secondary");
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

    // Mentions and Saved, one page at a time.
    auto* tabs = new QHBoxLayout;
    tabs->setSpacing(4);
    tabs_ = new QButtonGroup(this);
    tabs_->setExclusive(true);
    for (Tab t : { Tab::Mentions, Tab::Saved }) {
        auto* tab = new QPushButton(this);
        tab->setObjectName(QStringLiteral("inboxTab"));
        tab->setProperty("class", "chip");
        tab->setCheckable(true);
        tab->setCursor(Qt::PointingHandCursor);
        tabs_->addButton(tab, static_cast<int>(t));
        tabs->addWidget(tab);
    }
    tabs->addStretch(1);
    column->addLayout(tabs);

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

    // Which pings: one at a time.
    // Wrapping onto a second line in a narrow column rather than cut off.
    auto* chips = new FlowLayout(nullptr, 6);
    chips_ = new QButtonGroup(this);
    chips_->setExclusive(true);
    for (Filter f : { Filter::All, Filter::You, Filter::Roles, Filter::Everyone }) {
        auto* chip = new QPushButton(mentions);
        chip->setProperty("class", "chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        chips_->addButton(chip, static_cast<int>(f));
        chips->addWidget(chip);
    }
    mentionsColumn->addLayout(chips);
    connect(chips_, &QButtonGroup::idToggled, this, [this](int, bool on) { if (on) emit filterChanged(); });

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
    message_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    message_->setContentsMargins(2, 6, 2, 6);

    stack_->addWidget(list_);
    stack_->addWidget(message_);
    mentionsColumn->addWidget(stack_, 1);

    footnote_ = synapsys::ui::plainLabel(new QLabel(mentions));
    footnote_->setObjectName(QStringLiteral("memberNote"));
    footnote_->setWordWrap(true);
    mentionsColumn->addWidget(footnote_);

    spinner_ = new BusyOverlay(stack_, BusyOverlay::Backdrop::Panel);

    connect(markRead_, &QPushButton::clicked, this, &InboxPanel::markAllReadRequested);
    connect(close_, &QToolButton::clicked, this, &InboxPanel::closeRequested);
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { emit itemActivated(list_->row(item)); });
    connect(list_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (!more_ || loadingMore_ || value < list_->verticalScrollBar()->maximum() - 40) return;
        loadingMore_ = true;
        emit moreWanted();
    });

    chips_->button(static_cast<int>(Filter::You))->setChecked(true);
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
    return static_cast<Filter>(std::max(0, chips_->checkedId()));
}

void InboxPanel::setFilter(Filter filter) {
    if (QAbstractButton* chip = chips_->button(static_cast<int>(filter))) {
        const QSignalBlocker quiet(chips_);
        chip->setChecked(true);
    }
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
    const char* chips[] = { "chip.all", "chip.you", "chip.roles", "chip.everyone" };
    for (int i = 0; i < 4; ++i) chips_->button(i)->setText(text(chips[i]));
    footnote_->setText(text("label.inboxFootnote"));
    setNewCount(newCount_);
    setSavedCount(savedCount_);
}

void InboxPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(event);
}
