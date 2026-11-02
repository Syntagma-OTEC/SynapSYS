#include "IcsImportDialog.h"

#include "src/model/Lists.h"
#include "src/theme/ThemeColors.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("IcsImportDialog", key); }

    constexpr int kBox = 18;
    constexpr int kPad = 12;

    /** @brief Where a list item keeps the index of its row. */
    constexpr int kIndexRole = Qt::UserRole + 1;

    /** @return A swatch of colour @p index. */
    QIcon swatch(int index) {
        QPixmap pm(14, 14);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(synapsys::model::lists::colourOf(index)));
        p.drawEllipse(QRectF(1, 1, 12, 12));
        return QIcon(pm);
    }

    QLabel* plain(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }
}

/**
 * @class IcsImportDelegate
 * @brief A box to tick, the title, when it is, and under them what is amiss.
 */
class IcsImportDelegate : public QStyledItemDelegate {
public:
    explicit IcsImportDelegate(IcsImportDialog* dialog) : QStyledItemDelegate(dialog), dialog_(dialog) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.data(kIndexRole).toInt();
        const bool note = i >= 0 && i < dialog_->rows_.size() && !dialog_->rows_.at(i).note.isEmpty();
        const QFontMetrics fm(option.font);
        return QSize(option.rect.width(), 2 * kPad + fm.height() * (note ? 3 : 2) + (note ? 4 : 2));
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.data(kIndexRole).toInt();
        if (i < 0 || i >= dialog_->rows_.size()) return;

        const IcsImportDialog::Row& row = dialog_->rows_.at(i);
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
            p->drawLine(option.rect.left() + kPad, option.rect.bottom(), option.rect.right() - kPad, option.rect.bottom());
        }
        p->setOpacity(row.checked ? 1.0 : 0.6);

        // Its box, at the left.
        const QRect r = option.rect.adjusted(kPad, 0, -kPad, 0);
        const QRect box(r.left(), option.rect.top() + kPad + 1, kBox, kBox);
        p->setPen(QPen(colors.color(row.checked ? QStringLiteral("accent") : QStringLiteral("border")), 1));
        p->setBrush(row.checked ? colors.color(QStringLiteral("accent")) : colors.color(QStringLiteral("bg-panel")));
        p->drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
        if (row.checked) {
            QPainterPath tick;
            tick.moveTo(box.left() + kBox * 0.26, box.top() + kBox * 0.52);
            tick.lineTo(box.left() + kBox * 0.43, box.top() + kBox * 0.69);
            tick.lineTo(box.left() + kBox * 0.75, box.top() + kBox * 0.33);
            p->setPen(QPen(colors.color(QStringLiteral("selected-text")), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->setBrush(Qt::NoBrush);
            p->drawPath(tick);
        }

        // Title, when, and what is amiss.
        const int x = box.right() + 12;
        const int width = std::max(0, r.right() - x);
        QFont name = option.font;
        name.setBold(true);
        const QFontMetrics nfm(name), fm(option.font);
        int y = option.rect.top() + kPad;

        p->setFont(name);
        p->setPen(colors.color(QStringLiteral("text-bright")));
        p->drawText(QRect(x, y, width, nfm.height()), Qt::AlignLeft | Qt::AlignVCenter, nfm.elidedText(row.title, Qt::ElideRight, width));
        y += nfm.height() + 2;

        p->setFont(option.font);
        p->setPen(colors.color(QStringLiteral("text-muted")));
        p->drawText(QRect(x, y, width, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(row.when, Qt::ElideRight, width));
        y += fm.height() + 2;

        if (!row.note.isEmpty()) {
            p->setPen(colors.color(QStringLiteral("status-idle")));
            p->drawText(QRect(x, y, width, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(row.note, Qt::ElideRight, width));
        }
        p->restore();
    }

private:
    IcsImportDialog* dialog_;
};

IcsImportDialog::IcsImportDialog(const QString& fileName, const QVector<Row>& rows, const QString& leftOut, int colour, QWidget* parent)
    : QDialog(parent), rows_(rows) {
    setObjectName(QStringLiteral("icsImportDialog"));
    setWindowTitle(text("dialog.icsImport.title"));
    setMinimumWidth(520);

    auto* v = new QVBoxLayout(this);
    v->setSpacing(10);

    v->addWidget(plain(fileName, "createChannelSection", this));
    v->addWidget(plain(text("label.icsFound").arg(rows_.size()), "createChannelWhere", this));
    if (!leftOut.isEmpty()) v->addWidget(plain(leftOut, "memberNote", this));

    // One colour for all of them: the file names none.
    auto* colourRow = new QHBoxLayout;
    colourRow->setSpacing(12);
    colourRow->addWidget(plain(text("label.icsColour"), "memberNote", this));
    colour_ = new QComboBox(this);
    static const char* const colourNames[synapsys::model::lists::kColours] = {
        "label.colourGrey", "label.colourBlue", "label.colourAmber", "label.colourGreen",
        "label.colourRed", "label.colourViolet", "label.colourTeal", "label.colourOrange" };
    for (int i = 0; i < synapsys::model::lists::kColours; ++i)
        colour_->addItem(swatch(i), QCoreApplication::translate("ListDialogs", colourNames[i]), i);
    colour_->setCurrentIndex(std::clamp(colour, 0, synapsys::model::lists::kColours - 1));
    colourRow->addWidget(colour_);
    colourRow->addStretch(1);
    v->addLayout(colourRow);

    // All at once, or none: the file may be long.
    auto* all = new QHBoxLayout;
    all->setSpacing(12);
    auto* pickAll = new QPushButton(text("button.icsSelectAll"), this);
    pickAll->setProperty("class", "link");
    pickAll->setCursor(Qt::PointingHandCursor);
    auto* pickNone = new QPushButton(text("button.icsSelectNone"), this);
    pickNone->setProperty("class", "link");
    pickNone->setCursor(Qt::PointingHandCursor);
    all->addWidget(pickAll);
    all->addWidget(pickNone);
    all->addStretch(1);
    v->addLayout(all);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("icsImportEvents"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setItemDelegate(new IcsImportDelegate(this));
    list_->setCursor(Qt::PointingHandCursor);
    list_->setMinimumHeight(320);
    for (int i = 0; i < rows_.size(); ++i) {
        auto* item = new QListWidgetItem(list_);
        item->setData(kIndexRole, i);
        item->setData(Qt::AccessibleTextRole, rows_.at(i).title + QStringLiteral(", ") + rows_.at(i).when);
    }
    v->addWidget(list_, 1);

    v->addSpacing(4);
    auto* buttons = new QHBoxLayout;
    count_ = plain(QString(), "memberNote", this);
    buttons->addWidget(count_, 1);
    auto* cancel = new QPushButton(text("label.cancelButton"), this);
    cancel->setProperty("class", "secondary");
    import_ = new QPushButton(this);
    import_->setDefault(true);
    buttons->addWidget(cancel);
    buttons->addWidget(import_);
    v->addLayout(buttons);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(import_, &QPushButton::clicked, this, &QDialog::accept);
    connect(pickAll, &QPushButton::clicked, this, [this] { setAll(true); });
    connect(pickNone, &QPushButton::clicked, this, [this] { setAll(false); });
    connect(list_, &QListWidget::itemClicked, this, &IcsImportDialog::toggle);

    refresh();
}

int IcsImportDialog::colour() const {
    return std::clamp(colour_->currentData().toInt(), 0, synapsys::model::lists::kColours - 1);
}

QVector<int> IcsImportDialog::picked() const {
    QVector<int> out;
    for (int i = 0; i < rows_.size(); ++i)
        if (rows_.at(i).checked) out.append(i);
    return out;
}

void IcsImportDialog::toggle(QListWidgetItem* item) {
    if (!item) return;

    const int i = item->data(kIndexRole).toInt();
    if (i < 0 || i >= rows_.size()) return;

    rows_[i].checked = !rows_.at(i).checked;
    refresh();
}

void IcsImportDialog::setAll(bool checked) {
    for (Row& row : rows_) row.checked = checked;
    refresh();
}

void IcsImportDialog::refresh() {
    const int n = picked().size();
    count_->setText(text("label.icsPicked").arg(n).arg(rows_.size()));
    import_->setText(n == 1 ? text("button.icsImportOne") : text("button.icsImportMany").arg(n));
    import_->setEnabled(n > 0);
    list_->viewport()->update();
}
