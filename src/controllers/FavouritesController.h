/**
 * @file FavouritesController.h
 * @brief Fills the favourites section above the channel list, and keeps it in step.
 * @author SashexSRB
 */

#pragma once

#include <QHash>
#include <QObject>
#include <QString>

class ChannelTreeView;
class QStandardItem;
class QStandardItemModel;
class QTimer;

namespace synapsys::controller {

    /**
     * @class FavouritesController
     * @brief Mirrors the favourite channels' rows of the channel list into a tree of their own.
     *
     * A section row, "Favourites", holds a copy of each favourite channel's row
     * in the list's order: its name, kind, unread state and mentions, refreshed
     * whenever the channel list changes. The copies are dragged to reorder,
     * and a click on one opens the channel itself. The channel list is never
     * changed, so everything that walks it meets each channel once.
     */
    class FavouritesController : public QObject {
        Q_OBJECT

    public:
        /** @brief Most rows shown before the section scrolls. */
        static constexpr int kMaxVisibleRows = 8;

        /**
         * @brief Wires the section.
         * @param view The favourites tree, above the channel list.
         * @param channels The channel list's model.
         * @param parent Parent object.
         */
        FavouritesController(ChannelTreeView* view, QStandardItemModel* channels, QObject* parent = nullptr);

        /** @return The channels shown, in order: favourites the channel list holds now. */
        QStringList shown() const;

    signals:
        /** @brief A favourite was clicked: its channel is to be opened. */
        void channelChosen(const QString& channelId);

    private:
        /** @brief Builds the section again from the channel list and the favourites. */
        void rebuild();

        /** @brief Copies changed rows of the channel list into their copies here. */
        void refresh(const QModelIndex& topLeft, const QModelIndex& bottomRight);

        /** @brief Saves the order the rows were dragged into. */
        void takeDraggedOrder();

        /** @brief Sizes the tree to its rows, up to kMaxVisibleRows, and hides it when there are none. */
        void fitHeight();

        ChannelTreeView* view_;
        QStandardItemModel* channels_;
        QStandardItemModel* model_;

        /** @brief The section's row, holding the copies; null while there is none. */
        QStandardItem* section_ = nullptr;

        /** @brief Each copy, by channel id. */
        QHash<QString, QStandardItem*> copies_;

        /** @brief Coalesces the rebuilds a burst of changes to the channel list asks for. */
        QTimer* rebuildTimer_ = nullptr;

        /** @brief Set while rebuilding, so the rows it inserts are not taken for a drag. */
        bool rebuilding_ = false;

        /** @brief Whether the section was folded, kept through rebuilds. */
        bool folded_ = false;
    };
}
