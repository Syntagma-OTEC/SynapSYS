/**
 * @file SavedPanel.cpp
 * @brief Implementation of SavedPanel.h.
 * @author SashexSRB
 */

#include "SavedPanel.h"
#include "src/theme/Typography.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/prefs/DateTimeFormat.h"

#include <QCoreApplication>
#include <QEvent>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTextLayout>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("SavedPanel", key); }

    constexpr int kPad = 10;        ///< Inside a row.
    constexpr int kGap = 0;         ///< Over a row.
    constexpr int kMaxLines = 2;    ///< Of a message's words.
    constexpr int kButtonH = 24;
    constexpr int kButtonGap = 6;
    constexpr int kChipH = 20;
    constexpr int kClock = 11;

    QFont smallOf(const QFont& font) {
        QFont small = font;
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        return small;
    }

    int headHeight(const QFont& font) { return std::max(kChipH, QFontMetrics(smallOf(font)).height()); }

    /** @brief When, short: the time today, "Yesterday", else the date. */
    QString whenOf(const QDateTime& sent) {
        if (!sent.isValid()) return QString();
        const QDateTime local = sent.toLocalTime();
        const QDate today = QDate::currentDate();
        if (local.date() == today) return DateTimeFormat::instance().formatTime(local.time());
        if (local.date() == today.addDays(-1)) return text("label.yesterday");
        return DateTimeFormat::instance().formatDate(local.date());
    }

    QString lineOf(const SavedPanel::Item& item) { return item.author + QLatin1Char(' ') + item.text; }

    /** @brief Lays out at most kMaxLines lines; the last leaves room for an ellipsis when words are left over. */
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

    /** @brief The three buttons' words, left to right. */
    std::array<QString, 3> buttonWords() {
        return { text("button.jump"), text("button.remindMe"), text("button.done") };
    }

    /** @brief Where a card's buttons are, right-aligned at its foot. */
    std::array<QRect, 3> buttonRects(const QRect& area, const QFont& font) {
        const QFontMetrics fm(smallOf(font));
        const auto words = buttonWords();
        std::array<QRect, 3> out;
        int right = area.right();
        for (int i = 2; i >= 0; --i) {
            const int width = fm.horizontalAdvance(words[i]) + 20;
            out[i] = QRect(right - width + 1, area.bottom() - kButtonH + 1, width, kButtonH);
            right -= width + kButtonGap;
        }
        return out;
    }
}

/**
 * @class SavedCardDelegate
 * @brief A row: where and when, with its reminder; who and what they said; Jump, Remind me, Done.
 */
class SavedCardDelegate : public QStyledItemDelegate {
public:
    explicit SavedCardDelegate(SavedPanel* panel) : QStyledItemDelegate(panel), panel_(panel) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->items_.size()) return QSize(0, 0);
        const int width = std::max(80, option.rect.width() > 0 ? option.rect.width() : panel_->list_->viewport()->width());

        QTextLayout layout(lineOf(panel_->items_.at(i)), option.font);
        layOut(layout, width - 2 * kPad, QFontMetrics(option.font).horizontalAdvance(QStringLiteral("…")));
        const int lines = std::max(1, layout.lineCount());
        return QSize(width, kGap + kPad + headHeight(option.font) + 6 + lines * QFontMetrics(option.font).lineSpacing()
                            + 8 + kButtonH + kPad);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->items_.size()) return;
        const SavedPanel::Item& item = panel_->items_.at(i);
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
            p->drawLine(option.rect.left() + kPad, option.rect.bottom(), option.rect.right() - kPad, option.rect.bottom());
        }

        const QRect area = option.rect.adjusted(kPad, kGap + kPad, -kPad, -kPad);

        // A red dot in the gutter while its reminder is due.
        if (item.due) {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.color(QStringLiteral("danger")));
            p->drawEllipse(QPointF(option.rect.left() + kPad / 2.0, area.top() + headHeight(option.font) / 2.0), 3, 3);
        }
        const QFont small = smallOf(option.font);
        const QFontMetrics smallMetrics(small);
        const int head = headHeight(option.font);

        // The reminder's chip at the right: a clock and when.
        QFont chipFont = small;
        chipFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, chipFont);
        const QFontMetrics chipMetrics(chipFont);
        const int chipWidth = chipMetrics.horizontalAdvance(item.remind) + kClock + 18;
        const QRectF chip(area.right() + 1 - chipWidth, area.top() + (head - kChipH) / 2.0, chipWidth, kChipH);
        const QColor chipInk = item.due ? colors.color(QStringLiteral("danger")) : colors.color(QStringLiteral("text-muted"));
        p->setPen(Qt::NoPen);
        p->setBrush(colors.surface(QStringLiteral("bg-elevated")));
        p->drawRoundedRect(chip, kChipH / 2.0, kChipH / 2.0);
        const QPixmap clock = synapsys::ui::iconPixmap(u"timeout", kClock, chipInk, p->device()->devicePixelRatioF());
        p->drawPixmap(QRect(int(chip.left()) + 7, int(chip.top() + (kChipH - kClock) / 2.0), kClock, kClock), clock);
        p->setFont(chipFont);
        p->setPen(chipInk);
        p->drawText(chip.adjusted(kClock + 11, 0, -7, 0), Qt::AlignLeft | Qt::AlignVCenter, item.remind);

        // Where and when, cut to what is left of the line.
        QFont where = small;
        where.setBold(true);
        const QString when = whenOf(item.sent).isEmpty() ? QString() : QStringLiteral(" · ") + whenOf(item.sent);
        const int room = std::max(0, int(chip.left()) - 8 - area.left() - smallMetrics.horizontalAdvance(when));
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
        const QPointF origin(area.left(), area.top() + head + 6);
        layout.draw(p, origin);
        if (cut && layout.lineCount() > 0) {
            const QTextLine last = layout.lineAt(layout.lineCount() - 1);
            p->setFont(option.font);
            p->drawText(QPointF(origin.x() + last.naturalTextWidth(), origin.y() + last.y() + last.ascent()), QStringLiteral("…"));
        }

        // Jump, Remind me, Done; the one pointed at lit.
        const QPoint pointer = panel_->list_->viewport()->mapFromGlobal(QCursor::pos());
        const auto words = buttonWords();
        const auto buttons = buttonRects(area, option.font);
        p->setFont(small);
        for (int b = 0; b < 3; ++b) {
            const bool lit = hover && buttons[b].contains(pointer);
            p->setBrush(lit ? colors.surface(QStringLiteral("hover-surface")) : QColor(Qt::transparent));
            p->setPen(QPen(colors.color(lit ? QStringLiteral("accent") : QStringLiteral("border")), 1));
            p->drawRoundedRect(QRectF(buttons[b]).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
            p->setPen(colors.color(QStringLiteral("text-bright")));
            p->drawText(buttons[b], Qt::AlignCenter, words[b]);
        }
        p->restore();
    }

private:
    SavedPanel* panel_;
};

SavedPanel::SavedPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("savedPanel"));

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(8);

    stack_ = new QStackedWidget(this);
    list_ = new QListWidget(stack_);
    list_->setObjectName(QStringLiteral("inboxCards"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setResizeMode(QListView::Adjust);
    list_->setItemDelegate(new SavedCardDelegate(this));
    list_->viewport()->installEventFilter(this);

    empty_ = synapsys::ui::plainLabel(new QLabel(stack_));
    empty_->setObjectName(QStringLiteral("inboxMessage"));
    empty_->setWordWrap(true);
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setContentsMargins(16, 24, 16, 24);

    stack_->addWidget(list_);
    stack_->addWidget(empty_);
    column->addWidget(stack_, 1);

    retranslate();
    setItems({});
}

void SavedPanel::setItems(const QVector<Item>& items) {
    // The list keeps where it was scrolled to when only the cards changed.
    const int scrolled = list_->verticalScrollBar() ? list_->verticalScrollBar()->value() : 0;
    items_ = items;
    list_->clear();
    for (const Item& item : items_) {
        auto* row = new QListWidgetItem(list_);
        row->setData(Qt::AccessibleTextRole, item.where + QStringLiteral(": ") + item.author + QLatin1Char(' ') + item.text);
    }
    if (list_->verticalScrollBar()) list_->verticalScrollBar()->setValue(scrolled);
    stack_->setCurrentWidget(items_.isEmpty() ? static_cast<QWidget*>(empty_) : list_);
}

SavedPanel::Button SavedPanel::buttonAt(int row, const QPoint& pos) const {
    QListWidgetItem* item = list_->item(row);
    if (!item) return Button::None;

    const QRect rect = list_->visualItemRect(item);
    const QRect area = rect.adjusted(kPad, kGap + kPad, -kPad, -kPad);
    const auto buttons = buttonRects(area, list_->font());
    for (int b = 0; b < 3; ++b)
        if (buttons[b].contains(pos)) return static_cast<Button>(b);
    return Button::None;
}

bool SavedPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == list_->viewport()) {
        // The pointer over a button lights it and shows a hand.
        if (event->type() == QEvent::MouseMove) {
            const auto* me = static_cast<QMouseEvent*>(event);
            const QModelIndex index = list_->indexAt(me->pos());
            const bool onButton = index.isValid() && buttonAt(index.row(), me->pos()) != Button::None;
            list_->viewport()->setCursor(onButton ? Qt::PointingHandCursor : Qt::ArrowCursor);
            list_->viewport()->update();
        } else if (event->type() == QEvent::Leave) {
            list_->viewport()->update();
        } else if (event->type() == QEvent::MouseButtonRelease) {
            const auto* me = static_cast<QMouseEvent*>(event);
            const QModelIndex index = list_->indexAt(me->pos());
            if (me->button() != Qt::LeftButton || !index.isValid() || index.row() >= items_.size()) return false;

            const QString key = items_.at(index.row()).key;
            switch (buttonAt(index.row(), me->pos())) {
                case Button::Jump:   emit jumpRequested(key); return true;
                case Button::Remind: emit remindRequested(key, list_->viewport()->mapToGlobal(me->pos())); return true;
                case Button::Done:   emit doneRequested(key); return true;
                case Button::None:   break;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void SavedPanel::retranslate() {
    empty_->setText(text("label.savedEmpty"));
    list_->viewport()->update();
}

void SavedPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(event);
}
