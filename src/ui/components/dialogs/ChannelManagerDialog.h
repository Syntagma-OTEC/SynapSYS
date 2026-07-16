/**
 * @file ChannelManagerDialog.h
 * @brief Dialog for managing server categories and channels.
 * @author SashexSRB
 *
 * ChannelManagerDialog allows users to create, edit, delete, and reorder categories
 * and channels for a server. It tracks client-side operations and generates a
 * batch update payload to synchronize with the server.
 */

#pragma once

#include "ui_channelManagerDialog.h"
#include <QDialog>
#include <QStandardItemModel>
#include <QHash>
#include <QUuid>
#include <vector>

/**
 * @struct Channel
 * @brief Represents a single chat channel.
 */
struct Channel {
    uint64_t id = 0;            ///< Unique identifier
    QString name;               ///< Channel name
};

/**
 * @struct Category
 * @brief Represents a category containing channels.
 */
struct Category {
    uint64_t id = 0;            ///< Unique identifier
    QString name;               ///< Category name
    QVector<Channel> channels;  ///< Channels under this category
};

/** @brief Role for storing persistent IDs in QStandardItem. */
const int PersistentIdRole = Qt::UserRole + 10;

namespace Ui {
class ChannelManagerDialog;
}

/**
 * @class ChannelManagerDialog
 * @brief Dialog for creating, editing, and deleting server categories and channels.
 *
 * Maintains a working copy of the model for safe edits, tracks all operations
 * performed by the user, and emits a JSON payload representing batch changes
 * to synchronize with the server.
 */
class ChannelManagerDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * @brief Constructs the dialog.
     * @param sourceModelPtr Pointer to the source QStandardItemModel representing server data.
     * @param parent Optional parent widget.
     */
    explicit ChannelManagerDialog(QStandardItemModel *sourceModelPtr, QWidget *parent = nullptr);

    /**
     * @brief Destroys the dialog and releases resources.
     */
    ~ChannelManagerDialog();

    /**
     * @brief Applies server-assigned IDs to items that were temporarily created on the client.
     * @param tempToReal Mapping from temporary client IDs to real server IDs.
     */
    void applyServerIdMappings(const QHash<QString, uint64_t> &tempToReal);

signals:
    /**
     * @brief Emitted when the user accepts changes and a payload is ready for server update.
     * @param payload JSON-encoded batch update.
     */
    void requestChannelUpdate(const QByteArray &payload);

protected:
    /**
     * @brief Override to handle user acceptance and emit payload.
     */
    void accept() override;

private:
    /**
     * @struct Operation
     * @brief Tracks a single operation performed by the user.
     */
    struct Operation {
        /**
         * @enum Type
         * @brief  Type of operation to apply.
         */
        enum class Type : uint8_t {
            CreateCategory,     ///< Create new category
            UpdateCategory,     ///< Rename existing category
            DeleteCategory,     ///< Delete category
            CreateChannel,      ///< Create new channel
            UpdateChannel,      ///< Rename existing channel
            DeleteChannel,      ///< Delete channel
            SetDefaultChannel,  ///< Mark channel as default
        };

        Type type;              ///< Operation type
        QString tempId;         ///< Client-generated temporary ID for new items
        uint64_t id = 0;        ///< Real server-assigned ID (0 for new items)
        QString parentId;       ///< Parent category ID for channels
        QString name;           ///< Updated name

        /**
         * @brief Struct constructor.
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
    Ui::ChannelManagerDialog *ui = nullptr;

    /** @brief Original server model. */
    QStandardItemModel *sourceModel = nullptr;

    /** @brief Working copy for edits. */
    QStandardItemModel *workingModel = nullptr;

    /** @brief List of all operations. */
    std::vector<Operation> operations;

    /** @brief Lookup table for temp IDs. */
    QHash<QString, QStandardItem*> tempIdToItem;

    /**
     * @brief Copies the structure of a model to another model.
     * @param src Source model.
     * @param dst Destination model.
     */
    void copyModelStructure(const QStandardItemModel *src, QStandardItemModel *dst);

    /**
     * @brief Deep-clones a QStandardItem and all its children.
     * @param src Item to clone.
     * @return Pointer to the cloned item.
     */
    QStandardItem* deepClone(const QStandardItem *src) const;

    /**
     * @brief Retrieves the persistent ID string from an item.
     * @param item QStandardItem pointer.
     * @return ID as QString, either temp or real server ID.
     */
    QString getItemIdString(const QStandardItem *item) const;

    /**
     * @brief Checks if an ID string represents a temporary client-generated ID.
     * @param idStr ID string.
     * @retval true ID is temporary.
     * @retval false ID is not temporary.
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
     */
    void addCreateChannelOp(const QString &tempId, const QString &parentIdStr, const QString &name);

    /**
     * @brief Records an update (rename) operation.
     * @param item Item being renamed.
     * @param newName New name.
     */
    void addUpdateOp(QStandardItem *item, const QString &newName);

    /**
     * @brief Records a delete operation for an item.
     * @param item Item to delete.
     */
    void addDeleteOp(QStandardItem *item);

    /**
     * @brief Checks if any meaningful changes exist.
     * @retval true Operations list is not empty.
     * @retval false Operation list is empty.
     */
    bool hasMeaningfulChanges() const;

    /**
     * @brief Builds a JSON payload representing all operations for server update.
     * @return JSON-encoded QByteArray.
     */
    QByteArray buildBatchUpdatePayload() const;

private slots:
    /**
     * @brief Handles the "Add Category" button click.
     */
    void onAddCategory();

    /**
     * @brief Handles the "Add Channel" button click.
     */
    void onAddChannel();

    /**
     * @brief Handles the "Edit Selected" button click.
     */
    void onEditSelected();

    /**
     * @brief Handles the "Delete Selected" button click.
     */
    void onDeleteSelected();

    /**
     * @brief Handles the "Set Default Channel" button click.
     */
    void onSetDefault();

    /**
     * @brief Updates button states when the current tree selection changes.
     * @param current Newly selected index.
     * @param previous Previously selected index.
     */
    void onCurrentChanged(const QModelIndex &current, const QModelIndex &previous);
};
