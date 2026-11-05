/**
 * @file ForwardDialog.cpp
 * @brief Implementation of ForwardDialog.h.
 * @author SashexSRB
 */

#include "ForwardDialog.h"
#include "src/theme/Typography.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/Icons.h"
#include "src/utils/AvatarCache.h"

#include <QAction>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    constexpr int kRowH = 44;
    constexpr int kBadge = 26;
    constexpr int kBox = 18;

    /** @brief Whether a target's row is picked, and whether it may still be. */
    constexpr int kPickedRole = Qt::UserRole + 1;
    constexpr int kOpenRole = Qt::UserRole + 2;
    constexpr int kIndexRole = Qt::UserRole + 3;

    QLabel* plain(const QString& text, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(text, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }
}

/**
 * @class ForwardTargetDelegate
 * @brief One place: a '#' or the person's picture, its name and what it is, and a box to tick.
 */
class ForwardTargetDelegate : public QStyledItemDelegate {
public:
    ForwardTargetDelegate(const QVector<ForwardDialog::Target>* targets, QObject* parent)
        : QStyledItemDelegate(parent), targets_(targets) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
        return QSize(option.rect.width(), std::max(kRowH, QFontMetrics(option.font).height() * 2 + 8));
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.data(kIndexRole).toInt();
        if (i < 0 || i >= targets_->size()) return;
        const ForwardDialog::Target& t = targets_->at(i);
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const bool picked = index.data(kPickedRole).toBool();
        const bool open = index.data(kOpenRole).toBool();
        const bool hover = (option.state & QStyle::State_MouseOver) && open;

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        const QRect row = option.rect.adjusted(0, 1, 0, -1);
        if (picked || hover) {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.color(QStringLiteral("hover-surface")));
            p->drawRoundedRect(row, 7, 7);
        }
        p->setOpacity(open ? 1.0 : 0.45);

        // A channel's '#', or the person's picture in a circle.
        const QRect badge(row.left() + 10, row.center().y() - kBadge / 2 + 1, kBadge, kBadge);
        const QPixmap avatar = t.dm && !t.avatar.isEmpty()
            ? AvatarCache::instance().get(QStringLiteral("dm:") + t.id, t.avatar, kBadge, true) : QPixmap();
        if (!avatar.isNull()) {
            QPainterPath circle;
            circle.addEllipse(QRectF(badge));
            p->setClipPath(circle);
            p->drawPixmap(badge, avatar);
            p->setClipping(false);
        } else {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.color(QStringLiteral("bg-elevated")));
            if (t.dm) p->drawEllipse(badge);
            else p->drawRoundedRect(badge, 6, 6);
            p->setPen(colors.color(QStringLiteral("text-muted")));
            p->drawText(badge, Qt::AlignCenter, t.dm ? t.name.left(1).toUpper() : QStringLiteral("#"));
        }

        // Its tick box at the right.
        const QRect box(row.right() - 10 - kBox, row.center().y() - kBox / 2 + 1, kBox, kBox);
        p->setPen(QPen(colors.color(picked ? QStringLiteral("accent") : QStringLiteral("border")), 1));
        p->setBrush(picked ? colors.color(QStringLiteral("accent")) : colors.color(QStringLiteral("bg-panel")));
        p->drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
        if (picked) {
            // A plain tick, as the checkboxes' own mark is.
            QPainterPath tick;
            tick.moveTo(box.left() + kBox * 0.26, box.top() + kBox * 0.52);
            tick.lineTo(box.left() + kBox * 0.43, box.top() + kBox * 0.69);
            tick.lineTo(box.left() + kBox * 0.75, box.top() + kBox * 0.33);
            p->setPen(QPen(colors.color(QStringLiteral("selected-text")), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->setBrush(Qt::NoBrush);
            p->drawPath(tick);
        }

        // Its name, and under it what it is.
        const int x = badge.right() + 11;
        const QRect words(x, row.top(), box.left() - 10 - x, row.height());
        QFont small = option.font;
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        const QFontMetrics fm(option.font), sm(small);
        const int top = words.top() + (words.height() - fm.height() - sm.height()) / 2;
        p->setFont(option.font);
        p->setPen(colors.color(QStringLiteral("text-bright")));
        p->drawText(QRect(words.left(), top, words.width(), fm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                    fm.elidedText(t.name, Qt::ElideRight, words.width()));
        p->setFont(small);
        p->setPen(colors.color(QStringLiteral("text-faint")));
        p->drawText(QRect(words.left(), top + fm.height(), words.width(), sm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                    sm.elidedText(t.detail, Qt::ElideRight, words.width()));
        p->restore();
    }

private:
    const QVector<ForwardDialog::Target>* targets_;
};

ForwardDialog::ForwardDialog(const QVector<Target>& targets, const Preview& preview, int maxTargets, QWidget* parent)
    : QDialog(parent), targets_(targets), max_(std::max(1, maxTargets)), fromDm_(preview.fromDm) {
    setObjectName(QStringLiteral("forwardDialog"));
    setWindowTitle(tr("dialog.forward.title"));
    setMinimumWidth(480);

    auto* v = new QVBoxLayout(this);
    v->setSpacing(10);
    v->addWidget(plain(tr("label.forwardUpTo").arg(max_), "createChannelWhere", this));

    // Where to: a search over the places, each a row to tick.
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("forwardSearch"));
    search_->setPlaceholderText(tr("placeholder.forwardSearch"));
    search_->setClearButtonEnabled(true);
    search_->setMaxLength(100);
    search_->addAction(synapsys::ui::themedIcon(u"search"), QLineEdit::LeadingPosition);
    v->addWidget(search_);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("forwardTargets"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setItemDelegate(new ForwardTargetDelegate(&targets_, list_));
    list_->setCursor(Qt::PointingHandCursor);
    list_->setMinimumHeight(kRowH * 4);
    list_->setMaximumHeight(kRowH * 6);
    for (int i = 0; i < targets_.size(); ++i) {
        auto* item = new QListWidgetItem(list_);
        item->setData(kIndexRole, i);
        item->setData(kPickedRole, false);
        item->setData(kOpenRole, true);
        item->setData(Qt::AccessibleTextRole, targets_.at(i).name + QStringLiteral(", ") + targets_.at(i).detail);
    }
    v->addWidget(list_);

    empty_ = plain(tr("label.forwardNoTargets"), "memberNote", this);
    empty_->setVisible(targets_.isEmpty());
    v->addWidget(empty_);

    // What goes: who wrote it and where, its words, and how many files.
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("forwardPreview"));
    auto* cv = new QVBoxLayout(card);
    cv->setContentsMargins(10, 8, 10, 8);
    cv->setSpacing(3);
    cv->addWidget(plain(preview.author + QStringLiteral(" · ") + preview.where, "forwardPreviewFrom", card));
    QLabel* words = plain(QString(), "forwardPreviewText", card);
    words->setWordWrap(false);
    words->setText(words->fontMetrics().elidedText(preview.text.simplified(), Qt::ElideRight, 440));
    words->setVisible(!preview.text.trimmed().isEmpty());
    cv->addWidget(words);
    if (!preview.files.isEmpty()) {
        QLabel* files = plain(QString(), "forwardPreviewFrom", card);
        files->setWordWrap(false);
        files->setText(files->fontMetrics().elidedText(QStringLiteral("+ ") + preview.files.join(QStringLiteral(", ")),
                                                       Qt::ElideRight, 440));
        cv->addWidget(files);
    }
    v->addWidget(card);

    note_ = new QLineEdit(this);
    note_->setObjectName(QStringLiteral("forwardNote"));
    note_->setPlaceholderText(tr("placeholder.forwardNote"));
    note_->setMaxLength(kMaxNote);
    v->addWidget(note_);

    // Out of a conversation only two people could read, into a channel the server can.
    warning_ = new QFrame(this);
    warning_->setObjectName(QStringLiteral("forwardWarning"));
    auto* wh = new QHBoxLayout(warning_);
    wh->setContentsMargins(10, 8, 10, 8);
    wh->setSpacing(10);
    auto* sign = new QLabel(warning_);
    sign->setPixmap(synapsys::ui::iconPixmap(u"warning", 16, synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-idle")),
                                             devicePixelRatioF()));
    sign->setAlignment(Qt::AlignTop);
    wh->addWidget(sign);
    wh->addWidget(plain(tr("label.forwardDmWarning"), "forwardWarningText", warning_), 1);
    warning_->setVisible(false);
    v->addWidget(warning_);

    v->addSpacing(4);
    auto* buttons = new QHBoxLayout;
    count_ = plain(QString(), "memberNote", this);
    buttons->addWidget(count_, 1);
    auto* cancel = new QPushButton(tr("label.cancelButton"), this);
    cancel->setProperty("class", "secondary");
    send_ = new QPushButton(tr("button.forward"), this);
    send_->setDefault(true);
    buttons->addWidget(cancel);
    buttons->addWidget(send_);
    v->addLayout(buttons);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(send_, &QPushButton::clicked, this, &QDialog::accept);
    connect(search_, &QLineEdit::textChanged, this, &ForwardDialog::filter);
    connect(list_, &QListWidget::itemClicked, this, &ForwardDialog::toggle);

    refresh();
    search_->setFocus();
}

QVector<ForwardDialog::Target> ForwardDialog::picked() const {
    QVector<Target> out;
    for (int i : order_) out.append(targets_.at(i));
    return out;
}

QString ForwardDialog::note() const {
    return note_->text().trimmed();
}

void ForwardDialog::filter(const QString& words) {
    // Every word must begin a word of the name or of what it is.
    const QStringList wanted = words.simplified().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (int r = 0; r < list_->count(); ++r) {
        QListWidgetItem* item = list_->item(r);
        const Target& t = targets_.at(item->data(kIndexRole).toInt());
        const QString hay = (t.name + QLatin1Char(' ') + t.detail).toLower();
        const bool shown = std::all_of(wanted.cbegin(), wanted.cend(), [&hay](const QString& w) { return hay.contains(w); });
        item->setHidden(!shown);
    }
}

void ForwardDialog::toggle(QListWidgetItem* item) {
    if (!item || !item->data(kOpenRole).toBool()) return;

    const int i = item->data(kIndexRole).toInt();
    if (order_.contains(i)) order_.removeAll(i);
    else if (order_.size() < max_) order_.append(i);
    refresh();
}

void ForwardDialog::refresh() {
    // At the limit, only what is picked can still be clicked, to take it back.
    const bool full = order_.size() >= max_;
    bool channelPicked = false;
    for (int r = 0; r < list_->count(); ++r) {
        QListWidgetItem* item = list_->item(r);
        const int i = item->data(kIndexRole).toInt();
        const bool picked = order_.contains(i);
        item->setData(kPickedRole, picked);
        item->setData(kOpenRole, picked || !full);
        if (picked && !targets_.at(i).dm) channelPicked = true;
    }

    warning_->setVisible(fromDm_ && channelPicked);
    count_->setText(order_.isEmpty() ? QString() : tr("label.forwardPicked").arg(order_.size()).arg(max_));
    send_->setEnabled(!order_.isEmpty());
    list_->viewport()->update();
}
