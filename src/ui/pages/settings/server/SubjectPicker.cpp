#include "SubjectPicker.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "src/ui/shell/PopupArea.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/rows/RowDelegate.h"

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
    constexpr int kWidth = 290;
    constexpr int kRowHeight = 30;
    constexpr int kHeadingHeight = 26;
    constexpr int kMostRows = 10;
    constexpr int kRadius = 10;
    constexpr int kDot = 10;
    constexpr int kBox = 16;

    /** @brief Where a list item keeps the index of its row. */
    constexpr int kRowIndex = Qt::UserRole + 1;
}

/**
 * @class SubjectPickerDelegate
 * @brief A heading in fine capitals with a line after it, or a tick box, a dot, a name and a note.
 */
class SubjectPickerDelegate : public synapsys::ui::RowDelegate {
public:
    explicit SubjectPickerDelegate(SubjectPicker* picker) : RowDelegate(picker, Selection::Cursor), picker_(picker) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const bool heading = picker_->rows_.value(index.data(kRowIndex).toInt()).heading;
        return QSize(option.rect.width(), heading ? synapsys::theme::DisplayPrefs::textPx(kHeadingHeight) : synapsys::theme::DisplayPrefs::textPx(kRowHeight));
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const SubjectPicker::Row row = picker_->rows_.value(index.data(kRowIndex).toInt());
        if (!row.heading) {
            RowDelegate::paint(p, option, index);
            return;
        }

        const auto& colors = synapsys::theme::ThemeColors::instance();
        const QRect r = option.rect.adjusted(10, 0, -10, 0);
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        QFont fine = option.font;
        fine = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, fine);
        fine.setWeight(QFont::DemiBold);
        fine.setLetterSpacing(QFont::PercentageSpacing, 106);
        const QFontMetrics fm(fine);

        const QString text = fm.elidedText(row.candidate.name.toUpper(), Qt::ElideRight, r.width() * 2 / 3);
        const int textWidth = fm.horizontalAdvance(text);
        const int baseline = r.bottom() - 6;

        p->setFont(fine);
        p->setPen(colors.color(QStringLiteral("text-muted")));
        p->drawText(QPoint(r.left(), baseline), text);
        p->setPen(QPen(colors.color(QStringLiteral("border")), 1));
        p->drawLine(QPointF(r.left() + textWidth + 8, baseline - fm.ascent() / 2.0 + 0.5),
                    QPointF(r.right(), baseline - fm.ascent() / 2.0 + 0.5));
        p->restore();
    }

protected:
    void paintRow(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int rowIndex = index.data(kRowIndex).toInt();
        const SubjectPicker::Row row = picker_->rows_.value(rowIndex);
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const QRect r = option.rect.adjusted(10, 0, -10, 0);

        // The tick box: filled in the accent colour with a white tick when ticked.
        const bool on = picker_->ticked_.contains(rowIndex);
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

        // Round for a role, square for a member, as in the list beside the switches.
        const int dotLeft = r.left() + kBox + 8;
        const QColor dot = row.candidate.colour.isValid() ? row.candidate.colour : colors.color(QStringLiteral("text-muted"));
        const QRectF dotRect(dotLeft, r.center().y() - kDot / 2.0 + 0.5, kDot, kDot);
        p->setPen(Qt::NoPen);
        p->setBrush(dot);
        if (row.candidate.who.member) p->drawRoundedRect(dotRect, 2, 2);
        else p->drawEllipse(dotRect);

        // The note first, so the name gives way to it rather than the other way round.
        int right = r.right();
        if (!row.candidate.note.isEmpty()) {
            QFont fine = option.font;
            fine = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, fine);
            const QFontMetrics fm(fine);
            const QString note = fm.elidedText(row.candidate.note, Qt::ElideRight, r.width() / 3);
            const int width = fm.horizontalAdvance(note);
            p->setFont(fine);
            p->setPen(colors.color(QStringLiteral("text-faint")));
            p->drawText(QRect(right - width, r.top(), width, r.height()), Qt::AlignRight | Qt::AlignVCenter, note);
            right -= width + 8;
        }

        const QRect text(dotLeft + kDot + 8, r.top(), right - dotLeft - kDot - 8, r.height());
        p->setFont(option.font);
        p->setPen(colors.color(QStringLiteral("text-primary")));
        p->drawText(text, Qt::AlignLeft | Qt::AlignVCenter, option.fontMetrics.elidedText(row.candidate.name, Qt::ElideRight, text.width()));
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
    SubjectPicker* picker_;
};

SubjectPicker::SubjectPicker(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("subjectPicker"));
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setFixedWidth(kWidth);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(8, 8, 8, 8);
    column->setSpacing(6);

    // The role picker's field and list, so the two look alike.
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("rolePickerSearch"));
    search_->setPlaceholderText(tr("placeholder.findSubject"));
    search_->setClearButtonEnabled(true);
    search_->installEventFilter(this);
    column->addWidget(search_);
    connect(search_, &QLineEdit::textChanged, this, &SubjectPicker::filter);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("rolePickerList"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setItemDelegate(new SubjectPickerDelegate(this));
    column->addWidget(list_, 1);

    // Names are painted by the delegate, never read as markup; this is the app's own words.
    none_ = new QLabel(this);
    none_->setObjectName(QStringLiteral("rolePickerEmpty"));
    none_->setTextFormat(Qt::PlainText);
    none_->setWordWrap(true);
    column->addWidget(none_);

    // Nothing is added until this is pressed. The search keeps the focus, so
    // the keys go on working there; Enter and Esc stand in for the buttons.
    footer_ = new QWidget(this);
    footer_->setObjectName(QStringLiteral("rolePickerFooter"));
    auto* buttons = new QHBoxLayout(footer_);
    buttons->setContentsMargins(0, 2, 0, 0);
    buttons->setSpacing(6);

    add_ = new QPushButton(footer_);
    add_->setObjectName(QStringLiteral("subjectPickerAdd"));
    add_->setFocusPolicy(Qt::NoFocus);
    add_->setCursor(Qt::PointingHandCursor);
    connect(add_, &QPushButton::clicked, this, &SubjectPicker::accept);

    auto* cancel = new QPushButton(tr("button.cancel"), footer_);
    cancel->setProperty("class", "secondary");
    cancel->setFocusPolicy(Qt::NoFocus);
    cancel->setCursor(Qt::PointingHandCursor);
    connect(cancel, &QPushButton::clicked, this, &QWidget::hide);

    buttons->addWidget(add_, 1);
    buttons->addWidget(cancel);
    column->addWidget(footer_);

    updateAddButton();
}

void SubjectPicker::popUp(const QVector<Candidate>& roles, const QVector<Candidate>& members, const QRect& anchor) {
    rows_.clear();

    // A group's heading, then what is in it; filter() drops a heading with nothing kept under it.
    const auto group = [this](const QString& heading, const QVector<Candidate>& candidates) {
        if (candidates.isEmpty()) return;

        Row title;
        title.heading = true;
        title.candidate.name = heading;
        rows_.append(title);

        for (const Candidate& c : candidates) rows_.append(Row{ c, false });
    };
    group(tr("label.pickerRoles"), roles);
    group(tr("label.pickerMembers"), members);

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

void SubjectPicker::filter() {
    const QString wanted = search_->text().trimmed();
    list_->clear();
    stepping_ = false;

    int pendingHeading = -1;
    int shown = 0;
    int listHeight = 0;
    int shownRows = 0;

    for (int i = 0; i < rows_.size(); ++i) {
        const Row& row = rows_.at(i);
        if (row.heading) {
            pendingHeading = i;
            continue;
        }
        if (!wanted.isEmpty() && !row.candidate.name.contains(wanted, Qt::CaseInsensitive)
            && !row.candidate.note.contains(wanted, Qt::CaseInsensitive))
            continue;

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
        item->setToolTip(synapsys::ui::plainToolTip(row.candidate.name));
        if (shownRows < kMostRows) listHeight += synapsys::theme::DisplayPrefs::textPx(kRowHeight);
        ++shownRows;
        ++shown;
    }

    // The first row is the one Enter and Space start from.
    for (int i = 0; i < list_->count(); ++i)
        if (list_->item(i)->flags() != Qt::NoItemFlags) { list_->setCurrentRow(i); break; }

    const bool anyAtAll = std::any_of(rows_.cbegin(), rows_.cend(), [](const Row& r) { return !r.heading; });
    none_->setText(anyAtAll ? tr("label.subjectPickerNoMatch") : tr("label.subjectPickerNothing"));
    none_->setVisible(shown == 0);
    list_->setVisible(shown > 0);
    list_->setFixedHeight(listHeight + 2);
    search_->setVisible(anyAtAll);
    footer_->setVisible(anyAtAll);
    adjustSize();
}

void SubjectPicker::pickRow(int listRow) {
    QListWidgetItem* item = list_->item(listRow);
    if (!item || item->flags() == Qt::NoItemFlags) return;

    const int rowIndex = item->data(kRowIndex).toInt();
    if (rowIndex < 0 || rowIndex >= rows_.size() || rows_.at(rowIndex).heading) return;

    if (!ticked_.remove(rowIndex)) ticked_.insert(rowIndex);
    updateAddButton();
    list_->viewport()->update();
}

void SubjectPicker::updateAddButton() {
    const int count = int(ticked_.size());
    add_->setText(count > 0 ? tr("button.addSubjectsCount").arg(count) : tr("button.addSubjects"));
    add_->setEnabled(count > 0);
}

void SubjectPicker::accept() {
    // In the list's order, the ones the search hides as well.
    QVector<Overwrite> picked;
    for (int i = 0; i < rows_.size(); ++i)
        if (!rows_.at(i).heading && ticked_.contains(i)) picked.append(rows_.at(i).candidate.who);
    if (picked.isEmpty()) return;

    // Handed over before closing, so whoever listens to closed() sees what was added.
    emit this->picked(picked);
    hide();
}

void SubjectPicker::hideEvent(QHideEvent* event) {
    QFrame::hideEvent(event);
    emit closed();
}

bool SubjectPicker::eventFilter(QObject* watched, QEvent* event) {
    if (watched != search_ || event->type() != QEvent::KeyPress) return QFrame::eventFilter(watched, event);

    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
        // With nothing ticked, the row under the cursor is the one meant.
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

void SubjectPicker::paintEvent(QPaintEvent* event) {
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
