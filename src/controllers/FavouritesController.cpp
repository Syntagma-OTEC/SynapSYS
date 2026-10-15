/**
 * @file FavouritesController.cpp
 * @brief Implementation of FavouritesController.h.
 * @author SashexSRB
 */

#include "FavouritesController.h"

#include "src/network/FavouriteChannels.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/views/ChannelTreeView.h"

#include <QCoreApplication>
#include <QSet>
#include <QStandardItemModel>
#include <QTimer>

#include <algorithm>

namespace synapsys::controller {

namespace {
    QString idOf(const QStandardItem* item) {
        const QVariant id = item->data(PersistentIdRole);
        return id.userType() == QMetaType::QString ? id.toString() : QString::number(id.toULongLong());
    }
}

FavouritesController::FavouritesController(ChannelTreeView* view, QStandardItemModel* channels, QObject* parent)
    : QObject(parent),
      view_(view),
      channels_(channels),
      model_(new QStandardItemModel(this))
{
    Q_ASSERT(view_ && channels_);

    view_->setModel(model_);
    view_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view_->setContextMenuPolicy(Qt::CustomContextMenu);
    view_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    // Dragged to a new place in the section, and nowhere else.
    view_->setDragEnabled(true);
    view_->setAcceptDrops(true);
    view_->setDropIndicatorShown(true);
    view_->setDragDropMode(QAbstractItemView::InternalMove);
    view_->setDefaultDropAction(Qt::MoveAction);
    model_->invisibleRootItem()->setFlags(Qt::ItemIsEnabled);

    // A burst of changes to the channel list, as when it is sent again, is one rebuild.
    rebuildTimer_ = new QTimer(this);
    rebuildTimer_->setSingleShot(true);
    rebuildTimer_->setInterval(0);
    connect(rebuildTimer_, &QTimer::timeout, this, &FavouritesController::rebuild);

    const auto later = [this] { rebuildTimer_->start(); };
    connect(channels_, &QAbstractItemModel::modelReset, this, later);
    connect(channels_, &QAbstractItemModel::rowsInserted, this, later);
    connect(channels_, &QAbstractItemModel::rowsRemoved, this, later);
    connect(channels_, &QAbstractItemModel::rowsMoved, this, later);
    connect(channels_, &QAbstractItemModel::layoutChanged, this, later);
    connect(channels_, &QAbstractItemModel::dataChanged, this, &FavouritesController::refresh);
    connect(&network::FavouriteChannels::instance(), &network::FavouriteChannels::changed, this, later);

    // A drop inserts the dragged copy where it lands, then takes the old one out.
    connect(model_, &QAbstractItemModel::rowsRemoved, this, [this] {
        if (!rebuilding_) QTimer::singleShot(0, this, &FavouritesController::takeDraggedOrder);
    });

    connect(view_, &QAbstractItemView::clicked, this, [this](const QModelIndex& index) {
        if (!index.parent().isValid()) return;
        if (const QStandardItem* copy = model_->itemFromIndex(index)) emit channelChosen(idOf(copy));
    });

    // The section folds like a category; it stays folded through a rebuild.
    connect(view_, &QTreeView::collapsed, this, [this] { if (!rebuilding_) { folded_ = true;  fitHeight(); } });
    connect(view_, &QTreeView::expanded,  this, [this] { if (!rebuilding_) { folded_ = false; fitHeight(); } });
}

QStringList FavouritesController::shown() const {
    QStringList ids;
    if (!section_) return ids;
    for (int row = 0; row < section_->rowCount(); ++row) ids << idOf(section_->child(row));
    return ids;
}

void FavouritesController::rebuild() {
    rebuilding_ = true;
    model_->clear();
    section_ = nullptr;
    copies_.clear();

    const QStringList& favourites = network::FavouriteChannels::instance().ids();
    if (!favourites.isEmpty()) {
        // The channel list, by id, walked once.
        QHash<QString, const QStandardItem*> byId;
        for (int cat = 0; cat < channels_->rowCount(); ++cat) {
            const QStandardItem* category = channels_->item(cat);
            for (int row = 0; row < category->rowCount(); ++row) byId.insert(idOf(category->child(row)), category->child(row));
        }

        // Only what the list holds now: one this account cannot see stays a favourite, unshown.
        QList<QStandardItem*> rows;
        for (const QString& id : favourites) {
            const QStandardItem* source = byId.value(id);
            if (!source) continue;
            QStandardItem* copy = source->clone();
            copy->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
            copies_.insert(id, copy);
            rows << copy;
        }

        if (!rows.isEmpty()) {
            section_ = new QStandardItem(QCoreApplication::translate("FavouritesController", "label.favourites"));
            section_->setData(true, FavouritesSectionRole);
            section_->setFlags(Qt::ItemIsEnabled | Qt::ItemIsDropEnabled);
            section_->appendRows(rows);
            model_->appendRow(section_);
            view_->setExpanded(section_->index(), !folded_);
        }
    }

    rebuilding_ = false;
    fitHeight();
}

void FavouritesController::refresh(const QModelIndex& topLeft, const QModelIndex& bottomRight) {
    // Channels only: a category's row or a thread's has no copy here.
    const QModelIndex category = topLeft.parent();
    if (copies_.isEmpty() || !category.isValid() || category.parent().isValid()) return;

    for (int row = topLeft.row(); row <= bottomRight.row(); ++row) {
        const QStandardItem* source = channels_->itemFromIndex(channels_->index(row, 0, category));
        if (!source) continue;
        QStandardItem* copy = copies_.value(idOf(source));
        if (!copy) continue;

        const QMap<int, QVariant> data = channels_->itemData(source->index());
        for (auto it = data.cbegin(); it != data.cend(); ++it)
            if (copy->data(it.key()) != it.value()) copy->setData(it.value(), it.key());
    }
}

void FavouritesController::takeDraggedOrder() {
    if (!section_) return;

    // The shown ones take their new order in the places shown ones had; one not shown stays where it was.
    auto& list = network::FavouriteChannels::instance();
    const QStringList dragged = shown();
    const QSet<QString> moved(dragged.cbegin(), dragged.cend());
    QStringList order = list.ids();
    qsizetype next = 0;
    for (QString& id : order)
        if (moved.contains(id) && next < dragged.size()) id = dragged.at(next++);
    list.reorder(order);

    // Whatever the drop left behind, the rows are built again from the list as saved.
    rebuildTimer_->start();
}

void FavouritesController::fitHeight() {
    if (!section_) {
        view_->hide();
        return;
    }

    // The section's own row and, unfolded, its channels' up to the limit; every channel's row is as tall.
    const int sectionHeight = view_->sizeHintForIndex(section_->index()).height();
    const int rowHeight = section_->rowCount() > 0 ? view_->sizeHintForIndex(section_->child(0)->index()).height() : 0;
    const int rows = folded_ ? 0 : std::min(section_->rowCount(), kMaxVisibleRows);
    const QMargins margins = view_->contentsMargins();
    view_->setFixedHeight(sectionHeight + rows * rowHeight + margins.top() + margins.bottom());
    view_->show();
}

}
