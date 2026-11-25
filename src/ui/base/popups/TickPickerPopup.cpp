/**
 * @file TickPickerPopup.cpp
 * @brief Implementation of TickPickerPopup.h.
 * @author SashexSRB
 */

#include "TickPickerPopup.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/base/rows/RowDelegate.h"
#include "src/ui/shell/PopupArea.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

namespace synapsys::ui {

namespace {
    constexpr int kDot = 10;
    constexpr int kBox = 16;
}

/** @brief A heading in small capitals with a line after it, or a row's tick box, dot, name and note; a click picks it. */
class TickRowDelegate : public RowDelegate {
public:
    explicit TickRowDelegate(TickPickerPopup* picker) : RowDelegate(picker, Selection::Cursor), picker_(picker) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(heading(index) ? TickPickerPopup::kHeadingHeight
                                                                                               : TickPickerPopup::kRowHeight));
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        if (!heading(index)) {
            RowDelegate::paint(p, option, index);
            return;
        }

        const auto& colors = synapsys::theme::ThemeColors::instance();
        const QRect r = option.rect.adjusted(10, 0, -10, 0);
        QFont caps = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, option.font);
        caps.setWeight(QFont::DemiBold);
        caps.setLetterSpacing(QFont::PercentageSpacing, 106);
        const QFontMetrics fm(caps);
        const QString text = fm.elidedText(look(index).name.toUpper(), Qt::ElideRight, r.width() * 2 / 3);
        const int baseline = r.bottom() - 6;
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        p->setFont(caps);
        p->setPen(colors.color(QStringLiteral("text-muted")));
        p->drawText(QPoint(r.left(), baseline), text);
        p->setPen(QPen(colors.color(QStringLiteral("border")), 1));
        p->drawLine(QPointF(r.left() + fm.horizontalAdvance(text) + 8, baseline - fm.ascent() / 2.0 + 0.5),
                    QPointF(r.right(), baseline - fm.ascent() / 2.0 + 0.5));
        p->restore();
    }

    bool editorEvent(QEvent* event, QAbstractItemModel*, const QStyleOptionViewItem&, const QModelIndex& index) override {
        if (event->type() != QEvent::MouseButtonRelease || static_cast<QMouseEvent*>(event)->button() != Qt::LeftButton) return false;

        // The cursor follows the click, so the keys go on from there.
        if (index.flags() != Qt::NoItemFlags) picker_->list_->setCurrentRow(index.row());
        picker_->pickRow(index.row());
        return true;
    }

protected:
    void paintRow(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const TickPickerPopup::Look row = look(index);
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const QRect r = option.rect.adjusted(10, 0, -10, 0);

        // The tick box: filled in the accent colour with a white tick when ticked.
        const QRectF box(r.left() + 0.5, r.center().y() - kBox / 2.0 + 1, kBox - 1, kBox - 1);
        p->setPen(QPen(row.ticked ? colors.color(QStringLiteral("accent")) : colors.color(QStringLiteral("border-hover")), 1));
        p->setBrush(row.ticked ? colors.color(QStringLiteral("accent")) : QColor(Qt::transparent));
        p->drawRoundedRect(box, 4, 4);
        if (row.ticked) {
            QPainterPath tick;
            tick.moveTo(box.left() + 4, box.center().y() + 0.5);
            tick.lineTo(box.left() + 6.5, box.bottom() - 4);
            tick.lineTo(box.right() - 3.5, box.top() + 4.5);
            p->setPen(QPen(colors.color(QStringLiteral("selected-text")), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->setBrush(Qt::NoBrush);
            p->drawPath(tick);
        }

        // Round for a role, square for a person; without a colour of its own, the one names have.
        const int dotLeft = r.left() + kBox + 8;
        const QRectF dotRect(dotLeft, r.center().y() - kDot / 2.0 + 0.5, kDot, kDot);
        p->setPen(Qt::NoPen);
        p->setBrush(row.dot.isValid() ? row.dot : colors.color(QStringLiteral("text-muted")));
        if (row.square) p->drawRoundedRect(dotRect, 2, 2);
        else p->drawEllipse(dotRect);

        // The note first, so the name gives way to it rather than the other way round.
        int right = r.right();
        if (!row.note.isEmpty()) {
            const QFont fine = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, option.font);
            const QFontMetrics fm(fine);
            const QString note = fm.elidedText(row.note, Qt::ElideRight, r.width() / 3);
            const int width = fm.horizontalAdvance(note);
            p->setFont(fine);
            p->setPen(colors.color(QStringLiteral("text-faint")));
            p->drawText(QRect(right - width, r.top(), width, r.height()), Qt::AlignRight | Qt::AlignVCenter, note);
            right -= width + 8;
        }
        const QRect text(dotLeft + kDot + 8, r.top(), right - dotLeft - kDot - 8, r.height());
        p->setFont(option.font);
        p->setPen(colors.color(QStringLiteral("text-primary")));
        p->drawText(text, Qt::AlignLeft | Qt::AlignVCenter, option.fontMetrics.elidedText(row.name, Qt::ElideRight, text.width()));
    }

private:
    int rowOf(const QModelIndex& index) const { return index.data(TickPickerPopup::kRowRole).toInt(); }
    bool heading(const QModelIndex& index) const { const int i = rowOf(index); return i >= 0 && i < picker_->rowCount() && picker_->headingAt(i); }
    TickPickerPopup::Look look(const QModelIndex& index) const {
        const int i = rowOf(index);
        return i >= 0 && i < picker_->rowCount() ? picker_->lookAt(i) : TickPickerPopup::Look{};
    }

    TickPickerPopup* picker_;
};

TickPickerPopup::TickPickerPopup(const QString& objectName, int width, const QString& placeholder, const QString& addName,
                                 QWidget* parent)
    : FloatingPopup(parent, "bg-elevated") {
    setObjectName(objectName);
    setFixedWidth(width);

    column_ = new QVBoxLayout(this);
    column_->setContentsMargins(8, 8, 8, 8);
    column_->setSpacing(6);

    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("rolePickerSearch"));
    search_->setPlaceholderText(placeholder);
    search_->setClearButtonEnabled(true);
    search_->installEventFilter(this);
    column_->addWidget(search_);
    connect(search_, &QLineEdit::textChanged, this, [this] { filter(); });

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("rolePickerList"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setItemDelegate(new TickRowDelegate(this));
    column_->addWidget(list_, 1);

    // Names are painted by the delegate, never read as markup; this is the app's own words.
    none_ = new QLabel(this);
    none_->setObjectName(QStringLiteral("rolePickerEmpty"));
    none_->setTextFormat(Qt::PlainText);
    none_->setWordWrap(true);
    column_->addWidget(none_);

    // Nothing is given until Add is pressed. The search keeps the focus, so the keys go on working there.
    footer_ = new QWidget(this);
    footer_->setObjectName(QStringLiteral("rolePickerFooter"));
    auto* buttons = new QHBoxLayout(footer_);
    buttons->setContentsMargins(0, 2, 0, 0);
    buttons->setSpacing(6);
    add_ = new QPushButton(footer_);
    add_->setObjectName(addName);
    auto* cancel = new QPushButton(tr("button.cancel"), footer_);
    cancel->setProperty("class", "secondary");
    for (QPushButton* b : { add_, cancel }) {
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
    }
    connect(add_, &QPushButton::clicked, this, [this] { accept(); });
    connect(cancel, &QPushButton::clicked, this, &QWidget::hide);
    buttons->addWidget(add_, 1);
    buttons->addWidget(cancel);
    column_->addWidget(footer_);
}

void TickPickerPopup::filter() {
    const QString wanted = search_->text().trimmed();
    list_->clear();
    stepping_ = false;

    int pendingHeading = -1;
    int kept = 0;
    int listHeight = 0;
    bool anyAtAll = false;
    for (int i = 0; i < rowCount(); ++i) {
        if (headingAt(i)) {
            pendingHeading = i;
            continue;
        }
        anyAtAll = true;
        if (!wanted.isEmpty() && !keeps(i, wanted)) continue;

        // A heading goes in only once something under it does.
        if (pendingHeading >= 0) {
            auto* heading = new QListWidgetItem(list_);
            heading->setData(kRowRole, pendingHeading);
            heading->setFlags(Qt::NoItemFlags);
            if (list_->count() <= kMostRows) listHeight += synapsys::theme::DisplayPrefs::textPx(kHeadingHeight);
            pendingHeading = -1;
        }
        auto* item = new QListWidgetItem(list_);
        item->setData(kRowRole, i);
        item->setToolTip(tipAt(i));
        if (list_->count() <= kMostRows) listHeight += synapsys::theme::DisplayPrefs::textPx(kRowHeight);
        ++kept;
    }

    // The first row is the one Enter and Space start from.
    cursorToFirst();
    none_->setText(noneText(anyAtAll));
    none_->setVisible(kept == 0);
    list_->setVisible(kept > 0);
    list_->setFixedHeight(listHeight + 2);
    search_->setVisible(anyAtAll);
    footer_->setVisible(anyAtAll);
    filtered(anyAtAll);
    adjustSize();
}

void TickPickerPopup::openUnder(const QRect& anchor) {
    search_->clear();
    filter();
    adjustSize();
    openPopup(this, QPoint(anchor.left(), anchor.bottom() + 6), anchor, anchor.top() - height() - 6);
    search_->setFocus();
}

void TickPickerPopup::cursorToFirst() {
    for (int i = 0; i < list_->count(); ++i)
        if (list_->item(i)->flags() != Qt::NoItemFlags) {
            list_->setCurrentRow(i);
            break;
        }
}

bool TickPickerPopup::eventFilter(QObject* watched, QEvent* event) {
    if (watched != search_ || event->type() != QEvent::KeyPress) return FloatingPopup::eventFilter(watched, event);

    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
        // With nothing ticked, the row under the cursor is the one meant.
        if (nothingTicked()) pickRow(list_->currentRow());
        accept();
        return true;
    }

    // Space ticks before anything is typed, or once the arrows have moved the cursor; otherwise it is part of a name.
    if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier && (search_->text().isEmpty() || stepping_)) {
        pickRow(list_->currentRow());
        return true;
    }

    if (key->key() != Qt::Key_Down && key->key() != Qt::Key_Up) return FloatingPopup::eventFilter(watched, event);

    // Steps over the headings, which cannot be picked.
    const int step = key->key() == Qt::Key_Down ? 1 : -1;
    for (int i = list_->currentRow() + step; i >= 0 && i < list_->count(); i += step)
        if (list_->item(i)->flags() != Qt::NoItemFlags) {
            list_->setCurrentRow(i);
            break;
        }
    stepping_ = true;
    return true;
}

}
