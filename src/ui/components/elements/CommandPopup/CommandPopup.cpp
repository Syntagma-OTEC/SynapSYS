#include "CommandPopup.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "src/theme/ThemeColors.h"

#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace {
    enum { NameRole = Qt::UserRole, DescriptionRole, OptionsRole };

    constexpr int kRowHeight = 40;

    /** @brief A row: a round mark with a slash, the name, what it does, and its options, quieter. */
    class CommandRowDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
            return { option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kRowHeight) };
        }

        void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            const auto& colors = synapsys::theme::ThemeColors::instance();
            const QRect r = option.rect.adjusted(0, 1, 0, -1);
            p->save();
            p->setRenderHint(QPainter::Antialiasing, true);

            if (option.state & QStyle::State_Selected) {
                p->setPen(Qt::NoPen);
                p->setBrush(colors.surface(QStringLiteral("hover-surface")));
                p->drawRoundedRect(r, 7, 7);
            }

            // The mark: the accent behind a slash.
            const QRect mark(r.left() + 8, r.center().y() - 13, 26, 26);
            p->setPen(Qt::NoPen);
            p->setBrush(colors.color(QStringLiteral("accent")));
            p->drawEllipse(mark);
            p->setPen(QPen(colors.color(QStringLiteral("selected-text")), 2, Qt::SolidLine, Qt::RoundCap));
            p->drawLine(QPointF(mark.center().x() + 3, mark.top() + 8), QPointF(mark.center().x() - 3, mark.bottom() - 8));

            QFont bold = option.font;
            bold.setBold(true);
            const QFontMetrics bm(bold), fm(option.font);
            QFont small = option.font;
            small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
            const QFontMetrics sm(small);

            int x = mark.right() + 11;
            const QString name = QLatin1Char('/') + index.data(NameRole).toString();
            p->setFont(bold);
            p->setPen(colors.color(QStringLiteral("text-bright")));
            const int nameWidth = std::max(70, bm.horizontalAdvance(name) + 10);
            p->drawText(QRect(x, r.top(), nameWidth, r.height()), Qt::AlignLeft | Qt::AlignVCenter, name);
            x += nameWidth;

            // Its options at the far end, what it does in between, cut short when there is no room.
            const QString options = index.data(OptionsRole).toString();
            const int optionsWidth = options.isEmpty() ? 0 : std::min(sm.horizontalAdvance(options) + 2, r.width() / 3);
            const int right = r.right() - 10;
            if (!options.isEmpty()) {
                p->setFont(small);
                p->setPen(colors.color(QStringLiteral("text-faint")));
                p->drawText(QRect(right - optionsWidth, r.top(), optionsWidth, r.height()), Qt::AlignRight | Qt::AlignVCenter,
                            sm.elidedText(options, Qt::ElideRight, optionsWidth));
            }
            const int descriptionWidth = std::max(0, right - optionsWidth - 12 - x);
            p->setFont(option.font);
            p->setPen(colors.color(QStringLiteral("text-muted")));
            p->drawText(QRect(x, r.top(), descriptionWidth, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                        fm.elidedText(index.data(DescriptionRole).toString(), Qt::ElideRight, descriptionWidth));
            p->restore();
        }
    };
}

CommandPopup::CommandPopup(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("commandPopup"));
    setFocusPolicy(Qt::NoFocus);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(2);

    heading_ = new QLabel(tr("label.commandsHere"), this);
    heading_->setObjectName(QStringLiteral("commandPopupHeading"));
    v->addWidget(heading_);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("commandPopupList"));
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    list_->setItemDelegate(new CommandRowDelegate(list_));
    list_->setMouseTracking(true);
    v->addWidget(list_);
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { emit picked(item->data(NameRole).toString()); });

    hint_ = new QLabel(tr("label.commandsHint"), this);
    hint_->setObjectName(QStringLiteral("commandPopupHint"));
    v->addWidget(hint_);
}

void CommandPopup::setCommands(const QJsonArray& commands) {
    const QString previous = current();
    list_->clear();

    for (const QJsonValue& v : commands) {
        const QJsonObject c = v.toObject();
        QStringList options;
        for (const QJsonValue& o : c.value("options").toArray()) options << o.toObject().value("name").toString();

        auto* item = new QListWidgetItem(list_);
        item->setData(NameRole, c.value("name").toString());
        item->setData(DescriptionRole, c.value("description").toString());
        item->setData(OptionsRole, options.join(QStringLiteral(", ")));
        item->setSizeHint(QSize(0, synapsys::theme::DisplayPrefs::textPx(kRowHeight)));
        item->setToolTip(QString());
    }

    int keep = 0;
    for (int i = 0; i < list_->count(); ++i)
        if (list_->item(i)->data(NameRole).toString() == previous) keep = i;
    list_->setCurrentRow(list_->count() > 0 ? keep : -1);

    // As tall as its rows, up to six of them.
    list_->setFixedHeight(std::min(6, std::max(1, list_->count())) * synapsys::theme::DisplayPrefs::textPx(kRowHeight) + 2);
    adjustSize();
}

int CommandPopup::count() const {
    return list_->count();
}

QString CommandPopup::current() const {
    return list_->currentItem() ? list_->currentItem()->data(NameRole).toString() : QString();
}

void CommandPopup::move(int step) {
    const int n = list_->count();
    if (n == 0) return;
    list_->setCurrentRow((list_->currentRow() + step + n) % n);
}
