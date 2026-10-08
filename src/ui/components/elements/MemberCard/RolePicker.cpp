#include "RolePicker.h"

#include "src/theme/ThemeColors.h"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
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

    /** @brief Where a list item keeps the index of its row. */
    constexpr int kRowIndex = Qt::UserRole + 1;
}

/**
 * @class RolePickerDelegate
 * @brief A heading in small capitals with a line after it, or a role's dot and name.
 */
class RolePickerDelegate : public QStyledItemDelegate {
public:
    explicit RolePickerDelegate(RolePicker* picker) : QStyledItemDelegate(picker), picker_(picker) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const bool heading = picker_->rows_.value(index.data(kRowIndex).toInt()).roleId == 0;
        return QSize(option.rect.width(), heading ? kHeadingHeight : kRoleHeight);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const RolePicker::Row row = picker_->rows_.value(index.data(kRowIndex).toInt());
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const QRect r = option.rect.adjusted(10, 0, -10, 0);

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);

        if (row.roleId == 0) {
            QFont small = option.font;
            small.setPixelSize(11);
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

        // A role without a colour of its own shows the one names have.
        const QColor dot = row.color ? QColor::fromRgb(row.color) : colors.color(QStringLiteral("text-muted"));
        p->setPen(Qt::NoPen);
        p->setBrush(dot);
        p->drawEllipse(QRectF(r.left(), r.center().y() - kDot / 2.0 + 0.5, kDot, kDot));

        const QRect text(r.left() + kDot + 8, r.top(), r.width() - kDot - 8, r.height());
        p->setFont(option.font);
        p->setPen(colors.color(QStringLiteral("text-primary")));
        p->drawText(text, Qt::AlignLeft | Qt::AlignVCenter, option.fontMetrics.elidedText(row.name, Qt::ElideRight, text.width()));
        p->restore();
    }

    bool editorEvent(QEvent* event, QAbstractItemModel*, const QStyleOptionViewItem&, const QModelIndex& index) override {
        if (event->type() != QEvent::MouseButtonRelease) return false;
        if (static_cast<QMouseEvent*>(event)->button() != Qt::LeftButton) return false;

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

    note_ = new QLabel(tr("label.rolePickerNote"), this);
    note_->setObjectName(QStringLiteral("rolePickerNote"));
    note_->setTextFormat(Qt::PlainText);
    note_->setWordWrap(true);
    column->addWidget(note_);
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

    search_->clear();
    filter();
    adjustSize();

    QPoint pos(anchor.left(), anchor.bottom() + 6);
    if (QScreen* screen = QGuiApplication::screenAt(anchor.center())) {
        const QRect avail = screen->availableGeometry();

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
            if (shownRows < kMostRows) listHeight += kHeadingHeight;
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

    // The first role is the one Enter picks.
    for (int i = 0; i < list_->count(); ++i)
        if (list_->item(i)->flags() != Qt::NoItemFlags) { list_->setCurrentRow(i); break; }

    const bool anyAtAll = std::any_of(rows_.cbegin(), rows_.cend(), [](const Row& r) { return r.roleId != 0; });
    none_->setText(anyAtAll ? tr("label.rolePickerNoMatch") : tr("label.rolePickerNothing"));
    none_->setVisible(roles == 0);
    list_->setVisible(roles > 0);
    list_->setFixedHeight(listHeight + 2);
    search_->setVisible(anyAtAll);
    note_->setVisible(anyAtAll);
    adjustSize();
}

void RolePicker::pickRow(int row) {
    QListWidgetItem* item = list_->item(row);
    if (!item || item->flags() == Qt::NoItemFlags) return;

    const quint64 roleId = rows_.value(item->data(kRowIndex).toInt()).roleId;
    if (roleId == 0) return;

    hide();
    emit picked(roleId);
}

bool RolePicker::eventFilter(QObject* watched, QEvent* event) {
    if (watched != search_ || event->type() != QEvent::KeyPress) return QFrame::eventFilter(watched, event);

    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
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
