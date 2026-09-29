/**
 * @file ChannelManagerDialog.h
 * @brief Dialog for managing server categories and channels.
 * @author SashexSRB
 *
 * Edits categories and channels against a working copy, records every change as
 * an operation, and submits them as one batch payload.
 */

#pragma once

#include "ui_channelManagerDialog.h"
#include <QDialog>
#include <QStandardItemModel>
#include <QHash>
#include <QUuid>
#include <vector>

namespace synapsys::session { class ClientSession; }
class QPushButton;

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
 * @brief Edits the channel tree and submits the result as one batch.
 */
class ChannelManagerDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * @brief Constructs the dialog.
     * @param sourceModelPtr Pointer to the source QStandardItemModel representing server data.
     * @param session The login, whose permissions decide which buttons work.
     * @param parent Optional parent widget.
     */
    explicit ChannelManagerDialog(QStandardItemModel *sourceModelPtr, synapsys::session::ClientSession* session, QWidget *parent = nullptr);

    /** @brief Releases the working model and the generated UI. */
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
    /** @brief Builds the batch payload, emits it, and closes. */
    void accept() override;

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
            SetDefaultChannel,  ///< Mark channel as default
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
    Ui::ChannelManagerDialog *ui = nullptr;

    /** @brief Original server model. */
    QStandardItemModel *sourceModel = nullptr;

    /** @brief The login, for permissions and the current overwrites. */
    synapsys::session::ClientSession* session_ = nullptr;

    /** @brief Opens the overwrite editor for the selected item. */
    QPushButton* btnPermissions_ = nullptr;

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
     * @brief Whether anything was actually changed.
     * @return true if at least one operation was recorded.
     */
    bool hasMeaningfulChanges() const;

    /**
     * @brief Builds a JSON payload representing all operations for server update.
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

    /** @brief Marks the selected channel as the server's default. */
    void onSetDefault();

    /** @brief Edits the overwrites of the selected channel or category. */
    void onEditPermissions();

    /**
     * @brief Enables only the buttons the new selection allows.
     * @param current The row now selected.
     * @param previous The row that was selected before.
     */
    void onCurrentChanged(const QModelIndex &current, const QModelIndex &previous);
};
