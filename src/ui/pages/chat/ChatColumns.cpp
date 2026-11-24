#include "ChatColumns.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/shell/PageShade.h"

#include <QBoxLayout>
#include <QCoreApplication>
#include <QCursor>
#include <QEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QToolTip>

#include <algorithm>
#include <functional>

namespace {
    /** @brief The channels column: narrowest, widest, and as wide as it always was. */
    constexpr int kLeftMin = 200;
    constexpr int kLeftMax = 360;
    constexpr int kLeftDefault = 225;

    /** @brief The members column, and the same for a thread read beside the channel. */
    constexpr int kRightMin = 220;
    constexpr int kRightMax = 420;
    constexpr int kSideDefault = 256;
    constexpr int kThreadDefault = 400;

    /** @brief How narrow the middle may get before a column folds away to make room. */
    constexpr int kMiddleRoom = 480;

    /** @brief The frame around a folded column's panels while it is open over the middle. */
    constexpr int kSheetPadding = 6;

    /** @brief Where the widths are kept on this device. */
    constexpr auto kLeftKey = "layout/channelsWidth";
    constexpr auto kSideKey = "layout/membersWidth";
    constexpr auto kThreadKey = "layout/threadWidth";

    QString text(const char* key) {
        return QCoreApplication::translate("ChatColumns", key);
    }

    /**
     * @class ColumnEdge
     * @brief The gap between a column and the middle, dragged to make the column wider or narrower.
     */
    class ColumnEdge : public QWidget {
    public:
        std::function<void()> onPress;
        std::function<void(int)> onDrag;      ///< How far the pointer has gone right since the press.
        std::function<void()> onRelease;
        std::function<void()> onReset;

        ColumnEdge(int width, QWidget* parent) : QWidget(parent) {
            setObjectName(QStringLiteral("chatColumnEdge"));
            setFixedWidth(width);
            setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
            setCursor(Qt::SizeHorCursor);
            setAttribute(Qt::WA_Hover, true);
            setToolTip(text("tooltip.columnEdge"));
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            // A line down the middle of the gap while it is pointed at or dragged; nothing otherwise.
            if (!dragging_ && !underMouse()) return;

            const auto& colors = synapsys::theme::ThemeColors::instance();
            QPainter p(this);
            p.fillRect(QRect(width() / 2 - 1, 8, 2, height() - 16), colors.color(dragging_ ? "accent" : "border-hover"));
        }

        void mousePressEvent(QMouseEvent* event) override {
            if (event->button() != Qt::LeftButton) return QWidget::mousePressEvent(event);

            dragging_ = true;
            pressedAt_ = event->globalPosition().toPoint().x();
            if (onPress) onPress();
            update();
        }

        void mouseMoveEvent(QMouseEvent* event) override {
            if (dragging_ && onDrag) onDrag(event->globalPosition().toPoint().x() - pressedAt_);
        }

        void mouseReleaseEvent(QMouseEvent* event) override {
            if (event->button() != Qt::LeftButton || !dragging_) return QWidget::mouseReleaseEvent(event);

            dragging_ = false;
            QToolTip::hideText();
            if (onRelease) onRelease();
            update();
        }

        void mouseDoubleClickEvent(QMouseEvent* event) override {
            if (event->button() == Qt::LeftButton && onReset) onReset();
        }

        bool event(QEvent* event) override {
            if (event->type() == QEvent::HoverEnter || event->type() == QEvent::HoverLeave) update();
            return QWidget::event(event);
        }

    private:
        bool dragging_ = false;
        int pressedAt_ = 0;
    };
}

namespace synapsys::ui {

ChatColumn::ChatColumn(const QString& name, QWidget* parent) : QWidget(parent) {
    setObjectName(name);
    setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);

    column_ = new QVBoxLayout(this);
    column_->setContentsMargins(0, 0, 0, 0);
}

void ChatColumn::setPreferredWidth(int width) {
    if (width == width_) return;

    width_ = width;
    updateGeometry();
}

void ChatColumn::setFloating(bool floating) {
    if (floating == floating_) return;

    floating_ = floating;
    const int pad = floating ? kSheetPadding : 0;
    column_->setContentsMargins(pad, pad, pad, pad);
    update();
}

QSize ChatColumn::sizeHint() const {
    const int pad = floating_ ? 2 * kSheetPadding : 0;
    return QSize(width_ + pad, column_->sizeHint().height());
}

QSize ChatColumn::minimumSizeHint() const {
    return QSize(0, column_->minimumSize().height());
}

void ChatColumn::paintEvent(QPaintEvent*) {
    // Beside the middle the panels are all there is; over it, they lie on a sheet of the page's colour.
    if (!floating_) return;

    const auto& colors = synapsys::theme::ThemeColors::instance();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    QPainterPath sheet;
    sheet.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
    p.fillPath(sheet, colors.color("bg-base"));
    p.setPen(colors.color("border"));
    p.drawPath(sheet);
}

void ChatColumn::keyPressEvent(QKeyEvent* event) {
    if (floating_ && event->key() == Qt::Key_Escape) {
        emit closeRequested();
        event->accept();
        return;
    }

    QWidget::keyPressEvent(event);
}

ChatColumns::ChatColumns(QWidget* page, QBoxLayout* row, ChatColumn* left, ChatColumn* right)
    : QObject(page), page_(page), row_(row), left_(left), right_(right) {
    // The widths kept from last time, held to what they may be now.
    QSettings settings;
    leftWidth_ = std::clamp(settings.value(kLeftKey, kLeftDefault).toInt(), kLeftMin, kLeftMax);
    sideWidth_ = std::clamp(settings.value(kSideKey, kSideDefault).toInt(), kRightMin, kRightMax);
    threadWidth_ = std::clamp(settings.value(kThreadKey, kThreadDefault).toInt(), kRightMin, kRightMax);
    left_->setPreferredWidth(leftWidth_);
    right_->setPreferredWidth(sideWidth_);

    // The gaps between the columns become the edges that are dragged: as wide as the gaps were.
    // A layout in the row without spacing of its own takes the row's, so the middle keeps the one it had.
    const int gap = std::max(6, row_->spacing());
    for (int i = 0; i < row_->count(); ++i)
        if (QLayout* inner = row_->itemAt(i)->layout()) inner->setSpacing(inner->spacing());
    row_->setSpacing(0);

    auto* leftEdge = new ColumnEdge(gap, page_);
    auto* rightEdge = new ColumnEdge(gap, page_);
    leftEdge_ = leftEdge;
    rightEdge_ = rightEdge;

    row_->insertWidget(0, leftEdge_);
    row_->insertWidget(0, left_);
    row_->addWidget(rightEdge_);
    row_->addWidget(right_);

    leftEdge->onPress = [this] { startDrag(Side::Left); };
    leftEdge->onDrag = [this](int moved) { drag(Side::Left, moved); };
    leftEdge->onRelease = [this] { saveWidths(); };
    leftEdge->onReset = [this] { resetWidth(Side::Left); };

    rightEdge->onPress = [this] { startDrag(Side::Right); };
    rightEdge->onDrag = [this](int moved) { drag(Side::Right, moved); };
    rightEdge->onRelease = [this] { saveWidths(); };
    rightEdge->onReset = [this] { resetWidth(Side::Right); };

    // Over the page, under a column open over it.
    shade_ = new PageShade(page_);
    connect(shade_, &PageShade::clicked, this, &ChatColumns::close);

    connect(left_, &ChatColumn::closeRequested, this, &ChatColumns::close);
    connect(right_, &ChatColumn::closeRequested, this, &ChatColumns::close);
    page_->installEventFilter(this);
}

bool ChatColumns::isFolded(Side side) const {
    return side == Side::Left ? leftFolded_ : rightFolded_;
}

bool ChatColumns::isOpen(Side side) const {
    return openColumn_ && openColumn_ == column(side);
}

void ChatColumns::open(Side side) {
    if (!isFolded(side) || isOpen(side)) return;

    close();
    openColumn_ = column(side);
    openColumn_->setFloating(true);
    placeOpen();

    openColumn_->show();
    shade_->cover(openColumn_);
    openColumn_->setFocus(Qt::PopupFocusReason);
}

void ChatColumns::toggle(Side side) {
    if (isOpen(side)) close();
    else open(side);
}

void ChatColumns::close() {
    if (!openColumn_) return;

    ChatColumn* column = openColumn_;
    openColumn_ = nullptr;
    column->hide();
    column->setFloating(false);
    shade_->hide();
}

void ChatColumns::setRightWide(bool wide) {
    if (wide == rightWide_) return;

    rightWide_ = wide;
    right_->setPreferredWidth(rightWidth());
    relayout();
}

bool ChatColumns::eventFilter(QObject* watched, QEvent* event) {
    if (watched == page_) {
        if (event->type() == QEvent::Resize) relayout();

        // A column open over the page is closed when the page goes, so it is not still open when it comes back.
        if (event->type() == QEvent::Hide) close();
    }

    return QObject::eventFilter(watched, event);
}

void ChatColumns::relayout() {
    // The right column folds first, then the left one, each when the middle would be left too little room.
    const int room = rowWidth();
    const int gap = leftEdge_->width();
    const bool foldRight = theatre_ || room < leftWidth_ + gap + kMiddleRoom + gap + rightWidth();
    const bool foldLeft = theatre_ || (foldRight && room < leftWidth_ + gap + kMiddleRoom);

    if (foldLeft != leftFolded_ || foldRight != rightFolded_) {
        // A column open over the middle that is about to sit beside it again is closed first.
        if (openColumn_ == left_ && !foldLeft) close();
        if (openColumn_ == right_ && !foldRight) close();

        dock(Side::Left, !foldLeft);
        dock(Side::Right, !foldRight);
        emit foldsChanged(leftFolded_, rightFolded_);
    }

    if (openColumn_) placeOpen();
}

void ChatColumns::setLead(QWidget* lead) {
    lead_ = lead;
    leadGap_ = new QWidget(page_);
    leadGap_->setObjectName(QStringLiteral("chatLeadGap"));
    leadGap_->setFixedWidth(leftEdge_->width());
    leadGap_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    row_->insertWidget(0, leadGap_);
    row_->insertWidget(0, lead_);
    relayout();
}

void ChatColumns::setLeadShown(bool shown) {
    if (!lead_) return;
    lead_->setVisible(shown);
    leadGap_->setVisible(shown);
    relayout();
}

void ChatColumns::setTheatre(bool on) {
    if (on == theatre_) return;
    theatre_ = on;
    relayout();
}

void ChatColumns::dock(Side side, bool docked) {
    bool& folded = side == Side::Left ? leftFolded_ : rightFolded_;
    if (folded == !docked) return;
    folded = !docked;

    ChatColumn* c = column(side);
    QWidget* edge = side == Side::Left ? leftEdge_ : rightEdge_;
    edge->setVisible(docked);

    if (!docked) {
        // Out of the row, kept whole, until it is opened over the middle.
        row_->removeWidget(c);
        c->hide();
        return;
    }

    c->setFloating(false);
    if (side == Side::Left) row_->insertWidget(lead_ ? row_->indexOf(leadGap_) + 1 : 0, c);
    else row_->addWidget(c);
    c->show();
}

void ChatColumns::placeOpen() {
    QRect area = page_->rect().marginsRemoved(row_->contentsMargins());
    if (lead_ && lead_->isVisibleTo(page_)) area.setLeft(area.left() + lead_->width() + leadGap_->width());

    // As wide as it is beside the middle, never wider than the page leaves room for.
    const int width = std::min(openColumn_->sizeHint().width(), std::max(0, area.width() - 40));
    const int x = openColumn_ == left_ ? area.left() : area.right() + 1 - width;

    shade_->setGeometry(page_->rect());
    openColumn_->setGeometry(QRect(x, area.top(), width, area.height()));
}

void ChatColumns::startDrag(Side side) {
    dragFrom_ = side == Side::Left ? leftWidth_ : rightWidth();
}

void ChatColumns::drag(Side side, int moved) {
    // Dragged out from the middle the column gets wider: rightwards on the left, leftwards on the right.
    const int lowest = side == Side::Left ? kLeftMin : kRightMin;
    const int width = std::clamp(dragFrom_ + (side == Side::Left ? moved : -moved), lowest, widest(side));

    if (side == Side::Left) {
        leftWidth_ = width;
        left_->setPreferredWidth(width);
    } else {
        (rightWide_ ? threadWidth_ : sideWidth_) = width;
        right_->setPreferredWidth(width);
    }

    QToolTip::showText(QCursor::pos(), text("label.columnWidth").arg(width), side == Side::Left ? leftEdge_ : rightEdge_);
}

void ChatColumns::saveWidths() const {
    QSettings settings;
    settings.setValue(kLeftKey, leftWidth_);
    settings.setValue(kSideKey, sideWidth_);
    settings.setValue(kThreadKey, threadWidth_);
}

void ChatColumns::resetWidth(Side side) {
    if (side == Side::Left) {
        leftWidth_ = kLeftDefault;
        left_->setPreferredWidth(leftWidth_);
    } else {
        (rightWide_ ? threadWidth_ : sideWidth_) = rightWide_ ? kThreadDefault : kSideDefault;
        right_->setPreferredWidth(rightWidth());
    }

    saveWidths();
    relayout();
}

int ChatColumns::widest(Side side) const {
    // What the row has, less the middle's room and the other column beside it, if it is.
    const int gap = leftEdge_->width();
    const int other = side == Side::Left ? (rightFolded_ ? 0 : rightWidth() + gap) : (leftFolded_ ? 0 : leftWidth_ + gap);
    const int room = rowWidth() - kMiddleRoom - gap - other;

    const int lowest = side == Side::Left ? kLeftMin : kRightMin;
    const int highest = side == Side::Left ? kLeftMax : kRightMax;
    return std::clamp(room, lowest, highest);
}

int ChatColumns::rowWidth() const {
    const QMargins margins = row_->contentsMargins();
    const int lead = lead_ && lead_->isVisibleTo(page_) ? lead_->sizeHint().width() + leadGap_->width() : 0;
    return page_->width() - margins.left() - margins.right() - lead;
}

}
