#include "RolePicker.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "src/ui/shell/PopupArea.h"
#include "src/theme/ThemeColors.h"

#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

using namespace synapsys::model;

namespace {
    constexpr int kWidth = 248;
    constexpr int kRoleHeight = 30;
    constexpr int kHeadingHeight = 26;
    constexpr int kMostRows = 10;
    constexpr int kRadius = 10;
    constexpr int kDot = 10;
    constexpr int kBox = 16;

    /** @brief Where a list item keeps the index of its row. */
    constexpr int kRowIndex = Qt::UserRole + 1;
}

/**
 * @class RolePickerDelegate
 * @brief A heading in small capitals with a line after it, or a role's tick box, dot and name.
 */
class RolePickerDelegate : public QStyledItemDelegate {
public:
    explicit RolePickerDelegate(RolePicker* picker) : QStyledItemDelegate(picker), picker_(picker) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const bool heading = picker_->rows_.value(index.data(kRowIndex).toInt()).roleId == 0;
        return QSize(option.rect.width(), heading ? synapsys::theme::DisplayPrefs::textPx(kHeadingHeight) : kRoleHeight);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const RolePicker::Row row = picker_->rows_.value(index.data(kRowIndex).toInt());
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const QRect r = option.rect.adjusted(10, 0, -10, 0);

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);

        if (row.roleId == 0) {
            QFont small = option.font;
            small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
            small.setWeight(QFont::DemiBold);
            small.setLetterSpacing(QFont::PercentageSpacing, 106);
            const QFontMetrics fm(small);

            const QString text = fm.elidedText(row.name.toUpper(), Qt::ElideRight, r.width() * 2 / 3);
            const int textWidth = fm.horizontalAdvance(text);
            const int baseline = r.bottom() - 6;

            p->setFont(small);
            p->setPen(colors.color(QStringLiteral("text-muted")));
            p->drawText(QPoint(r.left(), baseline), text);
            p->setPen(QPen(colors.color(QStringLiteral("border")), 1));
            p->drawLine(QPointF(r.left() + textWidth + 8, baseline - fm.ascent() / 2.0 + 0.5),
                        QPointF(r.right(), baseline - fm.ascent() / 2.0 + 0.5));
            p->restore();
            return;
        }

        if (option.state & (QStyle::State_MouseOver | QStyle::State_Selected)) {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.color(QStringLiteral("hover-surface")));
            p->drawRoundedRect(QRectF(option.rect).adjusted(4, 1, -4, -1), 6, 6);
        }

        // The tick box: filled in the accent colour with a white tick when ticked.
        const bool on = picker_->ticked_.contains(row.roleId);
        const QRectF box(r.left() + 0.5, r.center().y() - kBox / 2.0 + 1, kBox - 1, kBox - 1);
        p->setPen(QPen(on ? colors.color(QStringLiteral("accent")) : colors.color(QStringLiteral("border-hover")), 1));
        p->setBrush(on ? colors.color(QStringLiteral("accent")) : QColor(Qt::transparent));
        p->drawRoundedRect(box, 4, 4);

        if (on) {
            QPainterPath tick;
            tick.moveTo(box.left() + 4, box.center().y() + 0.5);
            tick.lineTo(box.left() + 6.5, box.bottom() - 4);
            tick.lineTo(box.right() - 3.5, box.top() + 4.5);
            p->setPen(QPen(colors.color(QStringLiteral("selected-text")), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->setBrush(Qt::NoBrush);
            p->drawPath(tick);
        }

        // A role without a colour of its own shows the one names have.
        const int dotLeft = r.left() + kBox + 8;
        const QColor dot = row.color ? QColor::fromRgb(row.color) : colors.color(QStringLiteral("text-muted"));
        p->setPen(Qt::NoPen);
        p->setBrush(dot);
        p->drawEllipse(QRectF(dotLeft, r.center().y() - kDot / 2.0 + 0.5, kDot, kDot));

        const QRect text(dotLeft + kDot + 8, r.top(), r.right() - dotLeft - kDot - 8, r.height());
        p->setFont(option.font);
        p->setPen(colors.color(QStringLiteral("text-primary")));
        p->drawText(text, Qt::AlignLeft | Qt::AlignVCenter, option.fontMetrics.elidedText(row.name, Qt::ElideRight, text.width()));
        p->restore();
    }

    bool editorEvent(QEvent* event, QAbstractItemModel*, const QStyleOptionViewItem&, const QModelIndex& index) override {
        if (event->type() != QEvent::MouseButtonRelease) return false;
        if (static_cast<QMouseEvent*>(event)->button() != Qt::LeftButton) return false;

        // The cursor follows the click, so the keys go on from there.
        if (index.flags() != Qt::NoItemFlags) picker_->list_->setCurrentRow(index.row());
        picker_->pickRow(index.row());
        return true;
    }

private:
    RolePicker* picker_;
};

RolePicker::RolePicker(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("rolePicker"));
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setFixedWidth(kWidth);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(8, 8, 8, 8);
    column->setSpacing(6);

    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("rolePickerSearch"));
    search_->setPlaceholderText(tr("placeholder.findRole"));
    search_->setClearButtonEnabled(true);
    search_->installEventFilter(this);
    column->addWidget(search_);
    connect(search_, &QLineEdit::textChanged, this, &RolePicker::filter);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("rolePickerList"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setItemDelegate(new RolePickerDelegate(this));
    column->addWidget(list_, 1);

    // Untrusted names are painted by the delegate, never read as markup; these two are the app's own words.
    none_ = new QLabel(this);
    none_->setObjectName(QStringLiteral("rolePickerEmpty"));
    none_->setTextFormat(Qt::PlainText);
    none_->setWordWrap(true);
    column->addWidget(none_);

    // Nothing is given until this is pressed. The search keeps the focus, so
    // the keys go on working there; Enter and Esc stand in for the buttons.
    footer_ = new QWidget(this);
    footer_->setObjectName(QStringLiteral("rolePickerFooter"));
    auto* buttons = new QHBoxLayout(footer_);
    buttons->setContentsMargins(0, 2, 0, 0);
    buttons->setSpacing(6);

    add_ = new QPushButton(footer_);
    add_->setObjectName(QStringLiteral("rolePickerAdd"));
    add_->setFocusPolicy(Qt::NoFocus);
    add_->setCursor(Qt::PointingHandCursor);
    connect(add_, &QPushButton::clicked, this, &RolePicker::accept);

    auto* cancel = new QPushButton(tr("button.cancel"), footer_);
    cancel->setProperty("class", "secondary");
    cancel->setFocusPolicy(Qt::NoFocus);
    cancel->setCursor(Qt::PointingHandCursor);
    connect(cancel, &QPushButton::clicked, this, &QWidget::hide);

    buttons->addWidget(add_, 1);
    buttons->addWidget(cancel);
    column->addWidget(footer_);

    note_ = new QLabel(tr("label.rolePickerNote"), this);
    note_->setObjectName(QStringLiteral("rolePickerNote"));
    note_->setTextFormat(Qt::PlainText);
    note_->setWordWrap(true);
    column->addWidget(note_);

    updateAddButton();
}

void RolePicker::popUp(const QVector<RoleDef>& everyRole, const QVector<quint64>& offered, const QRect& anchor) {
    QVector<RoleDef> sorted = everyRole;
    std::sort(sorted.begin(), sorted.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    // Each divider heads the roles under it, down to the next one; filter()
    // drops a heading with nothing kept under it.
    rows_.clear();
    for (const RoleDef& r : sorted) {
        if (r.divider) rows_.append({ r.name, 0, 0 });
        else if (offered.contains(r.id)) rows_.append({ r.name, r.color, r.id });
    }

    // Each opening starts with nothing ticked.
    ticked_.clear();
    updateAddButton();

    search_->clear();
    filter();
    adjustSize();

    QPoint pos(anchor.left(), anchor.bottom() + 6);
    {
        // Inside the window it opens over, and no larger than it.
        const QRect avail = synapsys::ui::popupArea(this, anchor.center());
        synapsys::ui::fitInto(this, avail);

        // Above the button when there is no room below it.
        if (pos.y() + height() > avail.bottom()) pos.setY(anchor.top() - height() - 6);
        pos.setX(std::clamp(pos.x(), avail.left(), std::max(avail.left(), avail.right() - width())));
        pos.setY(std::clamp(pos.y(), avail.top(), std::max(avail.top(), avail.bottom() - height())));
    }

    move(pos);
    show();
    raise();
    search_->setFocus();
}

void RolePicker::filter() {
    const QString wanted = search_->text().trimmed();
    list_->clear();
    stepping_ = false;

    int pendingHeading = -1;
    int roles = 0;
    int listHeight = 0;
    int shownRows = 0;

    for (int i = 0; i < rows_.size(); ++i) {
        const Row& row = rows_.at(i);
        if (row.roleId == 0) {
            pendingHeading = i;
            continue;
        }
        if (!wanted.isEmpty() && !row.name.contains(wanted, Qt::CaseInsensitive)) continue;

        // A heading goes in only once something under it does.
        if (pendingHeading >= 0) {
            auto* heading = new QListWidgetItem(list_);
            heading->setData(kRowIndex, pendingHeading);
            heading->setFlags(Qt::NoItemFlags);
            if (shownRows < kMostRows) listHeight += synapsys::theme::DisplayPrefs::textPx(kHeadingHeight);
            ++shownRows;
            pendingHeading = -1;
        }

        auto* item = new QListWidgetItem(list_);
        item->setData(kRowIndex, i);
        item->setToolTip(QStringLiteral("<p>%1</p>").arg(row.name.toHtmlEscaped()));
        if (shownRows < kMostRows) listHeight += kRoleHeight;
        ++shownRows;
        ++roles;
    }

    // The first role is the one Enter and Space start from.
    for (int i = 0; i < list_->count(); ++i)
        if (list_->item(i)->flags() != Qt::NoItemFlags) { list_->setCurrentRow(i); break; }

    const bool anyAtAll = std::any_of(rows_.cbegin(), rows_.cend(), [](const Row& r) { return r.roleId != 0; });
    none_->setText(anyAtAll ? tr("label.rolePickerNoMatch") : tr("label.rolePickerNothing"));
    none_->setVisible(roles == 0);
    list_->setVisible(roles > 0);
    list_->setFixedHeight(listHeight + 2);
    search_->setVisible(anyAtAll);
    footer_->setVisible(anyAtAll);
    note_->setVisible(anyAtAll);
    adjustSize();
}

void RolePicker::pickRow(int row) {
    QListWidgetItem* item = list_->item(row);
    if (!item || item->flags() == Qt::NoItemFlags) return;

    const quint64 roleId = rows_.value(item->data(kRowIndex).toInt()).roleId;
    if (roleId == 0) return;

    if (!ticked_.remove(roleId)) ticked_.insert(roleId);
    updateAddButton();
    list_->viewport()->update();
}

void RolePicker::updateAddButton() {
    const int count = int(ticked_.size());
    add_->setText(count > 0 ? tr("button.addRolesCount").arg(count) : tr("button.addRoles"));
    add_->setEnabled(count > 0);
}

void RolePicker::accept() {
    // Highest first, as the list shows them, the ones the search hides as well.
    QVector<quint64> roleIds;
    for (const Row& row : std::as_const(rows_))
        if (row.roleId != 0 && ticked_.contains(row.roleId)) roleIds.append(row.roleId);
    if (roleIds.isEmpty()) return;

    hide();
    emit picked(roleIds);
}

bool RolePicker::eventFilter(QObject* watched, QEvent* event) {
    if (watched != search_ || event->type() != QEvent::KeyPress) return QFrame::eventFilter(watched, event);

    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
        // With nothing ticked, the role under the cursor is the one meant.
        if (ticked_.isEmpty()) pickRow(list_->currentRow());
        accept();
        return true;
    }

    // Space ticks before anything is typed, or once the arrows have moved
    // the cursor; otherwise it is part of a name being looked for.
    if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier
        && (search_->text().isEmpty() || stepping_)) {
        pickRow(list_->currentRow());
        return true;
    }

    if (key->key() != Qt::Key_Down && key->key() != Qt::Key_Up) return QFrame::eventFilter(watched, event);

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

void RolePicker::paintEvent(QPaintEvent* event) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const auto& colors = synapsys::theme::ThemeColors::instance();

    QPainterPath panel;
    panel.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);
    p.fillPath(panel, colors.color(QStringLiteral("bg-elevated")));
    p.setPen(QPen(colors.color(QStringLiteral("border"))));
    p.drawPath(panel);
    QFrame::paintEvent(event);
}
