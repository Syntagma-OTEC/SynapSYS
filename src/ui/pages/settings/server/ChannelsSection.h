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
 * once anything has been moved, after what is made, renamed and deleted.
 *
 * Beside the tree, the selected item's pane: its Overview, with its name,
 * its kind, a channel's moderation and its deletion, and its Permissions.
 * One save bar under the pane saves all of it. Permissions are edited against a copy of the sets the server
 * sent, as the server will apply them: a channel follows its category's set
 * until something is changed in it, then holds a copy of its own. What is
 * sent is worked out at save time, as the difference to what the server has,
 * after the layout: each changed entry once, the ones that give more first.
 */

#pragma once

#include "src/ui/base/panels/SettingsSection.h"

#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/ui/sidebar/ChannelTreeRoles.h"

#include <QStandardItemModel>
#include <QColor>
#include <QHash>
#include <QPointer>
#include <QUuid>
#include <vector>

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class SaveBar; class SettingsCard; class SettingsRow; }
class AdminUserModel;
class ChannelPermissionsPane;
class ChannelModerationEditor;
class VoiceChannelEditor;
class ChannelTreeView;
class ElidedLabel;
class QBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QToolButton;
class SubjectPicker;

namespace Ui {
class ChannelsSection;
}

/**
 * @class ChannelsSection
 * @brief Edits the channel tree and submits the result as one batch.
 */
class ChannelsSection : public synapsys::ui::SettingsSection
{
    Q_OBJECT

public:
    /**
     * @brief Builds the section from the channel tree as it is.
     * @param sourceModelPtr Pointer to the source QStandardItemModel representing server data.
     * @param session The login, whose permissions decide which buttons work.
     * @param members The server's members, to name them and to offer them in the permissions; may be null.
     * @param parent Optional parent widget.
     */
    explicit ChannelsSection(QStandardItemModel *sourceModelPtr, synapsys::session::ClientSession* session,
                             AdminUserModel* members = nullptr, QWidget *parent = nullptr);

    /** @brief Releases the working model and the generated UI. */
    ~ChannelsSection();

    /** @return The Voice tab's form, for whoever carries its settings to and from the server. */
    VoiceChannelEditor* voiceEditor() const { return voice_; }

    /** @return Whether there are changes not yet sent: in the tree, its permissions, or the Overview's moderation. */
    bool hasUnsavedChanges() const override;

    /**
     * @brief Whether an item may be moved under a parent.
     *
     * Arranging needs Manage Channels. A category stays among the
     * categories and a channel goes into a category. Into another category,
     * a channel keeps what applied to it unless it is asked to follow the
     * new one, which only then needs Manage Permissions as well.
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
     * @brief The connection ended: a save on its way gets no answer, so the page is let go.
     *
     * What the server holds is shown again, as after a refused batch, and the
     * changes kept here for the tree are dropped; nothing is told it failed.
     */
    void onConnectionEnded() override;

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

    /** @return The row holding the tree and the editor beside it, for the page to stack in a narrow window. */
    QBoxLayout* panes() const;

signals:
    /**
     * @brief The changes were saved and should go to the server.
     * @param payload JSON-encoded batch update.
     */
    void requestChannelUpdate(const QByteArray &payload);

    /** @brief The Voice tab opened on @p channelId: its settings are wanted. */
    void voiceTabShown(quint64 channelId);

    /** @brief A reflex-made channel is to be taken over, once confirmed. */
    void takeOverRequested(quint64 channelId);

protected:
    /** @brief Takes in a tree that changed while the page was not on screen. */
    void showEvent(QShowEvent* event) override;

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
            SetPermissions,     ///< Set one role's or member's overwrite on a channel or category
            ClearPermissions,   ///< Remove one role's or member's overwrite from a channel or category
            SyncPermissions,    ///< A channel follows its category's set again
            DetachPermissions,  ///< A channel takes a copy of its category's set as its own
        };

        Type type;              ///< Operation type
        QString tempId;         ///< Client-generated temporary ID for new items
        uint64_t id = 0;        ///< Real server-assigned ID (0 for new items)
        QString parentId;       ///< Parent category ID for channels
        QString name;           ///< Updated name
        bool    category = false; ///< For permission ops: whether the target is a category
        quint64 subjectId = 0;  ///< For Set and ClearPermissions: the role, or the member's account
        bool    member = false; ///< Whether subjectId names a member ("userId") rather than a role ("roleId")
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
    QPointer<synapsys::session::ClientSession> session_;

    /** @brief The server's members, for names and the picker; the controller owns it. */
    QPointer<AdminUserModel> members_;

    /** @brief The card beside the editor: the two buttons that make things, the tree, and the arrows. */
    synapsys::ui::SettingsCard* treeCard_ = nullptr;
    QPushButton* addCategory_ = nullptr;
    QPushButton* addChannel_ = nullptr;
    ChannelTreeView* tree_ = nullptr;

    /** @brief The selected item's title, and the tabs on its right. */
    QLabel* itemGlyph_ = nullptr;
    ElidedLabel* itemTitle_ = nullptr;
    QWidget* tabs_ = nullptr;
    QPushButton* tabOverview_ = nullptr;
    QPushButton* tabPermissions_ = nullptr;
    QPushButton* tabVoice_ = nullptr;
    QWidget* voicePage_ = nullptr;

    /** @brief The Overview's General card: the name, which renames as it is typed, and the kind. */
    QLineEdit* nameEdit_ = nullptr;
    QString nameFor_;   ///< The item the field shows, by targetKey(), so typing there is not undone by a refresh.
    QLabel* overviewType_ = nullptr;
    QLabel* typeNote_ = nullptr;

    /** @brief The Overview's Danger zone, and its one row with the delete button. */
    synapsys::ui::SettingsCard* dangerCard_ = nullptr;
    synapsys::ui::SettingsRow* deleteRow_ = nullptr;
    QPushButton* delete_ = nullptr;

    /** @brief The Permissions tab. */
    ChannelPermissionsPane* permissionsPane_ = nullptr;

    /** @brief The Overview's slow mode and lock, sent as a batch of their own; see moderationSaving_. */
    ChannelModerationEditor* moderation_ = nullptr;
    VoiceChannelEditor* voice_ = nullptr;

    /** @brief Under the editor while anything differs from the server: saves the tree's batch and the moderation. */
    synapsys::ui::SaveBar* saveBar_ = nullptr;

    /** @brief The roles and members to add, opened from the Permissions tab. */
    SubjectPicker* picker_ = nullptr;

    /** @brief Whether the Permissions tab is the one shown, kept from one item to the next. */
    bool onPermissionsTab_ = false;
    bool onVoiceTab_ = false;

    /** @brief What the open picker is for: to allow View Channel, or to list; and on which item, by targetKey(). */
    bool pickerForAccess_ = false;
    QString pickerTarget_;

    /** @brief An item just made private by someone who could see it, by targetKey(), until the picker closes. */
    QString sightCheck_;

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

    /** @brief True while the Overview's slow mode and lock are on their way: the answer is theirs, not the tree's. */
    bool moderationSaving_ = false;

    /** @brief The moderation goes out once the tree's batch is answered, so each answer is known for whose it is. */
    bool moderationAfterBatch_ = false;

    /** @brief True once something was moved, so the order goes with the next save. */
    bool layoutChanged_ = false;

    /** @brief A channel's permissions: its category's set while synced, else its own. */
    struct ChannelSet {
        bool synced = true;                          ///< Follows its category; new channels do.
        QVector<synapsys::model::Overwrite> own;     ///< Its own set, when not synced.
    };

    /** @brief Every category's and channel's permissions, by the id the tree gives them. */
    struct PermissionState {
        QHash<QString, QVector<synapsys::model::Overwrite>> categories;
        QHash<QString, ChannelSet> channels;
    };

    /** @brief As the server has them, taken with the tree whenever nothing is pending. */
    PermissionState serverPermissions_;

    /** @brief As edited here; the difference is what the next save sends. */
    PermissionState permissions_;

    /** @brief The category each of the server's channels was in when serverPermissions_ was taken. */
    QHash<QString, QString> serverCategoryOf_;

    /** @brief Roles and members added to a target's list with nothing set for them yet, by targetKey(). */
    QHash<QString, QVector<synapsys::model::Overwrite>> listed_;

    /** @brief Builds the batch, sends it, and waits for the answer; then the moderation, if it changed too. */
    void save();

    /** @brief Sends the Overview's slow mode and lock, if they changed. */
    void saveModeration();

    /** @brief Builds the card with the tree, the buttons that make things, and the arrows that order them. */
    void buildTreeCard();

    /** @brief Builds the editor's title row with its tabs, the Overview's cards, the empty page and the save bar. */
    void buildEditor();

    /**
     * @brief Renames the selected item to what its Name field says, as it is typed.
     *
     * A name left empty changes nothing. A name typed back to the one the
     * server has leaves nothing to save.
     *
     * @param text The field's text.
     */
    void renameSelected(const QString& text);

    /**
     * @brief The name a category or channel has on the server.
     * @param item A category or channel in the working tree.
     * @return Its name there; empty for one made here.
     */
    QString serverName(const QStandardItem* item) const;

    /** @brief Takes every set as the server has it, dropping what was changed here. */
    void loadPermissions();

    /**
     * @brief The set that applies to a category or channel, as edited here.
     * @param item A category or channel in the working tree.
     */
    QVector<synapsys::model::Overwrite> appliedSet(const QStandardItem* item) const;

    /**
     * @brief The set that applies to a category or channel when the server comes to its changes.
     *
     * A category's as the server has it; a channel's once the categories'
     * changes and the layout are through.
     *
     * @param item A category or channel in the working tree.
     */
    QVector<synapsys::model::Overwrite> setBeforeChanges(const QStandardItem* item) const;

    /**
     * @brief A channel as the layout leaves it, before its own changes.
     * @param channel A channel in the working tree.
     * @return Following its category, or holding a set of its own.
     */
    ChannelSet afterLayout(const QStandardItem* channel) const;

    /** @return Whether a channel in the working tree follows its category, as edited here. */
    bool isSynced(const QStandardItem* channel) const;

    /** @return The key listed_ keeps an item's added subjects under. */
    QString targetKey(const QStandardItem* item) const;

    /**
     * @brief Puts one entry into an item's set, as the server will.
     *
     * A synced channel first takes a copy of its category's set. Refused,
     * with a notice, past the number of members a set may name.
     *
     * @param item A category or channel in the working tree.
     * @param entry The subject with what it allows and denies; both zero to remove it.
     * @return false if refused.
     */
    bool putEntry(QStandardItem* item, const synapsys::model::Overwrite& entry);

    /**
     * @brief After a change to an item's permissions: the lock, the save buttons and the pane.
     * @param item The category or channel changed.
     * @param sawBefore Whether the user could see it before; if they no longer can, they are told.
     */
    void permissionsChanged(QStandardItem* item, bool sawBefore);

    /** @return Whether the user can see a category or channel with its set as edited here. */
    bool seesIt(const QStandardItem* item) const;

    /** @brief Tells the user that, saved like this, they would no longer see the item. */
    void warnLosingSight(const QStandardItem* item);

    /**
     * @brief What the user may change in a category or channel: what they hold there when the server comes to it.
     * @param item A category or channel in the working tree.
     * @return The bits they may change there; every one for an administrator or the owner.
     */
    quint64 grantableIn(const QStandardItem* item) const;

    /** @return The permissions a category or channel offers: what the channel's kind has, every one for a category. */
    quint64 shownIn(const QStandardItem* item) const;

    /** @brief A role or member as the Permissions tab lists it. */
    struct SubjectInfo {
        QString name;           ///< As shown.
        QColor colour;          ///< Its dot; invalid for the muted one.
        bool editable = false;  ///< Within the user's reach.
        int position = 0;       ///< A role's place, to list the highest first.
    };

    /**
     * @brief Names a role or member, and says whether the user may set something for them.
     * @param who The role or member.
     */
    SubjectInfo describe(const synapsys::model::Overwrite& who) const;

    /**
     * @brief A category or channel in the working tree by its id.
     * @param key Its id, real or made here.
     * @param category Whether it is a category; a channel otherwise.
     * @return The item; null if the tree has none.
     */
    QStandardItem* findItem(const QString& key, bool category) const;

    /** @brief The selected item; null for none. */
    QStandardItem* currentItem() const;

    /** @brief Shows the selected item's title, Overview and Permissions as they are now. */
    void refreshPane();

    /** @brief Marks every private category and channel in the tree with a lock. */
    void refreshLocks();

    /**
     * @brief Opens the picker for the selected item.
     * @param forAccess true to allow those picked View Channel; false to list them.
     * @param anchor Where to open it, in global coordinates.
     */
    void openPicker(bool forAccess, const QRect& anchor);

    /**
     * @brief After a channel moved to another category: keep what applies, or follow the new one.
     *
     * Equal sets, or no Manage Permissions to choose with, decide it at once;
     * otherwise it keeps what applied and the user is asked.
     *
     * @param channel The channel, already in its new category.
     * @param applied The set that applied to it before the move.
     */
    void settleMovedChannel(QStandardItem* channel, const QVector<synapsys::model::Overwrite>& applied);

    /**
     * @brief The permission operations the changes here come to.
     *
     * Categories first, then channels, each against what the server will
     * have by then. Within one target, entries that only give go first,
     * @everyone's first among them; entries that only take go last,
     * @everyone's last: so making something private allows the chosen ones
     * to see it before everyone else stops seeing it.
     *
     * @return The operations, in order.
     */
    std::vector<Operation> permissionOps() const;

    /** @return The channels the layout moves to another category that are to follow it. */
    QStringList syncedMoves() const;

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

    /** @brief A reload is queued for when the event loop is back; the next change adds nothing. */
    bool reloadQueued_ = false;

    /** @brief The tree changed while this page was not on screen; see showEvent(). */
    bool reloadWhenShown_ = false;

    /** @brief The selection is being put back by onCurrentChanged(), which asks nothing then. */
    bool revertingSelection_ = false;

    /** @brief Shows the save bar while there is something to save, its Save enabled while nothing is being sent. */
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
     * @brief Records a rename: one operation per item, whatever was typed before.
     *
     * One made here takes the name it is made with instead; one back at its
     * server name needs no operation at all.
     *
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

    /** @brief Deletes the selected category or channel. */
    void onDeleteSelected();

    /**
     * @brief Enables only the buttons the new selection allows.
     * @param current The row now selected.
     * @param previous The row that was selected before.
     */
    void onCurrentChanged(const QModelIndex &current, const QModelIndex &previous);
};
