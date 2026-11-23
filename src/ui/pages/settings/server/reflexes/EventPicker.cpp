#include "EventPicker.h"
#include "src/theme/Typography.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/Icons.h"
#include "src/ui/shell/PopupArea.h"

#include <QCoreApplication>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace synapsys::ui::reflexes {

namespace {
    QString text(const char* key) { return QCoreApplication::translate("EventPicker", key); }

    constexpr int kWidth = 360;
    constexpr int kRowHeight = 56;
    constexpr int kTile = 32;
    constexpr int kMostRows = 7;
    constexpr int kRadius = 10;
    constexpr int kMaxSearchChars = 100;

    /** @brief Where a list item keeps the index of its choice. */
    constexpr int kChoiceIndex = Qt::UserRole + 1;
}

/**
 * @class EventChoiceDelegate
 * @brief The title bold, when it happens under it, a row lit while pointed at.
 */
class EventChoiceDelegate : public QStyledItemDelegate {
public:
    explicit EventChoiceDelegate(EventPicker* picker) : QStyledItemDelegate(picker), picker_(picker) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
        return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kRowHeight));
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.data(kChoiceIndex).toInt();
        if (i < 0 || i >= picker_->choices_.size()) return;

        const EventPicker::Choice& choice = picker_->choices_.at(i);
        const auto& colors = synapsys::theme::ThemeColors::instance();

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);

        // Lit while pointed at; otherwise a hairline under it.
        if (option.state & QStyle::State_MouseOver) {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.color(QStringLiteral("hover-surface")));
            p->drawRoundedRect(QRectF(option.rect).adjusted(0, 1, 0, -1), 8, 8);
        } else {
            p->setPen(colors.color(QStringLiteral("border-subtle")));
            p->drawLine(option.rect.left() + 10, option.rect.bottom(), option.rect.right() - 10, option.rect.bottom());
        }

        // A calendar in a tile, then the title and under it when.
        const QRect r = option.rect.adjusted(10, 0, -10, 0);
        const QRectF tile(r.left(), r.top() + (r.height() - kTile) / 2.0, kTile, kTile);
        p->setPen(Qt::NoPen);
        p->setBrush(colors.color(QStringLiteral("bg-elevated")));
        p->drawRoundedRect(tile, 8, 8);
        constexpr int kGlyph = 16;
        p->drawPixmap(QRect(int(tile.left()) + (kTile - kGlyph) / 2, int(tile.top()) + (kTile - kGlyph) / 2, kGlyph, kGlyph),
                      synapsys::ui::iconPixmap(u"calendar", kGlyph, colors.color(QStringLiteral("text-muted")),
                                               p->device()->devicePixelRatioF()));

        const int x = int(tile.right()) + 12;
        const int width = std::max(0, r.right() - x);
        QFont name = option.font;
        name.setBold(true);
        const QFontMetrics nfm(name);
        QFont small = option.font;
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        const QFontMetrics sfm(small);
        const int top = r.top() + (r.height() - nfm.height() - 2 - sfm.height()) / 2;

        p->setFont(name);
        p->setPen(colors.color(QStringLiteral("text-bright")));
        p->drawText(QRect(x, top, width, nfm.height()), Qt::AlignLeft | Qt::AlignVCenter, nfm.elidedText(choice.title, Qt::ElideRight, width));

        p->setFont(small);
        p->setPen(colors.color(QStringLiteral("text-muted")));
        p->drawText(QRect(x, top + nfm.height() + 2, width, sfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                    sfm.elidedText(choice.detail, Qt::ElideRight, width));
        p->restore();
    }

    bool editorEvent(QEvent* event, QAbstractItemModel*, const QStyleOptionViewItem&, const QModelIndex& index) override {
        if (event->type() != QEvent::MouseButtonRelease || static_cast<QMouseEvent*>(event)->button() != Qt::LeftButton) return false;

        const int i = index.data(kChoiceIndex).toInt();
        if (i < 0 || i >= picker_->choices_.size()) return false;

        const quint64 id = picker_->choices_.at(i).id;
        picker_->hide();
        emit picker_->picked(id);
        return true;
    }

private:
    EventPicker* picker_;
};

EventPicker::EventPicker(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("eventPicker"));
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setFixedWidth(kWidth);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(8, 8, 8, 8);
    column->setSpacing(6);

    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("eventPickerSearch"));
    search_->setPlaceholderText(text("placeholder.searchEvents"));
    search_->setClearButtonEnabled(true);
    search_->setMaxLength(kMaxSearchChars);
    search_->addAction(synapsys::ui::themedIcon(u"search"), QLineEdit::LeadingPosition);
    column->addWidget(search_);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("eventPickerList"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setUniformItemSizes(true);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setCursor(Qt::PointingHandCursor);
    list_->setItemDelegate(new EventChoiceDelegate(this));
    column->addWidget(list_);

    empty_ = new QLabel(text("label.noEventsMatch"), this);
    empty_->setObjectName(QStringLiteral("eventPickerNote"));
    empty_->setWordWrap(true);
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setContentsMargins(12, 20, 12, 20);
    column->addWidget(empty_);

    note_ = new QLabel(this);
    note_->setObjectName(QStringLiteral("eventPickerNote"));
    note_->setWordWrap(true);
    note_->setAlignment(Qt::AlignCenter);
    note_->setContentsMargins(6, 2, 6, 2);
    column->addWidget(note_);

    // On the panel, not in boxes of their own: the theme frames lists and some labels.
    setStyleSheet(QStringLiteral("#eventPicker QLabel { background: transparent; border: none; }"
                                 "#eventPickerList { background: transparent; border: none; }"));

    connect(search_, &QLineEdit::textChanged, this, &EventPicker::applyFilter);

    // Enter takes the first of what is listed.
    connect(search_, &QLineEdit::returnPressed, this, [this] {
        if (list_->count() == 0) return;

        const int i = list_->item(0)->data(kChoiceIndex).toInt();
        if (i < 0 || i >= choices_.size()) return;

        const quint64 id = choices_.at(i).id;
        hide();
        emit picked(id);
    });
}

void EventPicker::popUp(const QVector<Choice>& choices, const QString& note, const QRect& anchor) {
    choices_ = choices;
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
    search_->clear();
    applyFilter();

    adjustSize();
    QPoint pos(anchor.right() - width(), anchor.bottom() + 6);

    // Inside the window it opens over, and no larger than it.
    const QRect avail = synapsys::ui::popupArea(this, anchor.center());
    synapsys::ui::fitInto(this, avail);
    pos.setX(std::clamp(pos.x(), avail.left(), std::max(avail.left(), avail.right() - width())));
    pos.setY(std::clamp(pos.y(), avail.top(), std::max(avail.top(), avail.bottom() - height())));

    move(pos);
    show();
    raise();
    search_->setFocus();
}

void EventPicker::applyFilter() {
    const QString words = search_->text().trimmed();

    list_->clear();
    for (int i = 0; i < choices_.size(); ++i) {
        const Choice& c = choices_.at(i);
        if (!words.isEmpty() && !c.title.contains(words, Qt::CaseInsensitive) && !c.detail.contains(words, Qt::CaseInsensitive)) continue;

        auto* item = new QListWidgetItem(list_);
        item->setData(kChoiceIndex, i);
        item->setData(Qt::AccessibleTextRole, c.title + QStringLiteral(": ") + c.detail);
    }

    const bool any = list_->count() > 0;
    list_->setVisible(any);
    empty_->setVisible(!any);
    list_->setFixedHeight(std::min(list_->count(), kMostRows) * synapsys::theme::DisplayPrefs::textPx(kRowHeight) + 2);
    adjustSize();
}

void EventPicker::paintEvent(QPaintEvent* event) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const auto& colors = synapsys::theme::ThemeColors::instance();

    QPainterPath card;
    card.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);
    p.fillPath(card, colors.color(QStringLiteral("bg-panel")));
    p.setPen(QPen(colors.color(QStringLiteral("border"))));
    p.drawPath(card);

    QFrame::paintEvent(event);
}

}
