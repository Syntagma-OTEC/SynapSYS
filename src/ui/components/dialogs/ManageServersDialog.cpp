#include "ManageServersDialog.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"
#include "src/utils/AvatarCache.h"

#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace {
    constexpr int IdRole = Qt::UserRole + 1;
    constexpr int kRowHeight = 44;
    constexpr int kBadge = 28;

    /** @brief A server's row: its picture, its name over its address, and "Signed in" on the current one. */
    class ServerRowDelegate : public QStyledItemDelegate {
    public:
        ServerRowDelegate(const QVector<ManageServersDialog::Entry>* servers, QObject* parent)
            : QStyledItemDelegate(parent), servers_(servers) {}

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
            return QSize(option.rect.width(), kRowHeight);
        }

        void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            const QString id = index.data(IdRole).toString();
            const ManageServersDialog::Entry* entry = nullptr;
            for (const auto& e : *servers_) if (e.id == id) entry = &e;
            if (!entry) return;

            const auto& theme = synapsys::theme::ThemeColors::instance();
            p->save();
            p->setRenderHint(QPainter::Antialiasing, true);
            if (option.state & (QStyle::State_Selected | QStyle::State_MouseOver)) {
                p->setPen(Qt::NoPen);
                p->setBrush(theme.color(QStringLiteral("hover-surface")));
                p->drawRoundedRect(option.rect.adjusted(2, 1, -2, -1), 6, 6);
            }

            const QRect r = option.rect.adjusted(10, 0, -10, 0);
            p->drawPixmap(QRect(r.left(), r.top() + (r.height() - kBadge) / 2, kBadge, kBadge),
                          MemberItemDelegate::avatarFor(entry->name, entry->iconBase64, kBadge, QColor(), QColor(),
                                                        MemberItemDelegate::serverKey(entry->iconBase64)));

            // Drawn as text, never markup: the names are the servers' own.
            const QFont small = synapsys::theme::textFont(synapsys::theme::Text::Meta, option.font);
            const QString here = entry->current ? QCoreApplication::translate("ManageServersDialog", "label.signedInHere") : QString();
            const int hereW = here.isEmpty() ? 0 : QFontMetrics(small).horizontalAdvance(here) + 12;
            const int left = r.left() + kBadge + 10;
            const int room = std::max(0, r.right() - left - hereW);
            const QFontMetrics nameMetrics(option.font);
            const QFontMetrics smallMetrics(small);
            const int top = r.top() + (r.height() - nameMetrics.height() - smallMetrics.height()) / 2;
            p->setFont(option.font);
            p->setPen(theme.color(QStringLiteral("text-bright")));
            p->drawText(QRect(left, top, room, nameMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
                        nameMetrics.elidedText(entry->name, Qt::ElideRight, room));
            p->setFont(small);
            p->setPen(theme.color(QStringLiteral("text-muted")));
            p->drawText(QRect(left, top + nameMetrics.height(), room, smallMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
                        smallMetrics.elidedText(entry->address, Qt::ElideRight, room));
            if (hereW > 0) {
                p->setPen(theme.color(QStringLiteral("status-online")));
                p->drawText(QRect(r.right() - hereW, r.top(), hereW, r.height()), Qt::AlignRight | Qt::AlignVCenter, here);
            }
            p->restore();
        }

    private:
        const QVector<ManageServersDialog::Entry>* servers_;
    };
}

ManageServersDialog::ManageServersDialog(const QVector<Entry>& servers, Actions actions, QWidget* parent)
    : QDialog(parent), actions_(std::move(actions)) {
    setObjectName(QStringLiteral("manageServersDialog"));
    setWindowTitle(tr("label.manageServersTitle"));
    setMinimumWidth(440);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 16, 20, 12);
    v->setSpacing(10);

    auto* title = new QLabel(windowTitle(), this);
    title->setObjectName(QStringLiteral("ownCodeTitle"));
    auto* intro = new QLabel(tr("label.manageServersIntro"), this);
    intro->setObjectName(QStringLiteral("memberNote"));
    intro->setWordWrap(true);
    v->addWidget(title);
    v->addWidget(intro);

    // Dragged within itself: the order is the saved list's as soon as a row is let go.
    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("manageServersList"));
    list_->setItemDelegate(new ServerRowDelegate(&servers_, list_));
    list_->setDragDropMode(QAbstractItemView::InternalMove);
    list_->setDefaultDropAction(Qt::MoveAction);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setMouseTracking(true);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMinimumHeight(kRowHeight * 4);
    v->addWidget(list_, 1);
    // Queued: the drop is still being handled when the move is told, and the rows are made again after.
    // A drop may come as a move or as a row taken out and put back; either way only a new order is saved.
    auto reordered = [this] {
        QStringList ids;
        QStringList before;
        for (int i = 0; i < list_->count(); ++i) ids << list_->item(i)->data(IdRole).toString();
        for (const Entry& e : std::as_const(servers_)) before << e.id;
        if (ids.size() != before.size() || ids == before || !actions_.reorder) return;
        fill(actions_.reorder(ids));
    };
    connect(list_->model(), &QAbstractItemModel::rowsMoved, this, reordered, Qt::QueuedConnection);
    connect(list_->model(), &QAbstractItemModel::rowsInserted, this, reordered, Qt::QueuedConnection);
    connect(list_, &QListWidget::currentRowChanged, this, &ManageServersDialog::refreshButtons);
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, list_->viewport(), [this](const QString&) { list_->viewport()->update(); });

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    remove_ = new QPushButton(tr("button.removeServer"), this);
    remove_->setProperty("class", "destructive");
    clearTrust_ = new QPushButton(tr("button.clearTrust"), this);
    clearTrust_->setProperty("class", "secondary");
    auto* done = new QPushButton(tr("button.done"), this);
    done->setProperty("class", "primary");
    done->setDefault(true);
    buttons->addWidget(remove_);
    buttons->addWidget(clearTrust_);
    buttons->addStretch(1);
    buttons->addWidget(done);
    v->addLayout(buttons);

    connect(done, &QPushButton::clicked, this, &QDialog::accept);
    connect(remove_, &QPushButton::clicked, this, [this] {
        const QString id = selectedId();
        if (!id.isEmpty() && actions_.remove) fill(actions_.remove(id));
    });
    connect(clearTrust_, &QPushButton::clicked, this, [this] {
        const QString id = selectedId();
        if (!id.isEmpty() && actions_.clearTrust) actions_.clearTrust(id);
    });

    fill(servers);
}

void ManageServersDialog::fill(const QVector<Entry>& servers) {
    const QString keep = selectedId();
    servers_ = servers;
    list_->clear();
    for (const Entry& e : servers) {
        auto* item = new QListWidgetItem(e.name, list_);
        item->setData(IdRole, e.id);
        item->setToolTip(synapsys::ui::plainToolTip(e.name + QLatin1Char('\n') + e.address));
        if (e.id == keep) list_->setCurrentItem(item);
    }
    if (!list_->currentItem() && list_->count() > 0) list_->setCurrentRow(0);
    list_->viewport()->update();
    refreshButtons();
}

QString ManageServersDialog::selectedId() const {
    const QListWidgetItem* item = list_ ? list_->currentItem() : nullptr;
    return item ? item->data(IdRole).toString() : QString();
}

void ManageServersDialog::refreshButtons() {
    // The server signed in to stays: leaving it is Disconnect's.
    const QString id = selectedId();
    bool current = false;
    for (const Entry& e : std::as_const(servers_)) if (e.id == id) current = e.current;
    remove_->setEnabled(!id.isEmpty() && !current);
    clearTrust_->setEnabled(!id.isEmpty());
}
