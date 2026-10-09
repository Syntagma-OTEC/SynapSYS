/**
 * @file ChannelsSection.h
 * @brief The server settings section for categories, channels and their permissions.
 * @author SashexSRB
 *
 * Edits categories and channels against a working copy, records every change as
 * an operation, and submits them as one batch payload when saved. Until then
 * the changes can be discarded; once the server has applied them, the working
 * copy follows the tree the server sends out again.
 *
 * Categories and channels are put in order with the arrows under the tree. A
 * channel moved past the first or last place in its category goes on into
 * the category above or below. The order goes to the server as one layout,
 * at the end of the batch, once anything has been moved.
 */

#pragma once

#include "src/model/ChannelType.h"
#include "src/ui/components/models/ChannelTreeRoles.h"

#include <QWidget>
#include <QStandardItemModel>
#include <QHash>
#include <QUuid>
#include <vector>

namespace synapsys::session { class ClientSession; }
class QPushButton;
class QToolButton;

namespace Ui {
class ChannelsSection;
}

/**
 * @class ChannelsSection
 * @brief Edits the channel tree and submits the result as one batch.
 */
class ChannelsSection : public QWidget
{
    Q_OBJECT

public:
    /**
     * @brief Builds the section from the channel tree as it is.
     * @param sourceModelPtr Pointer to the source QStandardItemModel representing server data.
     * @param session The login, whose permissions decide which buttons work.
     * @param parent Optional parent widget.
     */
    explicit ChannelsSection(QStandardItemModel *sourceModelPtr, synapsys::session::ClientSession* session, QWidget *parent = nullptr);

    /** @brief Releases the working model and the generated UI. */
    ~ChannelsSection();

    /** @return Whether there are changes not yet sent. */
    bool hasUnsavedChanges() const { return hasMeaningfulChanges() && !saving_; }

    /**
     * @brief Whether an item may be moved under a parent.
     *
     * Arranging needs Manage Channels. A category stays among the
     * categories and a channel goes into a category. Into another category,
     * a channel takes on that category's permissions, so that needs Manage
     * Permissions too, unless it is not made yet and has none.
     *
     * @param item The category or channel, in the section's tree.
     * @param parent Where it would go: a category for a channel, invalid for a category.
     * @return true if allowed.
     */
    bool canMove(const QModelIndex& item, const QModelIndex& parent) const;

    /**
     * @brief Moves a category or channel to a given place.
     * @param item The category or channel, in the section's tree.
     * @param parent Where it goes: a category for a channel, invalid for a category.
     * @param row Its place there, counted before it leaves where it was.
     * @return true if it moved; false if refused or already there.
     */
    bool moveItem(const QModelIndex& item, const QModelIndex& parent, int row);

    /**
     * @brief The server applied the batch: new items take the ids it gave them.
     *
     * Does nothing unless a save made here is waiting for its answer.
     * @param tempToReal Mapping from temporary client IDs to real server IDs.
     */
    void onSaved(const QHash<QString, uint64_t> &tempToReal);

    /**
     * @brief The server refused the batch.
     *
     * It applies a batch as far as it gets, so what it holds now is shown,
     * from its tree, and the changes kept here are dropped with a notice.
     * Does nothing unless a save made here is waiting for its answer.
     */
    void onSaveFailed();

    /**
     * @brief Selects a category or channel, as if it had been clicked.
     *
     * For opening the section at one, from the channel list's menu.
     *
     * @param id Its id.
     * @param category Whether it is a category; a channel otherwise.
     * @return false if the tree here has no such item.
     */
    bool selectItem(quint64 id, bool category);

signals:
    /**
     * @brief The changes were saved and should go to the server.
     * @param payload JSON-encoded batch update.
     */
    void requestChannelUpdate(const QByteArray &payload);

private:
    /**
     * @struct Operation
     * @brief Tracks a single operation performed by the user.
     */
    struct Operation {
        /**
         * @enum Type
         * @brief Which change one operation records.
         */
        enum class Type : uint8_t {
            CreateCategory,     ///< Create new category
            UpdateCategory,     ///< Rename existing category
            DeleteCategory,     ///< Delete category
            CreateChannel,      ///< Create new channel
            UpdateChannel,      ///< Rename existing channel
            DeleteChannel,      ///< Delete channel
            SetPermissions,     ///< Set one role's overwrite on a channel or category
            ClearPermissions,   ///< Remove one role's overwrite from a channel or category
        };

        Type type;              ///< Operation type
        QString tempId;         ///< Client-generated temporary ID for new items
        uint64_t id = 0;        ///< Real server-assigned ID (0 for new items)
        QString parentId;       ///< Parent category ID for channels
        QString name;           ///< Updated name
        bool    category = false; ///< For permission ops: whether the target is a category
        quint64 roleId = 0;     ///< For permission ops: the role
        quint64 allow = 0;      ///< For SetPermissions: bits allowed
        quint64 deny = 0;       ///< For SetPermissions: bits denied
        synapsys::model::ChannelType channelType = synapsys::model::ChannelType::Text; ///< For CreateChannel: its kind

        /**
         * @brief Builds one operation.
         * @param t Which change this records.
         * @param tId Client-generated temporary id, for new items.
         * @param realId Server-assigned id, zero for new items.
         * @param pId Parent category id, for channels.
         * @param n The name being set.
         */
        Operation(Type t = Type{},
                  QString tId = {},
                  uint64_t realId = 0,
                  QString pId = {},
                  QString n = {})
            : type(t),
            tempId(std::move(tId)),
            id(realId),
            parentId(std::move(pId)),
            name(std::move(n))
        {
        }
    };

    /** @brief UI pointer. */
    Ui::ChannelsSection *ui = nullptr;

    /** @brief Original server model. */
    QStandardItemModel *sourceModel = nullptr;

    /** @brief The login, for permissions and the current overwrites. */
    synapsys::session::ClientSession* session_ = nullptr;

    /** @brief Opens the overwrite editor for the selected item. */
    QPushButton* btnPermissions_ = nullptr;

    /** @brief Move the selected item one place up or down. */
    QToolButton* btnUp_ = nullptr;
    QToolButton* btnDown_ = nullptr;

    /** @brief Working copy for edits. */
    QStandardItemModel *workingModel = nullptr;

    /** @brief List of all operations. */
    std::vector<Operation> operations;

    /** @brief Lookup table for temp IDs. */
    QHash<QString, QStandardItem*> tempIdToItem;

    /** @brief True from a save until the server answers it. */
    bool saving_ = false;

    /** @brief True once something was moved, so the order goes with the next save. */
    bool layoutChanged_ = false;

    /** @brief Builds the batch, sends it, and waits for the answer. */
    void save();

    /**
     * @brief Where the selected item would go one place up or down.
     *
     * A category swaps with its neighbour. A channel swaps with its
     * neighbour, and from the first or last place in its category goes to
     * the end of the category above or the start of the one below.
     *
     * @param up true for up.
     * @param parent Set to where it would go: a category for a channel, invalid for a category.
     * @param row Set to its place there, counted before it leaves where it was.
     * @return false when there is nowhere to go, or the move is not allowed.
     */
    bool stepTarget(bool up, QModelIndex& parent, int& row) const;

    /**
     * @brief Moves the selected item one place.
     * @param up true for up.
     */
    void step(bool up);

    /** @brief Enables each arrow only when its move is possible and allowed. */
    void updateOrderButtons();

    /** @brief Drops every change and starts again from the tree as the server has it. */
    void discard();

    /** @brief Takes the tree as the server has it again, unless there are changes not yet saved. */
    void reloadIfUnchanged();

    /** @brief Enables Save and Discard while there is something to save, and nothing is being sent. */
    void updateSaveButtons();

    /**
     * @brief Copies the structure of a model to another model.
     * @param src Source model.
     * @param dst Destination model.
     */
    void copyModelStructure(const QStandardItemModel *src, QStandardItemModel *dst);

    /**
     * @brief Clones a category and its channels.
     *
     * The threads the live tree shows under its channels are not part of
     * its structure, and are left behind.
     *
     * @param src Item to clone.
     * @param depth How far down the tree @p src is: 0 for a category.
     * @return Pointer to the cloned item.
     */
    QStandardItem* deepClone(const QStandardItem *src, int depth = 0) const;

    /**
     * @brief Retrieves the persistent ID string from an item.
     * @param item QStandardItem pointer.
     * @return ID as QString, either temp or real server ID.
     */
    QString getItemIdString(const QStandardItem *item) const;

    /**
     * @brief Whether an id was generated on the client rather than the server.
     * @param idStr The id to inspect.
     * @return true if it is temporary.
     */
    bool isTempId(const QString &idStr) const;

    /**
     * @brief Records a "create category" operation.
     * @param tempId Temporary client-generated ID.
     * @param name Category name.
     */
    void addCreateCategoryOp(const QString &tempId, const QString &name);

    /**
     * @brief Records a "create channel" operation.
     * @param tempId Temporary client-generated ID.
     * @param parentIdStr Parent category ID.
     * @param name Channel name.
     * @param type Its kind.
     */
    void addCreateChannelOp(const QString &tempId, const QString &parentIdStr, const QString &name,
                            synapsys::model::ChannelType type);

    /**
     * @brief Records an update (rename) operation.
     * @param item Item being renamed.
     * @param newName New name.
     */
    void addUpdateOp(QStandardItem *item, const QString &newName);

    /**
     * @brief Records a delete operation for an item.
     *
     * What was not made yet, the item or anything in it, is dropped from the
     * batch instead, every operation on it included.
     *
     * @param item Item to delete.
     */
    void addDeleteOp(QStandardItem *item);

    /**
     * @brief Whether anything was actually changed.
     * @return true if at least one operation was recorded or something was moved.
     */
    bool hasMeaningfulChanges() const;

    /**
     * @brief Builds a JSON payload representing all operations for server update.
     *
     * What is made comes first, categories before channels, each channel in
     * the category it is in by now, so that everything after can name it.
     * The layout, if anything moved, comes last.
     *
     * @return JSON-encoded QByteArray.
     */
    QByteArray buildBatchUpdatePayload() const;

private slots:
    /** @brief Adds a category and records the operation. */
    void onAddCategory();

    /** @brief Adds a channel under the selected category. */
    void onAddChannel();

    /** @brief Renames the selected category or channel. */
    void onEditSelected();

    /** @brief Deletes the selected category or channel. */
    void onDeleteSelected();

    /** @brief Edits the overwrites of the selected channel or category. */
    void onEditPermissions();

    /**
     * @brief Enables only the buttons the new selection allows.
     * @param current The row now selected.
     * @param previous The row that was selected before.
     */
    void onCurrentChanged(const QModelIndex &current, const QModelIndex &previous);
};
