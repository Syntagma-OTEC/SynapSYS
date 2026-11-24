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
#include "src/ui/base/panels/MessageCardDelegate.h"

#include <QCoreApplication>
#include <QEvent>
#include <QLabel>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("SavedPanel", key); }

    constexpr int kButtonH = 24;
    constexpr int kButtonGap = 6;
    constexpr int kChipH = 20;
    constexpr int kClock = 11;
    constexpr int kPad = 10;

    /** @brief The three buttons' words, left to right. */
    std::array<QString, 3> buttonWords() {
        return { text("button.jump"), text("button.remindMe"), text("button.done") };
    }

    /** @brief Where a card's buttons are, right-aligned at its foot. */
    std::array<QRect, 3> buttonRects(const QRect& area, const QFont& font) {
        const QFontMetrics fm(synapsys::theme::textFont(synapsys::theme::Text::Meta, font));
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

/** @brief A saved message's card: its reminder's chip at the right, Jump, Remind me and Done under the words. */
class SavedCardDelegate : public synapsys::ui::MessageCardDelegate {
public:
    explicit SavedCardDelegate(QListView* list) : MessageCardDelegate(kChipH, 6, list), list_(list) {}

protected:
    const synapsys::ui::MessageRef* refAt(const QModelIndex& index) const override {
        const auto* rows = static_cast<const synapsys::ui::RowsModel<SavedPanel::Item>*>(index.model());
        return index.row() >= 0 && index.row() < rows->rowCount() ? &rows->at(index.row()) : nullptr;
    }

    QColor dotAt(const QModelIndex& index) const override {
        return itemAt(index).due ? synapsys::theme::ThemeColors::instance().color(QStringLiteral("danger")) : QColor();
    }

    int paintTag(QPainter* p, const QRect& head, const QModelIndex& index) const override {
        // The reminder's chip: a clock and when.
        const SavedPanel::Item& item = itemAt(index);
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const QFont chipFont = smallOf(list_->font());
        const int chipWidth = QFontMetrics(chipFont).horizontalAdvance(item.remind) + kClock + 18;
        const QRectF chip(head.right() + 1 - chipWidth, head.top() + (head.height() - kChipH) / 2.0, chipWidth, kChipH);
        const QColor chipInk = item.due ? colors.color(QStringLiteral("danger")) : colors.color(QStringLiteral("text-muted"));
        p->setPen(Qt::NoPen);
        p->setBrush(colors.surface(QStringLiteral("bg-elevated")));
        p->drawRoundedRect(chip, kChipH / 2.0, kChipH / 2.0);
        const QPixmap clock = synapsys::ui::iconPixmap(u"timeout", kClock, chipInk, p->device()->devicePixelRatioF());
        p->drawPixmap(QRect(int(chip.left()) + 7, int(chip.top() + (kChipH - kClock) / 2.0), kClock, kClock), clock);
        p->setFont(chipFont);
        p->setPen(chipInk);
        p->drawText(chip.adjusted(kClock + 11, 0, -7, 0), Qt::AlignLeft | Qt::AlignVCenter, item.remind);
        return chipWidth;
    }

    int footHeight() const override { return 8 + kButtonH; }

    void paintFoot(QPainter* p, const QRect& area, const QStyleOptionViewItem& option) const override {
        // Jump, Remind me, Done; the one pointed at lit.
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const QPoint pointer = list_->viewport()->mapFromGlobal(QCursor::pos());
        const bool hover = option.state & QStyle::State_MouseOver;
        const auto words = buttonWords();
        const auto buttons = buttonRects(area, option.font);
        p->setFont(smallOf(option.font));
        for (int b = 0; b < 3; ++b) {
            const bool lit = hover && buttons[b].contains(pointer);
            p->setBrush(lit ? colors.surface(QStringLiteral("hover-surface")) : QColor(Qt::transparent));
            p->setPen(QPen(colors.color(lit ? QStringLiteral("accent") : QStringLiteral("border")), 1));
            p->drawRoundedRect(QRectF(buttons[b]).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
            p->setPen(colors.color(QStringLiteral("text-bright")));
            p->drawText(buttons[b], Qt::AlignCenter, words[b]);
        }
    }

private:
    const SavedPanel::Item& itemAt(const QModelIndex& index) const { return *static_cast<const SavedPanel::Item*>(refAt(index)); }

    QListView* list_;
};

SavedPanel::SavedPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("savedPanel"));

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(8);

    stack_ = new QStackedWidget(this);
    model_ = new synapsys::ui::RowsModel<Item>(this);
    list_ = new QListView(stack_);
    list_->setObjectName(QStringLiteral("inboxCards"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setResizeMode(QListView::Adjust);
    list_->setModel(model_);
    list_->setItemDelegate(new SavedCardDelegate(list_));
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
    model_->set(items);
    if (list_->verticalScrollBar()) list_->verticalScrollBar()->setValue(scrolled);
    stack_->setCurrentWidget(items.isEmpty() ? static_cast<QWidget*>(empty_) : list_);
}

SavedPanel::Button SavedPanel::buttonAt(int row, const QPoint& pos) const {
    const QModelIndex index = model_->index(row);
    if (!index.isValid()) return Button::None;

    const QRect area = list_->visualRect(index).adjusted(kPad, kPad, -kPad, -kPad);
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
            if (me->button() != Qt::LeftButton || !index.isValid() || index.row() >= items().size()) return false;

            const QString key = items().at(index.row()).key;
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
